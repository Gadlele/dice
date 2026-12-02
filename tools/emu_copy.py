#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 the DICE contributors
"""The copy of DICE's sounds beside the browser emulator, for a page that cannot reach GitHub (a sandboxed one): a
checkout of the "sounds" branch (or tools/make_sounds.py's output) as OUT/copy/index.json ({"b64": index.txt}) and
OUT/copy/<lane>.json ({"b64": [each sound's file, by number]}: a page serves JSON anywhere, and a lane is one file).
The emulator's app.js uses it only when GitHub does not answer.

  tools/emu_copy.py SOUNDS_DIR OUT       e.g. ../dice-sounds dice/build/emu"""
import base64
import json
import sys
from pathlib import Path

LANES = ["kick", "snare", "clap", "hatc", "hato", "tom", "perc", "cym"]


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    src, out = Path(sys.argv[1]), Path(sys.argv[2]) / "copy"
    out.mkdir(parents=True, exist_ok=True)
    (out / "index.json").write_text(json.dumps({"b64": base64.b64encode((src / "index.txt").read_bytes()).decode()}))
    n = size = 0
    for lane in LANES:
        files = sorted((src / lane).glob("*.dice"))
        (out / f"{lane}.json").write_text(json.dumps({"b64": [base64.b64encode(f.read_bytes()).decode() for f in files]}))
        n += len(files)
        size += (out / f"{lane}.json").stat().st_size
    print(f"copy     {out}  ({n} sounds, {size // 1024} KB)")


main()
