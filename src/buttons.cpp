#include "buttons.h"

#include "config.h"

static constexpr uint32_t DEBOUNCE_MS = 25;

void Buttons::begin(uint8_t upPin, uint8_t selectPin) {
  up_.pin = upPin;
  sel_.pin = selectPin;
  pinMode(upPin, INPUT_PULLUP);
  pinMode(selectPin, INPUT_PULLUP);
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
  if (b.raw != b.down && now - b.rawChangedAt >= DEBOUNCE_MS) {
    b.down = b.raw;
    lastActivity_ = now;
    return true;
  }
  return false;
}

bool Buttons::anyDown() const { return up_.down || sel_.down; }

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
      if (!up_.swallow) ev = BtnEvent::Next;
    } else {
      up_.swallow = false;
    }
  } else if (up_.down && !up_.swallow && now - up_.downAt >= REPEAT_DELAY_MS &&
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
      if (!sel_.swallow && !sel_.longFired) ev = BtnEvent::Select;
      sel_.swallow = false;
    }
  } else if (sel_.down && !sel_.swallow && !sel_.longFired && now - sel_.downAt >= LONG_PRESS_MS) {
    sel_.longFired = true;
    lastActivity_ = now;
    ev = BtnEvent::Back;
  }
  return ev;
}
