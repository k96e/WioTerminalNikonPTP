// SAMD51 bulk pipe driver. See usb_bulk.h for why this exists.
//
// Hardware notes (SAMD51 USB host):
//  - One pipe = one descriptor bank (PCFG.BK = 0). While BK0RDY says the bank
//    is full (IN) / empty (OUT) the controller issues no tokens, so nothing
//    can arrive between two packets that software has not set up.
//  - NAKs are retried by the controller every frame; they are not errors.
//    STATUS_BK.ERRORFLOW is a sticky "NAK seen" indicator and is ignored.
//  - Bus errors (CRC, timeout, PID, toggle) are counted in STATUS_PIPE.ERCNT
//    and retried by the controller; PERR fires once CTRL_PIPE.PERMAX is
//    exceeded and the pipe is then frozen.
#include "usb_bulk.h"
#include <Usb.h>

namespace UsbBulk {

static const uint16_t kPkt = 64;      // full-speed bulk packet size
static const uint8_t kPermax = 3;     // bus errors tolerated per packet
static uint32_t errorEvents = 0;

const char *name(Result r) {
  switch (r) {
    case OK: return "ok";
    case TIMEOUT: return "timeout";
    case STALL: return "stall";
    case PIPE_ERROR: return "bus error";
    case NO_DEVICE: return "no device";
  }
  return "?";
}

uint32_t takeErrorCount() {
  uint32_t n = errorEvents;
  errorEvents = 0;
  return n;
}

static inline bool timeLeft(uint32_t deadline) { return (int32_t)(deadline - millis()) > 0; }
static inline bool vbusUp() { return UHD_GetVBUSState() == UHD_STATE_CONNECTED; }

void open(uint8_t pipe, uint8_t devAddr, uint8_t epNum, bool in) {
  UsbHostPipe &hp = USB->HOST.HostPipe[pipe];
  hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_PFREEZE;
  hp.PINTENCLR.reg = USB_HOST_PINTENCLR_MASK;  // polled, no interrupts
  hp.PCFG.reg = 0;                             // BK = 0: single bank
  hp.PCFG.bit.PTYPE = USB_TRANSFER_TYPE_BULK + 1;
  hp.PCFG.bit.PTOKEN = in ? USB_HOST_PCFG_PTOKEN_IN : USB_HOST_PCFG_PTOKEN_OUT;
  hp.BINTERVAL.reg = 0;

  memset((void *)&usb_pipe_table[pipe], 0, sizeof(usb_pipe_table[pipe]));
  volatile UsbHostDescBank &bk = usb_pipe_table[pipe].HostDescBank[0];
  bk.CTRL_PIPE.bit.PDADDR = devAddr;
  bk.CTRL_PIPE.bit.PEPNUM = epNum;
  bk.CTRL_PIPE.bit.PERMAX = kPermax;
  bk.PCKSIZE.bit.SIZE = USB_PCKSIZE_SIZE_64_BYTES;
  bk.PCKSIZE.bit.AUTO_ZLP = 0;

  hp.PSTATUSCLR.reg = USB_HOST_PSTATUSCLR_DTGL;
  // Bank "busy" for both directions until a transfer is set up.
  if (in)
    hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_BK0RDY;
  else
    hp.PSTATUSCLR.reg = USB_HOST_PSTATUSCLR_BK0RDY;
  hp.PINTFLAG.reg = USB_HOST_PINTFLAG_MASK;
}

void close(uint8_t pipe) {
  UsbHostPipe &hp = USB->HOST.HostPipe[pipe];
  hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_PFREEZE;
  hp.PINTENCLR.reg = USB_HOST_PINTENCLR_MASK;
  hp.PCFG.reg = 0;  // PTYPE 0: disabled
  hp.PINTFLAG.reg = USB_HOST_PINTFLAG_MASK;
}

void resetToggle(uint8_t pipe) {
  USB->HOST.HostPipe[pipe].PSTATUSSET.reg = USB_HOST_PSTATUSSET_PFREEZE;
  USB->HOST.HostPipe[pipe].PSTATUSCLR.reg = USB_HOST_PSTATUSCLR_DTGL;
}

// Runs one hardware transfer (single packet) that has been set up in the
// descriptor, until it completes, fails, or the deadline passes.
static Result runPacket(uint8_t pipe, bool in, uint32_t deadline) {
  UsbHostPipe &hp = USB->HOST.HostPipe[pipe];
  volatile UsbHostDescBank &bk = usb_pipe_table[pipe].HostDescBank[0];

  bk.STATUS_BK.reg = 0;
  bk.STATUS_PIPE.reg = 0;  // also resets ERCNT
  hp.PINTFLAG.reg = USB_HOST_PINTFLAG_MASK;
  if (in)
    hp.PSTATUSCLR.reg = USB_HOST_PSTATUSCLR_BK0RDY;  // bank empty: receive
  else
    hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_BK0RDY;  // bank full: send
  hp.PSTATUSCLR.reg = USB_HOST_PSTATUSCLR_PFREEZE;

  uint32_t polls = 0;
  for (;;) {
    uint8_t f = hp.PINTFLAG.reg;
    if (f & USB_HOST_PINTFLAG_TRCPT0) {
      hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_PFREEZE;
      hp.PINTFLAG.reg = USB_HOST_PINTFLAG_TRCPT0;
      return OK;
    }
    if (f & USB_HOST_PINTFLAG_STALL) {
      hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_PFREEZE;
      hp.PINTFLAG.reg = USB_HOST_PINTFLAG_STALL;
      return STALL;
    }
    if (f & USB_HOST_PINTFLAG_PERR) {
      hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_PFREEZE;
      hp.PINTFLAG.reg = USB_HOST_PINTFLAG_PERR;
      errorEvents++;
      return PIPE_ERROR;
    }
    if (f & USB_HOST_PINTFLAG_TRFAIL) {
      // Raised for NAK flow / single bus errors; the controller retries.
      hp.PINTFLAG.reg = USB_HOST_PINTFLAG_TRFAIL;
    }
    // Cheap checks every poll would slow the loop down for nothing.
    if ((++polls & 0xFF) == 0) {
      if (!vbusUp()) {
        hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_PFREEZE;
        return NO_DEVICE;
      }
      if (!timeLeft(deadline)) {
        hp.PSTATUSSET.reg = USB_HOST_PSTATUSSET_PFREEZE;
        // Freezing lets a transaction already on the wire finish (a 64-byte
        // full-speed packet takes ~50 us). Don't lose it: wait, then look.
        delayMicroseconds(200);
        if (hp.PINTFLAG.reg & USB_HOST_PINTFLAG_TRCPT0) {
          hp.PINTFLAG.reg = USB_HOST_PINTFLAG_TRCPT0;
          return OK;
        }
        return TIMEOUT;
      }
    }
  }
}

Result in(uint8_t pipe, uint8_t *buf, uint16_t cap, uint16_t *got, uint32_t deadline) {
  volatile UsbHostDescBank &bk = usb_pipe_table[pipe].HostDescBank[0];
  *got = 0;
  while (*got + kPkt <= cap) {
    bk.ADDR.reg = (uint32_t)(buf + *got);
    bk.PCKSIZE.bit.BYTE_COUNT = 0;
    bk.PCKSIZE.bit.MULTI_PACKET_SIZE = kPkt;
    Result r = runPacket(pipe, true, deadline);
    if (r != OK) return r;
    uint16_t n = bk.PCKSIZE.bit.BYTE_COUNT;
    if (n > kPkt) n = kPkt;
    *got += n;
    if (n < kPkt) break;  // short packet / ZLP ends the transfer
  }
  return OK;
}

Result out(uint8_t pipe, const uint8_t *buf, uint16_t len, uint32_t deadline) {
  volatile UsbHostDescBank &bk = usb_pipe_table[pipe].HostDescBank[0];
  uint16_t off = 0;
  while (off < len) {
    uint16_t n = (len - off) < kPkt ? (len - off) : kPkt;
    bk.ADDR.reg = (uint32_t)(buf + off);
    bk.PCKSIZE.bit.MULTI_PACKET_SIZE = 0;
    bk.PCKSIZE.bit.BYTE_COUNT = n;
    Result r = runPacket(pipe, false, deadline);
    if (r != OK) return r;
    off += n;
  }
  return OK;
}

}  // namespace UsbBulk
