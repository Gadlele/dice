# DICE's sounds

The drum one-shots DICE (https://github.com/Gadlele/dice) downloads, ready for the M-VAVE FM-1: 22.05 kHz IMA
ADPCM, trimmed to their lane's length, levelled. Made by `tools/make_sounds.py` (on the code branches) from free sample
libraries, all CC0: see [CREDITS.md](CREDITS.md), and [manifest.json](manifest.json) for where each sound came from.

- `index.txt`: "DICE SOUNDS 1", then each lane's folder and how many sounds it has
- `<lane>/<NNNN>.dice`: a sound (dice/sounds.h: a 48-byte header, then the ADPCM data)

The FM-1 reads them from raw.githubusercontent.com/Gadlele/dice/sounds/. Sounds can be added without a new firmware:
make them again and push this branch (the numbers in a lane run from 0000 without gaps).
