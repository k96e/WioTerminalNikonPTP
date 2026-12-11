// Camera model on top of PtpTransport: session handling, device info,
// shooting parameters (read / step / write), Nikon event polling, capture.
#pragma once
#include <Arduino.h>
#include "ptp_transport.h"

enum ParamId : uint8_t {
  P_SHUTTER = 0,  // tiles, row 1
  P_APERTURE,
  P_ISO,
  P_EV,
  P_WB,           // tiles, row 2
  P_FOCUS,
  P_METER,
  P_DRIVE,
  P_MODE,         // exposure mode: badge in the status bar (dial on the body)
  P_COUNT
};
static const uint8_t kTileCount = P_MODE;  // navigable parameters

struct PropState {
  static const uint16_t kMaxEnum = 128;
  uint16_t code = 0;     // resolved PTP property code, 0 = camera lacks it
  uint16_t type = 0;
  bool valid = false;    // descriptor read successfully
  bool writable = false;
  uint32_t value = 0;    // raw value (signed types are sign-extended)
  uint8_t form = 0;      // PTP_DPFF_*
  uint16_t count = 0;    // enumeration entries stored
  uint32_t vals[kMaxEnum];
  int32_t rmin = 0, rmax = 0, rstep = 1;

  uint16_t optionCount() const;
  uint32_t optionAt(uint16_t i) const;
  int indexOf(uint32_t v) const;  // -1 if not in list
};

struct CaptureResult {
  uint16_t code = 0;        // PTP response of the release command
  uint32_t handle = 0;      // object handle of the new image (0 = unknown)
  uint16_t format = 0;      // object format of that image
  char filename[24] = {0};
  uint32_t thumbLen = 0;    // bytes of JPEG thumbnail in the caller's buffer
};

enum class CamState : uint8_t { NoDevice, Connecting, Ready, Failed };

class NikonCamera {
 public:
  typedef void (*PhaseCb)(const char *phase);

  explicit NikonCamera(PtpTransport &t) : tr(t) {}

  // Call every loop(): connects on attach, polls events, refreshes.
  void loop();

  CamState state() const { return st; }
  const char *statusText() const { return status; }
  const char *manufacturer() const { return mfg; }
  const char *model() const { return mdl; }
  const char *firmware() const { return fw; }
  const char *serial() const { return sn; }
  bool isNikon() const { return vendorExt == PTP_VENDOR_NIKON || tr.vid() == USB_VID_NIKON; }
  uint16_t opCount() const { return nOps; }
  uint16_t propCount() const { return nProps; }
  uint16_t vid() const { return tr.vid(); }
  uint16_t pid() const { return tr.pid(); }

  const PropState &param(ParamId id) const { return params[id]; }
  bool available(ParamId id) const { return params[id].code && params[id].valid; }
  int battery() const { return batteryPct; }          // -1 unknown
  int32_t shotsRemaining() const { return remaining; }  // -1 unknown
  bool isoAuto() const { return isoAutoOn; }
  bool canCapture() const;

  // Bitmask of ParamId (+ bit 15 for status bar) that changed since last call.
  uint16_t takeDirty() {
    uint16_t d = dirty;
    dirty = 0;
    return d;
  }
  static const uint16_t DIRTY_STATUS = 0x8000;

  uint16_t setParam(ParamId id, uint32_t raw);
  uint16_t capture(bool autofocus, CaptureResult *res, uint8_t *thumbBuf, uint32_t thumbCap,
                   PhaseCb cb);

  static void formatValue(ParamId id, uint16_t code, uint32_t raw, char *out, size_t n);
  static const char *paramLabel(ParamId id);
  static const char *rcText(uint16_t rc);

 private:
  bool connect();
  void resolveCodes();
  bool refreshParam(ParamId id);
  void refreshAll();
  void refreshStatus();
  bool pollEvents(uint32_t *added = nullptr, uint8_t *nAdded = nullptr, bool *captureDone = nullptr);
  void onPropChanged(uint16_t code);
  bool supportsOp(uint16_t op) const;
  bool supportsProp(uint16_t code) const;
  uint16_t getPropDesc(uint16_t code, PropState *ps);
  bool readPropU32(uint16_t code, uint32_t *v);
  uint16_t waitReady(uint32_t timeoutMs);
  bool setPcMode(bool on);
  uint16_t release(bool autofocus);
  uint16_t captureShot(bool autofocus, CaptureResult *res, uint8_t *thumbBuf, uint32_t thumbCap,
                       PhaseCb cb);
  void handleTransportError(uint16_t rc);
  void setStatus(const char *s);

  PtpTransport &tr;
  CamState st = CamState::NoDevice;
  uint32_t seenGen = 0;
  char status[40] = "Waiting for camera";
  char mfg[24] = "", mdl[32] = "", fw[16] = "", sn[24] = "";
  uint32_t vendorExt = 0;

  static const uint16_t kMaxOps = 256, kMaxProps = 256;
  uint16_t ops[kMaxOps];
  uint16_t nOps = 0;
  uint16_t props[kMaxProps];
  uint16_t nProps = 0;

  PropState params[P_COUNT];
  int batteryPct = -1;
  int32_t remaining = -1;
  bool isoAutoOn = false;
  bool controlMode = false;   // camera currently in PC control mode
  bool needsPcMode = false;   // this body refused a release outside it
  bool release1Arg = false;   // body takes 0x9207 with one parameter
  uint16_t dirty = 0;

  uint32_t nextEventPoll = 0;
  uint32_t nextFullRefresh = 0;
  uint32_t nextRetry = 0;
  uint8_t connectTries = 0;
  uint8_t errorStreak = 0;
};
