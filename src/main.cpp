// IR Deck - handheld IR remote for the ESP32-C6 SuperMini.
//
// Up     : press = next item, hold = scroll
// Select : press = open / send, hold = back
//
// Signals are stored as Flipper Zero .ir files on LittleFS:
//   /universal/*.ir  Flipper universal remote libraries (tv, ac, audio, projector)
//   /remotes/*.ir    your own remotes (Flipper .ir files, plus Learned.ir)
#include <Arduino.h>
#include <LittleFS.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>

#include <algorithm>
#include <vector>

#include "battery.h"
#include "buttons.h"
#include "config.h"
#include "ir_hw.h"
#include "ir_signal.h"

// ---------------------------------------------------------------- display

#if OLED_SH1106
U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(OLED_ROTATE_180 ? U8G2_R2 : U8G2_R0, U8X8_PIN_NONE,
                                        PIN_OLED_SCL, PIN_OLED_SDA);
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(OLED_ROTATE_180 ? U8G2_R2 : U8G2_R0, U8X8_PIN_NONE,
                                         PIN_OLED_SCL, PIN_OLED_SDA);
#endif

static const uint8_t* FONT_SMALL = u8g2_font_6x10_tf;
static const uint8_t* FONT_BIG = u8g2_font_7x14B_tf;
static constexpr int HEADER_H = 12;
static constexpr int ROW_H = 13;
static constexpr int ROWS = 4;

Buttons buttons;
bool screenOn = true;
bool needRedraw = true;

// ---------------------------------------------------------------- state

enum class Screen : uint8_t { Main, Files, Buttons, LearnWait, LearnResult, Info };

struct Menu {
  String title;
  std::vector<String> items;
  int sel = 0;
  int top = 0;
  void reset(const String& t) {
    title = t;
    items.clear();
    sel = top = 0;
  }
  void next() {
    if (items.empty()) return;
    sel = (sel + 1) % items.size();
    if (sel < top) top = sel;
    if (sel >= top + ROWS) top = sel - ROWS + 1;
  }
};

Screen screen = Screen::Main;
Menu mainMenu, fileMenu, buttonMenu, learnMenu;
String curDir;                     // directory shown in fileMenu
std::vector<uint16_t> buttonCounts;  // signals per button name in curFile
IrSignal learned;                  // last captured signal
String flash;                      // one-line status message
uint32_t flashUntil = 0;

const char* MAIN_ITEMS[] = {"Universal remotes", "My remotes", "Learn new button", "Test IR LED",
                            "Device info"};

// ---------------------------------------------------------------- helpers

String pretty(const String& s) {
  String o = s;
  o.replace('_', ' ');
  return o;
}

void showFlash(const String& msg, uint32_t ms = 1500) {
  flash = msg;
  flashUntil = millis() + ms;
  needRedraw = true;
}

void drawBattery() {
  const int pct = battery::percent();
  oled.setFont(FONT_SMALL);
  if (pct < 0) {
    oled.drawStr(110, 9, "USB");
    return;
  }
  char b[6];
  snprintf(b, sizeof(b), "%d%%", pct);
  const int w = oled.getStrWidth(b);
  const int x = 128 - 14;
  oled.drawStr(x - w - 2, 9, b);
  oled.drawFrame(x, 2, 12, 7);
  oled.drawBox(x + 12, 4, 2, 3);
  oled.drawBox(x + 1, 3, (10 * pct + 50) / 100, 5);
}

void drawHeader(const String& title) {
  oled.setFont(FONT_SMALL);
  String t = title;
  while (t.length() > 1 && oled.getStrWidth(t.c_str()) > 80) t.remove(t.length() - 1);
  oled.drawStr(0, 9, t.c_str());
  drawBattery();
  oled.drawHLine(0, HEADER_H - 1, 128);
}

void drawMenu(const Menu& m) {
  drawHeader(m.title);
  oled.setFont(FONT_SMALL);
  if (m.items.empty()) {
    oled.drawStr(4, HEADER_H + 14, "(empty)");
    return;
  }
  for (int r = 0; r < ROWS; ++r) {
    const int i = m.top + r;
    if (i >= (int)m.items.size()) break;
    const int y = HEADER_H + 1 + r * ROW_H;
    String label = pretty(m.items[i]);
    while (label.length() > 1 && oled.getStrWidth(label.c_str()) > 118) label.remove(label.length() - 1);
    if (i == m.sel) {
      oled.setDrawColor(1);
      oled.drawBox(0, y, 122, ROW_H);
      oled.setDrawColor(0);
      oled.drawStr(3, y + 10, label.c_str());
      oled.setDrawColor(1);
    } else {
      oled.drawStr(3, y + 10, label.c_str());
    }
  }
  if ((int)m.items.size() > ROWS) {  // scrollbar
    const int trackH = 64 - HEADER_H;
    const int barH = std::max(4, trackH * ROWS / (int)m.items.size());
    const int barY = HEADER_H + (trackH - barH) * m.sel / ((int)m.items.size() - 1);
    oled.drawVLine(126, HEADER_H, trackH);
    oled.drawBox(125, barY, 3, barH);
  }
}

void drawCentered(int y, const char* s) {
  oled.drawStr((128 - oled.getStrWidth(s)) / 2, y, s);
}

void drawFlashOverlay() {
  if (!flash.length()) return;
  if ((int32_t)(millis() - flashUntil) > 0) {
    flash = "";
    return;
  }
  oled.setFont(FONT_SMALL);
  oled.setDrawColor(0);
  oled.drawBox(4, 22, 120, 22);
  oled.setDrawColor(1);
  oled.drawFrame(4, 22, 120, 22);
  drawCentered(36, flash.c_str());
}

// ---------------------------------------------------------------- file lists
// A folder lists, in order: All_brands.ir, other .ir files, subfolders, then
// the brands found in Brands.ir (a file with "# Brand: X" sections).

struct Entry {
  String path;      // file or folder
  bool dir = false;
  String brand;     // non-empty: only this brand's section of `path`
  uint32_t offset = 0;
};
std::vector<Entry> fileEntries;  // parallel to fileMenu.items
String rootDir;                  // top folder of the current browse

static const char BRANDS_FILE[] = "Brands.ir";

void drawLoading(const String& title) {
  oled.clearBuffer();
  drawHeader(title);
  oled.setFont(FONT_SMALL);
  drawCentered(38, "Loading...");
  oled.sendBuffer();
}

void listDir(const String& dir) {
  fileMenu.items.clear();
  fileEntries.clear();
  File root = LittleFS.open(dir);
  if (!root || !root.isDirectory()) return;
  std::vector<String> files, dirs;
  bool hasBrands = false;
  for (File f = root.openNextFile(); f; f = root.openNextFile()) {
    String n = f.name();
    const int slash = n.lastIndexOf('/');
    if (slash >= 0) n = n.substring(slash + 1);
    if (f.isDirectory())
      dirs.push_back(n);
    else if (n == BRANDS_FILE)
      hasBrands = true;
    else if (n.endsWith(".ir"))
      files.push_back(n.substring(0, n.length() - 3));
  }
  root.close();
  auto byName = [](const String& x, const String& y) {
    if (x == "All_brands") return true;
    if (y == "All_brands") return false;
    return strcasecmp(x.c_str(), y.c_str()) < 0;
  };
  std::sort(files.begin(), files.end(), byName);
  std::sort(dirs.begin(), dirs.end(), byName);
  for (const String& n : files) {
    fileMenu.items.push_back(n);
    fileEntries.push_back({dir + "/" + n + ".ir", false, "", 0});
  }
  for (const String& n : dirs) {
    fileMenu.items.push_back(n + " >");
    fileEntries.push_back({dir + "/" + n, true, "", 0});
  }
  if (hasBrands) {
    const String path = dir + "/" + BRANDS_FILE;
    IrFileReader r;
    if (r.open(path.c_str())) {
      std::vector<IrFileReader::BrandSection> brands;
      r.scanBrands(brands);
      r.close();
      for (const auto& b : brands) {
        fileMenu.items.push_back(b.name);
        fileEntries.push_back({path, false, b.name, b.offset});
      }
    }
  }
}

String baseName(const String& path) {
  const int slash = path.lastIndexOf('/');
  return slash >= 0 ? path.substring(slash + 1) : path;
}

void openDir(const String& dir, const String& title, const String& selectLabel = "") {
  curDir = dir;
  drawLoading(title);
  fileMenu.reset(title);
  listDir(dir);
  for (size_t i = 0; i < fileMenu.items.size(); ++i) {  // restore the cursor
    if (selectLabel.length() && fileMenu.items[i] == selectLabel) {
      while ((size_t)fileMenu.sel != i) fileMenu.next();
      break;
    }
  }
  screen = Screen::Files;
  needRedraw = true;
}

String rootTitle() { return rootDir == DIR_UNIVERSAL ? "Universal" : "My remotes"; }

void dirBack() {
  if (curDir == rootDir || curDir.lastIndexOf('/') <= 0) {
    screen = Screen::Main;
    needRedraw = true;
    return;
  }
  const String child = baseName(curDir) + " >";
  const String parent = curDir.substring(0, curDir.lastIndexOf('/'));
  openDir(parent, parent == rootDir ? rootTitle() : baseName(parent), child);
}

Entry curEntry;  // what the button list was loaded from

// Reads signals of an entry: the whole file, or only its brand section.
template <typename F>
void forEachSignal(const Entry& e, bool loadData, F&& fn) {
  IrFileReader r;
  if (!r.open(e.path.c_str())) return;
  if (e.brand.length()) r.seek(e.offset);
  IrSignal s;
  while (r.next(s, loadData)) {
    if (e.brand.length() && s.brand != e.brand) break;
    if (!fn(s)) break;
  }
  r.close();
}

void openEntry(const Entry& e, const String& title) {
  drawLoading(title);
  curEntry = e;
  buttonMenu.reset(title);
  buttonCounts.clear();
  forEachSignal(e, false, [](const IrSignal& s) {
    auto it = std::find(buttonMenu.items.begin(), buttonMenu.items.end(), s.name);
    if (it == buttonMenu.items.end()) {
      buttonMenu.items.push_back(s.name);
      buttonCounts.push_back(1);
    } else {
      buttonCounts[it - buttonMenu.items.begin()]++;
    }
    return true;
  });
  screen = Screen::Buttons;
  needRedraw = true;
}

// ---------------------------------------------------------------- sending

void drawSending(const String& name, int done, int total) {
  oled.clearBuffer();
  drawHeader("Sending");
  oled.setFont(FONT_BIG);
  String n = pretty(name);
  while (n.length() > 1 && oled.getStrWidth(n.c_str()) > 124) n.remove(n.length() - 1);
  drawCentered(30, n.c_str());
  oled.setFont(FONT_SMALL);
  if (total > 1) {
    char b[24];
    snprintf(b, sizeof(b), "%d / %d", done, total);
    drawCentered(44, b);
    oled.drawFrame(4, 48, 120, 6);
    oled.drawBox(5, 49, 118 * done / total, 4);
    drawCentered(63, "any button = stop");
  }
  oled.sendBuffer();
}

// Sends every signal named `name` in the current entry (one for a normal
// remote, several for a brand or a universal library). Any button press stops it.
void sendByName(const String& name, int total) {
  digitalWrite(LED_BUILTIN, HIGH);
  int done = 0;
  bool aborted = false;
  drawSending(name, 0, total);
  forEachSignal(curEntry, true, [&](const IrSignal& s) {
    if (s.name != name) return true;
    if (irTransmit(s))
      Serial.printf("[ir] sent %s: %s\n", s.name.c_str(), s.describe().c_str());
    else
      Serial.printf("[ir] skipped unsupported signal: %s\n", s.describe().c_str());
    ++done;
    if (total > 1) drawSending(name, done, total);
    if ((digitalRead(PIN_BTN_UP) == LOW && !buttons.upStuck()) ||
        (digitalRead(PIN_BTN_SELECT) == LOW && !buttons.selectStuck())) {
      aborted = true;
      return false;
    }
    return done < total;  // brand/file sections: stop once all are sent
  });
  digitalWrite(LED_BUILTIN, LOW);
  buttons.swallowUntilReleased();
  buttons.touch();
  if (aborted) showFlash("Stopped");
  needRedraw = true;
}

// Lights the IR LED (38 kHz carrier) for 1 s, off for 0.5 s, for about 10 s.
// IR is invisible to the eye but shows up as a light through most phone cameras.
void testIrLed() {
  digitalWrite(LED_BUILTIN, HIGH);
  static const uint32_t burst[] = {1000000};  // 1 s of carrier
  bool stop = false;
  for (int round = 0; round < 7 && !stop; ++round) {
    oled.clearBuffer();
    drawHeader("Test IR LED");
    oled.setFont(FONT_SMALL);
    drawCentered(26, "Look at the IR LED");
    drawCentered(38, "with a phone camera:");
    drawCentered(50, "1 s on, 0.5 s off");
    char b[24];
    snprintf(b, sizeof(b), "blink %d of 7", round + 1);
    drawCentered(63, b);
    oled.sendBuffer();
    irhw::sendRaw(burst, 1, 38000, 0.33f);
    for (int i = 0; i < 50 && !stop; ++i) {  // 0.5 s off
      delay(10);
      stop = digitalRead(PIN_BTN_UP) == LOW || digitalRead(PIN_BTN_SELECT) == LOW;
    }
  }
  digitalWrite(LED_BUILTIN, LOW);
  buttons.swallowUntilReleased();
  buttons.touch();
  needRedraw = true;
}

// ---------------------------------------------------------------- learning

void enterLearn() {
  screen = Screen::LearnWait;
  irhw::startListening();
  needRedraw = true;
}

void drawLearnWait() {
  drawHeader("Learn");
  oled.setFont(FONT_SMALL);
  drawCentered(28, "Point a remote at");
  drawCentered(40, "the receiver and");
  drawCentered(52, "press a button");
  const int dots = (millis() / 400) % 4;
  for (int i = 0; i < dots; ++i) oled.drawBox(56 + i * 6, 58, 3, 3);
}

void onCapture(const std::vector<uint32_t>& t) {
  IrSignal s;
  IrProto p;
  uint32_t a, c;
  if (irDecode(t.data(), t.size(), p, a, c)) {
    s.raw = false;
    s.proto = p;
    s.address = a;
    s.command = c;
  } else {
    s.raw = true;
    s.frequency = 38000;
    s.duty = 0.33f;
    s.timings = t;
  }
  s.name = "Captured";
  Serial.println("[ir] received:");
  irWriteSignal(Serial, s);

  if (screen == Screen::LearnWait) {
    learned = s;
    learnMenu.reset(s.describe());
    learnMenu.items = {"Save", "Send test", "Try again"};
    screen = Screen::LearnResult;
    needRedraw = true;
  }
}

void saveLearned() {
  LittleFS.mkdir(DIR_REMOTES);
  const int n = irFileCount(LEARNED_FILE) + 1;
  learned.name = "Button_" + String(n);
  if (irFileAppend(LEARNED_FILE, learned)) {
    showFlash("Saved as " + pretty(learned.name));
    Serial.printf("[ir] saved %s to %s\n", learned.name.c_str(), LEARNED_FILE);
  } else {
    showFlash("Save failed!");
  }
  enterLearn();
}

// ---------------------------------------------------------------- info

void drawInfo() {
  drawHeader("Device info");
  oled.setFont(FONT_SMALL);
  char b[32];
  const float v = battery::volts();
  if (v > 0)
    snprintf(b, sizeof(b), "Battery %.2fV %d%%", v, battery::percent());
  else
    snprintf(b, sizeof(b), "Battery: none (USB)");
  oled.drawStr(0, 24, b);
  snprintf(b, sizeof(b), "Storage %u/%u KB", (unsigned)(LittleFS.usedBytes() / 1024),
           (unsigned)(LittleFS.totalBytes() / 1024));
  oled.drawStr(0, 36, b);
  snprintf(b, sizeof(b), "Btn Up:%s Sel:%s", buttons.upDown() ? "DOWN" : "up",
           buttons.selectDown() ? "DOWN" : "up");
  oled.drawStr(0, 48, b);
  snprintf(b, sizeof(b), "IR Deck v%s", FW_VERSION);
  oled.drawStr(0, 60, b);
}

// ---------------------------------------------------------------- power

void setScreen(bool on) {
  if (on == screenOn) return;
  screenOn = on;
  oled.setPowerSave(on ? 0 : 1);
  if (on) needRedraw = true;
}

void goToSleep() {
#if DEEP_SLEEP_MS > 0
  Serial.println("[pwr] deep sleep, press a button to wake");
  Serial.flush();
  oled.setPowerSave(1);
  irhw::stopListening();
  const uint64_t mask = (1ULL << PIN_BTN_UP) | (1ULL << PIN_BTN_SELECT);
#if SOC_RTCIO_INPUT_OUTPUT_SUPPORTED
  for (gpio_num_t g : {(gpio_num_t)PIN_BTN_UP, (gpio_num_t)PIN_BTN_SELECT}) {
    rtc_gpio_pullup_en(g);
    rtc_gpio_pulldown_dis(g);
  }
#endif
  esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  esp_deep_sleep_start();
#endif
}

void handlePower() {
  const uint32_t idle = millis() - buttons.lastActivity();
  if (buttons.anyDown() && !screenOn) {
    setScreen(true);
    buttons.swallowUntilReleased();
  }
#if SCREEN_OFF_MS > 0
  // Keep the screen on while learning so you can see the result.
  if (screenOn && idle > SCREEN_OFF_MS && screen != Screen::LearnWait) setScreen(false);
#endif
#if DEEP_SLEEP_MS > 0
  if (idle > DEEP_SLEEP_MS && !buttons.anyDown()) goToSleep();
#endif
}

// ---------------------------------------------------------------- serial console
// Lets you manage files without wiping LittleFS:
//   ls [dir] | cat <file> | rm <file> | put <file> (then paste, end with a line "EOF")

String serialLine;
File putFile;

void serialCommand(String cmd) {
  cmd.trim();
  if (putFile) {
    if (cmd == "EOF") {
      putFile.close();
      Serial.println("[fs] saved");
      if (screen == Screen::Files) openDir(curDir, fileMenu.title);  // refresh
    } else {
      putFile.println(cmd);
    }
    return;
  }
  if (!cmd.length()) return;
  const int sp = cmd.indexOf(' ');
  String verb = sp < 0 ? cmd : cmd.substring(0, sp);
  String arg = sp < 0 ? "" : cmd.substring(sp + 1);
  arg.trim();
  if (verb == "ls") {
    if (!arg.length()) arg = "/";
    File root = LittleFS.open(arg);
    if (!root || !root.isDirectory()) {
      Serial.println("not a directory");
      return;
    }
    for (File f = root.openNextFile(); f; f = root.openNextFile())
      Serial.printf("%s%s  %u\n", f.name(), f.isDirectory() ? "/" : "", (unsigned)f.size());
  } else if (verb == "cat") {
    File f = LittleFS.open(arg, "r");
    if (!f) {
      Serial.println("not found");
      return;
    }
    while (f.available()) Serial.write(f.read());
    f.close();
    Serial.println();
  } else if (verb == "rm") {
    Serial.println(LittleFS.remove(arg) ? "removed" : "failed");
  } else if (verb == "put") {
    const int slash = arg.lastIndexOf('/');
    if (slash > 0) LittleFS.mkdir(arg.substring(0, slash));
    putFile = LittleFS.open(arg, "w");
    Serial.println(putFile ? "paste the file, then a line with EOF" : "can't create file");
  } else {
    Serial.println("commands: ls [dir], cat <file>, rm <file>, put <file>");
  }
}

void pollSerial() {
  while (Serial.available()) {
    const char ch = Serial.read();
    if (ch == '\n') {
      serialCommand(serialLine);
      serialLine = "";
    } else if (ch != '\r' && serialLine.length() < 8192) {
      serialLine += ch;
    }
  }
}

// ---------------------------------------------------------------- input

void handleEvent(BtnEvent ev) {
  if (ev == BtnEvent::None) return;
  needRedraw = true;
  switch (screen) {
    case Screen::Main:
      if (ev == BtnEvent::Next) mainMenu.next();
      if (ev == BtnEvent::Select) {
        switch (mainMenu.sel) {
          case 0:
            rootDir = DIR_UNIVERSAL;
            openDir(DIR_UNIVERSAL, "Universal");
            break;
          case 1:
            rootDir = DIR_REMOTES;
            openDir(DIR_REMOTES, "My remotes");
            break;
          case 2: enterLearn(); break;
          case 3: testIrLed(); break;
          case 4: screen = Screen::Info; break;
        }
      }
      break;

    case Screen::Files:
      if (ev == BtnEvent::Next) fileMenu.next();
      if (ev == BtnEvent::Back) dirBack();
      if (ev == BtnEvent::Select && !fileEntries.empty()) {
        const Entry e = fileEntries[fileMenu.sel];
        String label = fileMenu.items[fileMenu.sel];
        if (e.dir) {
          openDir(e.path, baseName(e.path));
        } else {
          // Brand lists show "TVs: Sony" so you know where you are.
          if (e.brand.length()) label = baseName(curDir) + ": " + label;
          openEntry(e, label);
        }
      }
      break;

    case Screen::Buttons:
      if (ev == BtnEvent::Next) buttonMenu.next();
      if (ev == BtnEvent::Back) screen = Screen::Files;
      if (ev == BtnEvent::Select && !buttonMenu.items.empty())
        sendByName(buttonMenu.items[buttonMenu.sel], buttonCounts[buttonMenu.sel]);
      break;

    case Screen::LearnWait:
      if (ev == BtnEvent::Back) {
        irhw::clearCapture();
        screen = Screen::Main;
      }
      break;

    case Screen::LearnResult:
      if (ev == BtnEvent::Next) learnMenu.next();
      if (ev == BtnEvent::Back) enterLearn();
      if (ev == BtnEvent::Select) {
        switch (learnMenu.sel) {
          case 0: saveLearned(); break;
          case 1:
            irTransmit(learned);
            showFlash("Sent", 700);
            break;
          case 2: enterLearn(); break;
        }
      }
      break;

    case Screen::Info:
      if (ev == BtnEvent::Back || ev == BtnEvent::Select) screen = Screen::Main;
      break;
  }
}

void render() {
  oled.clearBuffer();
  switch (screen) {
    case Screen::Main: drawMenu(mainMenu); break;
    case Screen::Files: drawMenu(fileMenu); break;
    case Screen::Buttons: drawMenu(buttonMenu); break;
    case Screen::LearnWait: drawLearnWait(); break;
    case Screen::LearnResult: drawMenu(learnMenu); break;
    case Screen::Info: drawInfo(); break;
  }
  drawFlashOverlay();
  if (buttons.upStuck() || buttons.selectStuck()) {
    oled.setFont(FONT_SMALL);
    oled.setDrawColor(0);
    oled.drawBox(0, 0, 128, HEADER_H - 1);
    oled.setDrawColor(1);
    char w[28];
    snprintf(w, sizeof(w), "%s BTN STUCK (GPIO%d)", buttons.upStuck() ? "UP" : "SEL",
             buttons.upStuck() ? PIN_BTN_UP : PIN_BTN_SELECT);
    oled.drawStr(0, 9, w);
  }
  oled.sendBuffer();
}

// ---------------------------------------------------------------- setup / loop

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  oled.setBusClock(OLED_I2C_HZ);
  oled.begin();
  oled.clearBuffer();
  oled.setFont(FONT_BIG);
  drawCentered(30, "IR Deck");
  oled.setFont(FONT_SMALL);
  drawCentered(46, "v" FW_VERSION);
  oled.sendBuffer();

  // Deep-sleep wake leaves the button pins routed to the low-power IO block;
  // hand them back to the normal GPIO matrix so digitalRead() sees them.
  rtc_gpio_deinit((gpio_num_t)PIN_BTN_UP);
  rtc_gpio_deinit((gpio_num_t)PIN_BTN_SELECT);
  buttons.begin(PIN_BTN_UP, PIN_BTN_SELECT);
  battery::begin();

  if (!LittleFS.begin(true)) {
    Serial.println("[fs] LittleFS mount failed");
    showFlash("Storage error", 3000);
  }
  LittleFS.mkdir(DIR_UNIVERSAL);
  LittleFS.mkdir(DIR_REMOTES);

  irhw::begin();

  mainMenu.reset("IR Deck");
  for (const char* s : MAIN_ITEMS) mainMenu.items.push_back(s);

  Serial.printf("IR Deck v%s ready. Type 'help' for file commands.\n", FW_VERSION);
  delay(700);
  needRedraw = true;
}

void loop() {
  pollSerial();
  battery::update();

  const bool wasOff = !screenOn;
  handlePower();
  BtnEvent ev = buttons.poll();
  if (wasOff) ev = BtnEvent::None;  // first press only wakes the screen
  handleEvent(ev);

  if (irhw::captureReady()) {
    std::vector<uint32_t> t;
    irhw::takeCapture(t);
    if (screen == Screen::LearnWait) setScreen(true);
    onCapture(t);
  }

  // Periodic refresh for the battery icon, animations and flash messages.
  static uint32_t lastDraw = 0;
  const uint32_t period = (screen == Screen::LearnWait || screen == Screen::Info) ? 200 : 1000;
  if (flash.length() && (int32_t)(millis() - flashUntil) > 0) needRedraw = true;
  if (screenOn && (needRedraw || millis() - lastDraw > period)) {
    render();
    lastDraw = millis();
    needRedraw = false;
  }
  delay(5);
}
