#include "ir_hw.h"

#include <esp_timer.h>
#include <hal/gpio_ll.h>
#include <soc/gpio_struct.h>

#include "config.h"

namespace irhw {
namespace {

constexpr uint32_t RMT_TICK_HZ = 1000000;  // 1 tick = 1 us
constexpr uint32_t RMT_MAX_TICKS = 32767;

volatile uint32_t rxBuf[IR_MAX_TIMINGS];
volatile uint16_t rxCount = 0;
volatile int64_t rxLastEdge = 0;
volatile bool rxActive = false;
volatile bool rxReady = false;
volatile bool rxListening = false;

void ARDUINO_ISR_ATTR onRxEdge() {
  if (!rxListening || rxReady) return;
  const int64_t now = esp_timer_get_time();
  const bool level = gpio_ll_get_level(&GPIO, PIN_IR_RX);  // receiver output: LOW = carrier seen
  if (!rxActive) {
    if (!level) {  // first falling edge starts a capture
      rxActive = true;
      rxCount = 0;
      rxLastEdge = now;
    }
    return;
  }
  const uint32_t d = (uint32_t)(now - rxLastEdge);
  rxLastEdge = now;
  const uint16_t n = rxCount;
  if (n < IR_MAX_TIMINGS) {
    rxBuf[n] = d;
    rxCount = n + 1;
  } else {
    rxReady = true;
  }
}

}  // namespace

void begin() {
  pinMode(PIN_IR_RX, INPUT_PULLUP);
  attachInterrupt(PIN_IR_RX, onRxEdge, CHANGE);

  if (!rmtInit(PIN_IR_TX, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, RMT_TICK_HZ)) {
    Serial.println("[ir] RMT init failed");
  }
  rmtSetEOT(PIN_IR_TX, IR_TX_INVERTED ? 1 : 0);
  startListening();
}

void startListening() {
  clearCapture();
  rxListening = true;
}

void stopListening() {
  rxListening = false;
  clearCapture();
}

void clearCapture() {
  noInterrupts();
  rxActive = false;
  rxReady = false;
  rxCount = 0;
  interrupts();
}

bool captureReady() {
  if (rxReady) return true;
  if (!rxActive) return false;
  noInterrupts();
  const int64_t last = rxLastEdge;
  interrupts();
  if (esp_timer_get_time() - last < IR_RX_END_US) return false;
  if (rxCount < IR_MIN_TIMINGS) {  // a glitch, not a remote
    clearCapture();
    return false;
  }
  rxReady = true;
  return true;
}

void takeCapture(std::vector<uint32_t>& out) {
  out.clear();
  const uint16_t n = rxCount;
  out.reserve(n);
  for (uint16_t i = 0; i < n; ++i) out.push_back(static_cast<uint32_t>(rxBuf[i]));
  // A capture must end on a mark (odd count).
  if (!out.empty() && out.size() % 2 == 0) out.pop_back();
  clearCapture();
}

void sendRaw(const uint32_t* timings, size_t count, uint32_t frequency, float duty) {
  if (count == 0) return;
  const bool wasListening = rxListening;
  rxListening = false;  // don't record our own transmission

  const bool inv = IR_TX_INVERTED;
  if (frequency > 0) {
    if (duty <= 0.0f || duty >= 1.0f) duty = 0.33f;
    rmtSetCarrier(PIN_IR_TX, true, !inv, frequency, duty);
  } else {
    rmtSetCarrier(PIN_IR_TX, false, !inv, 38000, 0.33f);
  }

  // Split durations longer than one RMT field, then pack two per symbol.
  std::vector<rmt_data_t> sym;
  sym.reserve(count / 2 + 8);
  rmt_data_t cur{};
  bool half = false;
  auto put = [&](bool mark, uint32_t ticks) {
    const uint32_t lvl = (mark != inv) ? 1 : 0;
    if (!half) {
      cur.val = 0;
      cur.duration0 = ticks;
      cur.level0 = lvl;
      half = true;
    } else {
      cur.duration1 = ticks;
      cur.level1 = lvl;
      sym.push_back(cur);
      half = false;
    }
  };
  for (size_t i = 0; i < count; ++i) {
    const bool mark = (i % 2) == 0;
    uint32_t d = timings[i];
    if (d == 0) d = 1;
    while (d > 0) {
      const uint32_t part = d > RMT_MAX_TICKS ? RMT_MAX_TICKS : d;
      put(mark, part);
      d -= part;
    }
  }
  if (half) put(false, 1);  // pad with a 1 us idle

  rmtWrite(PIN_IR_TX, sym.data(), sym.size(), RMT_WAIT_FOR_EVER);

  // Let the receiver settle, then drop anything it picked up from our LED.
  delay(5);
  clearCapture();
  rxListening = wasListening;
}

}  // namespace irhw
