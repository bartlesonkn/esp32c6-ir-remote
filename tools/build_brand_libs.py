#!/usr/bin/env python3
"""Build per-brand remote files for the IR Deck from Flipper-IRDB.

Flipper-IRDB (https://github.com/Lucaslhm/Flipper-IRDB, CC0) has one folder per
device type and brand, with one .ir file per remote model. This script merges
every model of a brand into one file per brand, keeps only the buttons that are
useful on a two-button remote, normalises button names (POWER / power -> Power,
VOL+ -> Vol_up, ...) and drops duplicate signals.

Usage:
    git clone --depth 1 https://github.com/Lucaslhm/Flipper-IRDB /tmp/irdb
    python tools/build_brand_libs.py /tmp/irdb
    pio run -t buildfs     (or uploadfs)

Output: data/universal/<Category>/Brands.ir, one file per category with every
brand in it. Each brand's signals follow a "# Brand: <name>" comment line, which
the IR Deck uses to build its brand menu (the file is still a valid Flipper .ir
file). One file per category instead of one per brand saves a lot of space,
because LittleFS uses at least one 4 KB block per file.
(data/universal/<Category>/All_brands.ir is Flipper's own universal library and
is left alone.)
"""
import pathlib
import re
import sys

# Category folder on the device -> (IRDB folders, buttons to keep, in menu order)
CATEGORIES = {
    "TVs": (["TVs"], ["Power", "Vol_up", "Vol_dn", "Mute", "Ch_next", "Ch_prev", "Source",
                      "Input", "Home", "Menu", "Up", "Down", "Left", "Right", "Ok", "Back"]),
    "ACs": (["ACs"], ["Power", "Off", "On", "Temp_up", "Temp_dn", "Mode", "Cool", "Heat", "Dry",
                      "Fan", "Swing", "Timer", "Sleep"]),
    "Audio": (["SoundBars", "Audio_and_Video_Receivers"],
              ["Power", "Vol_up", "Vol_dn", "Mute", "Source", "Input", "Bluetooth", "Play_pause",
               "Play", "Pause", "Next", "Prev"]),
    "Projectors": (["Projectors"], ["Power", "Off", "Source", "Input", "Menu", "Up", "Down",
                                    "Left", "Right", "Ok", "Vol_up", "Vol_dn", "Mute", "Freeze",
                                    "Blank"]),
    "Fans": (["Fans"], ["Power", "Off", "Speed", "Speed_up", "Speed_dn", "Swing", "Mode",
                        "Timer"]),
    "Streaming": (["Streaming_Devices"], ["Power", "Home", "Up", "Down", "Left", "Right", "Ok",
                                          "Back", "Play_pause", "Vol_up", "Vol_dn", "Mute"]),
}

ALIASES = {
    "power": "Power", "pwr": "Power", "power_on_off": "Power", "on_off": "Power",
    "power_off": "Off", "off": "Off", "power_on": "On", "on": "On",
    "vol+": "Vol_up", "vol_up": "Vol_up", "volup": "Vol_up", "volume_up": "Vol_up",
    "volume+": "Vol_up", "vol_+": "Vol_up",
    "vol-": "Vol_dn", "vol_dn": "Vol_dn", "vol_down": "Vol_dn", "voldown": "Vol_dn",
    "volume_down": "Vol_dn", "volume-": "Vol_dn", "vol_-": "Vol_dn",
    "mute": "Mute",
    "ch+": "Ch_next", "ch_next": "Ch_next", "ch_up": "Ch_next", "channel_up": "Ch_next",
    "ch-": "Ch_prev", "ch_prev": "Ch_prev", "ch_down": "Ch_prev", "channel_down": "Ch_prev",
    "source": "Source", "input": "Input",
    "home": "Home", "menu": "Menu", "up": "Up", "down": "Down", "left": "Left", "right": "Right",
    "ok": "Ok", "enter": "Ok", "select": "Ok", "back": "Back", "return": "Back",
    "temp+": "Temp_up", "temp_up": "Temp_up", "tempup": "Temp_up",
    "temp-": "Temp_dn", "temp_dn": "Temp_dn", "temp_down": "Temp_dn", "tempdown": "Temp_dn",
    "mode": "Mode", "cool": "Cool", "heat": "Heat", "dry": "Dry", "fan": "Fan",
    "swing": "Swing", "osc": "Swing", "oscillate": "Swing", "oscillation": "Swing",
    "rotate": "Swing", "rotation": "Swing",
    "timer": "Timer", "sleep": "Sleep",
    "speed": "Speed", "speed+": "Speed_up", "speed_up": "Speed_up", "fan_up": "Speed_up",
    "speed-": "Speed_dn", "speed_dn": "Speed_dn", "speed_down": "Speed_dn", "fan_down": "Speed_dn",
    "bluetooth": "Bluetooth", "bt": "Bluetooth",
    "play_pause": "Play_pause", "play/pause": "Play_pause", "playpause": "Play_pause",
    "play": "Play", "pause": "Pause", "next": "Next", "prev": "Prev", "previous": "Prev",
    "freeze": "Freeze", "blank": "Blank",
}


def normalise(name):
    key = re.sub(r"\s+", "_", name.strip().lower())
    return ALIASES.get(key)


def parse(path):
    """Yields (name, signal_lines) for each signal in a Flipper .ir file."""
    cur = None
    for line in path.read_text(errors="replace").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or ":" not in line:
            continue
        key, val = [x.strip() for x in line.split(":", 1)]
        if key == "name":
            if cur:
                yield cur
            cur = [val, []]
        elif cur and key in ("type", "protocol", "address", "command", "frequency",
                             "duty_cycle", "data"):
            cur[1].append(f"{key}: {val}")
    if cur:
        yield cur


def safe(name, limit=28):
    name = re.sub(r"[^A-Za-z0-9+&-]+", "_", name).strip("_")
    return name[:limit] or "Unknown"


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    irdb = pathlib.Path(sys.argv[1])
    out_root = pathlib.Path(__file__).resolve().parent.parent / "data" / "universal"
    total = 0
    for cat, (folders, keep) in CATEGORIES.items():
        out_dir = out_root / cat
        out_dir.mkdir(parents=True, exist_ok=True)
        brands = {}
        for folder in folders:
            for brand_dir in sorted((irdb / folder).iterdir()):
                if not brand_dir.is_dir():
                    continue
                b = safe(brand_dir.name)
                sigs = brands.setdefault(b.lower(), (b, {}))[1]
                for f in sorted(brand_dir.rglob("*.ir")):
                    for name, lines in parse(f):
                        n = normalise(name)
                        if n not in keep or not lines:
                            continue
                        lst = sigs.setdefault(n, [])
                        if lines not in lst:
                            lst.append(lines)
        parts = ["Filetype: IR signals file", "Version: 1"]
        for key in sorted(brands):
            display, sigs = brands[key]
            if not sigs:
                continue
            parts.append(f"# Brand: {display}")
            for n in keep:
                for lines in sigs.get(n, []):
                    parts += ["#", f"name: {n}"] + lines
        text = "\n".join(parts) + "\n"
        (out_dir / "Brands.ir").write_text(text)
        cat_bytes = len(text)
        n_brands = sum(1 for _, s in brands.values() if s)
        print(f"{cat}: {n_brands} brands, {cat_bytes // 1024} KB")
        total += cat_bytes
    print(f"total {total // 1024} KB")


if __name__ == "__main__":
    main()
