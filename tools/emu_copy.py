#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 the DICE contributors
"""The copy of DICE's sounds beside the browser emulator, for a page that cannot reach GitHub (a sandboxed one):
every file the catalog in dice/app.c names, from a sample-pi checkout, as OUT/copy/<kind>/<name>.json ({"b64": the
FLAC in base64}: a page serves JSON anywhere). The emulator's app.js uses it only when GitHub does not answer.

  tools/emu_copy.py SAMPLE_PI_ONE_SHOTS OUT       e.g. ../sample-pi/drums/one-shots dice/build/emu"""
import base64, json, re, sys
from pathlib import Path

def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    src, out = Path(sys.argv[1]), Path(sys.argv[2])
    app = (Path(__file__).resolve().parent.parent / "dice" / "app.c").read_text()
    names = sorted({n for block in re.findall(r"static const char \*const P_\w+\[\] = \{(.*?)\};", app, re.S)
                    for n in re.findall(r'"([\w/]+)"', block)})
    size = 0
    for n in names:
        flac = (src / (n + ".flac")).read_bytes()
        dst = out / "copy" / (n + ".json")
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(json.dumps({"b64": base64.b64encode(flac).decode()}))
        size += dst.stat().st_size
    print(f"copy     {out / 'copy'}  ({len(names)} files, {size // 1024} KB)")

main()
