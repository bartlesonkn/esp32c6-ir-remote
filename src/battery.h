// LiPo voltage via a 1:1 divider on an ADC pin.
#pragma once
#include <Arduino.h>

namespace battery {
void begin();
void update();          // call from loop(); samples every couple of seconds
float volts();          // battery voltage (0 if no battery detected)
int percent();          // 0-100, or -1 if no battery
}  // namespace battery
