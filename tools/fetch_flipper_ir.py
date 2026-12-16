#!/usr/bin/env python3
"""Refresh the "All brands" universal libraries in data/universal/<Category>/ from the Flipper Zero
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
# Flipper file -> category folder on the IR Deck
FILES = {"tv.ir": "TVs", "ac.ir": "ACs", "audio.ir": "Audio", "projector.ir": "Projectors"}

root = pathlib.Path(__file__).resolve().parent.parent / "data" / "universal"
for name, folder in FILES.items():
    out = root / folder
    out.mkdir(parents=True, exist_ok=True)
    with urllib.request.urlopen(BASE + name) as r:
        data = r.read()
    (out / "All_brands.ir").write_bytes(data)
    print(f"{folder}/All_brands.ir: {len(data)} bytes")
