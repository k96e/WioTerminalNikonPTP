#include "ptp_transport.h"
#include "applog.h"

static inline void put16(uint8_t *p, uint16_t v) {
  p[0] = v & 0xFF;
  p[1] = v >> 8;
}
static inline void put32(uint8_t *p, uint32_t v) {
  p[0] = v & 0xFF;
  p[1] = (v >> 8) & 0xFF;
  p[2] = (v >> 16) & 0xFF;
  p[3] = (v >> 24) & 0xFF;
}
static inline uint16_t get16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static inline uint32_t get32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline bool vbusUp() { return UHD_GetVBUSState() == UHD_STATE_CONNECTED; }

PtpTransport::PtpTransport(USBHost *usb) : pUsb(usb) {
  for (uint8_t i = 0; i < EP_COUNT; i++) {
    epInfo[i].epAddr = 0;
    epInfo[i].maxPktSize = (i) ? 0 : 8;
    epInfo[i].bmAttribs = 0;
    epInfo[i].bmSndToggle = 0;
    epInfo[i].bmRcvToggle = 0;
    // Only the control endpoint goes through the library; bulk endpoints
    // use our own pipes (usb_bulk.cpp).
    epInfo[i].bmNakPower = USB_NAK_MAX_POWER;
  }
  if (pUsb) pUsb->RegisterDeviceClass(this);
}

// ---------------------------------------------------------------------------
// Enumeration
// ---------------------------------------------------------------------------
uint32_t PtpTransport::Init(uint32_t parent, uint32_t port, uint32_t lowspeed) {
  uint8_t buf[sizeof(USB_DEVICE_DESCRIPTOR)];
  USB_DEVICE_DESCRIPTOR *udd = reinterpret_cast<USB_DEVICE_DESCRIPTOR *>(buf);
  uint32_t rcode;

  if (bAddress) return USB_ERROR_CLASS_INSTANCE_ALREADY_IN_USE;

  AddressPool &addrPool = pUsb->GetAddressPool();
  UsbDeviceDefinition *p = addrPool.GetUsbDevicePtr(0);
  if (!p) return USB_ERROR_ADDRESS_NOT_FOUND_IN_POOL;
  if (!p->epinfo) return USB_ERROR_EPINFO_IS_NULL;

  // Read the device descriptor through address 0 using our own EP0 record.
  EpInfo *oldep = p->epinfo;
  p->epinfo = epInfo;
  p->lowspeed = lowspeed;
  rcode = pUsb->getDevDescr(0, 0, sizeof(USB_DEVICE_DESCRIPTOR), buf);
  p->epinfo = oldep;
  if (rcode) {
    LOGF("usb: GetDevDescr failed 0x%02lx", rcode);
    return rcode;
  }

  idVendor = udd->idVendor;
  idProduct = udd->idProduct;
  uint8_t numConf = udd->bNumConfigurations;
  LOGF("usb: device %04x:%04x, ep0=%u, %u config(s)", idVendor, idProduct, udd->bMaxPacketSize0,
       numConf);

  bAddress = addrPool.AllocAddress(parent, false, port);
  if (!bAddress) return USB_ERROR_OUT_OF_ADDRESS_SPACE_IN_POOL;

  epInfo[EP_CTRL].maxPktSize = udd->bMaxPacketSize0;

  rcode = pUsb->setAddr(0, 0, bAddress);
  if (rcode) {
    p->lowspeed = false;
    addrPool.FreeAddress(bAddress);
    bAddress = 0;
    LOGF("usb: setAddr failed 0x%02lx", rcode);
    return rcode;
  }
  delay(20);  // SET_ADDRESS recovery interval

  p->lowspeed = false;
  p = addrPool.GetUsbDevicePtr(bAddress);
  if (!p) return USB_ERROR_ADDRESS_NOT_FOUND_IN_POOL;
  p->lowspeed = lowspeed;

  rcode = pUsb->setEpInfoEntry(bAddress, 1, epInfo);
  if (rcode) goto fail;

  // Look for the Still Image (PTP) interface: class 6 / subclass 1 / protocol 1.
  foundIface = false;
  bNumEP = 1;
  for (uint8_t i = 0; i < numConf && !foundIface; i++) {
    ConfigDescParser<PTP_USB_CLASS, PTP_USB_SUBCLASS, PTP_USB_PROTOCOL,
                     CP_MASK_COMPARE_CLASS | CP_MASK_COMPARE_SUBCLASS | CP_MASK_COMPARE_PROTOCOL>
        parser(this);
    rcode = pUsb->getConfDescr(bAddress, 0, i, &parser);
    if (rcode) goto fail;
  }
  if (!foundIface || !epInfo[EP_IN].epAddr || !epInfo[EP_OUT].epAddr) {
    LOGF("usb: no PTP (still image) interface, not a camera in PTP mode");
    rcode = USB_DEV_CONFIG_ERROR_DEVICE_NOT_SUPPORTED;
    goto fail;
  }
  if (epInfo[EP_IN].maxPktSize != 64 || epInfo[EP_OUT].maxPktSize != 64) {
    // Full-speed bulk is always 64; anything else is a descriptor oddity.
    LOGF("usb: note: bulk wMaxPacketSize in %lu / out %lu, using 64", epInfo[EP_IN].maxPktSize,
         epInfo[EP_OUT].maxPktSize);
  }

  // The library only ever sees the control endpoint, so it never touches
  // the bulk pipes (its own bulk path loses packets, see usb_bulk.h).
  bNumEP = 1;
  rcode = pUsb->setEpInfoEntry(bAddress, bNumEP, epInfo);
  if (rcode) goto fail;

  rcode = pUsb->setConf(bAddress, 0, bConfNum);
  if (rcode) goto fail;

  UsbBulk::open(kPipeIn, bAddress, epInAddr & 0x0F, true);
  UsbBulk::open(kPipeOut, bAddress, epOutAddr & 0x0F, false);
  pipesOpen = true;

  configured = true;
  transactionId = 0;
  gen++;
  LOGF("usb: PTP interface %u ready (conf %u, in 0x%02x, out 0x%02x%s)", bIface, bConfNum,
       epInAddr, epOutAddr, epInfo[EP_INT].epAddr ? ", event ep" : "");
  return 0;

fail:
  LOGF("usb: Init failed 0x%02lx", rcode);
  Release();
  return rcode;
}

void PtpTransport::EndpointXtract(uint32_t conf, uint32_t iface, uint32_t alt, uint32_t proto,
                                  const USB_ENDPOINT_DESCRIPTOR *pep) {
  (void)proto;
  if (alt != 0) return;
  if (foundIface && iface != bIface) return;  // only the first PTP interface

  uint8_t type = pep->bmAttributes & bmUSB_TRANSFER_TYPE;
  bool in = (pep->bEndpointAddress & 0x80) != 0;
  uint8_t idx;
  if (type == USB_TRANSFER_TYPE_BULK) {
    idx = in ? EP_IN : EP_OUT;
  } else if (type == USB_TRANSFER_TYPE_INTERRUPT && in) {
    idx = EP_INT;
  } else {
    return;
  }
  if (epInfo[idx].epAddr) return;  // keep the first one found

  bConfNum = conf;
  bIface = iface;
  foundIface = true;

  epInfo[idx].epAddr = pep->bEndpointAddress & 0x0F;
  epInfo[idx].maxPktSize = (uint8_t)pep->wMaxPacketSize;
  epInfo[idx].bmAttribs = pep->bmAttributes;
  epInfo[idx].bmSndToggle = 0;
  epInfo[idx].bmRcvToggle = 0;
  if (idx == EP_IN) epInAddr = pep->bEndpointAddress;
  if (idx == EP_OUT) epOutAddr = pep->bEndpointAddress;
}

uint32_t PtpTransport::Release() {
  if (pipesOpen) {
    UsbBulk::close(kPipeIn);
    UsbBulk::close(kPipeOut);
    pipesOpen = false;
  }
  if (bAddress) {
    LOGF("usb: release device at %u", bAddress);
    pUsb->GetAddressPool().FreeAddress(bAddress);
  }
  bAddress = 0;
  bConfNum = 0;
  bIface = 0;
  bNumEP = 1;
  configured = false;
  foundIface = false;
  epInAddr = epOutAddr = 0;
  for (uint8_t i = 1; i < EP_COUNT; i++) {
    epInfo[i].epAddr = 0;
    epInfo[i].maxPktSize = 0;
    epInfo[i].bmSndToggle = 0;
    epInfo[i].bmRcvToggle = 0;
  }
  epInfo[EP_CTRL].maxPktSize = 8;
  return 0;
}

// ---------------------------------------------------------------------------
// Bulk helpers
// ---------------------------------------------------------------------------
UsbBulk::Result PtpTransport::bulkOut(const uint8_t *data, uint32_t len, uint32_t deadline) {
  return UsbBulk::out(kPipeOut, data, (uint16_t)len, deadline);
}

// One USB IN transfer (ends on a short packet or when `cap` bytes arrived).
// The controller retries NAKs by itself until `deadline`. Bytes that did
// arrive before a timeout are valid and in order, so they are returned.
UsbBulk::Result PtpTransport::bulkIn(uint8_t *buf, uint16_t cap, uint16_t *got, uint32_t deadline) {
  UsbBulk::Result r = UsbBulk::in(kPipeIn, buf, cap, got, deadline);
  if (r == UsbBulk::TIMEOUT && *got > 0) return UsbBulk::OK;
  return r;
}

uint16_t PtpTransport::fail(UsbBulk::Result r, const char *phase) {
  lastUsbErr = r;
  uint32_t errs = UsbBulk::takeErrorCount();
  LOGF("ptp: %s failed: %s%s", phase, UsbBulk::name(r), errs ? " (bus errors)" : "");
  if (r == UsbBulk::TIMEOUT) return PTP_RC_X_TIMEOUT;
  return PTP_RC_X_USB_ERROR;
}

uint16_t PtpTransport::readResponse(uint32_t deadline, PtpResponse *resp) {
  uint16_t got = 0;
  do {  // skip zero-length packets that terminate an aligned data phase
    UsbBulk::Result rc = bulkIn(chunk, kChunk, &got, deadline);
    if (rc) return fail(rc, "response");
  } while (got == 0);

  if (got < PTP_HDR_LEN || get16(chunk + 4) != PTP_CT_RESPONSE) {
    LOGF("ptp: bad response container (len %u, type %u)", got, got >= 6 ? get16(chunk + 4) : 0);
    return PTP_RC_X_PROTOCOL;
  }
  uint16_t code = get16(chunk + 6);
  if (resp) {
    resp->code = code;
    uint32_t clen = get32(chunk);
    if (clen > got) clen = got;
    uint32_t np = (clen > PTP_HDR_LEN) ? (clen - PTP_HDR_LEN) / 4 : 0;
    resp->nparams = np > 5 ? 5 : (uint8_t)np;
    for (uint8_t i = 0; i < resp->nparams; i++) resp->params[i] = get32(chunk + PTP_HDR_LEN + 4 * i);
  }
  return code;
}

// ---------------------------------------------------------------------------
// Transactions
// ---------------------------------------------------------------------------
uint16_t PtpTransport::transaction(uint16_t op, const uint32_t *p, uint8_t np, bool dataOut,
                                   const uint8_t *outData, uint32_t outLen, uint8_t *inBuf,
                                   uint32_t inCap, uint32_t *inLen, uint32_t *inTotal,
                                   PtpResponse *resp, uint32_t timeoutMs) {
  if (!attached()) return PTP_RC_X_NOT_READY;
  if (np > 5) np = 5;
  const uint32_t deadline = millis() + timeoutMs;
  const uint32_t tid = transactionId++;
  if (inLen) *inLen = 0;
  if (inTotal) *inTotal = 0;

  // ---- Command phase ----
  uint32_t clen = PTP_HDR_LEN + 4u * np;
  put32(txbuf, clen);
  put16(txbuf + 4, PTP_CT_COMMAND);
  put16(txbuf + 6, op);
  put32(txbuf + 8, tid);
  for (uint8_t i = 0; i < np; i++) put32(txbuf + PTP_HDR_LEN + 4 * i, p[i]);
  UsbBulk::Result rc = bulkOut(txbuf, clen, deadline);
  if (rc) return fail(rc, "command");

  // ---- Data phase: host -> device ----
  if (dataOut) {
    // The whole container goes out as one transfer so it is split into
    // 64-byte packets correctly. Property values are only a few bytes.
    uint32_t dlen = PTP_HDR_LEN + outLen;
    if (dlen > sizeof(txbuf) || (dlen % 64) == 0) return PTP_RC_X_PROTOCOL;
    put32(txbuf, dlen);
    put16(txbuf + 4, PTP_CT_DATA);
    put16(txbuf + 6, op);
    put32(txbuf + 8, tid);
    memcpy(txbuf + PTP_HDR_LEN, outData, outLen);
    rc = bulkOut(txbuf, dlen, deadline);
    if (rc) return fail(rc, "data out");
  }

  // ---- Data phase: device -> host ----
  if (inBuf) {
    uint16_t got = 0;
    do {
      rc = bulkIn(chunk, kChunk, &got, deadline);
      if (rc) return fail(rc, "data in");
    } while (got == 0);
    if (got < PTP_HDR_LEN) return PTP_RC_X_PROTOCOL;

    uint16_t ctype = get16(chunk + 4);
    if (ctype == PTP_CT_RESPONSE) {
      // Camera skipped the data phase (typically an error response).
      uint16_t code = get16(chunk + 6);
      if (resp) {
        resp->code = code;
        resp->nparams = 0;
      }
      return code;
    }
    if (ctype != PTP_CT_DATA) {
      LOGF("ptp: expected data container, got type %u", ctype);
      return PTP_RC_X_PROTOCOL;
    }
    const uint32_t total = get32(chunk);  // includes the 12-byte header
    uint32_t received = got;
    uint32_t stored = 0;
    auto store = [&](const uint8_t *src, uint32_t n) {
      uint32_t room = (stored < inCap) ? inCap - stored : 0;
      uint32_t k = n < room ? n : room;
      if (k) memcpy(inBuf + stored, src, k);
      stored += k;
    };
    store(chunk + PTP_HDR_LEN, got - PTP_HDR_LEN);
    while (received < total) {
      // Ask for no more than what is left (rounded up to whole packets), so
      // a device that sends no ZLP after an aligned data phase cannot have
      // its response container swallowed into this transfer.
      uint32_t left = total - received;
      uint16_t want = left >= kChunk ? kChunk : (uint16_t)((left + 63) & ~63u);
      rc = bulkIn(chunk, want, &got, deadline);
      if (rc) {
        LOGF("ptp: data in stopped at %lu/%lu bytes", received, total);
        return fail(rc, "data in");
      }
      if (got == 0) {
        LOGF("ptp: data phase ended early (%lu/%lu)", received, total);
        return PTP_RC_X_PROTOCOL;
      }
      store(chunk, got);
      received += got;
    }
    if (inLen) *inLen = stored;
    if (inTotal) *inTotal = total - PTP_HDR_LEN;
  }

  // ---- Response phase ----
  PtpResponse local;
  uint16_t code = readResponse(deadline, resp ? resp : &local);
  return code;
}

uint16_t PtpTransport::command(uint16_t op, const uint32_t *p, uint8_t np, PtpResponse *resp,
                               uint32_t timeoutMs) {
  return transaction(op, p, np, false, nullptr, 0, nullptr, 0, nullptr, nullptr, resp, timeoutMs);
}

uint16_t PtpTransport::receive(uint16_t op, const uint32_t *p, uint8_t np, uint8_t *buf,
                               uint32_t cap, uint32_t *len, PtpResponse *resp, uint32_t timeoutMs,
                               uint32_t *total) {
  return transaction(op, p, np, false, nullptr, 0, buf, cap, len, total, resp, timeoutMs);
}

uint16_t PtpTransport::send(uint16_t op, const uint32_t *p, uint8_t np, const uint8_t *data,
                            uint32_t len, PtpResponse *resp, uint32_t timeoutMs) {
  return transaction(op, p, np, true, data, len, nullptr, 0, nullptr, nullptr, resp, timeoutMs);
}

// ---------------------------------------------------------------------------
// Recovery: PTP class "Device Reset" + CLEAR_FEATURE(ENDPOINT_HALT) on both
// bulk pipes, then drain anything stale. The device closes the session.
// ---------------------------------------------------------------------------
void PtpTransport::recover() {
  if (!attached() || !vbusUp()) return;
  LOGF("ptp: recovering (device reset + clear halt)");
  const uint8_t classOut = USB_SETUP_HOST_TO_DEVICE | USB_SETUP_TYPE_CLASS | USB_SETUP_RECIPIENT_INTERFACE;
  const uint8_t epOut = USB_SETUP_HOST_TO_DEVICE | USB_SETUP_TYPE_STANDARD | USB_SETUP_RECIPIENT_ENDPOINT;
  uint32_t rc = pUsb->ctrlReq(bAddress, 0, classOut, PTP_REQ_DEVICE_RESET, 0, 0, bIface, 0, 0, nullptr, nullptr);
  LOGF("ptp: device reset -> 0x%02lx", rc);
  pUsb->ctrlReq(bAddress, 0, epOut, USB_REQUEST_CLEAR_FEATURE, USB_FEATURE_ENDPOINT_HALT, 0, epInAddr, 0, 0, nullptr, nullptr);
  pUsb->ctrlReq(bAddress, 0, epOut, USB_REQUEST_CLEAR_FEATURE, USB_FEATURE_ENDPOINT_HALT, 0, epOutAddr, 0, 0, nullptr, nullptr);
  // CLEAR_FEATURE(ENDPOINT_HALT) puts the device side back to DATA0.
  UsbBulk::resetToggle(kPipeIn);
  UsbBulk::resetToggle(kPipeOut);
  // No drain read here: on an idle pipe an IN transfer can block for the
  // library's full transfer timeout. Device Reset already flushed the camera.
  delay(50);
  transactionId = 0;
}
