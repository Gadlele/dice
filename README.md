# DICE

A drum machine firmware for the M-VAVE FM-1 that fetches its own sounds over WiFi, with no computer in between.

Eight lanes (kick, snare, clap, closed and open hat, tom, perc, cymbal) and a 16-step sequencer. Each lane draws a
random sound of its kind from an online catalog; lock the ones you like and roll the rest again.

**Status: beta, not yet tried on an FM-1.** `dice/` is the drum machine; `probe/` is a test firmware that
times the downloads.

## DICE

At the start it joins the networks it knows (SEL lists the networks; the password is typed on the panel) and rolls a
first kit. Each lane's sound is a drum one-shot of its kind, ready-made for the FM-1 (22.05 kHz IMA ADPCM, trimmed,
levelled): about 560 of them, from free sample libraries (all CC0: sample-pi, the Stargate sample pack, VCSL,
Virtuosity Drums, cybernetic-samples, Frankensnare, the Meadowlark factory library). They live on this repository's
`sounds` branch; DICE reads its index (each lane's count) and downloads a sound for each lane from
`raw.githubusercontent.com`, about 35 KB a kit, straight into RAM. Sounds can be added without a new firmware.

| Control | |
| --- | --- |
| White keys | the 16 steps of the page shown, for the lane picked: on or off |
| Black keys 1–8 | pick a lane (and play it) |
| OCT- / OCT+ | the page of 16 steps (up to four: 64 steps) |
| SELECT | the lane, too |
| PRESET | the tempo (50–220 BPM), on every page |
| KNOB1 / KNOB2 | the swing (50 % straight to 75 %) / the steps in the pattern (1–64; longer, the new steps repeat the pattern) |
| KNOB3 / KNOB4 | DIST, a distortion on the whole mix (0 clean) / the delay's send |
| ALGORITHM | the delay's time: 1/32, 1/16 triplet, 1/16, 1/8 triplet, 1/8, 1/4 triplet, 1/8 dotted, 1/4 |
| PLAY | start, stop |
| REC | the dice: every lane not locked gets a new sound |
| ARP | a new sound for the lane picked |
| SAVE | lock the lane picked (the dice leaves it) |
| HOME | clear the lane's steps |
| **FX held** | **PUNCH-IN**, Felucca's: the white keys hold REPEAT 1/8 1/16 1/32, REVERSE, LPF, HPF, TAPE STOP, FREEZE, OCT UP, OCT DN, FLANGER, PHASER, DIST THROW, ECHO THROW; black keys 1–8 mute their lane; the knobs are FILTER, CRUSH, THROW, DEPTH |
| **SEQ** | **PATTERN**, Fantasma 2.0's generator: KNOB1 DENS (a whole kit as euclidean rhythms; back to OFF, your own pattern as it was), KNOB2 ROT, SELECT the lane they write (or ALL: choosing changes no step), KNOB3 MUTATE EVERY 1–16 turns, KNOB4 AMOUNT, ALGORITHM FEEL, HOME ORBIT / DRIFT; EDIT a pattern at random, ENV back to the one dialled; OCT- / OCT+ the page as on the main page, the whole pattern drawn small |
| SEL / GLO | the WiFi networks / WiFi on or off |

The keys light the lane's steps on the page; the step playing blinks. The screen shows the eight lanes, each with its
sound drawn behind its name (a padlock when it is locked), the step playing as a lit column, the sound of the lane
picked and the four knobs drawn as on the panel (what each does, its value); while a roll downloads, a die turns in
each lane that waits, and a sound draws itself in as it arrives; the bottom line says what the keys do ("REC: dice");
how long a roll took shows for a moment at the bottom. PUNCH IN draws the effect held (several side by side);
PATTERN lists its values (the four knobs first) over the whole pattern. At power-on a die in 3D tumbles in, lands on six and its pips light like a sequencer's steps; then it stays, still and faint, behind the WiFi pages. While playing, the header's die swells on each beat and a thin line in the kick's colour lights on each kick. The type is Barlow; the WiFi page shows the RAM (the heap now and its most
during the last download) and whether the effects got their buffers. Nothing is saved yet: the pattern and the kit
start over at each power-on.

The effects: a distortion on the whole mix (a soft saturation, before the delay) and a delay in time with the tempo,
dark as a tape's (until 0.5 a light reverb stood where the distortion is); their
buffers (about 32 KB with PUNCH-IN's) are taken at the start, before WiFi, and DICE says so if they could not be.

The platform is [fm1-base](https://github.com/charlesvestal/fm1-base) (`base/`, a submodule); the WiFi and the
HTTPS connection are [COSMOS](https://github.com/Gadlele/COSMOS)'s; the sounds are made by
`tools/make_sounds.py` (with [dr_flac](https://github.com/mackron/dr_libs) and ffmpeg, on a computer).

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
