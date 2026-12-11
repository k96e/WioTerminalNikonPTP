// Bulk pipes for the SAMD51 USB host, driven directly through the pipe
// registers instead of USB_Host_Library_SAMD's inTransfer/outTransfer.
//
// Why: the library re-allocates the pipe on every transfer with
// PCFG.BK = 1, i.e. *dual bank*, but only fills in the bank-0 descriptor
// (bank 1 is zeroed: buffer address 0, 8-byte packets). During a
// multi-packet IN the controller goes straight on into bank 1 before the
// software can freeze the pipe, and that packet is lost. Single-packet
// replies (OpenSession's response) work, the first multi-packet data phase
// (GetDeviceInfo) never completes. It also counts NAKs from a sticky status
// bit, so it gives up after ~10 ms of NAK and re-issues the transfer.
//
// Here each pipe is set up once per enumeration, single bank, and the
// hardware retries NAKs by itself until our own deadline. The data toggle
// stays in the pipe register across transfers. Pattern follows TinyUSB's
// hcd_samd.c (one packet per hardware transfer, software advances).
#pragma once
#include <Arduino.h>

namespace UsbBulk {

enum Result : uint8_t {
  OK = 0,
  TIMEOUT,     // device kept NAKing until the deadline
  STALL,       // endpoint halted: needs CLEAR_FEATURE(ENDPOINT_HALT)
  PIPE_ERROR,  // repeated bus errors (CRC / timeout / PID), pipe frozen
  NO_DEVICE,   // VBUS / device gone
};

const char *name(Result r);

// Configures `pipe` (1..7) for bulk transfers to endpoint `epNum` of the
// device at `devAddr`. Data toggle starts at DATA0.
void open(uint8_t pipe, uint8_t devAddr, uint8_t epNum, bool in);
void close(uint8_t pipe);
// Back to DATA0 (after CLEAR_FEATURE(ENDPOINT_HALT) or a class reset).
void resetToggle(uint8_t pipe);

// One USB IN transfer: packets are written to `buf` until a short packet
// (including a zero-length one) or `cap` bytes. `cap` must be a multiple
// of 64 (the DMA always writes whole packets). On TIMEOUT `*got` may hold
// bytes that did arrive; they are valid and in order.
Result in(uint8_t pipe, uint8_t *buf, uint16_t cap, uint16_t *got, uint32_t deadline);

// One USB OUT transfer of `len` bytes, split into 64-byte packets. No
// zero-length packet is appended. `buf` must be in RAM.
Result out(uint8_t pipe, const uint8_t *buf, uint16_t len, uint32_t deadline);

// Diagnostics: bus-error events seen (cleared on read).
uint32_t takeErrorCount();

}  // namespace UsbBulk
