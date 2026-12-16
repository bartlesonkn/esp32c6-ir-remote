#include "battery.h"

#include "config.h"

namespace battery {
namespace {

float smoothed = -1.0f;
uint32_t lastSample = 0;

// Typical single-cell LiPo resting voltage curve.
const float CURVE_V[] = {3.30f, 3.61f, 3.69f, 3.73f, 3.77f, 3.80f, 3.84f,
                         3.87f, 3.95f, 4.02f, 4.11f, 4.20f};
const int CURVE_P[] = {0, 5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};

float sample() {
  uint32_t mv = 0;
  for (int i = 0; i < 16; ++i) mv += analogReadMilliVolts(PIN_BATTERY);
  return (mv / 16.0f) / 1000.0f * BATTERY_DIVIDER * BATTERY_CAL;
}

}  // namespace

void begin() {
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_BATTERY, ADC_11db);
  smoothed = sample();
  lastSample = millis();
}

void update() {
  if (millis() - lastSample < 2000) return;
  lastSample = millis();
  const float v = sample();
  smoothed = (smoothed < 0) ? v : smoothed * 0.8f + v * 0.2f;
}

float volts() { return smoothed < BATTERY_NONE_V ? 0.0f : smoothed; }

int percent() {
  const float v = volts();
  if (v <= 0) return -1;
  const int n = sizeof(CURVE_V) / sizeof(CURVE_V[0]);
  if (v <= CURVE_V[0]) return 0;
  if (v >= CURVE_V[n - 1]) return 100;
  for (int i = 1; i < n; ++i) {
    if (v <= CURVE_V[i]) {
      const float f = (v - CURVE_V[i - 1]) / (CURVE_V[i] - CURVE_V[i - 1]);
      return CURVE_P[i - 1] + (int)(f * (CURVE_P[i] - CURVE_P[i - 1]) + 0.5f);
    }
  }
  return 100;
}

}  // namespace battery
