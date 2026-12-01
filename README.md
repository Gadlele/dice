# DICE

A drum machine firmware for the M-VAVE FM-1 that fetches its own sounds over WiFi, with no computer in between.

Eight lanes (kick, snare, clap, closed and open hat, tom, perc, cymbal) and a 16-step sequencer. Each lane draws a
random sound of its kind from an online catalog; lock the ones you like and roll the rest again.

**Status: measuring.** Nothing plays yet. The first thing in this repository is `probe/`, a test firmware that
answers one question: how long does the FM-1 take to fetch a kit from the internet?

## The plan

- **The sounds** come from [sample-pi](https://github.com/alex-esc/sample-pi) (CC0), sorted by kind. They are
  converted once, on this repository's site: 22.05 kHz IMA ADPCM, trimmed to a length per lane, with an index by
  category. The FM-1 only downloads and stores them; it converts nothing.
- **A kit** is about 35–45 KB. It sits in RAM beside WiFi while you roll, so a lane can change while the sequencer
  plays, and goes into flash when you keep it.
- **The platform** is [fm1-base](https://github.com/charlesvestal/fm1-base) (`base/`, a submodule); the WiFi and the
  HTTPS connection are [COSMOS](https://github.com/Gadlele/COSMOS)'s.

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
