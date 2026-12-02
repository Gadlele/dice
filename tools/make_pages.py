#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 the DICE contributors
"""Put DICE's site together (GitHub Pages, branch gh-pages), as COSMOS's:

  index.html, img/              the project page (web/site)
  wifi/                         the WiFi set up from the computer over USB (web/site/wifi, from COSMOS, with
                                fm1-base's web/fm1ota.js); the firmware answers it (fm1-base's wifi_frame)
  install/, firmware/, words/   DICE's web installer and its package (tools/make_install.py, from COSMOS)
  probe/install/, probe/firmware/   DICE PROBE's
  try/                          DICE in the browser: the firmware itself on a simulated FM-1 (dice/build/emu, from
                                ./build.sh dice --web with tools/wasm/emcc on the PATH), and the copy of its sounds
                                for a page that cannot reach GitHub (tools/emu_copy.py, from a checkout of the "sounds"
                                branch)

  tools/make_pages.py DICE.fwsc PROBE.fwsc VERSION SOUNDS_DIR OUT_DIR"""
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main(dice_pkg, probe_pkg, version, sounds, out):
    out = Path(out)
    tools = ROOT / "tools"
    subprocess.run([sys.executable, str(tools / "make_install.py"), str(ROOT / "dice"), dice_pkg, version, str(out)],
                   check=True)
    subprocess.run([sys.executable, str(tools / "make_install.py"), str(ROOT / "probe"), probe_pkg, version,
                    str(out / "probe")], check=True)
    (out / "probe" / "index.html").unlink()
    if (out / "probe" / "words").is_dir():          # one words folder for both
        for f in (out / "probe" / "words").iterdir():
            shutil.copy(f, out / "words" / f.name)
        shutil.rmtree(out / "probe" / "words")
    (out / "probe" / ".nojekyll").unlink(missing_ok=True)
    shutil.copy(ROOT / "web" / "site" / "index.html", out / "index.html")
    shutil.copytree(ROOT / "web" / "site" / "img", out / "img")
    shutil.copytree(ROOT / "web" / "site" / "wifi", out / "wifi")
    shutil.copy(ROOT / "base" / "web" / "fm1ota.js", out / "wifi" / "fm1ota.js")
    emu = ROOT / "dice" / "build" / "emu"
    if not (emu / "app.wasm").exists():
        raise SystemExit(f"{emu}: build the emulator first (PATH=$PWD/tools/wasm:$PATH ./build.sh dice --web)")
    shutil.copytree(emu, out / "try", ignore=shutil.ignore_patterns("o2", "copy"))
    subprocess.run([sys.executable, str(tools / "emu_copy.py"), sounds, str(out / "try")], check=True)
    print(f"site: {out}")


if __name__ == "__main__":
    if len(sys.argv) != 6:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
