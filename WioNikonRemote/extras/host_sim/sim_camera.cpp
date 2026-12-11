// Simulated Nikon Z camera behind a full-speed USB host.
//
// USB level: each PTP container is one bulk transfer. inTransfer() hands out
// 64-byte packets and stops on a short packet or when the requested length
// is reached, exactly like USB_Host_Library_SAMD; containers whose length is
// a multiple of 64 are followed by a zero-length packet. An empty queue NAKs.
#include "sim.h"
#include <Usb.h>
#include <deque>
#include <map>
#include <vector>
#include <cassert>
#include <cmath>

#include "../../ptp_codes.h"
#include "../../usb_bulk.h"

// ---------------------------------------------------------------------------
// Virtual time / pins / serial
// ---------------------------------------------------------------------------
static uint32_t g_now = 1000;
uint32_t millis() { return g_now; }
void delay(uint32_t ms) { g_now += ms; }
void simAdvance(uint32_t ms) { g_now += ms; }

static int g_pins[128];
static bool g_pinsInit = false;
void pinMode(uint8_t, uint8_t) {
  if (!g_pinsInit) {
    for (int &p : g_pins) p = HIGH;
    g_pinsInit = true;
  }
}
int digitalRead(uint8_t pin) { return g_pinsInit ? g_pins[pin] : HIGH; }
void digitalWrite(uint8_t pin, uint8_t v) {
  if (pin == PIN_USB_HOST_ENABLE || pin == OUTPUT_CTR_5V) simState().forbiddenPinWrites++;
}
void simSetPin(uint8_t pin, int v) { g_pins[pin] = v; }

SimSerial Serial1;
bool g_quietLog = false;
size_t SimSerial::printf(const char *fmt, ...) {
  if (g_quietLog) return 0;
  va_list ap;
  va_start(ap, fmt);
  int n = vfprintf(stdout, fmt, ap);
  va_end(ap);
  return n;
}
size_t SimSerial::print(const char *s) { return g_quietLog ? 0 : fputs(s, stdout); }

// ---------------------------------------------------------------------------
// Camera model
// ---------------------------------------------------------------------------
struct Prop {
  uint16_t type;
  bool rw;
  uint32_t value;
  std::vector<uint32_t> list;  // enumeration (empty = none)
};

static SimState g_state;
SimState &simState() { return g_state; }

static std::map<uint16_t, Prop> g_props;
static std::deque<std::vector<uint8_t>> g_inQ;  // pending IN transfers
static std::vector<uint8_t> g_out;              // partial OUT container
static uint32_t g_tidExpected = 0;
static bool g_sessionOpen = false;
static uint16_t g_pendingSetCode = 0;           // waiting for data phase
static uint32_t g_pendingSetTid = 0;
static std::deque<std::pair<uint16_t, uint32_t>> g_events;
static int g_busyPolls = 0;
static bool g_vbus = false;
static bool g_afFailPending = false;
static bool g_finalPending = false;
static uint32_t g_finalDue = 0, g_finalHandle = 0;
static const uint32_t kTempBit = 0x20000000;
// Current IN container being delivered packet by packet.
static std::vector<uint8_t> g_cur;
static size_t g_curOff = 0;
static bool g_curActive = false;
static bool g_midNakDone = false;
static uint32_t g_objCounter = 0x1000;
static int g_fileNo = 41;

static std::vector<uint8_t> g_thumb;

static void le16(std::vector<uint8_t> &v, uint16_t x) {
  v.push_back(x & 0xFF);
  v.push_back(x >> 8);
}
static void le32(std::vector<uint8_t> &v, uint32_t x) {
  for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 0xFF);
}
static void ptpStr(std::vector<uint8_t> &v, const char *s) {
  size_t n = strlen(s);
  if (!n) {
    v.push_back(0);
    return;
  }
  v.push_back((uint8_t)(n + 1));
  for (size_t i = 0; i < n; i++) le16(v, (uint8_t)s[i]);
  le16(v, 0);
}
static void putVal(std::vector<uint8_t> &v, uint16_t type, uint32_t x) {
  switch (type) {
    case PTP_DTC_INT8:
    case PTP_DTC_UINT8: v.push_back(x & 0xFF); break;
    case PTP_DTC_INT16:
    case PTP_DTC_UINT16: le16(v, x); break;
    default: le32(v, x); break;
  }
}
static uint8_t valSize(uint16_t t) {
  return (t == PTP_DTC_INT8 || t == PTP_DTC_UINT8) ? 1 : (t == PTP_DTC_INT16 || t == PTP_DTC_UINT16) ? 2 : 4;
}

static void queueContainer(uint16_t type, uint16_t code, uint32_t tid, const std::vector<uint8_t> &payload) {
  std::vector<uint8_t> c;
  le32(c, 12 + payload.size());
  le16(c, type);
  le16(c, code);
  le32(c, tid);
  c.insert(c.end(), payload.begin(), payload.end());
  g_inQ.push_back(c);
}
static void respond(uint16_t rc, uint32_t tid, std::vector<uint32_t> params = {}) {
  std::vector<uint8_t> p;
  for (uint32_t x : params) le32(p, x);
  queueContainer(PTP_CT_RESPONSE, rc, tid, p);
}

static const std::vector<uint16_t> kOps = {
    PTP_OC_GetDeviceInfo, PTP_OC_OpenSession, PTP_OC_CloseSession, PTP_OC_GetStorageIDs,
    PTP_OC_GetStorageInfo, PTP_OC_GetObjectInfo, PTP_OC_GetThumb, PTP_OC_InitiateCapture,
    PTP_OC_GetDevicePropDesc, PTP_OC_GetDevicePropValue, PTP_OC_SetDevicePropValue,
    PTP_OC_NIKON_ChangeCameraMode, PTP_OC_NIKON_GetEvent, PTP_OC_NIKON_DeviceReady,
    PTP_OC_NIKON_GetVendorPropCodes, PTP_OC_NIKON_InitiateCaptureRecInMedia};

static std::vector<uint32_t> shutterList() {
  // numerator<<16 | denominator, 30" ... 1/8000 in 1/3 stops (subset)
  const uint32_t fr[][2] = {{30, 1}, {25, 1}, {20, 1}, {15, 1}, {13, 1}, {10, 1}, {8, 1},
                            {6, 1},  {5, 1},  {4, 1},  {3, 1},  {25, 10}, {2, 1}, {16, 10},
                            {13, 10}, {1, 1}, {10, 13}, {10, 16}, {1, 2}, {10, 25}, {1, 3},
                            {1, 4},  {1, 5},  {1, 6},  {1, 8},  {1, 10}, {1, 13}, {1, 15},
                            {1, 20}, {1, 25}, {1, 30}, {1, 40}, {1, 50}, {1, 60}, {1, 80},
                            {1, 100}, {1, 125}, {1, 160}, {1, 200}, {1, 250}, {1, 320},
                            {1, 400}, {1, 500}, {1, 640}, {1, 800}, {1, 1000}, {1, 1250},
                            {1, 1600}, {1, 2000}, {1, 2500}, {1, 3200}, {1, 4000},
                            {1, 5000}, {1, 6400}, {1, 8000}};
  std::vector<uint32_t> v;
  for (auto &f : fr) v.push_back((f[0] << 16) | f[1]);
  v.push_back(0xFFFFFFFF);  // Bulb
  v.push_back(0xFFFFFFFD);  // Time
  return v;
}

void simResetCamera(const SimConfig &cfg) {
  g_state = SimState();
  g_state.cfg = cfg;
  g_inQ.clear();
  g_curActive = false;
  g_afFailPending = false;
  g_finalPending = false;
  g_out.clear();
  g_events.clear();
  g_sessionOpen = false;
  g_tidExpected = 0;
  g_pendingSetCode = 0;
  g_props.clear();
  g_props[PTP_DPC_BatteryLevel] = {PTP_DTC_UINT8, false, 78, {}};
  g_props[PTP_DPC_FNumber] = {PTP_DTC_UINT16, true, 560,
                              {400, 450, 500, 560, 630, 710, 800, 900, 1000, 1100, 1300, 1400,
                               1600, 1800, 2000, 2200}};
  g_props[PTP_DPC_ExposureIndex] = {PTP_DTC_UINT16, true, 400,
                                    {100, 125, 160, 200, 250, 320, 400, 500, 640, 800, 1000,
                                     1250, 1600, 2000, 2500, 3200, 4000, 5000, 6400, 8000, 10000,
                                     12800, 16000, 20000, 25600, 32000, 40000, 51200}};
  std::vector<uint32_t> ev;
  for (int i = -15; i <= 15; i++) ev.push_back((uint32_t)(int32_t)lround(i * 1000.0 / 3.0));
  g_props[PTP_DPC_ExposureBiasCompensation] = {PTP_DTC_INT16, true, (uint32_t)(int32_t)-667, ev};
  g_props[PTP_DPC_ExposureProgramMode] = {PTP_DTC_UINT16, false, 3, {1, 2, 3, 4}};
  g_props[PTP_DPC_WhiteBalance] = {PTP_DTC_UINT16, true, 2, {2, 0x8016, 4, 0x8010, 0x8011, 6, 5, 7, 0x8012, 0x8013}};
  g_props[PTP_DPC_FocusMode] = {PTP_DTC_UINT16, true, 0x8010, {0x8010, 0x8011, 1}};
  g_props[PTP_DPC_ExposureMeteringMode] = {PTP_DTC_UINT16, true, 3, {3, 2, 4, 0x8010}};
  // Read-only here, to exercise the read-only picker path.
  g_props[PTP_DPC_StillCaptureMode] = {PTP_DTC_UINT16, false, 1, {1, 0x8010, 2, 0x8011}};
  g_props[PTP_DPC_ExposureTime] = {PTP_DTC_UINT32, true, 40, {}};  // also present, 1/250 s
  g_props[PTP_DPC_NIKON_ExposureTime] = {PTP_DTC_UINT32, true, (1u << 16) | 250, shutterList()};
  g_props[PTP_DPC_NIKON_ISO_Auto] = {PTP_DTC_UINT8, true, 1, {0, 1}};
  g_props[PTP_DPC_NIKON_ExposureRemaining] = {PTP_DTC_UINT32, false, 1287, {}};

  FILE *f = fopen(cfg.thumbPath, "rb");
  g_thumb.clear();
  if (f) {
    uint8_t b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) g_thumb.insert(g_thumb.end(), b, b + n);
    fclose(f);
  }
  g_thumb.insert(g_thumb.end(), cfg.thumbPad, 0);  // trailing bytes after EOI are ignored
}

void simPlug(bool on) { g_vbus = on; }
void simQueueEvent(uint16_t code, uint32_t param) { g_events.push_back({code, param}); }
void simCameraSetProp(uint16_t code, uint32_t v) {
  g_props[code].value = v;
  simQueueEvent(PTP_EC_DevicePropChanged, code);
}

static std::vector<uint8_t> deviceInfo() {
  std::vector<uint8_t> d;
  le16(d, 100);
  le32(d, PTP_VENDOR_NIKON);
  le16(d, 100);
  ptpStr(d, "microsoft.com: 1.0");
  le16(d, 0);
  // Operations (+ padding ops so the dataset gets long, see cfg.padOps)
  le32(d, kOps.size() + g_state.cfg.padOps);
  for (uint16_t o : kOps) le16(d, o);
  for (int i = 0; i < g_state.cfg.padOps; i++) le16(d, 0x9400 + i);
  le32(d, 0);  // events
  std::vector<uint16_t> std;
  for (auto &p : g_props)
    if (p.first < 0xD000) std.push_back(p.first);
  le32(d, std.size());
  for (uint16_t c : std) le16(d, c);
  le32(d, 0);  // capture formats
  le32(d, 0);  // image formats
  ptpStr(d, "Nikon Corporation");
  ptpStr(d, "Z 6_2");
  ptpStr(d, "V1.50");
  ptpStr(d, "000006012345");
  return d;
}

static void handleCommand(uint16_t op, uint32_t tid, const std::vector<uint32_t> &p) {
  g_state.commands++;
  g_state.opLog.push_back(op);
  if (op == PTP_OC_OpenSession) {
    if (tid != 0) g_state.protocolErrors++;
    g_sessionOpen = true;
    g_tidExpected = 1;
    respond(PTP_RC_OK, tid);
    return;
  }
  if (tid != g_tidExpected) {
    fprintf(stdout, "SIM: tid mismatch op %04x got %u expected %u\n", op, tid, g_tidExpected);
    g_state.protocolErrors++;
  }
  g_tidExpected = tid + 1;
  if (!g_sessionOpen && op != PTP_OC_GetDeviceInfo) {
    respond(PTP_RC_SessionNotOpen, tid);
    return;
  }
  switch (op) {
    case PTP_OC_GetDeviceInfo:
    {
      std::vector<uint8_t> di = deviceInfo();
      g_state.deviceInfoLen = 12 + di.size();
      queueContainer(PTP_CT_DATA, op, tid, di);
    }
      respond(PTP_RC_OK, tid);
      break;
    case PTP_OC_NIKON_GetVendorPropCodes: {
      std::vector<uint8_t> d;
      std::vector<uint16_t> v;
      for (auto &pp : g_props)
        if (pp.first >= 0xD000) v.push_back(pp.first);
      le32(d, v.size());
      for (uint16_t c : v) le16(d, c);
      queueContainer(PTP_CT_DATA, op, tid, d);
      respond(PTP_RC_OK, tid);
      break;
    }
    case PTP_OC_GetDevicePropDesc: {
      auto it = g_props.find((uint16_t)p[0]);
      if (it == g_props.end()) {
        respond(PTP_RC_DevicePropNotSupported, tid);
        break;
      }
      const Prop &pr = it->second;
      std::vector<uint8_t> d;
      le16(d, it->first);
      le16(d, pr.type);
      d.push_back(pr.rw ? 1 : 0);
      putVal(d, pr.type, pr.value);
      putVal(d, pr.type, pr.value);
      if (pr.list.empty()) {
        d.push_back(PTP_DPFF_None);
      } else {
        d.push_back(PTP_DPFF_Enumeration);
        le16(d, pr.list.size());
        for (uint32_t x : pr.list) putVal(d, pr.type, x);
      }
      queueContainer(PTP_CT_DATA, op, tid, d);
      respond(PTP_RC_OK, tid);
      break;
    }
    case PTP_OC_SetDevicePropValue:
      g_pendingSetCode = (uint16_t)p[0];
      g_pendingSetTid = tid;
      break;  // response after data phase
    case PTP_OC_NIKON_GetEvent: {
      if (g_finalPending && (int32_t)(g_now - g_finalDue) >= 0) {
        g_finalPending = false;
        simQueueEvent(PTP_EC_ObjectAdded, g_finalHandle);
        simQueueEvent(PTP_EC_CaptureComplete, 0x21);
      }
      std::vector<uint8_t> d;
      le16(d, g_events.size());
      for (auto &e : g_events) {
        le16(d, e.first);
        le32(d, e.second);
      }
      g_events.clear();
      queueContainer(PTP_CT_DATA, op, tid, d);
      respond(PTP_RC_OK, tid);
      break;
    }
    case PTP_OC_NIKON_ChangeCameraMode:
      if (p.size() != 1 || p[0] > 1) g_state.protocolErrors++;
      g_state.pcMode = p.empty() ? 0 : (int)p[0];
      g_state.modeChanges++;
      respond(PTP_RC_OK, tid);
      break;
    case PTP_OC_NIKON_InitiateCaptureRecInMedia: {
      if (g_state.cfg.requirePcMode && !g_state.pcMode) {
        g_state.refusedReleases++;
        respond(PTP_RC_NIKON_InvalidStatus, tid);
        break;
      }
      g_state.captures++;
      if (p.size() != 2 || p[1] != 0) g_state.protocolErrors++;
      g_state.lastAf = p[0] == 0xFFFFFFFE;
      g_busyPolls = 3;
      if ((g_state.cfg.afFails && g_state.lastAf) || g_state.cfg.noImageEvent) {
        g_afFailPending = g_state.cfg.afFails && g_state.lastAf;
        respond(PTP_RC_OK, tid);
        break;
      }
      // New folder first (association), then the image itself.
      uint32_t folder = g_objCounter++, img = g_objCounter++;
      g_state.lastFolder = folder;
      g_state.lastImage = img;
      simQueueEvent(PTP_EC_ObjectAdded, folder);
      if (g_state.cfg.zFinalDelayMs >= 0) {
        simQueueEvent(PTP_EC_ObjectAdded, img | kTempBit);
        g_finalPending = true;
        g_finalDue = g_now + g_state.cfg.zFinalDelayMs;
        g_finalHandle = img;
      } else {
        simQueueEvent(PTP_EC_ObjectAdded, img);
        simQueueEvent(PTP_EC_CaptureComplete, 0);
      }
      g_props[PTP_DPC_NIKON_ExposureRemaining].value--;
      g_fileNo++;
      respond(PTP_RC_OK, tid);
      break;
    }
    case PTP_OC_NIKON_DeviceReady:
      if (g_busyPolls > 0) {
        g_busyPolls--;
        respond(PTP_RC_DeviceBusy, tid);
      } else if (g_afFailPending) {
        g_afFailPending = false;
        respond(PTP_RC_NIKON_OutOfFocus, tid);
      } else {
        respond(PTP_RC_OK, tid);
      }
      break;
    case PTP_OC_GetObjectInfo: {
      uint32_t h = p[0];
      std::vector<uint8_t> d;
      le32(d, 0x00010001);
      le16(d, h == g_state.lastFolder ? PTP_OFC_Association : 0x3801);
      le16(d, 0);
      le32(d, 12345678);
      le16(d, 0x3808);
      le32(d, g_thumb.size());
      le32(d, 160); le32(d, 120); le32(d, 6048); le32(d, 4024); le32(d, 24);
      le32(d, 0);
      le16(d, 0);
      le32(d, 0);
      le32(d, 0);
      char name[24];
      if (h == g_state.lastFolder) snprintf(name, sizeof name, "100NZ6_2");
      else snprintf(name, sizeof name, "DSC_%04d.JPG", g_fileNo);
      ptpStr(d, name);
      ptpStr(d, "20261211T120000");
      ptpStr(d, "20261211T120000");
      ptpStr(d, "");
      queueContainer(PTP_CT_DATA, op, tid, d);
      respond(PTP_RC_OK, tid);
      break;
    }
    case PTP_OC_GetThumb:
      if (p[0] == g_state.lastFolder) g_state.protocolErrors++;
      g_state.lastThumbHandle = p[0];
      if (p[0] & kTempBit) {  // still being written: no thumbnail yet
        g_state.thumbRefusals++;
        respond(PTP_RC_NoThumbnailPresent, tid);
        break;
      }
      queueContainer(PTP_CT_DATA, op, tid, g_thumb);
      g_state.thumbContainerLen = 12 + g_thumb.size();
      respond(PTP_RC_OK, tid);
      g_state.thumbsSent++;
      break;
    case PTP_OC_CloseSession:
      g_sessionOpen = false;
      respond(PTP_RC_OK, tid);
      break;
    default: respond(PTP_RC_OperationNotSupported, tid); break;
  }
}

static void handleData(uint16_t op, uint32_t tid, const uint8_t *d, uint32_t n) {
  if (op != PTP_OC_SetDevicePropValue || tid != g_pendingSetTid || !g_pendingSetCode) {
    g_state.protocolErrors++;
    return;
  }
  uint16_t code = g_pendingSetCode;
  g_pendingSetCode = 0;
  Prop &pr = g_props[code];
  if (n != valSize(pr.type)) {
    g_state.protocolErrors++;
    respond(PTP_RC_GeneralError, tid);
    return;
  }
  if (g_state.cfg.busyOnFirstSet && !g_state.sawBusySet) {
    g_state.sawBusySet = true;
    respond(PTP_RC_DeviceBusy, tid);
    return;
  }
  uint32_t v = 0;
  for (uint32_t i = 0; i < n; i++) v |= (uint32_t)d[i] << (8 * i);
  if (pr.type == PTP_DTC_INT16) v = (uint32_t)(int32_t)(int16_t)v;
  if (!pr.rw) {
    respond(PTP_RC_AccessDenied, tid);
    return;
  }
  bool ok = pr.list.empty();
  for (uint32_t x : pr.list) ok |= (x == v);
  if (!ok) {
    respond(PTP_RC_InvalidDevicePropValue, tid);
    return;
  }
  pr.value = v;
  g_state.sets++;
  simQueueEvent(PTP_EC_DevicePropChanged, code);
  respond(PTP_RC_OK, tid);
}

// Parses everything complete in g_out.
static void deviceConsume() {
  while (g_out.size() >= 12) {
    uint32_t len = g_out[0] | (g_out[1] << 8) | (g_out[2] << 16) | ((uint32_t)g_out[3] << 24);
    if (len < 12 || len > 4096) {
      g_state.protocolErrors++;
      g_out.clear();
      return;
    }
    if (g_out.size() < len) return;
    uint16_t type = g_out[4] | (g_out[5] << 8);
    uint16_t code = g_out[6] | (g_out[7] << 8);
    uint32_t tid = g_out[8] | (g_out[9] << 8) | (g_out[10] << 16) | ((uint32_t)g_out[11] << 24);
    if (type == PTP_CT_COMMAND) {
      std::vector<uint32_t> p;
      for (uint32_t o = 12; o + 4 <= len; o += 4)
        p.push_back(g_out[o] | (g_out[o + 1] << 8) | (g_out[o + 2] << 16) | ((uint32_t)g_out[o + 3] << 24));
      handleCommand(code, tid, p);
    } else if (type == PTP_CT_DATA) {
      handleData(code, tid, g_out.data() + 12, len - 12);
    } else {
      g_state.protocolErrors++;
    }
    g_out.erase(g_out.begin(), g_out.begin() + len);
  }
}

// ---------------------------------------------------------------------------
// USBHost / AddressPool fakes
// ---------------------------------------------------------------------------
uhd_vbus_state_t UHD_GetVBUSState() { return g_vbus ? UHD_STATE_CONNECTED : UHD_STATE_DISCONNECTED; }

UsbDeviceDefinition *AddressPool::GetUsbDevicePtr(uint32_t addr) {
  if (!init) {
    devs[0].epinfo = &ep0;
    init = true;
  }
  return addr <= 1 ? &devs[addr] : nullptr;
}
uint32_t AddressPool::AllocAddress(uint32_t, uint32_t, uint32_t) { return 1; }
void AddressPool::FreeAddress(uint32_t) { devs[1] = UsbDeviceDefinition(); }

uint32_t USBHost::Init() { return 0; }

static bool g_enumerated = false;
void USBHost::Task() {
  if (g_vbus && !g_enumerated && dev) {
    g_enumerated = true;
    uint32_t rc = dev->Init(0, 1, 0);
    g_state.enumerations++;
    if (rc) fprintf(stdout, "SIM: Init failed 0x%02x\n", rc);
  }
  if (!g_vbus && g_enumerated && dev) {
    g_enumerated = false;
    dev->Release();
    g_inQ.clear();
    g_curActive = false;
    g_out.clear();
    g_sessionOpen = false;
  }
}

uint32_t USBHost::setEpInfoEntry(uint32_t addr, uint32_t epcount, EpInfo *eps) {
  UsbDeviceDefinition *p = pool.GetUsbDevicePtr(addr);
  if (!p) return USB_ERROR_ADDRESS_NOT_FOUND_IN_POOL;
  p->epinfo = eps;
  p->epcount = epcount;
  return 0;
}

uint32_t USBHost::getDevDescr(uint32_t, uint32_t, uint32_t nbytes, uint8_t *data) {
  USB_DEVICE_DESCRIPTOR d = {18, 1, 0x0200, 0, 0, 0, 64, 0x04B0, 0x0443, 0x0100, 1, 2, 3, 1};
  memcpy(data, &d, std::min<uint32_t>(nbytes, sizeof d));
  return 0;
}

uint32_t USBHost::getConfDescr(uint32_t, uint32_t, uint32_t, USBReadParser *p) {
  SimParserBase *pb = static_cast<SimParserBase *>(p);
  if (pb->cls != PTP_USB_CLASS) return 0;
  USB_ENDPOINT_DESCRIPTOR in = {7, 5, 0x81, 2, 64, 0}, out = {7, 5, 0x02, 2, 64, 0},
                          irq = {7, 5, 0x83, 3, 8, 16};
  pb->x->EndpointXtract(1, 0, 0, 1, &in);
  pb->x->EndpointXtract(1, 0, 0, 1, &out);
  pb->x->EndpointXtract(1, 0, 0, 1, &irq);
  return 0;
}
uint32_t USBHost::setAddr(uint32_t, uint32_t, uint32_t) { return 0; }
uint32_t USBHost::setConf(uint32_t, uint32_t, uint32_t conf) { return conf == 1 ? 0 : 1; }
uint32_t USBHost::ctrlReq(uint32_t, uint32_t, uint8_t, uint8_t bRequest, uint8_t, uint8_t, uint16_t,
                          uint16_t, uint32_t, uint8_t *, USBReadParser *) {
  if (bRequest == PTP_REQ_DEVICE_RESET) {
    g_state.deviceResets++;
    g_inQ.clear();
    g_curActive = false;
    g_out.clear();
    g_sessionOpen = false;
  }
  return 0;
}

// ---------------------------------------------------------------------------
// UsbBulk (usb_bulk.h) on top of the simulated camera. Same contract as the
// SAMD51 register driver: one packet per hardware transfer, NAKs retried
// until the deadline, IN ends on a short packet / ZLP or at `cap`.
// ---------------------------------------------------------------------------
struct SimPipe {
  bool open = false, in = false;
  uint8_t addr = 0, ep = 0;
};
static SimPipe g_pipes[8];

const char *UsbBulk::name(UsbBulk::Result r) {
  static const char *n[] = {"ok", "timeout", "stall", "bus error", "no device"};
  return r <= UsbBulk::NO_DEVICE ? n[r] : "?";
}
uint32_t UsbBulk::takeErrorCount() { return 0; }

void UsbBulk::open(uint8_t pipe, uint8_t devAddr, uint8_t epNum, bool in) {
  if (pipe == 0 || pipe >= 8) g_state.protocolErrors++;
  g_pipes[pipe] = SimPipe{true, in, devAddr, epNum};
  g_state.pipeOpens++;
}
void UsbBulk::close(uint8_t pipe) { g_pipes[pipe].open = false; }
void UsbBulk::resetToggle(uint8_t pipe) {
  if (!g_pipes[pipe].open) g_state.protocolErrors++;
}

static bool simDeadlineLeft(uint32_t deadline) { return (int32_t)(deadline - g_now) > 0; }

UsbBulk::Result UsbBulk::out(uint8_t pipe, const uint8_t *buf, uint16_t len, uint32_t deadline) {
  (void)deadline;
  if (!g_vbus) return UsbBulk::NO_DEVICE;
  const SimPipe &p = g_pipes[pipe];
  if (!p.open || p.in || p.ep != 2) g_state.protocolErrors++;
  g_now += 1;
  g_out.insert(g_out.end(), buf, buf + len);
  g_state.bytesOut += len;
  deviceConsume();
  return UsbBulk::OK;
}


UsbBulk::Result UsbBulk::in(uint8_t pipe, uint8_t *data, uint16_t cap, uint16_t *got,
                            uint32_t deadline) {
  *got = 0;
  if (!g_vbus) return UsbBulk::NO_DEVICE;
  const SimPipe &p = g_pipes[pipe];
  if (!p.open || !p.in || p.ep != 1) g_state.protocolErrors++;
  // The SAMD DMA always writes whole packets: requested length must be a
  // multiple of 64 or the last packet could overrun the buffer.
  if (cap % 64 || cap == 0) g_state.dmaOverrunRisk++;
  while (*got + 64 <= cap) {
    // Wait (NAK) until the camera has something to send.
    for (;;) {
      if (!g_vbus) return UsbBulk::NO_DEVICE;
      if (g_curActive && g_curOff > 0 && g_state.cfg.midNakMs > 0 && !g_midNakDone) {
        // Camera pauses between packets of one container.
        g_now += g_state.cfg.midNakMs;
        g_midNakDone = true;
        g_state.midNaks++;
        if (!simDeadlineLeft(deadline)) return UsbBulk::TIMEOUT;
      }
      if (g_curActive || !g_inQ.empty()) break;
      g_now += 1;  // NAK, retried next frame
      if (!simDeadlineLeft(deadline)) return UsbBulk::TIMEOUT;
    }
    if (!g_curActive) {
      g_cur = g_inQ.front();
      g_inQ.pop_front();
      g_curOff = 0;
      g_curActive = true;
    }
    g_midNakDone = false;
    size_t left = g_cur.size() - g_curOff;
    if (left == 0 && g_state.cfg.noZlp) {
      // Device that sends no ZLP after an aligned container: next container.
      g_curActive = false;
      continue;
    }
    size_t pkt = left < 64 ? left : 64;  // 0 = zero-length packet
    memcpy(data + *got, g_cur.data() + g_curOff, pkt);
    g_curOff += pkt;
    *got += pkt;
    g_state.bytesIn += pkt;
    if (pkt < 64) g_curActive = false;  // short packet / ZLP ends the container
    if (pkt < 64) break;                // ...and the USB transfer
  }
  return UsbBulk::OK;
}
