// IR protocol encoders/decoders, ported from the Flipper Zero firmware
// (flipperdevices/flipperzero-firmware, lib/infrared/encoder_decoder, GPL-3.0).
#include "ir_protocols.h"
#include <string.h>

namespace {

struct Timing {
  uint32_t pm, ps;    // preamble mark / space
  uint32_t b1m, b1s;  // bit 1 mark / space
  uint32_t b0m, b0s;  // bit 0 mark / space
};

constexpr Timing T_NEC{9000, 4500, 560, 1690, 560, 560};
constexpr Timing T_SAMSUNG{4500, 4500, 550, 1650, 550, 550};
constexpr Timing T_SIRC{2400, 600, 1200, 600, 600, 600};
constexpr Timing T_KASEIKYO{3456, 1728, 432, 1296, 432, 432};
constexpr Timing T_RCA{4000, 4000, 500, 2000, 500, 1000};
constexpr Timing T_PIONEER{8500, 4225, 500, 1500, 500, 500};

constexpr uint32_t RC5_HALF = 888;
constexpr uint32_t RC6_HALF = 444;
constexpr uint32_t RC6_PRE_MARK = 2666;
constexpr uint32_t RC6_PRE_SPACE = 889;

// name, addrBits, cmdBits, freq, repeats, period, gap
const IrProtoInfo INFO[] = {
    {"NEC", 8, 8, 38000, 1, 110000, 0},
    {"NECext", 16, 16, 38000, 1, 110000, 0},
    {"NEC42", 13, 8, 38000, 1, 110000, 0},
    {"NEC42ext", 26, 16, 38000, 1, 110000, 0},
    {"Samsung32", 8, 8, 38000, 1, 0, 46000},
    {"RC6", 8, 8, 36000, 1, 0, 27000},
    {"RC5", 5, 6, 36000, 1, 114000, 0},
    {"RC5X", 5, 7, 36000, 1, 114000, 0},
    {"SIRC", 5, 7, 40000, 3, 45000, 0},
    {"SIRC15", 8, 7, 40000, 3, 45000, 0},
    {"SIRC20", 13, 7, 40000, 3, 45000, 0},
    {"Kaseikyo", 26, 10, 38000, 1, 130000, 0},
    {"RCA", 4, 8, 38000, 1, 0, 8000},
    {"Pioneer", 8, 8, 40000, 2, 0, 26000},
    {"Unknown", 0, 0, 38000, 1, 0, 40000},
};


bool rc5Toggle = false;
bool rc6Toggle = false;

// ---------- encoding helpers ----------

// Pulse-distance / pulse-width encoding, LSB first (Flipper "pdwm").
void encodePdwm(const Timing& t, const uint8_t* data, int bits, std::vector<uint32_t>& out) {
  out.push_back(t.pm);
  out.push_back(t.ps);
  const bool pwm = (t.b1s == t.b0s);
  for (int i = 0; i < bits; ++i) {
    const bool b = (data[i / 8] >> (i % 8)) & 1;
    out.push_back(b ? t.b1m : t.b0m);
    if (pwm && i == bits - 1) break;  // pulse-width: frame ends on the last bit's mark
    out.push_back(b ? t.b1s : t.b0s);
  }
  if (!pwm) out.push_back(t.b1m);  // pulse-distance: stop mark
}

// Builds a mark-first duration list from half-bit levels (true = mark).
class LevelBuilder {
 public:
  explicit LevelBuilder(std::vector<uint32_t>& o) : out(o) {}
  void add(bool mark, uint32_t dur) {
    if (out.empty() && !mark) return;  // leading silence
    const bool lastMark = (out.size() % 2) == 1;
    if (!out.empty() && lastMark == mark)
      out.back() += dur;
    else
      out.push_back(dur);
  }
  void finish() {
    if (!out.empty() && (out.size() % 2) == 0) out.pop_back();  // trailing space
  }

 private:
  std::vector<uint32_t>& out;
};

void encodeRc5(bool rc5x, uint32_t address, uint32_t command, std::vector<uint32_t>& out) {
  // Logical bits in transmit order; RC5 "1" = space then mark.
  bool L[14];
  L[0] = true;
  L[1] = !rc5x;
  L[2] = rc5Toggle;
  for (int i = 0; i < 5; ++i) L[3 + i] = (address >> (4 - i)) & 1;
  for (int i = 0; i < 6; ++i) L[8 + i] = (command >> (5 - i)) & 1;
  rc5Toggle = !rc5Toggle;
  LevelBuilder lb(out);
  for (bool b : L) {
    lb.add(!b, RC5_HALF);
    lb.add(b, RC5_HALF);
  }
  lb.finish();
}

void encodeRc6(uint32_t address, uint32_t command, std::vector<uint32_t>& out) {
  // RC6 mode 0. Logical "1" = mark then space. Toggle bit is double length.
  bool L[21];
  L[0] = true;
  L[1] = L[2] = L[3] = false;
  L[4] = rc6Toggle;
  for (int i = 0; i < 8; ++i) L[5 + i] = (address >> (7 - i)) & 1;
  for (int i = 0; i < 8; ++i) L[13 + i] = (command >> (7 - i)) & 1;
  rc6Toggle = !rc6Toggle;
  LevelBuilder lb(out);
  lb.add(true, RC6_PRE_MARK);
  lb.add(false, RC6_PRE_SPACE);
  for (int i = 0; i < 21; ++i) {
    const uint32_t d = (i == 4) ? RC6_HALF * 2 : RC6_HALF;
    lb.add(L[i], d);
    lb.add(!L[i], d);
  }
  lb.finish();
}

// ---------- decoding helpers ----------

bool near(uint32_t v, uint32_t ref, float tol = 0.25f) {
  return v >= ref * (1.0f - tol) && v <= ref * (1.0f + tol);
}

// Returns number of bits decoded, or -1 if the preamble/shape doesn't match.
int decodePdwm(const uint32_t* t, size_t n, const Timing& tm, uint8_t* data, int maxBits) {
  memset(data, 0, (maxBits + 7) / 8);
  if (n < 4 || !near(t[0], tm.pm) || !near(t[1], tm.ps)) return -1;
  int bits = 0;
  size_t i = 2;
  if (tm.b1s != tm.b0s) {
    // Pulse distance: equal marks, the space carries the bit, then a stop mark.
    const uint32_t thr = (tm.b1s + tm.b0s) / 2;
    const uint32_t maxSpace = tm.b1s + tm.b1s / 2;
    while (i + 1 < n && bits < maxBits) {
      const uint32_t m = t[i], s = t[i + 1];
      if (!near(m, tm.b0m, 0.6f)) return -1;
      if (s > maxSpace) break;  // end of frame
      if (s < tm.b0s / 2) return -1;
      if (s > thr) data[bits / 8] |= 1 << (bits % 8);
      ++bits;
      i += 2;
    }
    if (i >= n || !near(t[i], tm.b0m, 0.6f)) return -1;
  } else {
    // Pulse width: the mark carries the bit, fixed spaces.
    const uint32_t thr = (tm.b1m + tm.b0m) / 2;
    while (i < n && bits < maxBits) {
      const uint32_t m = t[i];
      if (m < tm.b0m / 2 || m > tm.b1m + tm.b1m / 2) return -1;
      if (m > thr) data[bits / 8] |= 1 << (bits % 8);
      ++bits;
      if (++i >= n) break;
      if (t[i] > tm.b0s * 3) break;  // end of frame
      ++i;
    }
  }
  return bits;
}

// Expands durations into half-bit units of `unit` us. Index parity gives the
// level: even timing index = mark.
bool expandUnits(const uint32_t* t, size_t n, size_t start, uint32_t unit, size_t want,
                 std::vector<uint8_t>& lv) {
  for (size_t i = start; i < n && lv.size() < want; ++i) {
    const bool mark = (i % 2) == 0;
    const uint32_t d = t[i];
    if (!mark && d > unit * 5) break;  // end of frame
    const uint32_t k = (d + unit / 2) / unit;
    if (k < 1 || k > 4) return false;
    // Each unit must be reasonably close to a multiple of the base unit.
    if (!near(d, k * unit, k == 1 ? 0.45f : 0.3f)) return false;
    for (uint32_t j = 0; j < k; ++j) lv.push_back(mark);
  }
  // The last space disappears into the silence after the frame.
  while (lv.size() < want && want - lv.size() <= 2) lv.push_back(0);
  if (lv.size() > want) lv.resize(want);
  return lv.size() == want;
}

bool decodeRc5(const uint32_t* t, size_t n, IrProto& p, uint32_t& a, uint32_t& c) {
  if (n < 7) return false;
  std::vector<uint8_t> lv;
  lv.push_back(0);  // the first start bit's leading space is part of the idle line
  if (!expandUnits(t, n, 0, RC5_HALF, 28, lv)) return false;
  bool L[14];
  for (int j = 0; j < 14; ++j) {
    const bool h1 = lv[2 * j], h2 = lv[2 * j + 1];
    if (h1 == h2) return false;
    L[j] = h2;  // space->mark = 1
  }
  if (!L[0]) return false;
  a = 0;
  c = 0;
  for (int i = 0; i < 5; ++i) a = (a << 1) | L[3 + i];
  for (int i = 0; i < 6; ++i) c = (c << 1) | L[8 + i];
  p = L[1] ? IrProto::RC5 : IrProto::RC5X;
  return true;
}

bool decodeRc6(const uint32_t* t, size_t n, IrProto& p, uint32_t& a, uint32_t& c) {
  if (n < 10 || !near(t[0], RC6_PRE_MARK) || !near(t[1], RC6_PRE_SPACE)) return false;
  std::vector<uint8_t> lv;
  if (!expandUnits(t, n, 2, RC6_HALF, 44, lv)) return false;
  bool L[21];
  for (int k = 0; k < 21; ++k) {
    size_t u1, u2;
    if (k < 4) {
      u1 = 2 * k;
      u2 = u1 + 1;
    } else if (k == 4) {
      if (lv[8] != lv[9] || lv[10] != lv[11]) return false;
      u1 = 8;
      u2 = 10;
    } else {
      u1 = 12 + 2 * (k - 5);
      u2 = u1 + 1;
    }
    if (lv[u1] == lv[u2]) return false;
    L[k] = lv[u1];  // mark->space = 1
  }
  if (!L[0] || L[1] || L[2] || L[3]) return false;  // start bit, mode 0
  a = 0;
  c = 0;
  for (int i = 0; i < 8; ++i) a = (a << 1) | L[5 + i];
  for (int i = 0; i < 8; ++i) c = (c << 1) | L[13 + i];
  p = IrProto::RC6;
  return true;
}

}  // namespace

const IrProtoInfo& irProtoInfo(IrProto p) {
  const size_t i = static_cast<size_t>(p);
  return INFO[i < sizeof(INFO) / sizeof(INFO[0]) ? i : static_cast<size_t>(IrProto::Unknown)];
}

IrProto irProtoFromName(const char* name) {
  for (size_t i = 0; i < static_cast<size_t>(IrProto::Unknown); ++i)
    if (strcasecmp(name, INFO[i].name) == 0) return static_cast<IrProto>(i);
  return IrProto::Unknown;
}

bool irEncode(IrProto p, uint32_t address, uint32_t command, std::vector<uint32_t>& out) {
  out.clear();
  uint8_t d[8] = {0};
  switch (p) {
    case IrProto::NEC: {
      d[0] = address;
      d[1] = ~address;
      d[2] = command;
      d[3] = ~command;
      encodePdwm(T_NEC, d, 32, out);
      return true;
    }
    case IrProto::NECext: {
      d[0] = address;
      d[1] = address >> 8;
      d[2] = command;
      d[3] = command >> 8;
      encodePdwm(T_NEC, d, 32, out);
      return true;
    }
    case IrProto::NEC42:
    case IrProto::NEC42ext: {
      uint64_t v;
      if (p == IrProto::NEC42) {
        v = (uint64_t)(address & 0x1FFF) | ((uint64_t)(~address & 0x1FFF) << 13) |
            ((uint64_t)(command & 0xFF) << 26) | ((uint64_t)(~command & 0xFF) << 34);
      } else {
        v = (uint64_t)(address & 0x3FFFFFF) | ((uint64_t)(command & 0xFFFF) << 26);
      }
      for (int i = 0; i < 6; ++i) d[i] = v >> (8 * i);
      encodePdwm(T_NEC, d, 42, out);
      return true;
    }
    case IrProto::Samsung32: {
      d[0] = address;
      d[1] = address;
      d[2] = command;
      d[3] = ~command;
      encodePdwm(T_SAMSUNG, d, 32, out);
      return true;
    }
    case IrProto::SIRC:
    case IrProto::SIRC15:
    case IrProto::SIRC20: {
      uint32_t v = command & 0x7F;
      int bits;
      if (p == IrProto::SIRC) {
        v |= (address & 0x1F) << 7;
        bits = 12;
      } else if (p == IrProto::SIRC15) {
        v |= (address & 0xFF) << 7;
        bits = 15;
      } else {
        v |= (address & 0x1FFF) << 7;
        bits = 20;
      }
      for (int i = 0; i < 3; ++i) d[i] = v >> (8 * i);
      encodePdwm(T_SIRC, d, bits, out);
      return true;
    }
    case IrProto::Kaseikyo: {
      const uint8_t id = (address >> 24) & 3;
      const uint16_t vendor = (address >> 8) & 0xFFFF;
      const uint8_t genre1 = (address >> 4) & 0xF;
      const uint8_t genre2 = address & 0xF;
      d[0] = vendor & 0xFF;
      d[1] = vendor >> 8;
      uint8_t vp = d[0] ^ d[1];
      vp = (vp & 0xF) ^ (vp >> 4);
      d[2] = (vp & 0xF) | (genre1 << 4);
      d[3] = (genre2 & 0xF) | ((command & 0xF) << 4);
      d[4] = (id << 6) | ((command >> 4) & 0x3F);
      d[5] = d[2] ^ d[3] ^ d[4];
      encodePdwm(T_KASEIKYO, d, 48, out);
      return true;
    }
    case IrProto::RCA: {
      uint32_t v = (address & 0xF) | ((command & 0xFF) << 4) | ((~address & 0xF) << 12) |
                   ((~command & 0xFF) << 16);
      for (int i = 0; i < 3; ++i) d[i] = v >> (8 * i);
      encodePdwm(T_RCA, d, 24, out);
      return true;
    }
    case IrProto::Pioneer: {
      d[0] = address;
      d[1] = ~address;
      d[2] = command;
      d[3] = ~command;
      // Flipper sends 33 bits where the last "0" bit's mark acts as the stop mark,
      // which is the same as 32 bits plus a stop mark.
      encodePdwm(T_PIONEER, d, 32, out);
      return true;
    }
    case IrProto::RC5:
    case IrProto::RC5X:
      encodeRc5(p == IrProto::RC5X, address, command, out);
      return true;
    case IrProto::RC6:
      encodeRc6(address, command, out);
      return true;
    default:
      return false;
  }
}

bool irDecode(const uint32_t* t, size_t n, IrProto& p, uint32_t& a, uint32_t& c) {
  uint8_t d[8];
  int bits;

  // NEC family (also catches NECext / NEC42 / NEC42ext)
  bits = decodePdwm(t, n, T_NEC, d, 42);
  if (bits == 32) {
    const bool inverses = d[0] == (uint8_t)~d[1] && d[2] == (uint8_t)~d[3];
    // Pioneer is NEC-shaped with a slightly shorter header (8500/4225 vs 9000/4500).
    if (inverses && t[0] < (T_NEC.pm + T_PIONEER.pm) / 2 + 80) {
      p = IrProto::Pioneer;
      a = d[0];
      c = d[2];
      return true;
    }
    if (inverses) {
      p = IrProto::NEC;
      a = d[0];
      c = d[2];
    } else {
      p = IrProto::NECext;
      a = d[0] | (d[1] << 8);
      c = d[2] | (d[3] << 8);
    }
    return true;
  }
  if (bits == 42) {
    uint64_t v = 0;
    for (int i = 0; i < 6; ++i) v |= (uint64_t)d[i] << (8 * i);
    const uint32_t addr = v & 0x1FFF, addrInv = (v >> 13) & 0x1FFF;
    const uint32_t cmd = (v >> 26) & 0xFF, cmdInv = (v >> 34) & 0xFF;
    if (addr == (~addrInv & 0x1FFF) && cmd == (~cmdInv & 0xFF)) {
      p = IrProto::NEC42;
      a = addr;
      c = cmd;
    } else {
      p = IrProto::NEC42ext;
      a = addr | (addrInv << 13);
      c = cmd | (cmdInv << 8);
    }
    return true;
  }

  bits = decodePdwm(t, n, T_SAMSUNG, d, 32);
  if (bits == 32 && d[0] == d[1] && d[2] == (uint8_t)~d[3]) {
    p = IrProto::Samsung32;
    a = d[0];
    c = d[2];
    return true;
  }

  bits = decodePdwm(t, n, T_RCA, d, 24);
  if (bits == 24) {
    const uint32_t v = d[0] | (d[1] << 8) | (d[2] << 16);
    const uint8_t addr = v & 0xF, cmd = (v >> 4) & 0xFF;
    const uint8_t addrInv = (v >> 12) & 0xF, cmdInv = (v >> 16) & 0xFF;
    if (addr == (~addrInv & 0xF) && cmd == (uint8_t)~cmdInv) {
      p = IrProto::RCA;
      a = addr;
      c = cmd;
      return true;
    }
  }

  bits = decodePdwm(t, n, T_KASEIKYO, d, 48);
  if (bits == 48) {
    uint8_t vp = d[0] ^ d[1];
    vp = (vp & 0xF) ^ (vp >> 4);
    if ((d[2] & 0xF) == vp && d[5] == (uint8_t)(d[2] ^ d[3] ^ d[4])) {
      const uint16_t vendor = d[0] | (d[1] << 8);
      p = IrProto::Kaseikyo;
      c = (d[3] >> 4) | ((d[4] & 0x3F) << 4);
      a = ((uint32_t)(d[4] >> 6) << 24) | ((uint32_t)vendor << 8) | ((d[2] >> 4) << 4) |
          (d[3] & 0xF);
      return true;
    }
  }

  // RC6 before SIRC: their preambles are close once a receiver distorts them.
  if (decodeRc6(t, n, p, a, c)) return true;

  bits = decodePdwm(t, n, T_SIRC, d, 20);
  if (bits == 12 || bits == 15 || bits == 20) {
    const uint32_t v = d[0] | (d[1] << 8) | (d[2] << 16);
    c = v & 0x7F;
    if (bits == 12) {
      p = IrProto::SIRC;
      a = (v >> 7) & 0x1F;
    } else if (bits == 15) {
      p = IrProto::SIRC15;
      a = (v >> 7) & 0xFF;
    } else {
      p = IrProto::SIRC20;
      a = (v >> 7) & 0x1FFF;
    }
    return true;
  }

  if (decodeRc5(t, n, p, a, c)) return true;
  return false;
}
