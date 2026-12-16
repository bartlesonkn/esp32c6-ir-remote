// Two-button input: Up (press = next, hold = auto-scroll) and
// Select (short press = OK, long press = Back).
#pragma once
#include <Arduino.h>

enum class BtnEvent : uint8_t { None, Next, Select, Back };

class Buttons {
 public:
  void begin(uint8_t upPin, uint8_t selectPin);
  BtnEvent poll();               // call often from loop()
  bool anyDown() const;          // raw debounced state
  void swallowUntilReleased();   // ignore the current press (e.g. it woke the screen)
  uint32_t lastActivity() const { return lastActivity_; }
  bool upDown() const { return up_.down; }
  bool selectDown() const { return sel_.down; }
  // True once a button has read "pressed" for BTN_STUCK_MS; cleared on release.
  bool upStuck() const { return up_.stuck; }
  bool selectStuck() const { return sel_.stuck; }
  void touch() { lastActivity_ = millis(); }  // count as user activity

 private:
  struct Btn {
    uint8_t pin = 0;
    bool down = false;       // debounced
    bool raw = false;
    uint32_t rawChangedAt = 0;
    uint32_t downAt = 0;
    uint32_t lastRepeat = 0;
    bool longFired = false;
    bool swallow = false;
    bool stuck = false;       // held low too long or toggling by itself
    bool noisy = false;       // stuck because it toggled by itself
    uint32_t burstStart = 0;  // for spotting a noisy (floating) pin
    uint8_t burstCount = 0;
  };
  bool update(Btn& b, uint32_t now);  // returns true on a debounced change
  Btn up_, sel_;
  uint32_t lastActivity_ = 0;
};
