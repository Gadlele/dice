# Changelog

DICE's versions, newest first. All of them are betas: none has been tried on an FM-1 yet.

## 0.10 — 2026-12-02

- **The reverb is back** on KNOB3, in the distortion's place: a simple one, a short room (Freeverb's four combs and
  two all-passes, mono), twice as present as before 0.5; it starts at 20. PUNCH-IN's DIST THROW is REV THROW again.

## 0.9.9 — 2026-12-02

- **Louder, still clean**: a compressor on the master holds the drums' peaks down (8:1 over about -29 dBFS, letting
  go in about 45 ms) and brings the rest up by 8 dB, under a soft ceiling at about -15 dBFS (0.9.8 peaked up to
  -14.5, clean). In the simulator, on the same three kits: about 7 dB louder on average than 0.9.8, peaks no higher.

## 0.9.8 — 2026-12-02

- **Clean at full volume**: the output is 12 dB lower. On the FM-1, MASTER past half distorted in headphones
  (the audio's load was under 20 % with no dropouts: the level, not the processor); full MASTER now gives what half
  gave. The emulator is quieter by as much.

## 0.9.7 — 2026-12-02

- **The output kept within 24 bits**: past -4 dBFS a loud mix now bends softly towards full scale. The FM-1
  wraps what goes past full scale instead of clipping it, which crackles.
- The WiFi page (SEL) shows the audio's load (CPU %) and its dropouts since the start (XRUN), to find what makes a
  loud pattern sound bad on the FM-1.

## 0.9.6 — 2026-12-02

- **More delay times**: ALGORITHM picks 1/32, 1/16 triplet, 1/16, 1/8 triplet, 1/8, 1/4 triplet, dotted 1/8 or 1/4
  (it was 1/16, 1/8, dotted 1/8, 1/4), and the screen says the time chosen ("ALGO: DELAY TIME 1/8T").

## 0.9.5 — 2026-12-02

- **The beat on screen**: the small die in the header swells and lights on every beat, white on the bar's first;
  under the header a thin line in the kick's colour lights on each kick and fades over the next two steps.

## 0.9.4 — 2026-12-02

- The die no longer turns behind the screens: it stays, still and faint, behind the WiFi pages alone.

## 0.9.3 — 2026-12-02

- **The die, in 3D**: at power-on a die tumbles in, bounces, lands on six and turns to face you; the six's
  pips, two rows of three, light in turn like a sequencer's steps, then all together as DICE appears. Then the same die stays on every screen as a watermark,
  faint behind everything: it turns a quarter a bar, swells on each beat, and tumbles while a roll downloads.
- **WiFi from the computer**: the site's WiFi page sets the FM-1's network over USB (Chrome or Edge), the password
  typed on the computer's keyboard.

## 0.9.2 — 2026-12-02

- PATTERN lists its values as text, without bars.

## 0.9.1 — 2026-12-02

- PATTERN lists its values again over the whole pattern, the four knobs first (density, rotate, mutate every,
  amount), then SELECT, ALGO and HOME.
- The main screen's last line: `REC: dice  ARP: lane  SAVE: lock  SEQ: pattern`.

## 0.9 — 2026-12-02

- **A livelier screen**: each lane's sound drawn behind its name, a padlock on the locked lanes, the step playing
  as a lit column, the steps as rounded boxes, the four knobs as arcs as on the panel; a die turns in each lane while
  its sound downloads, and the sound draws itself in as it arrives.
- **PUNCH IN** draws the effect held, big; several held show side by side.
- The keys' lines say what each key does (`REC: dice`); DICE in the middle of the header.
- The type is Barlow.

## 0.8 — 2026-12-02

- **PRESET** is the tempo on every page; **KNOB1** the swing (50 % straight to 75 %).
- The main screen shows the four knobs and their values.

## 0.7 — 2026-12-02

- Choosing PATTERN's lane changes no step.

## 0.6 — 2026-12-02

- DENS back to OFF gives your own pattern back.

## 0.5 — 2026-12-02

- A distortion in the reverb's place (KNOB3), and DIST THROW among the punch-in effects.

## 0.4 — 2026-12-02

- PATTERN's grid centred, the lane picked on a lighter band.

## 0.3 — 2026-12-02

- 64 steps on the PATTERN page too: OCT- / OCT+ move between pages, the whole pattern drawn small.

## 0.2 — 2026-12-02

- **About 560 ready-made sounds** from free (CC0) libraries: sample-pi, the Stargate sample pack, VCSL, Virtuosity
  Drums, cybernetic-samples, Frankensnare and the Meadowlark factory library, ready for the FM-1 in advance.
- A short guide in the emulator.

## 0.1 — 2026-12-01

The first beta: eight lanes whose sounds the FM-1 downloads itself over WiFi, at random by kind, with locks; a
sequencer of up to 64 steps; a delay in time with the tempo; Felucca's punch-in effects; Fantasma 2.0's pattern
generator; DICE PROBE, which times the downloads.
