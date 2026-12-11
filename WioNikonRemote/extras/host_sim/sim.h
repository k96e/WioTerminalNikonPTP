// Host simulation control API.
#pragma once
#include <cstdint>
#include <vector>

struct SimConfig {
  int padOps = 0;              // extra opcodes in DeviceInfo (to vary dataset length)
  bool busyOnFirstSet = false; // first SetDevicePropValue answers DeviceBusy
  const char *thumbPath = "";
  int thumbPad = 0;            // extra bytes appended to the thumbnail
  bool noZlp = false;          // no zero-length packet after 64-aligned containers
  int midNakMs = 0;            // camera NAKs this long between packets of a container
  bool requirePcMode = false;  // 0x9207 answers InvalidStatus outside PC control mode
  bool afFails = false;        // AF release: DeviceReady ends with OutOfFocus, no image
  bool noImageEvent = false;   // release OK, but no ObjectAdded is ever queued
  int zFinalDelayMs = -1;      // >= 0: Nikon Z style, temporary object (no thumbnail)
                               // first, final object + CaptureComplete this much later
};

struct SimState {
  SimConfig cfg;
  int commands = 0, protocolErrors = 0, dmaOverrunRisk = 0, captures = 0, sets = 0;
  int pipeOpens = 0, midNaks = 0;
  int pcMode = 0, modeChanges = 0, refusedReleases = 0;
  int thumbRefusals = 0;
  uint32_t lastThumbHandle = 0;
  int deviceResets = 0, enumerations = 0, thumbsSent = 0, forbiddenPinWrites = 0;
  bool sawBusySet = false, lastAf = false;
  uint32_t lastFolder = 0, lastImage = 0;
  uint64_t bytesIn = 0, bytesOut = 0;
  uint32_t deviceInfoLen = 0;
  uint32_t thumbContainerLen = 0;  // container length of the last DeviceInfo
  std::vector<uint16_t> opLog;
};

SimState &simState();
void simResetCamera(const SimConfig &cfg);
void simPlug(bool on);
void simQueueEvent(uint16_t code, uint32_t param);
void simCameraSetProp(uint16_t code, uint32_t v);
void simAdvance(uint32_t ms);
void simSetPin(uint8_t pin, int v);
extern bool g_quietLog;
