#include "nikon_camera.h"
#include "applog.h"
#include "config.h"

// Shared receive buffer for datasets (DeviceInfo, PropDesc, events, ObjectInfo).
static uint8_t rx[4096] __attribute__((aligned(4)));

// ---------------------------------------------------------------------------
// Little-endian dataset reader
// ---------------------------------------------------------------------------
namespace {
struct Reader {
  const uint8_t *p;
  uint32_t len, off = 0;
  bool ok = true;
  Reader(const uint8_t *d, uint32_t l) : p(d), len(l) {}
  bool need(uint32_t n) {
    if (off + n > len) ok = false;
    return ok;
  }
  uint8_t u8() { return need(1) ? p[off++] : 0; }
  uint16_t u16() {
    if (!need(2)) return 0;
    uint16_t v = p[off] | (p[off + 1] << 8);
    off += 2;
    return v;
  }
  uint32_t u32() {
    if (!need(4)) return 0;
    uint32_t v = (uint32_t)p[off] | ((uint32_t)p[off + 1] << 8) | ((uint32_t)p[off + 2] << 16) |
                 ((uint32_t)p[off + 3] << 24);
    off += 4;
    return v;
  }
  void skip(uint32_t n) {
    if (need(n)) off += n;
  }
  // PTP string: count (incl. NUL) of UTF-16LE units. Non-ASCII -> '?'.
  void str(char *out, size_t cap) {
    uint8_t n = u8();
    size_t w = 0;
    for (uint8_t i = 0; i < n; i++) {
      uint16_t c = u16();
      if (!ok) break;
      if (c == 0) continue;
      if (out && w + 1 < cap) out[w++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    if (out && cap) out[w] = 0;
  }
  // uint16 array (uint32 count + elements).
  uint16_t arr16(uint16_t *out, uint16_t cap) {
    uint32_t n = u32();
    uint16_t stored = 0;
    for (uint32_t i = 0; i < n && ok; i++) {
      uint16_t v = u16();
      if (out && stored < cap) out[stored++] = v;
    }
    return stored;
  }
};

uint8_t typeSize(uint16_t t) {
  switch (t & ~PTP_DTC_ARRAY_MASK) {
    case PTP_DTC_INT8:
    case PTP_DTC_UINT8: return 1;
    case PTP_DTC_INT16:
    case PTP_DTC_UINT16: return 2;
    case PTP_DTC_INT32:
    case PTP_DTC_UINT32: return 4;
    case PTP_DTC_INT64:
    case PTP_DTC_UINT64: return 8;
    case PTP_DTC_INT128:
    case PTP_DTC_UINT128: return 16;
  }
  return 0;
}

// Reads one value of PTP data type `t`; returns its low 32 bits
// (sign-extended for signed 8/16-bit types). Strings/arrays are skipped.
uint32_t readValue(Reader &r, uint16_t t) {
  if (t == PTP_DTC_STR) {
    r.str(nullptr, 0);
    return 0;
  }
  if (t & PTP_DTC_ARRAY_MASK) {
    uint32_t n = r.u32();
    r.skip(n * typeSize(t));
    return 0;
  }
  switch (t) {
    case PTP_DTC_INT8: return (uint32_t)(int32_t)(int8_t)r.u8();
    case PTP_DTC_UINT8: return r.u8();
    case PTP_DTC_INT16: return (uint32_t)(int32_t)(int16_t)r.u16();
    case PTP_DTC_UINT16: return r.u16();
    case PTP_DTC_INT32:
    case PTP_DTC_UINT32: return r.u32();
    default: {
      uint8_t s = typeSize(t);
      if (!s) {
        r.ok = false;
        return 0;
      }
      uint32_t lo = r.u32();
      r.skip(s - 4);
      return lo;
    }
  }
}

bool isBusy(uint16_t rc) {
  return rc == PTP_RC_DeviceBusy || rc == PTP_RC_NIKON_Bulb_Release_Busy;
}
bool isTransportError(uint16_t rc) { return rc >= 0xF000; }
}  // namespace

// ---------------------------------------------------------------------------
// PropState helpers: enumeration and range forms look the same to the UI.
// ---------------------------------------------------------------------------
uint16_t PropState::optionCount() const {
  if (form == PTP_DPFF_Enumeration) return count;
  if (form == PTP_DPFF_Range && rstep > 0 && rmax >= rmin) {
    uint32_t n = (uint32_t)((rmax - rmin) / rstep) + 1;
    return n > 1000 ? 1000 : (uint16_t)n;
  }
  return 0;
}

uint32_t PropState::optionAt(uint16_t i) const {
  if (form == PTP_DPFF_Enumeration) return i < count ? vals[i] : value;
  return (uint32_t)(rmin + (int32_t)i * rstep);
}

int PropState::indexOf(uint32_t v) const {
  if (form == PTP_DPFF_Enumeration) {
    for (uint16_t i = 0; i < count; i++)
      if (vals[i] == v) return i;
    return -1;
  }
  if (form == PTP_DPFF_Range && rstep > 0) {
    int32_t s = (int32_t)v;
    if (s < rmin || s > rmax) return -1;
    return (s - rmin) / rstep;
  }
  return -1;
}

// ---------------------------------------------------------------------------
// Labels and formatting
// ---------------------------------------------------------------------------
const char *NikonCamera::paramLabel(ParamId id) {
  static const char *const names[P_COUNT] = {"SHUTTER", "APERTURE", "ISO",   "EXPOSURE",
                                             "WHITE BAL", "FOCUS",  "METERING", "DRIVE", "MODE"};
  return id < P_COUNT ? names[id] : "";
}

struct CodeName {
  uint32_t v;
  const char *s;
};
static const char *lookup(const CodeName *t, size_t n, uint32_t v) {
  for (size_t i = 0; i < n; i++)
    if (t[i].v == v) return t[i].s;
  return nullptr;
}
#define LOOKUP(tbl, v) lookup(tbl, sizeof(tbl) / sizeof(tbl[0]), v)

static const CodeName kModes[] = {{1, "M"},       {2, "P"},       {3, "A"},       {4, "S"},
                                  {0x8010, "AUTO"}, {0x8011, "PORT"}, {0x8012, "LAND"},
                                  {0x8013, "MACRO"}, {0x8014, "SPORT"}, {0x8015, "N.PORT"},
                                  {0x8016, "N.LAND"}, {0x8017, "CHILD"}, {0x8018, "NOFLSH"},
                                  {0x8050, "U1"},   {0x8051, "U2"},   {0x8052, "U3"}};
static const CodeName kWb[] = {{1, "Manual"},    {2, "Auto"},      {3, "1-Push"},
                               {4, "Sunny"},     {5, "Fluor."},    {6, "Incand."},
                               {7, "Flash"},     {0x8010, "Cloudy"}, {0x8011, "Shade"},
                               {0x8012, "Kelvin"}, {0x8013, "Preset"}, {0x8014, "Off"},
                               {0x8015, "Flash"}, {0x8016, "Natural"}};
static const CodeName kFocus[] = {{1, "MF"},       {2, "AF"},       {3, "Macro"},
                                  {0x8010, "AF-S"}, {0x8011, "AF-C"}, {0x8012, "AF-A"},
                                  {0x8013, "AF-F"}};
static const CodeName kMeter[] = {{1, "Average"}, {2, "Center"}, {3, "Matrix"}, {4, "Spot"},
                                  {0x8010, "Hilite"}};
static const CodeName kDrive[] = {{1, "S"},        {2, "CH"},       {3, "Interval"},
                                  {0x8010, "CL"},    {0x8011, "Timer"}, {0x8012, "MUP"},
                                  {0x8013, "Remote"}, {0x8014, "QR"},   {0x8015, "Delay"},
                                  {0x8016, "Q"},     {0x8018, "QC"}};

static void fmtDecimal1(char *out, size_t n, uint32_t num, uint32_t den, const char *suffix) {
  // num/den with one decimal, trailing ".0" dropped.
  uint32_t tenths = (num * 10 + den / 2) / den;
  if (tenths % 10)
    snprintf(out, n, "%lu.%lu%s", tenths / 10, tenths % 10, suffix);
  else
    snprintf(out, n, "%lu%s", tenths / 10, suffix);
}

void NikonCamera::formatValue(ParamId id, uint16_t code, uint32_t v, char *out, size_t n) {
  const char *s = nullptr;
  switch (id) {
    case P_SHUTTER:
      if (v == 0xFFFFFFFF) s = "BULB";
      else if (v == 0xFFFFFFFD) s = "TIME";
      else if (v == 0xFFFFFFFE) s = "X200";
      if (s) break;
      if (code == PTP_DPC_NIKON_ExposureTime) {  // numerator<<16 | denominator
        uint32_t num = v >> 16, den = v & 0xFFFF;
        if (!den) den = 1;
        if (num >= den) {
          fmtDecimal1(out, n, num, den, "\"");
        } else if (num == 1) {
          snprintf(out, n, "1/%lu", den);
        } else {
          char tmp[12];
          fmtDecimal1(tmp, sizeof tmp, den, num, "");
          snprintf(out, n, "1/%s", tmp);
        }
      } else {  // 0x500D: units of 1/10000 s
        if (!v) {
          snprintf(out, n, "--");
        } else if (v >= 3000) {
          fmtDecimal1(out, n, v, 10000, "\"");
        } else {
          uint32_t den10 = (100000 + v / 2) / v;  // 10 * (1/t)
          if (den10 >= 100 || den10 % 10 == 0)
            snprintf(out, n, "1/%lu", (den10 + 5) / 10);
          else
            snprintf(out, n, "1/%lu.%lu", den10 / 10, den10 % 10);
        }
      }
      return;
    case P_APERTURE:
      if (!v) {
        snprintf(out, n, "--");
      } else if ((v % 100) / 10)
        snprintf(out, n, "f/%lu.%lu", v / 100, (v % 100) / 10);
      else
        snprintf(out, n, "f/%lu", v / 100);
      return;
    case P_ISO:
      snprintf(out, n, "%lu", v);
      return;
    case P_EV: {
      int32_t e = (int32_t)v;  // 1/1000 EV
      if (e == 0) {
        snprintf(out, n, "0.0");
        return;
      }
      uint32_t a = e < 0 ? -e : e;
      uint32_t tenths = (a + 50) / 100;
      snprintf(out, n, "%c%lu.%lu", e < 0 ? '-' : '+', tenths / 10, tenths % 10);
      return;
    }
    case P_MODE: s = LOOKUP(kModes, v); break;
    case P_WB: s = LOOKUP(kWb, v); break;
    case P_FOCUS: s = LOOKUP(kFocus, v); break;
    case P_METER: s = LOOKUP(kMeter, v); break;
    case P_DRIVE: s = LOOKUP(kDrive, v); break;
    default: break;
  }
  if (s)
    snprintf(out, n, "%s", s);
  else
    snprintf(out, n, "0x%04lX", v);
}

const char *NikonCamera::rcText(uint16_t rc) {
  switch (rc) {
    case PTP_RC_OK: return "OK";
    case PTP_RC_GeneralError: return "General error";
    case PTP_RC_OperationNotSupported: return "Not supported";
    case PTP_RC_DevicePropNotSupported: return "Property not supported";
    case PTP_RC_AccessDenied: return "Access denied";
    case PTP_RC_StoreFull: return "Card full";
    case PTP_RC_StoreNotAvailable: return "No memory card";
    case PTP_RC_DeviceBusy: return "Camera busy";
    case PTP_RC_InvalidDevicePropValue: return "Invalid value";
    case PTP_RC_NIKON_OutOfFocus: return "Focus failed";
    case PTP_RC_NIKON_InvalidStatus: return "Camera not ready";
    case PTP_RC_NIKON_SetPropertyNotSupported: return "Locked by camera";
    case PTP_RC_NIKON_StoreError: return "Card error";
    case PTP_RC_NIKON_HardwareError: return "Hardware error";
    case PTP_RC_X_USB_ERROR: return "USB error";
    case PTP_RC_X_TIMEOUT: return "Timeout";
    case PTP_RC_X_PROTOCOL: return "Protocol error";
    case PTP_RC_X_NOT_READY: return "Not connected";
    case PTP_RC_X_NO_IMAGE: return "No new image";
    case PTP_RC_NoThumbnailPresent: return "No thumbnail";
    case PTP_RC_NIKON_ChangeCameraModeFailed: return "Mode change failed";
  }
  static char buf[16];
  snprintf(buf, sizeof buf, "Error 0x%04X", rc);
  return buf;
}

// ---------------------------------------------------------------------------
// Session / device info
// ---------------------------------------------------------------------------
void NikonCamera::setStatus(const char *s) {
  snprintf(status, sizeof status, "%s", s);
  dirty |= DIRTY_STATUS;
  LOGF("cam: %s", s);
}

bool NikonCamera::supportsOp(uint16_t op) const {
  for (uint16_t i = 0; i < nOps; i++)
    if (ops[i] == op) return true;
  return false;
}

bool NikonCamera::supportsProp(uint16_t code) const {
  for (uint16_t i = 0; i < nProps; i++)
    if (props[i] == code) return true;
  return false;
}

bool NikonCamera::canCapture() const {
  return st == CamState::Ready &&
         (supportsOp(PTP_OC_NIKON_InitiateCaptureRecInMedia) || supportsOp(PTP_OC_InitiateCapture));
}

bool NikonCamera::connect() {
  setStatus("Opening PTP session");
  delay(250);  // give the camera a moment after SET_CONFIGURATION

  PtpResponse resp;
  uint32_t len = 0;

  // OpenSession must use transaction id 0.
  tr.resetTransactionId();
  uint32_t sid = 1;
  uint16_t rc = tr.command(PTP_OC_OpenSession, &sid, 1, &resp, 3000);
  if (rc == PTP_RC_SessionAlreadyOpened) {
    LOGF("cam: session already open, reusing");
  } else if (rc != PTP_RC_OK) {
    LOGF("cam: OpenSession -> %s", rcText(rc));
    return false;
  }

  rc = tr.receive(PTP_OC_GetDeviceInfo, nullptr, 0, rx, sizeof rx, &len, &resp, 5000);
  if (rc != PTP_RC_OK) {
    LOGF("cam: GetDeviceInfo -> %s", rcText(rc));
    return false;
  }
  Reader r(rx, len);
  r.u16();                    // StandardVersion
  vendorExt = r.u32();        // VendorExtensionID
  r.u16();                    // VendorExtensionVersion
  r.str(nullptr, 0);          // VendorExtensionDesc
  r.u16();                    // FunctionalMode
  nOps = r.arr16(ops, kMaxOps);
  r.arr16(nullptr, 0);        // EventsSupported
  nProps = r.arr16(props, kMaxProps);
  r.arr16(nullptr, 0);        // CaptureFormats
  r.arr16(nullptr, 0);        // ImageFormats
  r.str(mfg, sizeof mfg);
  r.str(mdl, sizeof mdl);
  r.str(fw, sizeof fw);
  r.str(sn, sizeof sn);
  if (!r.ok) LOGF("cam: DeviceInfo truncated (%lu bytes)", len);
  LOGF("cam: %s %s fw %s, vendor 0x%lx, %u ops, %u props", mfg, mdl, fw, vendorExt, nOps, nProps);

  // Nikon keeps its vendor properties out of DeviceInfo.
  if (supportsOp(PTP_OC_NIKON_GetVendorPropCodes)) {
    rc = tr.receive(PTP_OC_NIKON_GetVendorPropCodes, nullptr, 0, rx, sizeof rx, &len, &resp, 3000);
    if (rc == PTP_RC_OK) {
      Reader vr(rx, len);
      uint32_t n = vr.u32();
      for (uint32_t i = 0; i < n && vr.ok; i++) {
        uint16_t c = vr.u16();
        if (vr.ok && nProps < kMaxProps) props[nProps++] = c;
      }
      LOGF("cam: +%lu vendor props", n);
    }
  }

  controlMode = false;  // a new session starts in normal mode
  needsPcMode = false;
  release1Arg = false;
  resolveCodes();
  refreshAll();
  refreshStatus();
  return true;
}

void NikonCamera::resolveCodes() {
  static const uint16_t std[P_COUNT] = {
      PTP_DPC_ExposureTime,     PTP_DPC_FNumber,           PTP_DPC_ExposureIndex,
      PTP_DPC_ExposureBiasCompensation, PTP_DPC_WhiteBalance, PTP_DPC_FocusMode,
      PTP_DPC_ExposureMeteringMode, PTP_DPC_StillCaptureMode, PTP_DPC_ExposureProgramMode};
  for (uint8_t i = 0; i < P_COUNT; i++) {
    params[i] = PropState();
    params[i].code = supportsProp(std[i]) ? std[i] : 0;
  }
  // Prefer Nikon's exact fractional shutter speed when the body offers it.
  if (supportsProp(PTP_DPC_NIKON_ExposureTime)) params[P_SHUTTER].code = PTP_DPC_NIKON_ExposureTime;
}

uint16_t NikonCamera::getPropDesc(uint16_t code, PropState *ps) {
  uint32_t len = 0;
  PtpResponse resp;
  uint32_t c = code;
  uint16_t rc = tr.receive(PTP_OC_GetDevicePropDesc, &c, 1, rx, sizeof rx, &len, &resp, 3000);
  if (rc != PTP_RC_OK) return rc;

  Reader r(rx, len);
  uint16_t rcode = r.u16();
  uint16_t type = r.u16();
  uint8_t getset = r.u8();
  readValue(r, type);  // factory default
  uint32_t cur = readValue(r, type);
  uint8_t form = r.u8();
  if (!r.ok || rcode != code) return PTP_RC_X_PROTOCOL;

  ps->code = code;
  ps->type = type;
  ps->writable = getset != 0;
  ps->value = cur;
  ps->form = PTP_DPFF_None;
  ps->count = 0;
  if (form == PTP_DPFF_Range) {
    ps->rmin = (int32_t)readValue(r, type);
    ps->rmax = (int32_t)readValue(r, type);
    ps->rstep = (int32_t)readValue(r, type);
    if (r.ok) ps->form = PTP_DPFF_Range;
  } else if (form == PTP_DPFF_Enumeration) {
    uint16_t n = r.u16();
    for (uint16_t i = 0; i < n && r.ok; i++) {
      uint32_t v = readValue(r, type);
      if (r.ok && ps->count < PropState::kMaxEnum) ps->vals[ps->count++] = v;
    }
    ps->form = PTP_DPFF_Enumeration;
  }
  ps->valid = true;
  return PTP_RC_OK;
}

bool NikonCamera::refreshParam(ParamId id) {
  PropState &ps = params[id];
  if (!ps.code) return false;
  uint16_t rc = getPropDesc(ps.code, &ps);
  if (rc != PTP_RC_OK) {
    LOGF("cam: desc 0x%04x -> %s", ps.code, rcText(rc));
    // Shutter: fall back from Nikon 0xD100 to the standard 0x500D.
    if (id == P_SHUTTER && ps.code == PTP_DPC_NIKON_ExposureTime &&
        supportsProp(PTP_DPC_ExposureTime)) {
      ps = PropState();
      ps.code = PTP_DPC_ExposureTime;
      rc = getPropDesc(ps.code, &ps);
    }
    if (rc != PTP_RC_OK) {
      ps.valid = false;
      handleTransportError(rc);
    }
  }
  dirty |= (1u << id);
  return ps.valid;
}

void NikonCamera::refreshAll() {
  for (uint8_t i = 0; i < P_COUNT; i++) {
    if (st == CamState::NoDevice || !tr.attached()) return;
    refreshParam((ParamId)i);
  }
}

bool NikonCamera::readPropU32(uint16_t code, uint32_t *v) {
  if (!supportsProp(code)) return false;
  PropState tmp;
  if (getPropDesc(code, &tmp) != PTP_RC_OK) return false;
  *v = tmp.value;
  return true;
}

void NikonCamera::refreshStatus() {
  uint32_t v;
  if (readPropU32(PTP_DPC_BatteryLevel, &v)) batteryPct = (int)v;
  if (readPropU32(PTP_DPC_NIKON_ExposureRemaining, &v)) {
    remaining = (int32_t)v;
  } else if (supportsOp(PTP_OC_GetStorageIDs) && supportsOp(PTP_OC_GetStorageInfo)) {
    // Fallback: FreeSpaceInImages of the first store.
    uint32_t len = 0;
    if (tr.receive(PTP_OC_GetStorageIDs, nullptr, 0, rx, sizeof rx, &len) == PTP_RC_OK && len >= 8) {
      Reader r(rx, len);
      uint32_t n = r.u32();
      uint32_t sid = r.u32();
      if (n && r.ok &&
          tr.receive(PTP_OC_GetStorageInfo, &sid, 1, rx, sizeof rx, &len) == PTP_RC_OK) {
        Reader s(rx, len);
        s.u16(); s.u16(); s.u16();  // StorageType, FilesystemType, AccessCapability
        s.skip(16);                 // MaxCapacity, FreeSpaceInBytes (uint64 each)
        uint32_t freeImg = s.u32();
        if (s.ok) remaining = (freeImg == 0xFFFFFFFF) ? -1 : (int32_t)freeImg;
      }
    }
  }
  if (readPropU32(PTP_DPC_NIKON_ISO_Auto, &v)) isoAutoOn = v != 0;
  dirty |= DIRTY_STATUS;
}

void NikonCamera::onPropChanged(uint16_t code) {
  for (uint8_t i = 0; i < P_COUNT; i++) {
    if (params[i].code == code) {
      refreshParam((ParamId)i);
      // A new exposure mode changes which values are settable (and their lists).
      if (i == P_MODE)
        for (uint8_t j = 0; j < P_COUNT; j++)
          if (j != P_MODE) refreshParam((ParamId)j);
      return;
    }
  }
  if (code == PTP_DPC_BatteryLevel || code == PTP_DPC_NIKON_ExposureRemaining ||
      code == PTP_DPC_NIKON_ISO_Auto)
    refreshStatus();
}

// Nikon GetEvent (0x90C7): uint16 count, then count x {uint16 code, uint32 param}.
bool NikonCamera::pollEvents(uint32_t *added, uint8_t *nAdded, bool *captureDone) {
  if (!supportsOp(PTP_OC_NIKON_GetEvent)) return false;
  uint32_t len = 0;
  uint16_t rc = tr.receive(PTP_OC_NIKON_GetEvent, nullptr, 0, rx, sizeof rx, &len, nullptr, 3000);
  if (rc != PTP_RC_OK) {
    handleTransportError(rc);
    return false;
  }
  if (len < 2) return true;
  uint16_t n = rx[0] | (rx[1] << 8);
  if ((uint32_t)n * 6 + 2 > len) n = (len - 2) / 6;

  // Copy out first: refreshing a property reuses the rx buffer.
  struct Ev {
    uint16_t code;
    uint32_t param;
  };
  Ev evs[32];
  uint16_t m = n > 32 ? 32 : n;
  for (uint16_t i = 0; i < m; i++) {
    const uint8_t *e = rx + 2 + 6 * i;
    evs[i].code = e[0] | (e[1] << 8);
    evs[i].param = (uint32_t)e[2] | ((uint32_t)e[3] << 8) | ((uint32_t)e[4] << 16) | ((uint32_t)e[5] << 24);
  }
  bool statusChanged = false;
  for (uint16_t i = 0; i < m; i++) {
    LOGF("evt: 0x%04x param 0x%08lx", evs[i].code, evs[i].param);
    switch (evs[i].code) {
      case PTP_EC_DevicePropChanged: onPropChanged((uint16_t)evs[i].param); break;
      case PTP_EC_ObjectAdded:
      case PTP_EC_NIKON_ObjectAddedInSDRAM:
        if (added && nAdded && *nAdded < 4) added[(*nAdded)++] = evs[i].param ? evs[i].param : 0xFFFF0001;
        statusChanged = true;
        break;
      case PTP_EC_CaptureComplete:
      case PTP_EC_NIKON_CaptureCompleteRecInSdram:
        if (captureDone) *captureDone = true;
        break;
      case PTP_EC_StoreAdded:
      case PTP_EC_StoreRemoved:
      case PTP_EC_StorageInfoChanged:
      case PTP_EC_StoreFull: statusChanged = true; break;
      default: break;
    }
  }
  if (statusChanged) refreshStatus();
  return true;
}

void NikonCamera::handleTransportError(uint16_t rc) {
  if (!isTransportError(rc) || st != CamState::Ready) return;
  if (++errorStreak >= 2 && tr.attached()) {
    // Lost sync with the camera: reset the pipe and start a fresh session.
    tr.recover();
    st = CamState::Connecting;
    connectTries = 0;
    nextRetry = millis() + 300;
    setStatus("Reconnecting");
    errorStreak = 0;
  }
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------
void NikonCamera::loop() {
  if (!tr.attached()) {
    if (st != CamState::NoDevice) {
      st = CamState::NoDevice;
      nOps = nProps = 0;
      batteryPct = -1;
      remaining = -1;
      mdl[0] = mfg[0] = 0;
      setStatus("Waiting for camera");
    }
    return;
  }

  if (tr.generation() != seenGen) {  // new enumeration
    seenGen = tr.generation();
    st = CamState::Connecting;
    connectTries = 0;
    nextRetry = millis() + 150;  // let the UI show "connecting" first
    setStatus("Camera found");
    return;
  }

  uint32_t now = millis();
  if (st == CamState::Connecting && (int32_t)(now - nextRetry) >= 0) {
    if (connect()) {
      st = CamState::Ready;
      errorStreak = 0;
      setStatus("Ready");
      nextEventPoll = millis() + APP_EVENT_POLL_MS;
      nextFullRefresh = millis() + APP_FULL_REFRESH_MS;
    } else if (++connectTries >= 4) {
      st = CamState::Failed;
      setStatus("Camera did not answer");
    } else {
      tr.recover();
      nextRetry = millis() + 600u * connectTries;
      setStatus("Retrying session");
    }
    return;
  }

  if (st != CamState::Ready) return;

  if ((int32_t)(now - nextEventPoll) >= 0) {
    nextEventPoll = now + APP_EVENT_POLL_MS;
    if (!pollEvents()) {
      // Camera without Nikon events: periodic refresh instead.
      if (!supportsOp(PTP_OC_NIKON_GetEvent)) nextFullRefresh = min(nextFullRefresh, now + 2000);
    } else {
      errorStreak = 0;
    }
  }
  if ((int32_t)(now - nextFullRefresh) >= 0) {
    nextFullRefresh = now + APP_FULL_REFRESH_MS;
    refreshAll();
    refreshStatus();
  }
}

// ---------------------------------------------------------------------------
// Setting a parameter
// ---------------------------------------------------------------------------
uint16_t NikonCamera::setParam(ParamId id, uint32_t raw) {
  PropState &ps = params[id];
  if (st != CamState::Ready || !ps.valid) return PTP_RC_X_NOT_READY;
  if (!ps.writable) return PTP_RC_AccessDenied;

  uint8_t data[8];
  uint8_t sz = typeSize(ps.type);
  if (!sz || sz > 8 || (ps.type & PTP_DTC_ARRAY_MASK)) return PTP_RC_X_PROTOCOL;
  for (uint8_t i = 0; i < sz; i++) data[i] = i < 4 ? (raw >> (8 * i)) & 0xFF : 0;
  if (sz == 8 && (ps.type == PTP_DTC_INT64) && (int32_t)raw < 0) memset(data + 4, 0xFF, 4);

  uint32_t c = ps.code;
  uint16_t rc;
  uint32_t until = millis() + 2000;
  do {
    rc = tr.send(PTP_OC_SetDevicePropValue, &c, 1, data, sz, nullptr, 3000);
    if (!isBusy(rc)) break;
    delay(30);
  } while ((int32_t)(until - millis()) > 0);
  LOGF("cam: set 0x%04x = 0x%lx -> %s", ps.code, raw, rcText(rc));

  // Read back: the camera may round/clamp, and dependent lists may change.
  refreshParam(id);
  if (id == P_MODE) {
    for (uint8_t i = 0; i < P_COUNT; i++)
      if (i != P_MODE) refreshParam((ParamId)i);
  }
  handleTransportError(rc);
  return rc;
}

// ---------------------------------------------------------------------------
// Capture (image is stored on the camera's card)
// ---------------------------------------------------------------------------
uint16_t NikonCamera::waitReady(uint32_t timeoutMs) {
  if (!supportsOp(PTP_OC_NIKON_DeviceReady)) {
    delay(300);
    return PTP_RC_OK;
  }
  uint32_t until = millis() + timeoutMs;
  uint16_t rc;
  do {
    rc = tr.command(PTP_OC_NIKON_DeviceReady, nullptr, 0, nullptr, 3000);
    if (rc == PTP_RC_NIKON_Silent_Release_Busy) return PTP_RC_OK;
    if (!isBusy(rc)) return rc;
    delay(40);
  } while ((int32_t)(until - millis()) > 0);
  return rc;
}

bool NikonCamera::setPcMode(bool on) {
  if (!supportsOp(PTP_OC_NIKON_ChangeCameraMode)) return false;
  uint32_t mode = on ? 1 : 0;
  uint16_t m = tr.command(PTP_OC_NIKON_ChangeCameraMode, &mode, 1);
  LOGF("cam: ChangeCameraMode(%lu) -> %s", mode, rcText(m));
  // libgphoto2: "ChangeCameraModeFailed does not seem to be problematic".
  if (m != PTP_RC_OK && m != PTP_RC_NIKON_ChangeCameraModeFailed) return false;
  controlMode = on;
  return true;
}

uint16_t NikonCamera::release(bool autofocus) {
  uint16_t rc;
  uint32_t until = millis() + 3000;
  if (supportsOp(PTP_OC_NIKON_InitiateCaptureRecInMedia)) {
    // 0x9207(af, target): af 0xFFFFFFFE = AF then release, 0xFFFFFFFF = no AF;
    // target 0 = memory card.
    do {
      uint32_t p[2] = {autofocus ? 0xFFFFFFFEu : 0xFFFFFFFFu, 0};
      rc = tr.command(PTP_OC_NIKON_InitiateCaptureRecInMedia, p, release1Arg ? 1 : 2, nullptr, 20000);
      if (rc == PTP_RC_ParameterNotSupported && !release1Arg) {
        release1Arg = true;  // older bodies take a single argument
        continue;
      }
      if (!isBusy(rc) && rc != PTP_RC_NIKON_InvalidStatus) break;
      delay(50);
    } while ((int32_t)(until - millis()) > 0);
  } else {
    uint32_t p[2] = {0, 0};
    do {
      rc = tr.command(PTP_OC_InitiateCapture, p, 2, nullptr, 20000);
      if (!isBusy(rc)) break;
      delay(50);
    } while ((int32_t)(until - millis()) > 0);
  }
  return rc;
}

uint16_t NikonCamera::capture(bool autofocus, CaptureResult *res, uint8_t *thumbBuf,
                              uint32_t thumbCap, PhaseCb cb) {
  *res = CaptureResult();
  if (st != CamState::Ready) return res->code = PTP_RC_X_NOT_READY;
  uint16_t rc = captureShot(autofocus, res, thumbBuf, thumbCap, cb);
#if APP_PC_CONTROL_MODE == 0
  // Hand the body back: leaves the "connected to computer" screen and
  // unlocks the camera's own controls and monitor.
  if (controlMode && st == CamState::Ready && tr.attached()) setPcMode(false);
#endif
  return res->code = rc;
}

uint16_t NikonCamera::captureShot(bool autofocus, CaptureResult *res, uint8_t *thumbBuf,
                                  uint32_t thumbCap, PhaseCb cb) {
#if APP_PC_CONTROL_MODE == 1
  if (!controlMode) setPcMode(true);
#else
  // Only bodies that refused a release without it go into PC control mode.
  if (needsPcMode && !controlMode) setPcMode(true);
#endif

  // Drain queued events so we only see this shot's ObjectAdded.
  pollEvents();

  if (cb) cb(autofocus ? "Focusing" : "Releasing");
  uint16_t rc = release(autofocus);
  LOGF("cam: release -> %s%s", rcText(rc), controlMode ? " (PC control mode)" : "");
  if (rc != PTP_RC_OK && !controlMode && !isTransportError(rc) && rc != PTP_RC_NIKON_OutOfFocus &&
      rc != PTP_RC_StoreFull && rc != PTP_RC_StoreNotAvailable && rc != PTP_RC_NIKON_StoreError &&
      supportsOp(PTP_OC_NIKON_ChangeCameraMode)) {
    LOGF("cam: release refused, retrying in PC control mode");
    if (setPcMode(true)) {
      needsPcMode = true;
      rc = release(autofocus);
      LOGF("cam: release -> %s (PC control mode)", rcText(rc));
    }
  }
  if (rc != PTP_RC_OK) {
    handleTransportError(rc);
    return rc;
  }

  if (cb) cb("Exposing");
  // Long exposures: wait up to 15 min for the camera to become ready again.
  rc = waitReady(15UL * 60UL * 1000UL);
  if (rc != PTP_RC_OK) {
    // e.g. 0xA002 "out of focus": the shutter never fired.
    LOGF("cam: DeviceReady -> %s", rcText(rc));
    if (rc == PTP_RC_NIKON_OutOfFocus || rc == PTP_RC_NIKON_HardwareError ||
        rc == PTP_RC_NIKON_StoreError || rc == PTP_RC_StoreFull) {
      refreshStatus();
      return rc;
    }
  }

  if (cb) cb("Saving");
  // Wait for ObjectAdded of an image (not a newly created folder). Nikon Z
  // bodies first add a temporary object (handle with a high bit set, no
  // thumbnail yet), then the final file, then CaptureComplete. So after the
  // first image keep listening until CaptureComplete or a short settle
  // time, and use the last image reported.
  uint32_t handle = 0;
  bool done = false;
  auto inspect = [&](uint32_t h) -> bool {  // true if h is an image
    uint32_t len = 0;
    uint16_t orc = tr.receive(PTP_OC_GetObjectInfo, &h, 1, rx, sizeof rx, &len);
    if (orc != PTP_RC_OK || len < 52) {
      LOGF("cam: object 0x%08lx: GetObjectInfo -> %s, using it anyway", h, rcText(orc));
      return true;
    }
    Reader r(rx, len);
    r.u32();                 // StorageID
    uint16_t fmt = r.u16();  // ObjectFormat
    // ProtectionStatus, CompressedSize, ThumbFormat, ThumbCompressedSize,
    // 5 x (Thumb/Image W,H, BitDepth), ParentObject, AssocType, AssocDesc, SeqNo
    r.skip(2 + 4 + 2 + 4 + 4 * 5 + 4 + 2 + 4 + 4);
    char name[24];
    r.str(name, sizeof name);
    if (fmt == PTP_OFC_Association) {
      LOGF("cam: object 0x%08lx is a folder", h);
      return false;
    }
    res->format = fmt;
    snprintf(res->filename, sizeof res->filename, "%s", r.ok ? name : "");
    LOGF("cam: new image 0x%08lx fmt 0x%04x %s", h, fmt, res->filename);
    return true;
  };
  auto collect = [&]() {  // one GetEvent round; newest image wins
    uint32_t hs[4];
    uint8_t nh = 0;
    pollEvents(hs, &nh, &done);
    for (uint8_t k = 0; k < nh; k++)
      if (hs[k] != handle && inspect(hs[k])) handle = hs[k];
  };

  uint32_t evUntil = millis() + APP_IMAGE_EVENT_MS;
  while (!handle && (int32_t)(evUntil - millis()) > 0 && tr.attached()) {
    collect();
    if (!handle) delay(60);
  }
  uint32_t settleUntil = millis() + APP_IMAGE_SETTLE_MS;
  while (handle && !done && (int32_t)(settleUntil - millis()) > 0 && tr.attached()) {
    delay(60);
    collect();
  }
  res->handle = handle;
  refreshStatus();
  if (!handle) {
    LOGF("cam: no ObjectAdded for an image within %u ms", (unsigned)APP_IMAGE_EVENT_MS);
    return tr.attached() ? PTP_RC_X_NO_IMAGE : PTP_RC_X_NOT_READY;
  }

#if APP_SHOW_PREVIEW
  if (thumbBuf && thumbCap && supportsOp(PTP_OC_GetThumb)) {
    if (cb) cb("Preview");
    uint32_t thumbUntil = millis() + APP_THUMB_WAIT_MS;
    for (;;) {
      uint32_t len = 0, total = 0;
      uint16_t trc = tr.receive(PTP_OC_GetThumb, &handle, 1, thumbBuf, thumbCap, &len, nullptr, 8000, &total);
      if (trc == PTP_RC_OK && len == total) {
        res->thumbLen = len;
        break;
      }
      LOGF("cam: GetThumb 0x%08lx -> %s (%lu/%lu)", handle, rcText(trc), len, total);
      bool retry = trc == PTP_RC_NoThumbnailPresent || isBusy(trc) || trc == PTP_RC_NIKON_InvalidStatus;
      if (!retry || (int32_t)(thumbUntil - millis()) <= 0 || !tr.attached()) break;
      delay(250);
      collect();  // the final object may be announced meanwhile
    }
  }
#else
  (void)thumbBuf;
  (void)thumbCap;
#endif
  res->handle = handle;
  return PTP_RC_OK;
}
