// PTP-over-USB transport for the SAMD51 USB host (USB_Host_Library_SAMD).
//
// Implements the USB Still Image Capture Device class bulk protocol:
//   Command container  ->  bulk OUT
//   [Data container]   <-> bulk IN / OUT
//   Response container <-  bulk IN
// plus class requests (Device Reset) and endpoint-halt recovery.
#pragma once
#include <Arduino.h>
#include <Usb.h>
#include "ptp_codes.h"
#include "usb_bulk.h"

struct PtpResponse {
  uint16_t code = PTP_RC_Undefined;
  uint8_t nparams = 0;
  uint32_t params[5] = {0, 0, 0, 0, 0};
};

class PtpTransport : public USBDeviceConfig, public UsbConfigXtracter {
 public:
  explicit PtpTransport(USBHost *usb);

  // ---- USBDeviceConfig ----
  uint32_t Init(uint32_t parent, uint32_t port, uint32_t lowspeed) override;
  uint32_t Release() override;
  uint32_t Poll() override { return 0; }
  uint32_t GetAddress() override { return bAddress; }

  // ---- UsbConfigXtracter ----
  void EndpointXtract(uint32_t conf, uint32_t iface, uint32_t alt, uint32_t proto,
                      const USB_ENDPOINT_DESCRIPTOR *ep) override;

  bool attached() const { return bAddress != 0 && configured; }
  // Incremented on every (re-)enumeration, so the app can notice replugs.
  uint32_t generation() const { return gen; }
  uint16_t vid() const { return idVendor; }
  uint16_t pid() const { return idProduct; }

  // ---- PTP transactions ----
  // Resets the transaction counter; next transaction uses id 0 (OpenSession).
  void resetTransactionId() { transactionId = 0; }

  // No data phase.
  uint16_t command(uint16_t op, const uint32_t *p, uint8_t np, PtpResponse *resp = nullptr,
                   uint32_t timeoutMs = 5000);
  // Data phase device -> host. Bytes beyond `cap` are drained and dropped;
  // *len receives the stored length, *total (optional) the full payload size.
  uint16_t receive(uint16_t op, const uint32_t *p, uint8_t np, uint8_t *buf, uint32_t cap,
                   uint32_t *len, PtpResponse *resp = nullptr, uint32_t timeoutMs = 5000,
                   uint32_t *total = nullptr);
  // Data phase host -> device.
  uint16_t send(uint16_t op, const uint32_t *p, uint8_t np, const uint8_t *data, uint32_t len,
                PtpResponse *resp = nullptr, uint32_t timeoutMs = 5000);

  // Class-level recovery after a STALL/timeout (Device Reset + clear halts).
  void recover();

  uint32_t lastUsbError() const { return lastUsbErr; }

 private:
  enum { EP_CTRL = 0, EP_IN = 1, EP_OUT = 2, EP_INT = 3, EP_COUNT = 4 };

  uint16_t transaction(uint16_t op, const uint32_t *p, uint8_t np, bool dataOut,
                       const uint8_t *outData, uint32_t outLen, uint8_t *inBuf, uint32_t inCap,
                       uint32_t *inLen, uint32_t *inTotal, PtpResponse *resp, uint32_t timeoutMs);
  UsbBulk::Result bulkOut(const uint8_t *data, uint32_t len, uint32_t deadline);
  UsbBulk::Result bulkIn(uint8_t *buf, uint16_t cap, uint16_t *got, uint32_t deadline);
  uint16_t readResponse(uint32_t deadline, PtpResponse *resp);
  uint16_t fail(UsbBulk::Result r, const char *phase);

  // Host pipes for the bulk endpoints (pipe 0 is the library's control pipe).
  static const uint8_t kPipeIn = 1, kPipeOut = 2;
  bool pipesOpen = false;

  USBHost *pUsb;
  EpInfo epInfo[EP_COUNT];
  uint8_t bAddress = 0;
  uint8_t bConfNum = 0;
  uint8_t bIface = 0;
  uint8_t bNumEP = 1;
  bool configured = false;
  bool foundIface = false;
  uint16_t idVendor = 0, idProduct = 0;
  uint32_t gen = 0;
  uint32_t transactionId = 0;
  uint32_t lastUsbErr = 0;
  uint8_t epInAddr = 0, epOutAddr = 0;  // with direction bit, for ClearFeature

  // 512-byte bulk IN bounce buffer: multiple of 64 so the DMA of the last
  // packet can never run past the end, word aligned for the USB DMA.
  static const uint16_t kChunk = 512;
  alignas(4) uint8_t chunk[kChunk];
  alignas(4) uint8_t txbuf[PTP_HDR_LEN + 5 * 4 + 64];
};
