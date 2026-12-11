// Tiny printf-style logger on Serial1 (the Type-C port is the USB host).
#pragma once
#include <Arduino.h>
#include "config.h"

#if APP_DEBUG
#define LOG_BEGIN() Serial1.begin(APP_DEBUG_BAUD)
#define LOGF(...)                       \
  do {                                  \
    Serial1.printf("[%7lu] ", millis()); \
    Serial1.printf(__VA_ARGS__);        \
    Serial1.print("\r\n");              \
  } while (0)
#else
#define LOG_BEGIN() \
  do {              \
  } while (0)
#define LOGF(...) \
  do {            \
  } while (0)
#endif
