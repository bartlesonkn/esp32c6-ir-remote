// Flipper Zero .ir file support (read, append) and signal transmission.
//
// File format (https://developer.flipper.net/flipperzero/doxygen/infrared_file_format.html):
//   Filetype: IR signals file        (or "IR library file" for universal remotes)
//   Version: 1
//   #
//   name: Power
//   type: parsed
//   protocol: NEC
//   address: 07 00 00 00
//   command: 02 00 00 00
//   #
//   name: Vol_up
//   type: raw
//   frequency: 38000
//   duty_cycle: 0.330000
//   data: 9024 4512 579 552 ...
#pragma once
#include <Arduino.h>
#include <FS.h>
#include <vector>

#include "ir_protocols.h"

struct IrSignal {
  String name;
  String brand;  // from a "# Brand: X" comment above the signal, if any
  bool raw = false;
  // parsed
  IrProto proto = IrProto::Unknown;
  uint32_t address = 0;
  uint32_t command = 0;
  // raw
  uint32_t frequency = 38000;
  float duty = 0.33f;
  std::vector<uint32_t> timings;

  bool valid() const { return raw ? !timings.empty() : proto != IrProto::Unknown; }
  String describe() const;  // short text for the screen
};

class IrFileReader {
 public:
  bool open(const char* path);
  void close();
  // Reads the next signal. With loadData=false the raw timings are skipped
  // (fast scan for button names). Returns false at end of file.
  bool next(IrSignal& s, bool loadData = true);
  // Jumps to a byte offset (e.g. a brand section found by scanBrands()).
  bool seek(size_t pos);
  size_t size() { return f ? f.size() : 0; }

  struct BrandSection {
    String name;
    uint32_t offset;  // start of the "# Brand:" line
  };
  // Lists the "# Brand: X" sections of the open file, in file order.
  void scanBrands(std::vector<BrandSection>& out);

 private:
  bool readLine(String& line);
  File f;
  char buf[512];
  size_t bufLen = 0, bufPos = 0;
  String pendingName;
  String pendingBrand;
  String brand;
  bool hasPending = false;
};

// Appends a signal to a Flipper .ir file, creating it with a header if needed.
bool irFileAppend(const char* path, const IrSignal& s);
// Writes a signal in .ir format to any stream (used for the serial log too).
void irWriteSignal(Print& out, const IrSignal& s);
// Number of signals in a file.
int irFileCount(const char* path);

// Transmits a signal (with the protocol's normal repeats and trailing gap).
bool irTransmit(const IrSignal& s);
