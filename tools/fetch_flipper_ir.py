#!/usr/bin/env python3
"""Refresh the universal remote libraries in data/universal from the Flipper Zero
firmware repository (flipperdevices/flipperzero-firmware, GPL-3.0).

Usage:  python tools/fetch_flipper_ir.py [branch]
Then:   pio run -t uploadfs      (note: this replaces everything on the device,
                                  including /remotes/Learned.ir, so back it up first)
"""
import pathlib
import sys
import urllib.request

BRANCH = sys.argv[1] if len(sys.argv) > 1 else "dev"
BASE = ("https://raw.githubusercontent.com/flipperdevices/flipperzero-firmware/"
        f"{BRANCH}/applications/main/infrared/resources/infrared/assets/")
FILES = ["tv.ir", "ac.ir", "audio.ir", "projector.ir"]

out = pathlib.Path(__file__).resolve().parent.parent / "data" / "universal"
out.mkdir(parents=True, exist_ok=True)
for name in FILES:
    with urllib.request.urlopen(BASE + name) as r:
        data = r.read()
    (out / name).write_bytes(data)
    print(f"{name}: {len(data)} bytes")
