// WioNikonRemote - USB-tethered remote for Nikon mirrorless cameras on a
// Seeed Wio Terminal (SAMD51, native USB host).
//
//   Type-C port (OTG adapter) -> camera USB port, camera in PTP/MTP mode.
//   Debug log: Serial1 on the 40-pin header (pin 8 TXD, pin 10 RXD), 115200.
//
// Keys:  A = shoot   B = AF before shot on/off   C = info / back
//        5-way: move between parameters, press = open value picker,
//               in the picker left/right (up/down) choose, press = apply.
// Exposure mode (P/S/A/M) is shown as a badge; it follows the mode dial.
//
// The USB host is started with USBHost::Init() only. As requested this
// sketch does NOT drive PIN_USB_HOST_ENABLE low and does NOT touch
// OUTPUT_CTR_5V.
//
// Board: "Seeeduino Wio Terminal", Tools > USB Stack: "Arduino" (not TinyUSB).

#include <Usb.h>
#include <TFT_eSPI.h>
#include "config.h"
#include "applog.h"
#include "ptp_transport.h"
#include "nikon_camera.h"
#include "input.h"
#include "ui.h"

USBHost usb;
PtpTransport ptp(&usb);
NikonCamera cam(ptp);
TFT_eSPI tft;
Ui ui(tft);
Input input;

static uint8_t thumb[32 * 1024] __attribute__((aligned(4)));

enum class Screen : uint8_t { Waiting, Home, Picker, Info, Preview };
static Screen screen = Screen::Waiting;
static CamState shownState = CamState::NoDevice;

static uint8_t sel = P_SHUTTER;
static int pickIdx = 0;
static bool afOn = APP_DEFAULT_AF;

static char toastMsg[48] = "Ready";
static ToastKind toastKind = ToastKind::Ok;
static uint32_t toastUntil = 0;
static uint32_t previewUntil = 0;
static uint32_t nextAnim = 0;
static uint8_t anim = 0;

// ---------------------------------------------------------------------------
static void showBottom() {
  if (screen == Screen::Home || screen == Screen::Picker)
    ui.drawBottom(toastMsg, toastKind, afOn, cam.canCapture());
}

static void toast(const char *msg, ToastKind kind, uint32_t ms = 2500) {
  snprintf(toastMsg, sizeof toastMsg, "%s", msg);
  toastKind = kind;
  toastUntil = ms ? millis() + ms : 0;
  showBottom();
}

static void goHome() {
  screen = Screen::Home;
  ui.drawHome(cam, sel, afOn);
  showBottom();
}

static void goWaiting() {
  screen = Screen::Waiting;
  shownState = cam.state();
  ui.drawWaiting(cam, anim, true);
}

// Up/Down switches between the two rows of four tiles (same column).
static uint8_t otherRow(uint8_t id) { return id < 4 ? id + 4 : id - 4; }

static void moveSel(uint8_t next) {
  if (next == sel) return;
  uint8_t prev = sel;
  sel = next;
  ui.drawTile(cam, (ParamId)prev, false);
  ui.drawTile(cam, (ParamId)sel, true);
}

// ---------------------------------------------------------------------------
// Picker
// ---------------------------------------------------------------------------
static void openPicker() {
  const PropState &ps = cam.param((ParamId)sel);
  int i = ps.indexOf(ps.value);
  pickIdx = i < 0 ? 0 : i;
  screen = Screen::Picker;
  ui.drawPickerFrame(cam, (ParamId)sel);
  ui.drawPickerWheel(cam, (ParamId)sel, pickIdx);
}

static void closePicker() {
  screen = Screen::Home;
  ui.drawTiles(cam, sel);
  showBottom();
}

static void stepPicker(int d) {
  const PropState &ps = cam.param((ParamId)sel);
  int n = ps.optionCount();
  if (n <= 0 || !ps.writable) return;
  int ni = pickIdx + d;
  if (ni < 0) ni = 0;
  if (ni >= n) ni = n - 1;
  if (ni == pickIdx) return;
  pickIdx = ni;
  ui.drawPickerWheel(cam, (ParamId)sel, pickIdx);
}

static void applyPicker() {
  const PropState &ps = cam.param((ParamId)sel);
  if (!cam.available((ParamId)sel) || !ps.writable || ps.optionCount() == 0 ||
      pickIdx == ps.indexOf(ps.value)) {
    closePicker();
    return;
  }
  uint32_t v = ps.optionAt(pickIdx);
  char val[20], msg[48];
  NikonCamera::formatValue((ParamId)sel, ps.code, v, val, sizeof val);
  closePicker();
  snprintf(msg, sizeof msg, "Setting %s ...", val);
  toast(msg, ToastKind::Busy, 0);
  uint16_t rc = cam.setParam((ParamId)sel, v);
  if (screen != Screen::Home) return;  // connection dropped meanwhile
  if (rc == PTP_RC_OK) {
    snprintf(msg, sizeof msg, "%s  %s", NikonCamera::paramLabel((ParamId)sel), val);
    toast(msg, ToastKind::Ok);
  } else {
    toast(NikonCamera::rcText(rc), ToastKind::Error, 3500);
  }
  cam.takeDirty();
  ui.drawTiles(cam, sel);
}

// ---------------------------------------------------------------------------
// Capture
// ---------------------------------------------------------------------------
static void onPhase(const char *phase) {
  char msg[32];
  snprintf(msg, sizeof msg, "%s ...", phase);
  snprintf(toastMsg, sizeof toastMsg, "%s", msg);
  toastKind = ToastKind::Busy;
  toastUntil = 0;
  ui.drawBottom(toastMsg, toastKind, afOn, false);
  if (!strcmp(phase, "Exposing")) ui.shutterFlash();
}

static void doCapture() {
  if (!cam.canCapture()) {
    toast("Capture not supported", ToastKind::Error);
    return;
  }
  if (screen != Screen::Home) goHome();
  CaptureResult res;
  uint16_t rc = cam.capture(afOn, &res, thumb, sizeof thumb, onPhase);
  if (cam.state() != CamState::Ready) return;  // dropped; loop() shows it

  if (rc != PTP_RC_OK) {
    toast(NikonCamera::rcText(rc), ToastKind::Error, 3500);
    return;
  }

  char sh[16] = "", ap[16] = "", iso[16] = "", caption[64];
  if (cam.available(P_SHUTTER))
    NikonCamera::formatValue(P_SHUTTER, cam.param(P_SHUTTER).code, cam.param(P_SHUTTER).value, sh, sizeof sh);
  if (cam.available(P_APERTURE))
    NikonCamera::formatValue(P_APERTURE, cam.param(P_APERTURE).code, cam.param(P_APERTURE).value, ap, sizeof ap);
  if (cam.available(P_ISO))
    NikonCamera::formatValue(P_ISO, cam.param(P_ISO).code, cam.param(P_ISO).value, iso, sizeof iso);
  snprintf(caption, sizeof caption, "%s   %s  %s  ISO %s", res.filename[0] ? res.filename : "Saved",
           sh, ap, iso);

#if APP_SHOW_PREVIEW
  if (res.thumbLen) {
    screen = Screen::Preview;
    if (!ui.drawPreview(thumb, res.thumbLen, caption))
      ui.drawNoPreview(caption, "Thumbnail could not be decoded");
    previewUntil = millis() + APP_PREVIEW_MS;
    snprintf(toastMsg, sizeof toastMsg, "Saved %s", res.filename);
    toastKind = ToastKind::Ok;
    toastUntil = millis() + APP_PREVIEW_MS + 2500;
    return;
  }
#endif
  char msg[48];
  snprintf(msg, sizeof msg, "Saved %s", res.filename[0] ? res.filename : "to card");
  toast(msg, ToastKind::Ok, 3000);
  ui.drawStatusBar(cam);
}

// ---------------------------------------------------------------------------
static void handleKey(Key k) {
  if (k == Key::None) return;
  switch (screen) {
    case Screen::Waiting:
      break;

    case Screen::Home:
      switch (k) {
        case Key::Left: moveSel((sel + kTileCount - 1) % kTileCount); break;
        case Key::Right: moveSel((sel + 1) % kTileCount); break;
        case Key::Up:
        case Key::Down: moveSel(otherRow(sel)); break;
        case Key::Press: openPicker(); break;
        case Key::A: doCapture(); break;
        case Key::B:
          afOn = !afOn;
          toast(afOn ? "Autofocus before shot" : "Release without autofocus", ToastKind::Info);
          break;
        case Key::C:
          screen = Screen::Info;
          ui.drawInfo(cam, afOn);
          break;
        default: break;
      }
      break;

    case Screen::Picker:
      switch (k) {
        case Key::Left:
        case Key::Down: stepPicker(-1); break;
        case Key::Right:
        case Key::Up: stepPicker(+1); break;
        case Key::Press: applyPicker(); break;
        case Key::C: closePicker(); break;
        case Key::A:
          closePicker();
          doCapture();
          break;
        default: break;
      }
      break;

    case Screen::Info:
      if (k == Key::C || k == Key::Press) goHome();
      else if (k == Key::A) {
        goHome();
        doCapture();
      }
      break;

    case Screen::Preview:
      goHome();
      if (k == Key::A) doCapture();
      break;
  }
}

static void handleDirty() {
  uint16_t d = cam.takeDirty();
  if (!d) return;
  if (screen == Screen::Home) {
    if (d & (NikonCamera::DIRTY_STATUS | (1u << P_MODE))) ui.drawStatusBar(cam);
    for (uint8_t i = 0; i < kTileCount; i++)
      if (d & (1u << i)) ui.drawTile(cam, (ParamId)i, i == sel);
  } else if (screen == Screen::Picker) {
    if (d & (1u << sel)) {
      // Camera changed this value (or its list) while the picker is open.
      int n = cam.param((ParamId)sel).optionCount();
      if (pickIdx >= n) pickIdx = n > 0 ? n - 1 : 0;
      ui.drawPickerWheel(cam, (ParamId)sel, pickIdx);
    }
  }
}

// ---------------------------------------------------------------------------
void setup() {
  LOG_BEGIN();
  LOGF("WioNikonRemote starting");
  ui.begin();
  input.begin();

  // Native USB port -> host mode. Nothing else: PIN_USB_HOST_ENABLE is not
  // pulled low and OUTPUT_CTR_5V is left untouched.
  if (usb.Init()) LOGF("USB host did not start");
  delay(20);

  goWaiting();
}

void loop() {
  usb.Task();
  cam.loop();

  const CamState cs = cam.state();
  if (cs == CamState::Ready) {
    if (screen == Screen::Waiting) {
      toast("Connected", ToastKind::Ok);
      goHome();
    }
  } else if (screen != Screen::Waiting || cs != shownState) {
    goWaiting();
  }

  handleKey(input.poll());
  handleDirty();

  const uint32_t now = millis();
  if (screen == Screen::Waiting && (int32_t)(now - nextAnim) >= 0) {
    nextAnim = now + 350;
    anim++;
    ui.drawWaiting(cam, anim, false);
  }
  if (screen == Screen::Preview && (int32_t)(now - previewUntil) >= 0) goHome();
  if (toastUntil && (int32_t)(now - toastUntil) >= 0 && screen != Screen::Preview) {
    toastUntil = 0;
    snprintf(toastMsg, sizeof toastMsg, "Ready");
    toastKind = ToastKind::Ok;
    showBottom();
  }
}
