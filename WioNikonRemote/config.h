// Build-time options for WioNikonRemote.
#pragma once

// Debug log goes to the hardware UART on the 40-pin header
// (pin 8 = TXD, pin 10 = RXD, 115200 8N1), because the Type-C port
// is busy acting as the USB host. Set to 0 to drop all logging.
#define APP_DEBUG 1
#define APP_DEBUG_BAUD 115200

// Default for "autofocus before release". Toggled at runtime with key B.
#define APP_DEFAULT_AF 1

// Show the camera's thumbnail after every capture.
#define APP_SHOW_PREVIEW 1
// How long the preview stays on screen (any key dismisses it earlier).
#define APP_PREVIEW_MS 4000

// Nikon "PC control mode" (ChangeCameraMode 1). In this mode the body
// shows a full-screen "connected to computer" message, its controls and
// monitor are locked, and only the host can operate it.
//   0 = enter it only if a release is refused without it, and leave it
//       again (ChangeCameraMode 0) right after the shot.  [default]
//   1 = enter it before the first release and stay in it (libgphoto2 style).
#define APP_PC_CONTROL_MODE 0

// How long to wait for the camera to report the new image after a release.
#define APP_IMAGE_EVENT_MS 15000
// After the first image is reported, keep listening this long (or until
// CaptureComplete) for the final object. Nikon Z bodies first announce a
// temporary object that has no thumbnail yet, then the file on the card.
#define APP_IMAGE_SETTLE_MS 2000
// How long to keep retrying GetThumb while the camera says "no thumbnail
// present" / "busy" (the file may still be being written).
#define APP_THUMB_WAIT_MS 5000

// Poll interval of Nikon GetEvent (0x90C7) while idle.
#define APP_EVENT_POLL_MS 400
// Full refresh of all parameters (fallback if events are missed).
#define APP_FULL_REFRESH_MS 15000

// NOTE (deliberate): this firmware does NOT drive PIN_USB_HOST_ENABLE
// low and does NOT touch OUTPUT_CTR_5V. The host port is started with
// USBHost::Init() only. If your camera needs VBUS to see the cable,
// supply 5 V from your own hardware (powered OTG Y-cable / hub).
