#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 the DICE contributors
"""DICE's sounds, ready for the FM-1: drum one-shots gathered from free sample libraries (CC0 all), a lane each,
converted by dice/conv.c (through tools/sound_conv.c) and laid out as dice/sounds.h says, for the "sounds" branch.

  tools/make_sounds.py CACHE_DIR OUT_DIR

CACHE_DIR keeps the libraries' clones (only the files used are fetched); OUT_DIR gets the lanes' folders,
index.txt, manifest.json (every sound: its lane, number, source, path, licence) and CREDITS.md. Needs git, ffmpeg
and a C compiler. The same inputs give the same output: the libraries are pinned to a commit, the choice has no
randomness.

The choice, from each library (CAP sounds at most): its drum hits are given a lane by their names and folders
(LANE_RULES); hits that are one sound at several levels or takes (velocity layers, round robins, microphones) are
one group, of which the middle level is taken first; then the lanes take turns, a group each, until the cap, so a
library gives every lane it has a share. Sounds that are not percussive (the loudest moment late, no attack) or
are near silent are left out after decoding."""
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LANES = ["kick", "snare", "clap", "hatc", "hato", "tom", "perc", "cym"]
# each lane's longest sound (ms) and peak (/256): dice/app.c's LANE table
LANE_MS = [500, 400, 300, 120, 500, 450, 300, 600]
LANE_LEVEL = [256, 230, 205, 154, 140, 218, 180, 140]
AUDIO = re.compile(r"\.(wav|flac|ogg|aif|aiff)$", re.I)

# ---- the libraries
LIBS = [
    dict(key="sample-pi", url="https://github.com/alex-esc/sample-pi", commit="f14596be37abf227bf77d198c9b0b60d9eb4dca9",
         cap=100, licence="CC0-1.0", credit="Sonic Pi's samples (Sam Aaron and the Sonic Pi contributors), as sample-pi",
         take=lambda p: p.startswith("drums/one-shots/")),
    dict(key="stargate", url="https://github.com/stargatedaw/stargate-sample-pack",
         commit="dbfd6ec52d4ed53b60bdbea5fc6adf295127c027", cap=100, licence="CC0-1.0",
         credit="Stargate sample pack (Fugue State Audio, Karoryfer Samples, microlag, freesound CC0 uploads)",
         take=lambda p: re.search(r"/(drums|kicks|hats|cymbals|hihats|snares|toms|percussion|One-Shots)/", p) is not None
         and "/loops/" not in p.lower()),
    dict(key="vcsl", url="https://github.com/sgossner/VCSL", commit="c1ea7bcc3c7309650ab0da9d15c9cd1fbc4a4c7e",
         cap=100, licence="CC0-1.0", credit="Versilian Community Sample Library (Sam Gossner and contributors)",
         take=lambda p: (p.startswith("Membranophones/") or p.startswith("Idiophones/"))
         and not re.search(r"_(Hi|Close|Far|Room)\.\w+$", p) or re.search(r"Hi-Hat", p) is not None),
    dict(key="virtuosity", url="https://github.com/sfzinstruments/virtuosity_drums",
         commit="9f04cf9a734527edfbb0a4eee1f674e45bbf71bc", cap=100, licence="CC0-1.0",
         credit="Virtuosity Drums (Versilian Studios)",
         take=lambda p: p.startswith("Samples/mid/") or p.startswith("Samples/perc/mid/")),
    dict(key="cybernetic", url="https://github.com/d0kt0r0/cybernetic-samples",
         commit="47b394009fbd75a6a43215f5753f66c365bf70e1", cap=100, licence="CC0-1.0",
         credit="cybernetic-samples (the Cybernetic Orchestra)", take=lambda p: p.startswith("sounds/"), per_folder=6),
    dict(key="frankensnare", url="https://github.com/sfzinstruments/karoryfer.frankensnare",
         commit="9151c2d79fcbb73c65d63f78918d4ba7abc91a81", cap=50, licence="CC0-1.0",
         credit="Frankensnare (Karoryfer Samples)", take=lambda p: "/top/" in p),
    dict(key="meadowlark", url="https://github.com/BillyDM/meadowlark-factory-library",
         commit="9e99c929508cd6c59bffd8cd953525b712bf9af1", cap=100, licence="CC0-1.0",
         credit="Meadowlark factory library (Billy Messenger and contributors)", take=lambda p: True),
]

# ---- a lane from a path: the first rule that fits (None: not a drum hit DICE wants)
NOT_DRUMS = re.compile(r"(timpani|marimba|xylophone|vibraphone|glockenspiel|balafon|kalimba|mbira|nyunga|wine|tubular|"
                       r"hand chimes|piano|organ|\borg/|harm/|bajo|cuerdas|strum|water|warble|italian|lovebird|elevator|"
                       r"mixing|crackling|falls|efecto|echobeat|contratiempos|jaguar|custom/|/bus/|/rad/|vocal|voice|"
                       r"shotgun|december|excuse|fantastic|hope_it|life_goes|one_two|praise|pretty_cool|shine_|insane|"
                       r"word_up|check_this|drum_roll|/roll/|loop|synth-fx|guitar|_roll|sizzle|chime_bar|wind|"
                       r"tabla_tun|tabla_ghe[2-7]|tabla_tas|tabla_na_o)", re.I)
HAT = re.compile(r"(hi-?hat|hihat|\bhh|/hh/|_hh_|hats?/|\bhat[-_]|[-_]hat\b|hatclsd|hatopen|cymbal/closed|cymbal/open|"
                 r"cymbal_closed|cymbal_pedal|cymbal_open|icshaker|^/sounds/oh/)", re.I)
HAT_OPEN = re.compile(r"(open|half|_34|splash|hatopen|hito\b|hito_|hitoc|loose|^/sounds/oh/)", re.I)
RULES = [
    ("clap", re.compile(r"(clap|snap(?!py)|ovenclaps|/slap/)", re.I)),
    ("kick", re.compile(r"(kick|bass ?drum|bassdrum|\bbd[_\d]|/bd_|expbd|foldbd|sub-a|/kicks?/)", re.I)),
    ("snare", re.compile(r"(snare|sn_|/sn/|tarola|snr)", re.I)),
    ("tom", re.compile(r"((?<!cus)tom\b|toms?/|_tom|tom_|hitom|lotom|midtom|htom|ltom|floor|tabla_ghe|tabla_na\b|medieval_drum)",
                       re.I)),
    ("perc", re.compile(r"(cowbell|agogo|clave|maraca|shaker|cabasa|tambourine|tamb|guiro|guira|woodblock|wood block|"
                        r"conga|tumba|bongo|cajon|darbuka|frame drum|rim|block|perc|tabla|glitch|robot|metal|anvil|bones|"
                        r"chain|sword|pitchfork|antlers|teeth|shoemaker|zap|8bit|fmperc|elec_|knob|kettle|measurecup|"
                        r"tablehit|sharpener|squeak|nutcrack|stool|chair|bdoor|cabinet|fridge|football|ftstep|ftang|"
                        r"lxpaper|bbox|i7|fizzypop|litefix|mstand|ping|s4|sspro|whitechair|blackchair|bperc|nperc|"
                        r"brake|triangle|gong)", re.I)),
    ("cym", re.compile(r"(crash|ride|cymbal|splash|china|bell|till|impact|fgong)", re.I)),
]


def lane_of(path):
    p = "/" + path
    if NOT_DRUMS.search(p):
        return None
    if HAT.search(p) and not re.search(r"(crash|ride|china)", p, re.I):
        return "hato" if HAT_OPEN.search(p) else "hatc"
    if re.search(r"(triangle|cowbell|agogo|clave)", p, re.I):  # (bells that are percussion, before CYM's "bell")
        return "perc"
    for lane, rx in RULES:
        if lane == "perc" and re.search(r"(crash|ride|cymbal|splash|china|fgong)", p, re.I):
            continue                                           # (a cymbal is a cymbal, whatever its folder)
        if rx.search(p):
            return lane
    return None


# a group: the same hit at several levels or takes (velocity layers vl3, v2; round robins rr1; a take -001; a mic)
VARIANT = re.compile(r"([_-](vl?|rr|dyn|v)\d+|[_-]\d{3}|_(mid|main|hi|lo)|\d+)(?=[_.-]|$)", re.I)


def group_of(path):
    name = Path(path).name
    stem = re.sub(r"\.\w+$", "", name)
    return str(Path(path).parent / VARIANT.sub("", stem))


def level_of(path):                                            # its velocity layer, 0 when none
    m = re.search(r"[_-]vl?(\d+)", Path(path).name, re.I)
    return int(m.group(1)) if m else 0


def git(*args, cwd=None, capture=True):
    r = subprocess.run(["git", *args], cwd=cwd, capture_output=capture, text=True)
    if r.returncode:
        raise SystemExit(f"git {' '.join(args)}: {r.stderr.strip()}")
    return r.stdout


def clone(lib, cache):
    d = cache / lib["key"]
    if not (d / ".git").exists():
        d.mkdir(parents=True, exist_ok=True)
        git("init", "-q", cwd=d)
        git("remote", "add", "origin", lib["url"], cwd=d)
    git("-c", "protocol.version=2", "fetch", "-q", "--depth", "1", "--filter=blob:none", "origin", lib["commit"], cwd=d)
    return d


def fetch(d, commit, paths):                                   # the files' contents, in one batch
    with tempfile.NamedTemporaryFile("w", delete=False) as f:
        f.write("\0".join(paths))
    git("-c", "advice.detachedHead=false", "checkout", "-q", commit, "--pathspec-from-file=" + f.name,
        "--pathspec-file-nul", "--", cwd=d)


def decode(src, dst):                                           # anything ffmpeg reads -> 44.1 kHz FLAC, the first 4 s
    r = subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", str(src), "-t", "4", "-ar", "44100",
                        "-sample_fmt", "s16", "-c:a", "flac", str(dst)], capture_output=True)
    return r.returncode == 0


def percussive(flac):                                           # loudest within its first 80 ms, and not near silent
    r = subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(flac), "-ac", "1", "-f", "s16le", "-"],
                       capture_output=True)
    import array
    a = array.array("h")
    a.frombytes(r.stdout[: len(r.stdout) // 2 * 2])
    if not a:
        return False
    peak = max(abs(v) for v in a)
    start = next((i for i, v in enumerate(a) if abs(v) > peak * 0.05), 0)
    early = max((abs(v) for v in a[start:start + 3528]), default=0)
    return peak > 330 and early >= peak * 0.5


def choose(lib, files):
    """the library's hits by lane and group; the lanes take turns, a sound each: first a sound of each group (its middle
    level), then the groups' other levels, until the cap"""
    groups = {}
    for p in files:
        lane = lane_of(p)
        if lane:
            groups.setdefault((lane, group_of(p)), []).append(p)
    for k in groups:                                           # the middle level first, then the others outwards
        g = sorted(groups[k], key=lambda p: (level_of(p), p))
        mid = len(g) // 2
        groups[k] = sorted(g, key=lambda p: (abs(g.index(p) - mid), p))
    queue = {}                                                 # each lane: its groups' first, then their next ..
    for rank in range(64):
        for (lane, grp), g in sorted(groups.items()):
            if rank < len(g):
                queue.setdefault(lane, []).append(g[rank])
    order = []
    per_folder = lib.get("per_folder")
    while any(queue.values()):                                 # the lanes take turns: a fair share each
        for lane in LANES:
            if queue.get(lane):
                order.append((lane, queue[lane].pop(0)))
    if per_folder:                                             # (a folder of one object: a few of it)
        seen, kept = {}, []
        for lane, p in order:
            f = str(Path(p).parent)
            if seen.get(f, 0) < per_folder:
                seen[f] = seen.get(f, 0) + 1
                kept.append((lane, p))
        order = kept
    return order


def main(cache, out):
    cache, out = Path(cache).resolve(), Path(out).resolve()
    cache.mkdir(parents=True, exist_ok=True)
    if out.exists():
        shutil.rmtree(out)
    for lane in LANES:
        (out / lane).mkdir(parents=True)
    conv = cache / "sound_conv"
    subprocess.run(["cc", "-O1", "-w", "-o", str(conv), str(ROOT / "tools" / "sound_conv.c")], check=True)
    work = cache / "work"
    work.mkdir(exist_ok=True)
    made = {lane: [] for lane in LANES}
    for lib in LIBS:
        d = clone(lib, cache)
        files = [p for p in git("ls-tree", "-r", "--name-only", lib["commit"], cwd=d).splitlines()
                 if AUDIO.search(p) and lib["take"](p)]
        order = choose(lib, files)
        got, tried = [], 0
        while len(got) < lib["cap"] and tried < len(order):
            batch = order[tried:tried + max(20, (lib["cap"] - len(got)) * 2)]
            tried += len(batch)
            fetch(d, lib["commit"], [p for _, p in batch])
            for lane, p in batch:
                if len(got) >= lib["cap"]:
                    break
                flac = work / "in.flac"
                if not decode(d / p, flac) or not percussive(flac):
                    continue
                li = LANES.index(lane)
                name = re.sub(r"[^A-Za-z0-9_.+-]", "_", Path(p).stem)[:23]
                tmp = work / "out.dice"
                r = subprocess.run([str(conv), str(flac), str(tmp), str(li), str(LANE_MS[li] * 22050 // 1000),
                                    str(LANE_LEVEL[li]), name, lib["key"][:11]], capture_output=True, text=True)
                if r.returncode:
                    continue
                got.append(dict(lane=lane, src=lib["key"], path=p, name=name, samples=int(r.stdout),
                                data=tmp.read_bytes()))
        by = {}
        for g in got:
            by[g["lane"]] = by.get(g["lane"], 0) + 1
        print(f"{lib['key']:12s} {len(got):4d}  " + "  ".join(f"{l} {by.get(l, 0)}" for l in LANES))
        for g in got:
            made[g["lane"]].append(g)
    manifest = []
    for lane in LANES:
        for i, g in enumerate(made[lane]):
            (out / lane / f"{i:04d}.dice").write_bytes(g["data"])
            lib = next(x for x in LIBS if x["key"] == g["src"])
            manifest.append(dict(lane=lane, n=i, name=g["name"], source=lib["key"], repo=lib["url"],
                                 commit=lib["commit"], path=g["path"], licence=lib["licence"], samples=g["samples"]))
    (out / "index.txt").write_text(SND_INDEX + "\n" + "".join(f"{l} {len(made[l])}\n" for l in LANES))
    (out / "manifest.json").write_text(json.dumps(manifest, indent=1) + "\n")
    credits = ["# DICE's sounds", "",
               "Drum one-shots for DICE (https://github.com/Gadlele/dice), converted for the M-VAVE FM-1 (22.05 kHz IMA",
               "ADPCM, trimmed, levelled) by tools/make_sounds.py. Every source is CC0 1.0 (public domain dedication):",
               "no attribution is required, and these are given with thanks. manifest.json says where each sound came",
               "from.", "", "| Source | Sounds | Licence | Repository (commit) |", "| --- | --- | --- | --- |"]
    for lib in LIBS:
        n = sum(1 for m in manifest if m["source"] == lib["key"])
        credits.append(f"| {lib['credit']} | {n} | {lib['licence']} | {lib['url']} ({lib['commit'][:7]}) |")
    (out / "CREDITS.md").write_text("\n".join(credits) + "\n")
    total = sum(len(v) for v in made.values())
    print(f"{'total':12s} {total:4d}  " + "  ".join(f"{l} {len(made[l])}" for l in LANES))


SND_INDEX = "DICE SOUNDS 1"

if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
