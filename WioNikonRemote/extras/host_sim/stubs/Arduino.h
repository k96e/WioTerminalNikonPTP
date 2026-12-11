// Minimal Arduino API for running the sketch on a PC (host simulation).
#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdarg>
#include <string>
#include <algorithm>

typedef bool boolean;
#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2

// Wio Terminal pins used by the sketch (values from variant.h).
#define WIO_KEY_A 28
#define WIO_KEY_B 29
#define WIO_KEY_C 30
#define WIO_5S_UP 31
#define WIO_5S_LEFT 32
#define WIO_5S_RIGHT 33
#define WIO_5S_DOWN 34
#define WIO_5S_PRESS 35
#define PIN_USB_HOST_ENABLE 44
#define OUTPUT_CTR_5V 91

uint32_t millis();
void delay(uint32_t ms);
void pinMode(uint8_t pin, uint8_t mode);
int digitalRead(uint8_t pin);
void digitalWrite(uint8_t pin, uint8_t v);

using std::min;
using std::max;

class String {
 public:
  String() {}
  String(const char *s) : s_(s ? s : "") {}
  String(int v) : s_(std::to_string(v)) {}
  String(long v) : s_(std::to_string(v)) {}
  String operator+(const char *o) const { return String((s_ + o).c_str()); }
  String operator+(const String &o) const { return String((s_ + o.s_).c_str()); }
  const char *c_str() const { return s_.c_str(); }
  unsigned length() const { return (unsigned)s_.size(); }

 private:
  std::string s_;
};

struct SimSerial {
  void begin(unsigned long) {}
  size_t printf(const char *fmt, ...);
  size_t print(const char *s);
};
extern SimSerial Serial1;
