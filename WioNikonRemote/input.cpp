#include "input.h"

void Input::begin() {
  const struct {
    uint8_t pin;
    Key key;
    bool rep;
  } map[kN] = {{WIO_5S_UP, Key::Up, true},       {WIO_5S_DOWN, Key::Down, true},
               {WIO_5S_LEFT, Key::Left, true},   {WIO_5S_RIGHT, Key::Right, true},
               {WIO_5S_PRESS, Key::Press, false}, {WIO_KEY_A, Key::A, false},
               {WIO_KEY_B, Key::B, false},       {WIO_KEY_C, Key::C, false}};
  for (uint8_t i = 0; i < kN; i++) {
    pinMode(map[i].pin, INPUT_PULLUP);
    b[i] = Btn{map[i].pin, map[i].key, map[i].rep, false, false, 0, 0, 0};
  }
  lastAct = millis();
}

Key Input::poll() {
  const uint32_t now = millis();
  for (uint8_t i = 0; i < kN; i++) {
    Btn &k = b[i];
    bool r = digitalRead(k.pin) == LOW;
    if (r != k.raw) {
      k.raw = r;
      k.changed = now;
    }
    if (k.raw != k.stable && now - k.changed >= 15) {
      k.stable = k.raw;
      if (k.stable) {
        k.downAt = now;
        k.nextRep = now + 380;
        lastAct = now;
        return k.key;
      }
    }
    if (k.stable && k.repeat && (int32_t)(now - k.nextRep) >= 0) {
      // Faster repeat the longer the key is held.
      k.nextRep = now + ((now - k.downAt) > 1500 ? 45 : 95);
      lastAct = now;
      return k.key;
    }
  }
  return Key::None;
}
