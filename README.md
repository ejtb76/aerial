# AERIAL

A synth for the M-VAVE FM-1 that the Wi-Fi in the air plays, by Presethead. The FM-1's Wi-Fi receiver listens to one
channel and counts what it hears. Through a mod matrix of eight slots, those readings choose the notes: in a scale,
and only on the steps of a clock (AERIAL's own, or a MIDI clock it follows). They also move the filter, the noise
bursts, the crackle, the crusher and the effects. The keys choose the root and so the key, so AERIAL fits with what
else is playing.

- **Install:** [ejtb76.github.io/aerial](https://ejtb76.github.io/aerial/) (Chrome or Edge, FM-1 on USB); or with
  Python, see [Installing](#installing)
- **Identity:** `FM-1_819XXYYZZ` (0.3.1 is `FM-1_819000301`)
- **Licence:** GPL-3.0-only (see [LICENSE](LICENSE)). Every sound is synthesized.
- **Built on:** [fm1-base](https://github.com/charlesvestal/fm1-base) and felucca-bsp, from Felucca by Leo Kuroshita
  (Hügelton Instruments), with fm1-base's own Bluetooth and Wi-Fi stacks from Optimist by Henri David. Its installer
  can always put M-VAVE's own firmware back.
- **The air:** AERIAL only listens to Wi-Fi. It never joins a network and sends nothing over it.

## The air: five sources

AERIAL never joins a network. It listens to one Wi-Fi channel and turns what it hears into five sources:

| Source | What it is |
| --- | --- |
| **TRAFFIC** | Wi-Fi frames received per second, from every network on the channel |
| **SIGNAL** | The signal (dBm) of the busiest transmitter, usually your router |
| **NOISE** | False CCA per second: radio energy the receiver heard that was not a frame |
| **BUSY** | How much of the time the channel is busy |
| **ERRORS** | Bad frames (CRC and PHY errors) per second |

AERIAL also has three sources of its own:

- **LFO:** a sine.
- **RANDOM:** a new value once per LFO cycle, glided to.
- **CRACKLE:** sparse spikes, each of a random height, falling away over CRK DECAY (5 to 200 ms). CRK SYNC lets them
  come anywhere (FREE) or only on the clock's 1/16 or 1/32 grid. CRACKLE sets how often: up to about 30 a second
  free, or the chance per grid point. Sent to CUTOFF they blip the filter; to VOLUME with a negative amount they make
  the voice stutter. This replaces the audible clicks of earlier versions.

Each air source is ranged by what it did lately. Its range widens at once when a reading goes beyond it and narrows
again over RANGE (1 to 120 s). So a source spans 0 to 1 whatever the room's level, and a steady one sits in the middle.

## The landing page

AERIAL starts silent and says LISTENING... until the Wi-Fi receiver hears the air (a few seconds: Bluetooth starts the
radio first, and its start holds the sound a moment). Then the voice fades in and the pattern starts from the bar's
beginning, so what plays first is already the air's. It sends no Start then: an FM-1 switched on does not start the
others. Without the air after 8 seconds (a radio that cannot start), it plays anyway.

It starts with the patch kept by SAVE alone. Loading a preset (SEL + key) does not change that: to start with a
preset, load it and press SAVE alone. With no patch kept (the first start, or one saved by a version too old to read),
it throws everything as ARP does, once the air is heard, the air's first readings seeding the dice (the start's timing
alone is much the same every time, and so would the throw be). SAVE is lit then: press it to keep the throw.

AERIAL opens on a picture of the sound: a landscape of points, seen from above at an angle (isometric), drifting away
from you. The front row is now; about ten times a second a new one comes in and the older ones move back.

- **Hills:** each of the eight sources is a hill at its own place across the field, as high as the source is.
- **The settings shape it:** RESO narrows the hills, CUTOFF sets how high the relief rises, and the envelope lifts the
  whole field. OSC and WAVE lay a ripple of their own over it, and a gap presses it flat.
- **Notes:** each step that plays sends a wave from its note's place (low notes left, high right). The wave spreads
  as it moves back, a wake through the field.
- **Colour:** by height, from deep violet through blue and cyan to warm white; far points are dimmer and smaller.

Above the field: AERIAL, the note playing, the tempo and a dot for every step that plays. Below it: the key, and
ARP=RANDOMIZE as a reminder.

ALGORITHM chooses how the field is drawn, ARP throws one too, and SAVE keeps the choice:

- **TERRAIN:** the isometric landscape of points.
- **RIDGES:** each row a line across, seen from the front; the newest at the bottom, the older ones higher up and
  behind it.
- **RINGS:** each row a ring around the middle, the newest the innermost, the older ones spreading out like waves.
- **MOSAIC:** the field from above, a coloured tile for each point, time running down the screen.

SEL held + ALGORITHM chooses the palette, from the field's low to its high: AERIAL (violet, blue, cyan, warm white),
EMBER (dark red, orange, yellow, white), AURORA (teal, green, light green, lilac), DUSK (purple, magenta, salmon,
peach), ICE (steel blue to ice white) and MOSS (dark green, olive, moss, cream). ARP throws one too, and SAVE keeps it. ARP
throws everything (as on MOD MATRIX), PRESETS changes the scale, the keys and presets work as everywhere, and SELECT
goes on to MOD MATRIX and the other pages.

## The mod matrix

The second page. It has eight slots, each `SOURCE > DESTINATION`:

- **AMOUNT:** -100 to +100.
- **SMOOTH:** how slowly the slot follows its source, from at once up to 10 s.
- **Live meters:** each row shows its source's level and the share it passes on.

The destinations:

- **PITCH:** which note a step plays. 0 is the root, a full amount reaches SPAN octaves above it, always on a note of
  the scale.
- **DIV:** the steps' division, moved up to 4 places along 1/1, 1/2, 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32 (a positive
  amount: faster). A new division takes up its own grid counted from the bar's start, so it stays in time with the
  clock. The STEP page shows what plays now beside DIV, for example 1/8>1/16.
- **DENSITY:** the chance that a step plays.
- **GAP:** the chance that a step is silent.
- **BURST:** the chance of a noise burst on a step that plays, and its level.
- **CRACKLE:** how often the crackle source spikes.
- **CRUSH.**
- **CUTOFF, RESO, WAVE, DETUNE, NOISE, DRIVE:** the voice and its filter.
- **ATTACK, DECAY:** the envelope.
- **DLY THROW, DLY FB, REV THROW, REV SIZE, REV DAMP:** the effects.
- **VOLUME.**

A new patch plays from the start:

- TRAFFIC > PITCH
- BUSY > DENSITY
- ERRORS > CRACKLE (how often it spikes)
- RANDOM > BURST
- NOISE > CUTOFF
- SIGNAL > REV SIZE
- CRACKLE > CUTOFF
- NOISE > REV THROW

On every page a white tick on a parameter's bar shows where the matrix has moved it.

## Steps, scale and clock

- **DIV:** a step every 1/1, 1/2, 1/4, 1/8, 1/16 or 1/32, or 1/8 or 1/16 triplets.
- **What a step does:** it plays with the chance DENSITY gives it. A step that plays takes the matrix's PITCH as it
  is at that moment and rounds it to a note of the scale. It starts the envelope (STEP mode) and, with the chance
  BURST gives, a noise burst. So the air changes the notes only in time and in key. With the chances DLY THROW and
  REV THROW the step is thrown whole into the delay or the reverb until the next step: bursts of echo and of space
  on single notes.
- **GAP:** any step, played or not, is silent with the chance GAP. The voice closes until the next step, with 5 ms
  ramps. The gap is before the effects, so the delay's and the reverb's tails ring on in the silence.
- **SCALE** (PRESETS, on any page): eleven scales (major, minor, dorian, phrygian, lydian, mixolydian, harmonic minor,
  pentatonic major, pentatonic minor, blues, chromatic), then eleven chords (MAJ, MIN, MAJ7, MIN7, DOM7, SUS2, SUS4,
  ADD9, MIN9, DIM7, 5TH). With a chord the notes are its tones only, and every key you press is a new chord on that
  root: play a chord progression on the keys.
- **SLIDE:** the chance that a step that plays slides to its note, as a 303's slide: in 60 ms, in a straight line,
  landing exactly on the note. Every other step jumps to its note at once, so every note is on its pitch. (Before,
  this was GLIDE, a time; a patch saved then reads its GLIDE as the chance.)
- **ORDER:** which note a step plays. AIR: the matrix's PITCH as it is then (0 the root, a full amount the top of the
  span). UP, DOWN, UP/DN: an arpeggio, the next tone of the scale or chord at every step that plays, over SPAN
  octaves; the matrix's PITCH moves the whole pattern along the tones, so the air still plays it.
- **SPAN:** 1 to 3 octaves above the root.
- **The root:** the key you press. Key F3 gives F2, and OCT- / OCT+ move the keys an octave. The root is the scale's
  tonic and its lowest note: press A with SCALE on MINOR for A minor. A MIDI note does the same.
- **The clock:** AERIAL runs on its own TEMPO (40 to 240 BPM) until a MIDI clock comes in (USB, the TRS jack or
  Bluetooth). Then it follows that clock, with the delay-locked loop GABBERKIX, Amenity and FMLarynx use; the header
  shows EXT and the tempo found. A Start puts a step on its first pulse, and Continue goes on where it was. A Start
  always turns the voice on, however AERIAL was stopped (by a Stop or by PLAY); it fades in within 30 ms, so the first
  beat is there. After a Stop the voice fades out and the steps wait (the header shows STOP), until the next Start or
  until you press PLAY to go back to AERIAL's own tempo. Half a second without pulses and no Stop: AERIAL's own clock
  runs on.
- **Sending the clock:** while AERIAL runs on its own tempo, it sends MIDI clock to USB and Bluetooth, each pulse at
  the moment it is heard, so another FM-1 (GABBERKIX, FMLarynx, Amenity) or a DAW follows AERIAL. PLAY on sends
  Start, and AERIAL's bar starts again with it; PLAY off sends Stop.
- **THRU:** everything that comes in (but SysEx) goes on at once to the other outputs, never back where it came from,
  so FM-1s can be chained. Incoming clock is held back while AERIAL sends its own.

## The sound

- **The voice:** two oscillators of the type OSC, DETUNE between them, an INTERVAL for the second (unison, +5th,
  +oct, -oct, +4th), a sine SUB an octave down, NOISE, VOLUME. WAVE moves each type's
  character, and it is a matrix destination:

  | OSC | WAVE 0 | WAVE 100 |
  | --- | --- | --- |
  | **SAW>SQR** | saw | square |
  | **PULSE** | square | a narrow needle (PWM) |
  | **FOLD** | a sine (a folded triangle) | many folds, bright |
  | **SYNC** | a saw, hard-synced | the slave 8 times the note: the sync sweep |
  | **FM** | a sine | a sine modulated at twice the note, index 6: metallic |
  | **SUPERSAW** | three saws, tight | spread 3 %: wide and beating |
  | **FORMANT** | the vowel A | through E, I, O to U: two band-passes at a vowel's formants, like a voice |
  | **PLUCK** | a dark string | a bright string: Karplus-Strong, plucked by every step that plays (and a key) |
  | **RING** | oscillator A's sine | A ring-modulated by B (INTERVAL and DETUNE set B): bells, metal |
- **The raw edges:**
  - BURST: noise bursts of 20 to 120 ms on the steps, through the filter.
  - CRUSH: holds each sample for up to 24 frames and cuts the bits from 16 to 4.
- **FILTER:** a resonant state-variable filter (low, band or high pass) per channel, with DRIVE before it and ENV>CUT
  (the envelope on the cutoff). The level stays within about 1 dB from no resonance to full.
- **ENVELOPE:** STEP mode rises over ATTACK on every step that plays (and on a key), then falls over DECAY to FLOOR,
  which keeps a drone beneath. DRONE mode holds the voice open and changes only its note.
- **DELAY:** a ping-pong delay whose TIME is a note value (1/32 to 1/2, triplets and dotted) at the tempo, AERIAL's
  own or the MIDI clock's. A time longer than its 0.8 s is halved until it fits, so it stays on the beat. FDBK,
  THROW (the chance a played step goes in whole), SEND (a steady part always sent) and LEVEL (its return).
- **REVERB:** a four-line reverb with SIZE, DAMP, THROW, SEND and LEVEL as the delay's; the delay's echoes go into
  it at half the send.

## Controls

| Control | What it does |
| --- | --- |
| **SELECT** | The page: AERIAL (the landing page), MOD MATRIX, STEP, VOICE, FILTER, ENVELOPE, DELAY, REVERB, AIR |
| **K1-K4** | The page's top row; **SEL** held + K1-K4: its second row (the page says so under it; the row K1-K4 turn is the bright one) |
| **ALGORITHM** | On AERIAL: the view (TERRAIN, RIDGES, RINGS, MOSAIC); with SEL held, the palette. On MOD MATRIX: the slot (1-8). K1 sets its source, K2 its destination, K3 its amount, K4 its smoothing |
| **PRESETS** | The scale, on any page; MOD MATRIX shows the key (root and scale) under the slots |
| **ARP** | Throw the dice on the page shown (below); **SEL** held + ARP: the last throw undone |
| **Keys** | The root (lit). In STEP mode a key also starts the envelope |
| **OCT- / OCT+** | The keys an octave down / up |
| **PLAY** | The voice on / off (a fade); after a MIDI clock's Stop, off and on runs AERIAL's own clock again |
| **SAVE** | Pressed alone: keep the patch (it loads at power-on); lit when changed since. **SAVE** held + a key: keep it as that key's preset |
| **SEL** held + a key | Load that key's preset; **SEL** + ARP takes it back |
| **REC** | A marker in the computer's log |
| **EDIT** | The connections page, and back (below) |
| **MIDI in** | A note sets the root; clock, Start, Continue and Stop are followed |
| **MASTER** | Volume |

| Page | K1-K4 | SEL held + K1-K4 |
| --- | --- | --- |
| **STEP** | DIV, DENSITY, ORDER, SPAN | BURST, GAP, SLIDE, TEMPO |
| **VOICE** | OSC, WAVE, DETUNE, INTERVAL | SUB, NOISE, CRUSH, VOLUME |
| **FILTER** | CUTOFF, RESO, TYPE, DRIVE | ENV>CUT |
| **ENVELOPE** | MODE (DRONE, STEP), ATTACK, DECAY, FLOOR | |
| **DELAY** | TIME, FDBK, THROW, SEND | LEVEL |
| **REVERB** | SIZE, DAMP, THROW, SEND | LEVEL |
| **AIR** | CHANNEL, LFO RATE, RANGE | CRACKLE, CRK DECAY, CRK SYNC |

**The connections page (EDIT),** as on GABBERKIX, FMLarynx and Amenity:

- **BT:** the Bluetooth MIDI devices found nearby, such as another FM-1. SELECT moves the cursor; SAVE connects to the
  one under it, or lets the one connected go.
- **USB:** the port's role. SAVE switches between DEVICE (to a computer) and HOST (to a MIDI device, such as another
  FM-1 on a USB cable).
- **MIDI:** the channel the notes are heard on: K1 sets ALL (any channel) or 1 to 16. Clock, Start and Stop have no
  channel and are always followed. The channel is kept with SAVE.
- **Leaving it:** EDIT again goes back to the page you came from.

**Presets:** 27, one on each key, white and black. Hold SAVE and press a key to keep the patch there. Hold SEL and
press a key to load it. A preset is the sound, the matrix and the scale (or chord). Loading keeps the root (the key
played last), the tempo and the Wi-Fi channel, so the sound and the chord change while the music stays on its root
and in time. While SEL or
SAVE is held, the keys that hold a preset light dim and the one loaded or saved last lights bright, and the keys set
no root. SAVE acts on release, so a SAVE that took a key keeps nothing else. The presets are kept in the FM-1's
flash (offsets 0xD4000 and 0xD2000) and survive a restart and an update of AERIAL.

**The dice (ARP):** ambient by and large, by measuring hundreds of throws (tests/dice_test.c): what made a throw
shrill was above all the filter's type, then a high ENV>CUT, a high cutoff, the matrix opening the filter, high notes,
and the RING, FM and SYNC oscillators. So the dice keep the filter a low-pass four times in five (never a high-pass),
the cutoff, ENV>CUT and the matrix's pulls on the filter moderate, and the warmer oscillators likelier; envelopes are
longer, with a drone beneath, and the space larger and darker. Measured: shrill throws went from 43 % to a few.

That took the rhythmic noise ticks away too, which suit what AERIAL does, so each throw has a character: **TONAL**
(two in three), as above, or **RADIO** (one in three): many short noise bursts (a burst is shorter with a short DECAY),
a ticking envelope over a soft floor, noise in the voice, a band-pass likelier, some resonance and crush, the crackle on
its grid, and the matrix's first slots on the bursts, the crackle, the crusher, the noise, the gaps and the filter; its
VOLUME thrown high so it is as loud at its peaks as a TONAL throw. Measured: TONAL about 1 tick a second, RADIO about 3
to 4.

- **On AERIAL and MOD MATRIX:** everything: every slot again, every page's values (as below), the keys' octave and the
  landing page's view and palette. Slot 1 always goes to PITCH, so a melody stays. Each other slot is on four times in
  five, with a destination none of the others has. Amounts are 25 to 90; GAP gets 15 to 40, CUTOFF 15 to 50, RESO 10
  to 40, and DIV 15 to 40 up or down.
- **Signs:** one amount in four is negative. VOLUME's always is, so it dips; PITCH's, DENSITY's and GAP's never are,
  so the melody never falls quiet.
- **The octave:** the register where the root (the key played last) lands on C2 to D3 is likeliest; a little lower or
  higher sometimes, never lost in the deep or shrill.
- **The steps by the tempo:** DIV is thrown so that 1.5 to 5 steps a second are likeliest: a fast tempo gets a slower
  division rather than a flurry. Measured at 90, 110 and 150 BPM alike: about 2 notes a second.
- **Smoothing:** 0 to 80, and PITCH's 0 to 30, so the notes follow their source.
- **On any other page:** that page's values within the same bounds. TEMPO, SCALE, VOLUME, the effects' LEVELs, the
  channel and RANGE stay as they are.
- **SEL + ARP:** takes the last throw back (the octave too).

The header shows the note playing, the tempo (or EXT and the tempo followed, or STOP), and a dot that lights on every
step that plays. The AIR page shows each source's reading and the audio's share of the CPU. The bottom of every page
shows the eight sources as the matrix takes them, the envelope and the output level.

AERIAL keeps its patch at flash offset 0xD6000 and its Wi-Fi record at 0xD8000, apart from GABBERKIX's presets and
settings. A patch and presets saved by the version before ORDER (version 5) are read and kept, with ORDER at AIR; an
older patch (version 1 to 4, before OSC) is not loaded.

# The probe (probe/)

A measuring firmware for the M-VAVE FM-1, by Presethead. It reads the raw numbers that the FM-1's Bluetooth and Wi-Fi
receivers and its key converter produce. It shows them, sends them to a computer over USB and can play them as a
tone. The goal is to find out which of them change when a hand, a phone, a microwave oven or a running appliance comes
near the FM-1. The AERIAL drone synth will be built on the readings that do.

The measuring firmware that AERIAL was built on. It is a lab tool, not a release. Its identity is `FM-1_819900`, its
own within AERIAL's `FM-1_819` (free in the hub's catalogue on 2026-11-25). Build it with
`python3 base/tools/build.py probe`; it installs as `probe/build/aerial_probe.fwsc`.

### Sources

ALGORITHM picks the source:

| Source | What it listens to | Readings |
| --- | --- | --- |
| **BT** | The Bluetooth receiver. Its scanner is parked on one frequency, set with K1: 2402 to 2482 MHz, or `37/38/39` (the three advertising channels, as the stack normally uses them). | `RSSI0`–`RSSI3`, `RX GAIN`, `ANL OUT` (the engine's per-link control block, read every millisecond); `AGC 80`–`AGC 94` (the BT AGC block); `ADV/S` and `ADV RSSI` (Bluetooth advertisements received each second, and their RSSI word) |
| **WIFI** | The Wi-Fi receiver on one channel, set with K1: 1 to 13. It takes every frame, including bad ones. | `FRAMES/S`; `RSSI A/B/C` (the three RSSI bytes in the receive header); `STRONGEST`; `LOUDEST TX` (the signal of the transmitter heard most often, such as your router); the MAC's `CRC ERR/S`, `PHY ERR/S`, `FALSE CCA/S` (energy that was not a frame), `PLCP ERR/S`; `BUSY US/S` and `IDLE US/S` (channel busy and idle time) |
| **KEYS** | The key converter: each key on the two lower rows about every 2.2 ms (1023 when the key is open). K1 picks a key. | `KEY` and `KEY SPAN` (the picked key's mean and spread); `ALL KEYS` and `ALL SPAN`; `SAMPLES/S` |

`hw/radio_probe.h` explains where each register is and why it might move. Each reading is either a mean over a window
of about 17 ms, or a count per second averaged over the last quarter second.

### Controls

| Control | What it does |
| --- | --- |
| **ALGORITHM** | Source: BT, WIFI, KEYS |
| **K1** | Tuning: the BT frequency, the Wi-Fi channel or the key |
| **SELECT** | The reading the graph shows and the tone follows |
| **ARP** | Sweep: step through K1's whole range (BT 60 ms a step, Wi-Fi 300 ms) and draw the picked reading against frequency |
| **PLAY** | Tone on/off: its pitch follows the picked reading over the range the graph shows (110 to 880 Hz) |
| **REC** | Marker +1, shown on screen and written to the log ("hand on now") |
| **MASTER** | Volume of the tone |

A green dot in front of a reading means it moved in the last two seconds. That shows which numbers are alive.

### What to try

1. **Which numbers are alive?** In each source, leave the FM-1 on the table and see which dots are green.
2. **A hand.** WIFI on your router's channel (or BT on `37/38/39`), pick `LOUDEST TX` or `ADV RSSI`, PLAY on. With the
   logger running, press REC, then move a hand around and over the FM-1 for ten seconds. Press REC again, take the
   hand away for ten seconds, and repeat.
3. **A phone.** Hold a phone near the FM-1 and away again. Then do the same while it streams (a video, music over
   Bluetooth).
4. **A microwave oven.** Start it with a cup of water and stand at a few distances. Sweep BT (ARP): ovens leak around
   2450 MHz. Also try WIFI channels 8 to 11 with `FALSE CCA/S`, `BUSY US/S` and `PHY ERR/S`.
5. **Appliances.** Bring the FM-1 near a laptop charger, a fridge or a lamp dimmer, on KEYS (`ALL SPAN`) and on BT.
6. **The BT tuning itself.** With BT on 2440 MHz, `ADV/S` should drop to almost 0 because advertisements are only
   sent on 2402, 2426 and 2480 MHz. If it stays as high as on `37/38/39`, the scanner does not follow the tuning.

## The log (both firmwares)

```
pip install mido python-rtmidi
python tools/aerial_log.py
```

The logger writes one CSV per source to `logs/` (one row per window: the computer's time, the FM-1's time, the window
length, the tuning, the marker and each reading) and prints a line twice a second. Ctrl-C ends it and prints each
reading's mean and standard deviation per marker side by side, and which readings never moved.

## Installing

1. Open **https://ejtb76.github.io/aerial/** in Chrome or Edge and connect the FM-1 by USB with a cable that carries
   data.
2. Choose **Install** and follow the page. Don't unplug the FM-1 until the page says Done; if the install stops, plug
   it back in and press Install again: it carries on.
3. To leave AERIAL, use the same page: **Back to the stock firmware**, or install any other firmware.

Each release on GitHub has the firmware as `aerial-X.Y.Z.fwsc`, for other installers such as The Firmware Hub.

**What it keeps:** the patch, the 27 presets and the Wi-Fi record, in the FM-1's flash outside the firmware (offsets
0xD2000 to 0xD9FFF): they survive a restart and an update of AERIAL. AERIAL does not read other firmwares' projects or
samples, and another firmware may erase its presets.

Over USB with Python instead (mido and python-rtmidi):

```
python base/tools/fm1_install.py app/build/aerial.fwsc
```

It installs like GABBERKIX does, and the same installer puts any other firmware back afterwards.

## The splash

At power-on the FM-1 shows AERIAL's picture (`assets/splash.png`, 240 × 240, scaled from `assets/aerial.png`) and
the version, for 2.5 seconds, while AERIAL starts silent and listens. To change it: a new 240 × 240 PNG there, then
`python -I tools/make_splash.py assets/splash.png app/splash.inc` (64 colours, a byte a pixel: 57.6 KB of flash; 16
colours lost the picture's cream glow).

## Building

In WSL or on Linux, with the JieLi toolchain in `~/.jieli/toolchain` (see fm1-base's README):

```
git submodule update --init --recursive
sh build.sh                     # app/build/aerial.fwsc
sh build.sh --host              # the host simulator: app/build/host/aerial_host app/tests/clock.txt OUTDIR
gcc -O2 -DPLAT_HOST -Ibase/include -Iapp/synth tests/synth_test.c app/synth/synth.c -lm -o build/synth_test
./build/synth_test              # the notes in the scale, DENSITY's share, the level, the delay on the beat, GAP, throws
```

Built on [fm1-base](https://github.com/charlesvestal/fm1-base) 8820d6f (the own Bluetooth and Wi-Fi stacks, from
Optimist by Henri David) and felucca-bsp, from Felucca by Leo Kuroshita (Hügelton Instruments).

## Licence

GPL-3.0-only (LICENSE). fm1-base's files keep their own licences.
