#include "buttons.h"

#include "config.h"

void Buttons::begin(uint8_t upPin, uint8_t selectPin) {
  up_.pin = upPin;
  sel_.pin = selectPin;
  pinMode(upPin, INPUT_PULLUP);
  pinMode(selectPin, INPUT_PULLUP);
  delay(5);  // let the pull-ups charge the lines before the first read
  lastActivity_ = millis();
  // If a button is already held (e.g. it woke us from sleep), ignore that press.
  const uint32_t now = millis();
  for (Btn* b : {&up_, &sel_}) {
    b->raw = b->down = digitalRead(b->pin) == LOW;
    b->rawChangedAt = now;
    b->swallow = b->down;
  }
}

bool Buttons::update(Btn& b, uint32_t now) {
  const bool raw = digitalRead(b.pin) == LOW;
  if (raw != b.raw) {
    b.raw = raw;
    b.rawChangedAt = now;
  }
  if (b.raw != b.down && now - b.rawChangedAt >= BTN_DEBOUNCE_MS) {
    b.down = b.raw;
    Serial.printf("[btn] GPIO%u %s\n", b.pin, b.down ? "pressed" : "released");
    if (!b.down && b.stuck && !b.noisy) {
      b.stuck = false;
      Serial.printf("[btn] GPIO%u works again\n", b.pin);
    }
    if (b.down) {
      // More presses per second than a thumb can do: the line is noisy/floating.
      if (now - b.burstStart > 1000) {
        b.burstStart = now;
        b.burstCount = 0;
      }
      if (++b.burstCount > 10 && !b.stuck) {
        b.stuck = true;
        b.noisy = true;
        b.swallow = true;
        Serial.printf("[btn] GPIO%u is toggling by itself, ignoring it. Check the wiring.\n", b.pin);
      }
    }
    if (!b.stuck) lastActivity_ = now;
    return true;
  }
  // A noisy pin counts as fixed after 3 s with no presses.
  if (b.noisy && !b.down && now - b.rawChangedAt > 3000) {
    b.stuck = false;
    b.noisy = false;
    b.burstCount = 0;
    Serial.printf("[btn] GPIO%u is quiet again\n", b.pin);
  }
  // Held far longer than any real press: probably wiring holding the pin low.
  if (b.down && !b.stuck && now - b.rawChangedAt >= BTN_STUCK_MS) {
    b.stuck = true;
    b.swallow = true;
    Serial.printf("[btn] GPIO%u reads pressed for %u ms, ignoring it until released. Check the wiring.\n",
                  b.pin, (unsigned)BTN_STUCK_MS);
  }
  return false;
}

bool Buttons::anyDown() const { return (up_.down && !up_.stuck) || (sel_.down && !sel_.stuck); }

void Buttons::swallowUntilReleased() {
  if (up_.down) up_.swallow = true;
  if (sel_.down) sel_.swallow = true;
}

BtnEvent Buttons::poll() {
  const uint32_t now = millis();
  BtnEvent ev = BtnEvent::None;

  // Up / Next: fires on press, auto-repeats while held.
  if (update(up_, now)) {
    if (up_.down) {
      up_.downAt = now;
      up_.lastRepeat = now;
      if (!up_.swallow && !up_.stuck) ev = BtnEvent::Next;
    } else {
      up_.swallow = false;
    }
  } else if (up_.down && !up_.swallow && !up_.stuck && now - up_.downAt >= REPEAT_DELAY_MS &&
             now - up_.lastRepeat >= REPEAT_RATE_MS) {
    up_.lastRepeat = now;
    lastActivity_ = now;
    ev = BtnEvent::Next;
  }
  if (ev != BtnEvent::None) return ev;

  // Select: short press on release, long press fires while held.
  if (update(sel_, now)) {
    if (sel_.down) {
      sel_.downAt = now;
      sel_.longFired = false;
    } else {
      if (!sel_.swallow && !sel_.stuck && !sel_.longFired) ev = BtnEvent::Select;
      sel_.swallow = false;
    }
  } else if (sel_.down && !sel_.swallow && !sel_.stuck && !sel_.longFired && now - sel_.downAt >= LONG_PRESS_MS) {
    sel_.longFired = true;
    lastActivity_ = now;
    ev = BtnEvent::Back;
  }
  return ev;
}
