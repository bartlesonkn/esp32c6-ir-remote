// IR transmitter (RMT peripheral with hardware carrier) and receiver
// (GPIO edge interrupts) for the ESP32-C6.
#pragma once
#include <Arduino.h>
#include <vector>

namespace irhw {

void begin();

// Send one burst of alternating mark/space durations (us), mark first.
// Blocks until the burst has been sent.
void sendRaw(const uint32_t* timings, size_t count, uint32_t frequency, float duty);

// Receiver: listening is on by default; transmit pauses it automatically.
void startListening();
void stopListening();
// Returns true once a complete capture is ready (ended by IR_RX_END_US of silence).
bool captureReady();
// Copies the capture out and re-arms the receiver.
void takeCapture(std::vector<uint32_t>& out);
// Discards anything captured so far.
void clearCapture();

}  // namespace irhw
