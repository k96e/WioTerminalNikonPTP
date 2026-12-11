// Debounced Wio Terminal keys with auto-repeat on the 5-way switch.
#pragma once
#include <Arduino.h>

enum class Key : uint8_t { None, Up, Down, Left, Right, Press, A, B, C };

class Input {
 public:
  void begin();
  // Returns the next key event (press or auto-repeat), Key::None if idle.
  Key poll();
  uint32_t lastActivity() const { return lastAct; }

 private:
  struct Btn {
    uint8_t pin;
    Key key;
    bool repeat;
    bool stable;      // debounced state, true = pressed
    bool raw;
    uint32_t changed; // last raw change
    uint32_t downAt;
    uint32_t nextRep;
  };
  static const uint8_t kN = 8;
  Btn b[kN];
  uint32_t lastAct = 0;
};
