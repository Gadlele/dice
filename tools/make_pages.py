#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 the DICE contributors
"""Put DICE's site together (GitHub Pages, branch gh-pages), as COSMOS's:

  index.html, img/              the project page: web/site/landing.html (the template of Gadlele's FM-1 sites) filled
                                from web/site/project.json, "What's new" and the versions from CHANGELOG.md
  wifi/                         the WiFi set up from the computer over USB (web/site/wifi, from COSMOS, with
                                fm1-base's web/fm1ota.js); the firmware answers it (fm1-base's wifi_frame)
  install/, firmware/, words/   DICE's web installer and its package (tools/make_install.py, from COSMOS)
  probe/install/, probe/firmware/   DICE PROBE's
  try/                          DICE in the browser: the firmware itself on a simulated FM-1 (dice/build/emu, from
                                ./build.sh dice --web with tools/wasm/emcc on the PATH), and the copy of its sounds
                                for a page that cannot reach GitHub (tools/emu_copy.py, from a checkout of the "sounds"
                                branch)

  tools/make_pages.py DICE.fwsc PROBE.fwsc VERSION SOUNDS_DIR OUT_DIR"""
import html
import importlib.util
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

# the project page's own sections, in the template's {{SOUNDS}} place: where the sounds come from, the controls
EXTRA = """<section>
  <div class="wrap">
    <h2>Where the sounds come from</h2>
    <p class="sub">Each lane draws a one-shot of its kind from about 560 drum sounds gathered from free sample libraries,
      all CC0, made ready for the FM-1 in advance (22.05 kHz ADPCM, trimmed and levelled) on the repository's
      <a href="https://github.com/Gadlele/dice/tree/sounds">sounds branch</a>. A whole kit is about 35 KB.</p>
    <div class="three">
      <div><h3>The libraries</h3><p><a href="https://github.com/alex-esc/sample-pi">sample-pi</a>, the
        <a href="https://github.com/stargatedaw/stargate-sample-pack">Stargate sample pack</a>,
        <a href="https://github.com/sgossner/VCSL">VCSL</a>, <a href="https://github.com/sfzinstruments/virtuosity_drums">Virtuosity
        Drums</a>, <a href="https://github.com/d0kt0r0/cybernetic-samples">cybernetic-samples</a>,
        <a href="https://github.com/sfzinstruments/karoryfer.frankensnare">Frankensnare</a> and the
        <a href="https://github.com/BillyDM/meadowlark-factory-library">Meadowlark factory library</a>.
        <a href="https://github.com/Gadlele/dice/blob/sounds/CREDITS.md">Credits</a>.</p></div>
      <div><h3>Over WiFi</h3><p>The FM-1 joins your network and downloads each sound itself over HTTPS; while a roll
        downloads, a die turns in each lane that waits, and the sound draws itself in as it arrives.</p></div>
      <div><h3>The network</h3><p>Set it from the computer on the <a href="wifi/">WiFi page</a> (USB, Chrome or Edge),
        or on the FM-1: SEL lists the networks, the password is typed on the panel. It remembers them.</p></div>
    </div>
  </div>
</section>

<section>
  <div class="wrap">
    <h2>The controls</h2>
    <p class="sub">The bottom line of every screen says what the keys do there.</p>
    <div class="features">
      <div class="feature"><h3>Steps</h3><p><b>White keys</b> the 16 steps of the page shown; <b>black keys 1–8</b>
        pick a lane and play it; <b>OCT− / OCT+</b> the page; <b>HOME</b> clears the lane.</p></div>
      <div class="feature"><h3>Knobs</h3><p><b>PRESET</b> the tempo on every screen; <b>KNOB1</b> swing, <b>KNOB2</b>
        length (1–64), <b>KNOB3</b> distortion, <b>KNOB4</b> delay; <b>ALGORITHM</b> the delay's time.</p></div>
      <div class="feature"><h3>Sounds</h3><p><b>REC</b> rolls the dice for every lane not locked, <b>ARP</b> the lane
        picked, <b>SAVE</b> locks it.</p></div>
      <div class="feature"><h3>FX held</h3><p>Punch-in on the white keys, mutes on the black keys, the knobs FILTER,
        CRUSH, THROW, DEPTH.</p></div>
      <div class="feature"><h3>SEQ</h3><p>PATTERN: <b>K1</b> density, <b>K2</b> rotate, <b>K3</b> mutate every,
        <b>K4</b> amount, <b>SELECT</b> the lane, <b>ALGO</b> feel, <b>HOME</b> orbit or drift; <b>EDIT</b> a pattern at
        random, <b>ENV</b> back.</p></div>
      <div class="feature"><h3>WiFi</h3><p><b>SEL</b> the networks, <b>GLO</b> WiFi on or off.</p></div>
    </div>
  </div>
</section>
"""


def fill(page, cfg):
    for k, v in cfg.items():
        page = page.replace("{{" + k + "}}", v)
    left = re.findall(r"\{\{[A-Z_0-9]+\}\}", page)
    if left:
        raise SystemExit(f"unfilled: {sorted(set(left))}")
    return page


def landing(version):
    """the project page, from the template, project.json and CHANGELOG.md (its newest entry must be VERSION)"""
    p = json.loads((ROOT / "web" / "site" / "project.json").read_text(encoding="utf-8"))
    spec = importlib.util.spec_from_file_location("changelog", ROOT / "tools" / "changelog.py")
    cl = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cl)
    log = cl.entries(ROOT / "CHANGELOG.md")
    if not log or log[0][0] != version:
        raise SystemExit(f"CHANGELOG.md: the newest entry must be {version}")
    feats = "\n".join(
        f'      <div class="feature" style="--c:{f.get("c", "var(--accent)")}"><h3>{html.escape(f["t"])}</h3><p>{f["p"]}</p></div>'
        for f in p["features"])
    gal = "\n".join(
        f'      <figure><img src="img/{g["img"]}" alt="{html.escape(g["t"])}" loading="lazy" width="240" height="240">'
        f'<figcaption><b>{html.escape(g["t"])}</b> · {g["p"]}</figcaption></figure>' for g in p["gallery"])
    return fill((ROOT / "web" / "site" / "landing.html").read_text(encoding="utf-8"), {
        "NAME": p["name"], "VERSION": version, "TAGLINE": html.escape(p["tagline"]), "REPO": p["repo"],
        "FONTS": p["fonts"], "THEME": p["theme"], "LEAD": p["lead"], "H1_TRACK": p["h1_track"],
        "H1_EXTRA": p["h1_extra"], "STRIPES": p["stripes"], "DOT_RADIUS": p["dot_radius"],
        "DEVICE_TITLE": p["device_title"], "DEVICE_SUB": p["device_sub"], "FEATURES_SUB": p["features_sub"],
        "FEATURES": feats, "GALLERY_SUB": p["gallery_sub"], "GALLERY": gal, "CREDITS": p["credits"], "SOUNDS": EXTRA,
        "NEWS": cl.html(log[0][2]), "NEWS_DATE": html.escape(log[0][1]),
        "VERSIONS": "\n".join(f'      <li><b>{v}</b><span>{html.escape(d)}</span>{" <em>latest</em>" if i == 0 else ""}</li>'
                              for i, (v, d, _) in enumerate(log))})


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
    (out / "index.html").write_text(landing(version), encoding="utf-8")
    for doc in ("LICENSE", "LICENSING.md"):            # (the page's footer links them)
        shutil.copy(ROOT / doc, out / "firmware" / doc)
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
