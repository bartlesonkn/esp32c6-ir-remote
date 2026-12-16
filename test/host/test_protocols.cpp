// Host-side round-trip test for the IR protocol encoders/decoders.
// Build & run:  g++ -std=c++17 -Itest/host -Isrc test/host/test_protocols.cpp src/ir_protocols.cpp -o /tmp/irtest && /tmp/irtest
#include <cstdio>
#include <random>
#include <vector>
#include "ir_protocols.h"

int main() {
  std::mt19937 rng(1);
  int fails = 0, runs = 0;
  for (int pi = 0; pi < (int)IrProto::Unknown; ++pi) {
    IrProto p = (IrProto)pi;
    const IrProtoInfo& info = irProtoInfo(p);
    for (int k = 0; k < 300; ++k) {
      uint32_t amask = info.addressBits >= 32 ? 0xFFFFFFFF : (1u << info.addressBits) - 1;
      uint32_t cmask = (1u << info.commandBits) - 1;
      if (p == IrProto::RC5X) cmask = 0x3F;  // Flipper's RC5X command field is 6 bits
      uint32_t a = rng() & amask, c = rng() & cmask;
      if (p == IrProto::NECext) {  // avoid values that look like plain NEC
        if ((uint8_t)a == (uint8_t)~(a >> 8) && (uint8_t)c == (uint8_t)~(c >> 8)) continue;
      }
      if (p == IrProto::NEC42ext) {
        if ((a & 0x1FFF) == (~(a >> 13) & 0x1FFF) && (c & 0xFF) == (~(c >> 8) & 0xFF)) continue;
      }
      std::vector<uint32_t> t;
      if (!irEncode(p, a, c, t)) { printf("encode failed %s\n", info.name); fails++; continue; }
      // Simulate a real receiver: marks stretched, spaces shortened, jitter.
      std::uniform_int_distribution<int> jit(-60, 60);
      for (size_t i = 0; i < t.size(); ++i) {
        int d = (int)t[i] + jit(rng) + ((i % 2 == 0) ? 80 : -80);
        t[i] = d < 50 ? 50 : d;
      }
      IrProto dp; uint32_t da, dc;
      runs++;
      if (!irDecode(t.data(), t.size(), dp, da, dc) || dp != p || da != a || dc != c) {
        fails++;
        if (fails < 20)
          printf("FAIL %s a=%X c=%X -> %s a=%X c=%X\n", info.name, a, c,
                 irProtoInfo(dp).name, da, dc);
      }
    }
  }
  // Known-good NEC frame: address 0x04, command 0x08
  std::vector<uint32_t> t;
  irEncode(IrProto::NEC, 0x04, 0x08, t);
  printf("NEC 04/08: %zu timings, first %u %u %u %u, last %u\n", t.size(), t[0], t[1], t[2], t[3], t.back());
  printf("%d/%d round trips failed\n", fails, runs);
  return fails ? 1 : 0;
}
