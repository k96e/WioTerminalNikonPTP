// Runs the real sketch (setup/loop) against the simulated camera and LCD.
// Produces screenshots in ./shots and exits non-zero on any failed check.
#include "sim.h"
#include "../../WioNikonRemote.ino"

#include <functional>

static int g_fail = 0;
#define CHECK(cond, ...)                         \
  do {                                           \
    if (cond) {                                  \
      printf("  ok   " __VA_ARGS__);             \
      printf("\n");                              \
    } else {                                     \
      printf("  FAIL " __VA_ARGS__);             \
      printf("   (%s:%d)\n", __FILE__, __LINE__); \
      g_fail++;                                  \
    }                                            \
  } while (0)

static void runFor(uint32_t ms) {
  uint32_t until = millis() + ms;
  while ((int32_t)(until - millis()) > 0) {
    loop();
    simAdvance(5);
  }
}

static bool runUntil(std::function<bool()> cond, uint32_t maxMs) {
  uint32_t until = millis() + maxMs;
  while ((int32_t)(until - millis()) > 0) {
    loop();
    if (cond()) return true;
    simAdvance(5);
  }
  return cond();
}

static void press(uint8_t pin, uint32_t holdMs = 60) {
  simSetPin(pin, LOW);
  runFor(holdMs);
  simSetPin(pin, HIGH);
  runFor(60);
}

static void shot(const char *name) {
  char path[128];
  snprintf(path, sizeof path, "shots/%s.ppm", name);
  tft.savePPM(path);
  printf("  [screenshot %s]\n", name);
}

static std::string fmt(ParamId id) {
  char b[24];
  const PropState &p = cam.param(id);
  NikonCamera::formatValue(id, p.code, p.value, b, sizeof b);
  return b;
}

int main(int argc, char **argv) {
  SimConfig cfg;
  cfg.thumbPath = argc > 1 ? argv[1] : "thumb.jpg";
  cfg.busyOnFirstSet = true;
  simResetCamera(cfg);
  g_quietLog = getenv("SIM_VERBOSE") == nullptr;

  printf("== boot without camera\n");
  setup();
  runFor(1200);
  CHECK(screen == Screen::Waiting, "waiting screen shown");
  CHECK(simState().forbiddenPinWrites == 0, "PIN_USB_HOST_ENABLE / OUTPUT_CTR_5V untouched");
  shot("01_waiting");

  printf("== plug camera\n");
  simPlug(true);
  CHECK(runUntil([] { return screen == Screen::Home; }, 5000), "connected and home screen shown");
  CHECK(!strcmp(cam.model(), "Z 6_2"), "model parsed: '%s'", cam.model());
  CHECK(cam.param(P_SHUTTER).code == PTP_DPC_NIKON_ExposureTime, "shutter uses Nikon 0xD100");
  CHECK(fmt(P_SHUTTER) == "1/250", "shutter = %s", fmt(P_SHUTTER).c_str());
  CHECK(fmt(P_APERTURE) == "f/5.6", "aperture = %s", fmt(P_APERTURE).c_str());
  CHECK(fmt(P_ISO) == "400", "iso = %s", fmt(P_ISO).c_str());
  CHECK(fmt(P_EV) == "-0.7", "ev = %s", fmt(P_EV).c_str());
  CHECK(fmt(P_MODE) == "A" && !cam.param(P_MODE).writable, "mode = %s (read-only)", fmt(P_MODE).c_str());
  CHECK(fmt(P_WB) == "Auto" && fmt(P_FOCUS) == "AF-S" && fmt(P_METER) == "Matrix" && fmt(P_DRIVE) == "S",
        "wb/focus/meter/drive = %s/%s/%s/%s", fmt(P_WB).c_str(), fmt(P_FOCUS).c_str(),
        fmt(P_METER).c_str(), fmt(P_DRIVE).c_str());
  CHECK(cam.battery() == 78 && cam.shotsRemaining() == 1287 && cam.isoAuto(), "battery %d%%, %ld shots, iso auto",
        cam.battery(), (long)cam.shotsRemaining());
  runFor(2600);  // let the "Connected" toast expire
  shot("02_home");

  printf("== change ISO through the picker\n");
  press(WIO_5S_RIGHT);
  press(WIO_5S_RIGHT);
  CHECK(sel == P_ISO, "ISO tile selected");
  press(WIO_5S_PRESS);
  CHECK(screen == Screen::Picker, "picker open");
  press(WIO_5S_RIGHT);
  press(WIO_5S_RIGHT);
  press(WIO_5S_RIGHT);
  shot("03_picker_iso");
  press(WIO_5S_PRESS);
  CHECK(screen == Screen::Home, "back home after apply");
  CHECK(simState().sawBusySet && simState().sets == 1, "busy answer retried, value set once");
  CHECK(fmt(P_ISO) == "800", "iso now %s", fmt(P_ISO).c_str());
  shot("04_home_iso_set");

  printf("== hold-to-scroll shutter picker\n");
  press(WIO_5S_LEFT);
  press(WIO_5S_LEFT);
  CHECK(sel == P_SHUTTER, "shutter tile selected");
  press(WIO_5S_PRESS);
  press(WIO_5S_RIGHT, 900);  // auto-repeat
  shot("05_picker_shutter");
  press(WIO_KEY_C);
  CHECK(screen == Screen::Home && fmt(P_SHUTTER) == "1/250", "cancel keeps 1/250");

  printf("== value changed on the camera body\n");
  simCameraSetProp(PTP_DPC_FNumber, 800);
  simCameraSetProp(PTP_DPC_ExposureProgramMode, 1);
  runFor(1000);
  CHECK(fmt(P_APERTURE) == "f/8" && fmt(P_MODE) == "M", "event refresh: %s, mode %s", fmt(P_APERTURE).c_str(),
        fmt(P_MODE).c_str());

  printf("== read-only parameter\n");
  press(WIO_5S_DOWN);
  CHECK(sel == P_WB, "white balance tile selected (down from shutter)");
  press(WIO_5S_LEFT);
  CHECK(sel == P_EV, "left wraps across rows to exposure comp.");
  press(WIO_5S_RIGHT);
  press(WIO_5S_RIGHT);
  press(WIO_5S_RIGHT);
  press(WIO_5S_RIGHT);
  CHECK(sel == P_DRIVE, "drive tile selected");
  press(WIO_5S_PRESS);
  shot("06_picker_drive_readonly");
  press(WIO_5S_RIGHT);
  press(WIO_5S_PRESS);
  CHECK(screen == Screen::Home && simState().sets == 1, "read-only picker closes without writing");
  press(WIO_5S_LEFT);
  press(WIO_5S_LEFT);
  shot("07_home_meter_selected");

  printf("== info page\n");
  press(WIO_KEY_C);
  CHECK(screen == Screen::Info, "info screen");
  shot("08_info");
  press(WIO_KEY_C);

  printf("== capture with AF\n");
  press(WIO_KEY_A);
  CHECK(simState().captures == 1 && simState().lastAf, "0x9207 sent with AF");
  CHECK(simState().thumbsSent == 1, "thumbnail of the image (not the folder) fetched");
  CHECK(screen == Screen::Preview, "preview shown");
  CHECK(cam.shotsRemaining() == 1286, "shots remaining refreshed: %ld", (long)cam.shotsRemaining());
  shot("09_preview");
  runFor(APP_PREVIEW_MS + 200);
  CHECK(screen == Screen::Home, "preview times out");
  shot("10_home_after_capture");

  printf("== capture without AF\n");
  press(WIO_KEY_B);
  CHECK(!afOn, "AF toggled off");
  press(WIO_KEY_A);
  CHECK(simState().captures == 2 && !simState().lastAf, "0x9207 sent without AF");
  press(WIO_KEY_C);  // any key leaves the preview
  CHECK(screen == Screen::Home, "key leaves preview");

  CHECK(simState().modeChanges == 0 && simState().pcMode == 0,
        "body never put into PC control mode (release works without it)");
  CHECK(simState().protocolErrors == 0, "no PTP protocol errors (%d)", simState().protocolErrors);
  CHECK(simState().dmaOverrunRisk == 0, "all bulk IN reads are multiples of 64");

  printf("== body that only releases in PC control mode\n");
  {
    SimConfig c = cfg;
    c.busyOnFirstSet = false;
    c.requirePcMode = true;
    simPlug(false);
    runFor(200);
    simResetCamera(c);
    simPlug(true);
    runUntil([] { return screen == Screen::Home && cam.state() == CamState::Ready; }, 6000);
    press(WIO_KEY_A);
    int refused = simState().refusedReleases;
    CHECK(refused >= 1 && simState().captures == 1 && screen == Screen::Preview,
          "refused (%d), then captured in PC control mode, preview shown", refused);
    CHECK(simState().pcMode == 0 && simState().modeChanges == 2, "PC control mode left after the shot");
    press(WIO_KEY_C);
    press(WIO_KEY_A);
    CHECK(simState().refusedReleases == refused && simState().captures == 2 && simState().pcMode == 0 &&
              simState().modeChanges == 4,
          "second shot enters PC mode up front and leaves it again");
    press(WIO_KEY_C);
    CHECK(simState().protocolErrors == 0, "no protocol errors");
  }

  printf("== Nikon Z: temporary object first, final file later\n");
  for (int delayMs : {500, 3000}) {
    SimConfig c = cfg;
    c.busyOnFirstSet = false;
    c.zFinalDelayMs = delayMs;
    simPlug(false);
    runFor(200);
    simResetCamera(c);
    simPlug(true);
    runUntil([] { return screen == Screen::Home && cam.state() == CamState::Ready; }, 6000);
    press(WIO_KEY_A);
    CHECK(screen == Screen::Preview && simState().thumbsSent == 1 &&
              simState().lastThumbHandle == simState().lastImage && cam.state() == CamState::Ready,
          "final after %d ms: preview from 0x%08x (temp refusals %d)", delayMs,
          simState().lastThumbHandle, simState().thumbRefusals);
    press(WIO_KEY_C);
  }

  printf("== autofocus fails\n");
  {
    SimConfig c = cfg;
    c.busyOnFirstSet = false;
    c.afFails = true;
    simPlug(false);
    runFor(200);
    simResetCamera(c);
    simPlug(true);
    runUntil([] { return screen == Screen::Home && cam.state() == CamState::Ready; }, 6000);
    if (!afOn) press(WIO_KEY_B);
    int thumbs = simState().thumbsSent;
    press(WIO_KEY_A);
    CHECK(screen == Screen::Home && !strcmp(toastMsg, "Focus failed") && simState().thumbsSent == thumbs,
          "toast '%s', no preview", toastMsg);
  }

  printf("== release accepted but no image reported\n");
  {
    SimConfig c = cfg;
    c.busyOnFirstSet = false;
    c.noImageEvent = true;
    simPlug(false);
    runFor(200);
    simResetCamera(c);
    simPlug(true);
    runUntil([] { return screen == Screen::Home && cam.state() == CamState::Ready; }, 6000);
    press(WIO_KEY_A);
    CHECK(screen == Screen::Home && !strcmp(toastMsg, "No new image") && cam.state() == CamState::Ready,
          "toast '%s', still connected", toastMsg);
    simPlug(false);
    runFor(200);
    simResetCamera(cfg);
    simPlug(true);
    runUntil([] { return screen == Screen::Home && cam.state() == CamState::Ready; }, 6000);
  }

  printf("== unplug\n");
  simPlug(false);
  runFor(800);
  CHECK(screen == Screen::Waiting && cam.state() == CamState::NoDevice, "back to waiting screen");

  printf("== DeviceInfo length sweep (multi-chunk datasets)\n");
  g_quietLog = true;
  int sweepOk = 0, sweepN = 0;
  for (int pad = 0; pad <= 300; pad += 3) {
    SimConfig c2 = cfg;
    c2.padOps = pad;
    c2.busyOnFirstSet = false;
    simResetCamera(c2);
    simPlug(true);
    bool ok = runUntil([] { return cam.state() == CamState::Ready; }, 6000);
    ok = ok && cam.opCount() == (uint16_t)std::min(16 + pad, 256) && !strcmp(cam.model(), "Z 6_2") &&
         simState().protocolErrors == 0;
    sweepOk += ok;
    sweepN++;
    if (!ok) printf("  sweep pad=%d failed (state %d, ops %u)\n", pad, (int)cam.state(), cam.opCount());
    simPlug(false);
    runFor(50);
  }
  CHECK(sweepOk == sweepN, "%d/%d DeviceInfo sizes parsed", sweepOk, sweepN);

  printf("== thumbnail length sweep (64/512-byte boundaries -> zero-length packets)\n");
  FILE *tf = fopen(cfg.thumbPath, "rb");
  fseek(tf, 0, SEEK_END);
  long base = 12 + ftell(tf);
  fclose(tf);
  int okN = 0, n = 0, hit64 = 0, hit512 = 0;
  for (int target = 0; target < 6; target++) {
    // container lengths: next multiples of 64 and 512, and +-1 around them
    long m = target < 3 ? 64 : 512;
    long aligned = ((base + m - 1) / m + (target % 3)) * m;
    for (int delta = -1; delta <= 1; delta++) {
      SimConfig c3 = cfg;
      c3.busyOnFirstSet = false;
      c3.thumbPad = (int)(aligned + delta - base);
      simResetCamera(c3);
      simPlug(true);
      bool ok = runUntil([] { return screen == Screen::Home; }, 6000);
      press(WIO_KEY_A);
      uint32_t cl = simState().thumbContainerLen;
      ok = ok && screen == Screen::Preview && cl == (uint32_t)(aligned + delta);
      // The link must stay in sync afterwards (a stray ZLP would break it).
      runFor(1500);
      ok = ok && cam.state() == CamState::Ready && simState().protocolErrors == 0;
      press(WIO_5S_RIGHT);
      press(WIO_5S_PRESS);
      press(WIO_5S_RIGHT);
      press(WIO_5S_PRESS);
      ok = ok && simState().sets == 1;
      if (cl % 64 == 0) hit64++;
      if (cl % 512 == 0) hit512++;
      okN += ok;
      n++;
      if (!ok) printf("  thumb container %u failed\n", cl);
      simPlug(false);
      runFor(50);
      sel = P_SHUTTER;
    }
  }
  CHECK(okN == n, "%d/%d thumbnail sizes OK (%d multiples of 64, %d of 512)", okN, n, hit64, hit512);

  printf("== camera variants: pauses between packets, no ZLP after aligned data\n");
  struct Variant {
    const char *name;
    bool noZlp;
    int midNakMs;
  } variants[] = {{"pause 30 ms between packets", false, 30},
                  {"no ZLP after aligned data", true, 0},
                  {"both", true, 30}};
  for (const Variant &v : variants) {
    int vOk = 0, vN = 0;
    for (int pad = 0; pad <= 120; pad += 7) {  // DeviceInfo sizes across packet boundaries
      SimConfig c4 = cfg;
      c4.busyOnFirstSet = false;
      c4.noZlp = v.noZlp;
      c4.midNakMs = v.midNakMs;
      c4.padOps = pad;
      // thumbnail container on a 512-byte boundary, or on a 64-byte one
      // that is not a multiple of 512 (the data phase then ends mid-read)
      long al = (pad / 21) % 2 ? 512 : 64;
      long tl = ((base + al - 1) / al) * al;
      if (al == 64 && tl % 512 == 0) tl += 64;
      c4.thumbPad = (int)(tl - base);
      simResetCamera(c4);
      simPlug(true);
      bool ok = runUntil([] { return screen == Screen::Home && cam.state() == CamState::Ready; }, 20000);
      ok = ok && cam.opCount() == (uint16_t)std::min(16 + pad, 256);
      if (pad % 21 == 0) {  // capture on some of them (slow with pauses)
        press(WIO_KEY_A);
        ok = ok && screen == Screen::Preview && simState().thumbContainerLen == (uint32_t)tl;
        runFor(1500);
      }
      ok = ok && cam.state() == CamState::Ready && simState().protocolErrors == 0 &&
           simState().dmaOverrunRisk == 0 && (v.midNakMs == 0 || simState().midNaks > 0);
      vOk += ok;
      vN++;
      if (!ok) printf("  %s pad=%d failed (state %d)\n", v.name, pad, (int)cam.state());
      simPlug(false);
      runFor(50);
      sel = P_SHUTTER;
    }
    CHECK(vOk == vN, "%s: %d/%d", v.name, vOk, vN);
  }

  printf("\n%s (%d failure%s)\n", g_fail ? "FAILED" : "ALL PASSED", g_fail, g_fail == 1 ? "" : "s");
  return g_fail ? 1 : 0;
}
