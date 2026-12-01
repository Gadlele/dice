# DICE

A drum machine firmware for the M-VAVE FM-1 that fetches its own sounds over WiFi, with no computer in between.

Eight lanes (kick, snare, clap, closed and open hat, tom, perc, cymbal) and a 16-step sequencer. Each lane draws a
random sound of its kind from an online catalog; lock the ones you like and roll the rest again.

**Status: a first version, not yet tried on an FM-1.** `dice/` is the drum machine; `probe/` is a test firmware that
times the downloads.

## DICE

At the start it joins the networks it knows (SEL lists the networks; the password is typed on the panel) and rolls a
first kit. Each lane's sound is a [sample-pi](https://github.com/alex-esc/sample-pi) one-shot (CC0) of its kind,
downloaded as FLAC from `raw.githubusercontent.com` (only the start of the file it can use) and decoded on the FM-1
as it arrives: mono, 22.05 kHz, trimmed to the lane's length, IMA ADPCM in RAM (about 40 KB a kit).

| Control | |
| --- | --- |
| White keys | the 16 steps of the lane picked: on or off |
| Black keys 1–8 | pick a lane (and play it) |
| SELECT | the lane, too |
| KNOB1 / KNOB2 | the tempo (50–220 BPM) / the steps in the pattern (1–16) |
| PLAY | start, stop |
| REC | the dice: every lane not locked gets a new sound |
| FX | a new sound for the lane picked |
| SAVE | lock the lane picked (the dice leaves it) |
| HOME | clear the lane's steps |
| SEL / GLO | the WiFi networks / WiFi on or off |

The keys light the lane's steps; the step playing blinks. The screen shows the eight lanes, the sound of the lane
picked, and how long the last roll took. Nothing is saved yet: the pattern and the kit start over at each power-on.

The platform is [fm1-base](https://github.com/charlesvestal/fm1-base) (`base/`, a submodule); the WiFi and the
HTTPS connection are [COSMOS](https://github.com/Gadlele/COSMOS)'s; the FLAC decoder is
[dr_flac](https://github.com/mackron/dr_libs), with its 64-bit products moved out of line for the FM-1's CPU
(felucca-bsp `docs/CPU.md`).

## DICE PROBE

It joins a network (pick it with SEL, type the password on the panel), then fetches real sample-pi files from
`raw.githubusercontent.com` over HTTPS and shows:

| Row | What it measures |
| --- | --- |
| 1 UN SUONO | one 19 KB sample from nothing: DNS, TCP, TLS, the file (rolling one lane) |
| 2 KIT 8 SUONI | eight files, 418 KB of FLAC, on one connection, and the average speed |
| 3 FILE LUNGO | one 323 KB file: the steady speed, without the handshake |
| STIMA KIT PRONTO 40 KB | the handshake plus 40 KB at that speed: a converted kit |
| FLASH 40 KB SCRITTI | 40 KB erased and written into the flash's data area |
| RAM LIBERA | the biggest block of RAM left beside WiFi |

PLAY runs the tests again, SEL lists the networks, REC turns WiFi on and off. The server's certificate is not
checked (as in COSMOS).

## Build and install

See [docs/BUILDING.md](docs/BUILDING.md).

## Licence

DICE is free software under the [GNU General Public License v3.0](LICENSE) (GPL-3.0-only). The code it includes from
others keeps its own licence: see [LICENSING.md](LICENSING.md).

M-VAVE and FM-1 are trademarks of their owners. DICE is an independent project.
