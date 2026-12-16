// IR Deck - hardware and behaviour settings.
// Change these if your wiring differs.
#pragma once

// ---------------- Pins (ESP32-C6 SuperMini) ----------------
// Avoid GPIO8 (on-board RGB LED), GPIO9 (BOOT), GPIO12/13 (USB), GPIO15.
#define PIN_OLED_SDA      6
#define PIN_OLED_SCL      7
#define PIN_IR_RX         5   // IR receiver module OUT (active low, idles high)
#define PIN_IR_TX         4   // IR transmitter module signal / S pin
#define PIN_BTN_UP        18  // Up / Next  -> GND, internal pull-up
#define PIN_BTN_SELECT    3   // Select     -> GND, internal pull-up. Must be GPIO0-7 (LP GPIO)
                              // because it wakes the board from deep sleep.
#define PIN_BATTERY       0   // Midpoint of a 1:1 divider from B+ to GND (ADC1, GPIO0-6 only)

// ---------------- Display ----------------
// 0 = SSD1306 (most 0.96" modules), 1 = SH1106 (most 1.3" modules).
// If the picture is shifted by 2 pixels with garbage on one edge, flip this.
#define OLED_SH1106       0
#define OLED_ROTATE_180   0
#define OLED_I2C_HZ       400000

// ---------------- IR transmitter ----------------
// Most 3-pin IR LED modules switch the LED on when S is HIGH.
// Set to 1 if your module lights the LED when S is LOW.
#define IR_TX_INVERTED    0

// ---------------- Battery ----------------
#define BATTERY_DIVIDER   2.0f   // two equal resistors -> battery = 2 x pin voltage
#define BATTERY_CAL       1.00f  // fine tune if the reading is off (measured / shown)
#define BATTERY_NONE_V    2.50f  // below this we assume no battery is connected

// ---------------- Buttons / UI ----------------
#define LONG_PRESS_MS     600    // hold Select this long to go back
#define REPEAT_DELAY_MS   450    // hold Up this long to start auto-scrolling
#define REPEAT_RATE_MS    120

// ---------------- Power saving ----------------
#define SCREEN_OFF_MS     30000UL    // 0 = never turn the screen off
#define DEEP_SLEEP_MS     300000UL   // 0 = never deep sleep. Wakes on the Select button.

// ---------------- Storage paths (LittleFS) ----------------
#define DIR_UNIVERSAL     "/universal"
#define DIR_REMOTES       "/remotes"
#define LEARNED_FILE      "/remotes/Learned.ir"

// ---------------- IR capture ----------------
#define IR_MAX_TIMINGS    1024       // same limit as the Flipper
#define IR_RX_END_US      150000     // silence that ends a capture
#define IR_MIN_TIMINGS    6          // ignore shorter bursts (noise)

#define FW_VERSION        "1.0.0"
