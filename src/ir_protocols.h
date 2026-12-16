// IR protocol encoders/decoders.
// Timings, bit layouts and address/command conventions are ported from the
// Flipper Zero firmware (lib/infrared/encoder_decoder, GPL-3.0) so that
// "type: parsed" signals in Flipper .ir files transmit exactly as on a Flipper.
#pragma once
#include <Arduino.h>
#include <vector>

enum class IrProto : uint8_t {
  NEC, NECext, NEC42, NEC42ext, Samsung32, RC6, RC5, RC5X,
  SIRC, SIRC15, SIRC20, Kaseikyo, RCA, Pioneer, Unknown
};

struct IrProtoInfo {
  const char* name;
  uint8_t addressBits;
  uint8_t commandBits;
  uint32_t frequency;
  uint8_t minRepeats;   // how many frames are sent for one button press
  uint32_t framePeriodUs; // start-to-start time between repeated frames (0 = use gap)
  uint32_t gapUs;         // silence after the last frame
};

const IrProtoInfo& irProtoInfo(IrProto p);
IrProto irProtoFromName(const char* name);   // Unknown if not supported

// One frame as alternating mark/space durations in microseconds, starting
// with a mark and ending with a mark.
bool irEncode(IrProto p, uint32_t address, uint32_t command, std::vector<uint32_t>& out);

// Try to recognise a captured raw signal (mark first). Returns true and fills
// proto/address/command on success.
bool irDecode(const uint32_t* timings, size_t count, IrProto& proto, uint32_t& address,
              uint32_t& command);
