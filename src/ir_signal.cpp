#include "ir_signal.h"

#include <LittleFS.h>

#include "config.h"
#include "ir_hw.h"

namespace {

constexpr uint32_t MIN_SIGNAL_GAP_MS = 40;

uint32_t parseHexBytes(const String& v) {
  // "07 00 00 00" -> little endian 0x00000007
  uint32_t out = 0;
  int shift = 0;
  int i = 0;
  const int n = v.length();
  while (i < n && shift < 32) {
    while (i < n && v[i] == ' ') ++i;
    if (i >= n) break;
    const uint32_t b = strtoul(v.c_str() + i, nullptr, 16) & 0xFF;
    out |= b << shift;
    shift += 8;
    while (i < n && v[i] != ' ') ++i;
  }
  return out;
}

void parseTimings(const String& v, std::vector<uint32_t>& out) {
  out.clear();
  const char* p = v.c_str();
  while (*p && out.size() < IR_MAX_TIMINGS) {
    while (*p == ' ') ++p;
    if (!*p) break;
    char* end;
    const unsigned long t = strtoul(p, &end, 10);
    if (end == p) break;
    out.push_back(t);
    p = end;
  }
}

void writeHexBytes(Print& out, uint32_t v) {
  for (int i = 0; i < 4; ++i) {
    if (i) out.print(' ');
    out.printf("%02X", (unsigned)((v >> (8 * i)) & 0xFF));
  }
}

}  // namespace

String IrSignal::describe() const {
  char b[40];
  if (raw) {
    snprintf(b, sizeof(b), "RAW %u timings", (unsigned)timings.size());
  } else {
    snprintf(b, sizeof(b), "%s A:%lX C:%lX", irProtoInfo(proto).name, (unsigned long)address,
             (unsigned long)command);
  }
  return String(b);
}

bool IrFileReader::open(const char* path) {
  close();
  f = LittleFS.open(path, "r");
  return (bool)f;
}

void IrFileReader::close() {
  if (f) f.close();
  bufLen = bufPos = 0;
  hasPending = false;
  pendingName = "";
  brand = "";
}

bool IrFileReader::seek(size_t pos) {
  if (!f || !f.seek(pos)) return false;
  bufLen = bufPos = 0;
  hasPending = false;
  brand = "";
  return true;
}

void IrFileReader::scanBrands(std::vector<BrandSection>& out) {
  out.clear();
  if (!seek(0)) return;
  static const char TAG[] = "# Brand:";
  const size_t tagLen = sizeof(TAG) - 1;
  // Byte-level scan: only lines that start with the tag are copied.
  uint32_t filePos = 0;    // offset of buf[0]
  bool lineStart = true;
  int match = 0;           // chars of TAG matched at the start of this line
  bool capturing = false;
  uint32_t lineOffset = 0;
  String name;
  for (;;) {
    const size_t n = f.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
    if (n == 0) break;
    for (size_t i = 0; i < n; ++i) {
      const char c = buf[i];
      if (c == '\n') {
        if (capturing) {
          name.trim();
          if (name.length()) out.push_back({name, lineOffset});
        }
        lineStart = true;
        match = 0;
        capturing = false;
        name = "";
        continue;
      }
      if (lineStart) {
        lineOffset = filePos + i;
        lineStart = false;
        match = 0;
      }
      if (capturing) {
        if (c != '\r' && name.length() < 40) name += c;
      } else if (match >= 0 && (size_t)match < tagLen) {
        if (c == TAG[match]) {
          if ((size_t)++match == tagLen) capturing = true;
        } else {
          match = -1;  // not a brand line
        }
      }
    }
    filePos += n;
  }
  if (capturing) {
    name.trim();
    if (name.length()) out.push_back({name, lineOffset});
  }
  seek(0);
}

bool IrFileReader::readLine(String& line) {
  line = "";
  for (;;) {
    if (bufPos >= bufLen) {
      bufLen = f.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
      bufPos = 0;
      if (bufLen == 0) return line.length() > 0;
    }
    // Copy up to the newline in one go.
    size_t start = bufPos;
    while (bufPos < bufLen && buf[bufPos] != '\n') ++bufPos;
    if (bufPos > start) line.concat(buf + start, bufPos - start);
    if (bufPos < bufLen) {  // found '\n'
      ++bufPos;
      if (line.endsWith("\r")) line.remove(line.length() - 1);
      return true;
    }
  }
}

bool IrFileReader::next(IrSignal& s, bool loadData) {
  if (!f) return false;
  s = IrSignal();
  bool haveName = false;
  if (hasPending) {
    s.name = pendingName;
    s.brand = pendingBrand;
    haveName = true;
    hasPending = false;
  }
  String line;
  String protoName;
  while (readLine(line)) {
    if (line.length() == 0) continue;
    if (line[0] == '#') {
      if (line.startsWith("# Brand:")) {
        brand = line.substring(8);
        brand.trim();
      }
      continue;
    }
    const int colon = line.indexOf(':');
    if (colon < 0) continue;
    String key = line.substring(0, colon);
    key.trim();
    // Raw data lines can be several KB; only copy the value when we need it.
    if (key == "data") {
      if (loadData && haveName) {
        String v = line.substring(colon + 1);
        parseTimings(v, s.timings);
      } else if (haveName) {
        s.timings.assign(1, 0);  // mark as "has data" without parsing it
      }
      continue;
    }
    String val = line.substring(colon + 1);
    val.trim();
    if (key == "name") {
      if (haveName) {  // start of the next signal
        pendingName = val;
        pendingBrand = brand;
        hasPending = true;
        break;
      }
      s.name = val;
      s.brand = brand;
      haveName = true;
    } else if (!haveName) {
      continue;  // header lines (Filetype, Version)
    } else if (key == "type") {
      s.raw = (val == "raw");
    } else if (key == "protocol") {
      s.proto = irProtoFromName(val.c_str());
    } else if (key == "address") {
      s.address = parseHexBytes(val);
    } else if (key == "command") {
      s.command = parseHexBytes(val);
    } else if (key == "frequency") {
      s.frequency = val.toInt();
    } else if (key == "duty_cycle") {
      s.duty = val.toFloat();
    }
  }
  return haveName;
}

void irWriteSignal(Print& out, const IrSignal& s) {
  out.print("# \nname: ");
  out.println(s.name);
  if (s.raw) {
    out.println("type: raw");
    out.printf("frequency: %lu\n", (unsigned long)s.frequency);
    out.printf("duty_cycle: %.6f\n", s.duty);
    out.print("data:");
    for (uint32_t t : s.timings) {
      out.print(' ');
      out.print(t);
    }
    out.println();
  } else {
    out.println("type: parsed");
    out.print("protocol: ");
    out.println(irProtoInfo(s.proto).name);
    out.print("address: ");
    writeHexBytes(out, s.address);
    out.println();
    out.print("command: ");
    writeHexBytes(out, s.command);
    out.println();
  }
}

bool irFileAppend(const char* path, const IrSignal& s) {
  const bool exists = LittleFS.exists(path);
  File f = LittleFS.open(path, exists ? "a" : "w");
  if (!f) return false;
  if (!exists) f.print("Filetype: IR signals file\nVersion: 1\n");
  irWriteSignal(f, s);
  f.close();
  return true;
}

int irFileCount(const char* path) {
  IrFileReader r;
  if (!r.open(path)) return 0;
  IrSignal s;
  int n = 0;
  while (r.next(s, false)) ++n;
  r.close();
  return n;
}

bool irTransmit(const IrSignal& s) {
  if (s.raw) {
    if (s.timings.empty()) return false;
    irhw::sendRaw(s.timings.data(), s.timings.size(), s.frequency, s.duty);
    delay(MIN_SIGNAL_GAP_MS);
    return true;
  }
  std::vector<uint32_t> frame;
  if (!irEncode(s.proto, s.address, s.command, frame)) return false;
  const IrProtoInfo& info = irProtoInfo(s.proto);
  for (uint8_t r = 0; r < info.minRepeats; ++r) {
    const uint32_t t0 = micros();
    irhw::sendRaw(frame.data(), frame.size(), info.frequency, 0.33f);
    uint32_t waitUs = info.gapUs;
    if (info.framePeriodUs) {
      const uint32_t elapsed = micros() - t0;
      waitUs = elapsed < info.framePeriodUs ? info.framePeriodUs - elapsed : 0;
    }
    if (waitUs < MIN_SIGNAL_GAP_MS * 1000 && r + 1 == info.minRepeats)
      waitUs = MIN_SIGNAL_GAP_MS * 1000;
    delay(waitUs / 1000);
    delayMicroseconds(waitUs % 1000);
  }
  return true;
}
