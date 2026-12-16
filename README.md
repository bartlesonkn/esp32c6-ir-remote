# IR Deck

A pocket IR remote built on an **ESP32-C6 SuperMini**, a 128x64 I2C OLED, an IR receiver,
an IR transmitter and two buttons. It reads and writes **Flipper Zero `.ir` files** and ships
with the Flipper's universal remote libraries plus per-brand codes from
[Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB), so it can:

- **Universal remotes**: pick a device type (TVs, ACs, Audio, Projectors, Fans, Streaming), then
  either **All brands** (blast every known Power / Vol / Mute code) or **a specific brand**
  (only that brand's codes, so it's quicker and doesn't hit other gear in the room)
- **My remotes**: send buttons from any Flipper `.ir` file you copy onto it
- **Learn**: capture a button from an existing remote, decode it (NEC, Samsung, Sony SIRC,
  RC5/RC6, Kaseikyo, RCA, Pioneer, or raw) and save it

## Wiring

| Part | Pin | ESP32-C6 SuperMini |
|---|---|---|
| OLED | SDA | GPIO6 |
| OLED | SCL | GPIO7 |
| OLED | VCC / GND | 3V3 / GND |
| IR receiver | OUT | GPIO5 |
| IR receiver | VCC / GND | 3V3 / GND |
| IR transmitter | S / signal | GPIO4 |
| IR transmitter | VCC / GND | 3V3 / GND |
| Button Up/Next | one leg | GPIO0, other leg to GND |
| Button Select | one leg | GPIO1, other leg to GND |
| Battery sense | divider midpoint | GPIO2 (10k from B+, 10k to GND) |
| LiPo | + / - | B+ / B- pads |

GPIO8 (RGB LED), GPIO9 (BOOT), GPIO12/13 (USB) and GPIO15 are left alone. All pins can be
changed in [`include/config.h`](include/config.h).

## Controls

| Button | Press | Hold |
|---|---|---|
| Up | next item | keep scrolling |
| Select | open / send | back (one level up) |

While a universal remote is sending (it can be hundreds of codes), press any button to stop.
The screen turns off after 30 s and the board deep-sleeps after 5 min; press either button to wake.

## Build and flash

1. Install [PlatformIO](https://platformio.org/) (VS Code extension or `pip install platformio`).
2. Plug the SuperMini in over USB-C.
3. Flash the firmware: `pio run -t upload`
4. Flash the remote files in `data/`: `pio run -t uploadfs`
5. Optional serial monitor: `pio device monitor`

If upload can't find the board, hold **BOOT**, tap **RST**, release BOOT, and try again.

ESP32-C6 needs Arduino core 3.x or newer, which the official PlatformIO platform doesn't ship,
so `platformio.ini` uses the community [pioarduino](https://github.com/pioarduino/platform-espressif32) platform.
The first build downloads it automatically.

## Adding remotes

Any Flipper `.ir` file works, for example from
[Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB) or one you saved on a Flipper.

- **Before flashing:** drop files in `data/remotes/` (personal remotes) or `data/universal/` (libraries),
  then run `pio run -t uploadfs`.
  ⚠️ `uploadfs` replaces the whole file system, including buttons you learned on the device.
  Back them up first with the `cat` command below.
- **Without wiping anything:** use the serial console (115200 baud):

| Command | What it does |
|---|---|
| `ls /remotes` | list files |
| `cat /remotes/Learned.ir` | print a file (copy it to back it up) |
| `put /remotes/Sony_TV.ir` | paste a file's contents, then a line with just `EOF` |
| `rm /remotes/Old.ir` | delete a file |

Learned buttons are saved to `/remotes/Learned.ir` as `Button 1`, `Button 2`, … To rename them,
`cat` the file, edit the `name:` lines, and `put` it back. Every received signal is also printed to
the serial monitor in `.ir` format.

### Universal remote files

```
data/universal/TVs/All_brands.ir     Flipper's universal TV library
data/universal/TVs/Brands.ir         every brand, one "# Brand: X" section each
data/universal/ACs/...  Audio/...  Projectors/...  Fans/...  Streaming/...
```

`Brands.ir` is a normal Flipper `.ir` file with a `# Brand: <name>` comment line
before each brand's signals. The IR Deck turns those sections into the brand menu.
They're kept in one file per category because LittleFS uses at least 4 KB per file,
and hundreds of small brand files wouldn't fit.

- Refresh `All_brands.ir` from the latest Flipper firmware: `python tools/fetch_flipper_ir.py`
- Rebuild `Brands.ir` from Flipper-IRDB (and change which buttons are kept per category):
  ```
  git clone --depth 1 https://github.com/Lucaslhm/Flipper-IRDB /tmp/irdb
  python tools/build_brand_libs.py /tmp/irdb
  ```

You can also add your own subfolders under `data/remotes/`; the menus follow the folder tree.

## Settings (`include/config.h`)

- `OLED_SH1106`: set to `1` if you have a 1.3" SH1106 display (the image looks shifted or has a noisy column on an SSD1306 setting).
- `OLED_ROTATE_180`: flip the screen.
- `IR_TX_INVERTED`: set to `1` if your transmitter module turns the LED on with a LOW signal.
- `BATTERY_CAL`: multiply the battery reading if it's a bit off from a multimeter.
- `SCREEN_OFF_MS`, `DEEP_SLEEP_MS`: power saving timers (`0` disables).

## Range tip

A bare IR LED module driven straight from a 3.3 V GPIO usually reaches only 1-3 m. For room-scale
range, drive the LED through an NPN transistor or logic-level MOSFET with a small resistor
(for example 2N2222 with about 22 Ω from 3V3 or B+), still controlled by GPIO4.

## How it works

- `src/ir_protocols.cpp`: protocol encoders/decoders ported from the Flipper Zero firmware
  (`lib/infrared/encoder_decoder`). A host test checks every protocol against Flipper's own encoder,
  timing for timing (see `test/host/`).
- `src/ir_hw.cpp`: transmit with the ESP32-C6 RMT peripheral (hardware carrier at the file's
  frequency and duty cycle), receive with GPIO edge interrupts.
- `src/ir_signal.cpp`: Flipper `.ir` reader/writer and transmit logic (repeats per protocol).
- `src/main.cpp`: OLED menus, learning, power saving and the serial console.

Run the protocol test on a PC:

```
g++ -std=c++17 -Itest/host -Isrc test/host/test_protocols.cpp src/ir_protocols.cpp -o irtest && ./irtest
```

## License

GPL-3.0, because the protocol code and the `All_brands.ir` files come from the
[Flipper Zero firmware](https://github.com/flipperdevices/flipperzero-firmware) (GPL-3.0).
The `Brands.ir` files are built from [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB) (CC0).
