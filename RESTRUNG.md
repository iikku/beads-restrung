# Restrung

Clocked slicer firmware for Mutable Instruments Beads, based on beads-tuneup. It records the input continuously, cuts it into sixteenths, and plays the slices back in time with a clock. Audio always plays at its original speed.

The timing was checked on a module with the first version, under a light load. The delay, filter, breaks, reordering, modulation and long loops have only been tested on a desktop computer.

## Clock

- **SEED input:** one pulse per sixteenth note. The first pulse after a stop of 1.5 s or more is the first beat.
- **Nothing in SEED:** an internal clock runs at 120 BPM, or carries on at the last tempo. Tap quarter notes on the SEED button to set it.
- The SEED LED is lit during the first sixteenth of each beat.
- Output is about 4.5 ms later than the clock.

## Loop length

The loop is as long as the memory allows, at the current tempo and quality: 1, 2, 4, 8 or 16 bars, or less than a bar at slow tempos. [A] (quality) is therefore also the choice of the loop length.

At 120 BPM:

| Quality | Stereo | One input |
|---|---|---|
| Dirty tape | 4 bars | 8 bars |
| Clean tape | 4 bars | 8 bars |
| Vintage | 2 bars | 4 bars |
| Digital (best) | 1 bar | 2 bars |

Faster tempos fit more bars. In stereo, from about:

| Quality | 2 bars | 4 bars | 8 bars |
|---|---|---|---|
| Dirty tape | 32 BPM | 62 BPM | 122 BPM |
| Clean tape | 48 BPM | 93 BPM | 183 BPM |
| Vintage | 64 BPM | 124 BPM | 244 BPM |
| Digital (best) | 128 BPM | 248 BPM | |

With one input, half these tempos are enough.

To use a shorter loop, hold **[A]** and turn **TIME**: at most 1/4, 1/2, 1, 2, 4, 8 or 16 bars. The three small LEDs show the setting while you turn: each one is dim, then bright, so 1 bar is one bright LED and 4 bars are two. It isn't saved: the longest loop comes back at power-up.

While frozen, a shorter setting repeats the end of the recording, and a longer one brings the rest back. Until a long loop has been recorded, the missing parts are filled with the ones already there.

## Controls

| Control | Counter-clockwise | Noon | Clockwise |
|---|---|---|---|
| DENSITY | From noon outwards: one hit every 2 bars, 1/1, 1/2, 1/4, 1/8, 1/16, 1/32, 1/64 | Silent, or the plain loop when SIZE is at either end | Eleven patterns, sparse to busy; the last one is 1/32 notes with a 1/64 roll |
| TIME (ORDER) | More and more recent, by whole beats, down to one beat ago | As recorded, one loop ago | Reorders each bar: five areas, from mild to wild |
| SIZE | At the mark on the panel, at half past 10: 1/8 of a sixteenth. Below it: longer, reversed; from about 20 to 8, rings under the next hits | Longer | Longer; lasts until the next hit from about 3 o'clock, then rings under the next hits |
| SHAPE | Fully left: untouched. 10 o'clock: loses its highs | Some folding, and loses some highs | 2 o'clock: folds, then clean again. Fully right: loses its lows |
| PITCH (BREAKS) | Only the last half of the loop plays, then the last quarter, and so on | Off | Gets stuck on a beat, for longer and longer; from 3 o'clock, hits stutter |

### Order

- **Left of noon:** each hit plays something more recent, one beat closer at a time. Fully left, it is what was recorded one beat ago. While frozen, the loop starts one beat later, then two, and so on. The shift goes by half bars in an 8-bar loop, by bars in a 16-bar loop, and by a quarter of the loop when it is shorter than a bar.
- **Noon:** the same step of the loop. While recording, that is one whole loop ago.
- **Right of noon,** in this order:
  1. the first half of each beat, twice
  2. beats swapped in pairs: 2 1 4 3
  3. the steps of each bar backwards; each slice still plays forwards
  4. every other step, so each bar plays twice as fast, two times
  5. all steps of the bar shuffled; the SEED button shuffles them again
- **Small TIME knob and CV:** they move by single steps from there, through the whole loop. With the small knob fully clockwise, a CV of about 5 V covers the loop once, then starts again.
- Everything also works on the plain loop and while frozen.

### Breaks

- **Left of noon:** only the end of the loop is read, again and again: the last half just left of noon, then the last quarter, and so on. Fully counter-clockwise, only the last sixteenth of the loop is left. In a loop of 4 bars:

| Area | What plays |
|---|---|
| 1 | The last 2 bars, twice |
| 2 | The last bar, 4 times |
| 3 | The last 2 beats, 8 times |
| 4 | The last beat, 16 times |
| 5 | The last eighth, 32 times |
| 6 | The last sixteenth, 64 times |

- The recording goes on, so new audio comes with each loop. Use FREEZE to keep the same. Shorter loops have fewer, wider areas. The knob takes effect on the next beat.
- DENSITY, TIME, SIZE and SHAPE work as usual, on what is left of the loop. TIME moves and reorders within it.
- **From noon to 3 o'clock:** the last beat of every 4 bars gets stuck: it is caught and repeated, in time. There are four areas:
  1. during that beat only
  2. during the next bar too
  3. during the next 2 bars too
  4. at once, on the next beat, until the knob is moved to another area
- The caught beat is played whole, in halves or in quarters. The last beat of each bar is a variation in shorter pieces, sometimes backwards. The SEED button deals new ones.
- **The recording is paused while stuck,** as with FREEZE, so that the beat isn't replaced. It starts again for the end, back in time with the clock. Steps which are missing from the recording are replaced by the same ones of another bar or beat for one loop.
- It replaces the hits and plays without gaps, whatever SIZE is.
- **From 3 o'clock to the end:** hits stutter. At first 4 hits out of 10 do, and all of them fully clockwise. There are two kinds:
  - **Longer:** the hit is played 2 or 3 times, once per sixteenth.
  - **Speeding up:** once, then twice, then 4 times per sixteenth, over 3 or 4 sixteenths. There are hardly any at 3 o'clock, and nothing else fully clockwise.
- A stutter replaces the hits which come during it, and ends with the bar. Its pieces follow each other without gaps, and the last one lasts as long as SIZE says. The recording goes on.
- Stutters come back on the same hits in each bar. The SEED button deals new ones.
- Pieces never repeat faster than 35 times per second, which would sound like a note.
- Both sides also work on the plain loop (DENSITY at noon, SIZE at either end).

### Shape

- Each slice starts as it was recorded, then changes while it plays. The knob goes from one position to the next smoothly:

| Position | During each slice |
|---|---|
| Fully counter-clockwise | Untouched |
| 10 o'clock | A low-pass filter closes, down to 300 Hz |
| Noon | Half of each: the low-pass filter closes half-way, after some folding |
| 2 o'clock | Wavefolding: from clean to folded in the middle, and back to clean |
| Fully clockwise | A high-pass filter closes, up to 1.5 kHz: quickly at first, so that the lows are soon gone |

- **The original sound is fully counter-clockwise,** not at noon. The drawings on the panel don't apply.
- **Folding adds frequencies:** overtones on a single note, and also the sums and differences of the notes of a chord. Loud parts fold more, twice at most, and get a bit quieter; quiet parts get louder, up to 3 times. In the two lowest sample rates (dirty tape and vintage), high notes also get gritty. The filters come after it, and only remove frequencies.
- The whole movement fits in the slice, as set by SIZE. The filter stays where it ended while the slice rings under the next hits.
- The dry signal is never folded or filtered. The delay repeats the slices as they are heard, and the loop feedback records them.
- It has no effect on the plain loop, which has no hits.

### Feedback

FEEDBACK brings in two things, one after the other:

| Position | Delay | Recorded back into the loop |
|---|---|---|
| Fully left | Off | Off |
| 10 o'clock | A few repeats | Hardly anything |
| Noon | A clear tail | About a third of the level |
| 3 o'clock | A long tail | Almost all of it |
| Fully right | Builds up slowly | Builds up quickly |

- **The delay** repeats all that the slicer plays, in time with the clock, and rings on by itself. It never changes the recording, so while frozen the whole knob is a delay on an intact loop.
- **The rest** is the original feedback: it is recorded, and heard again when a hit plays that part of the loop.
- **DENSITY sets the time between the repeats,** in sixteenths:

| DENSITY | Time |
|---|---|
| 1/64, 1/32 | 1 |
| 1/16 and slower, up to noon | 3: a dotted eighth, which rolls between the beats |
| Patterns, sparse to busy | 4, then 3, then 2, then 1 |

At slow tempos, it is shortened to what fits: 4 sixteenths need about 88 BPM, and 3 need about 66 BPM. Vintage goes down to about 59 and 44 BPM, with darker repeats.

### Small knobs

They modulate the large knob above them, as on the original firmware. For TIME, they choose other slices, whatever its position:

| | Counter-clockwise | Clockwise |
|---|---|---|
| CV patched | The CV sets the amount of randomness | Attenuates the CV |
| Nothing patched | Slow random LFO, a new target each bar | A new random value on each hit |

The slow LFO comes from the delay mode of the original firmware, but follows the clock.

### Everything else

- **SIZE** is relative to the time until the next hit, on each side of the mark on the panel, which is at a third of the travel, as on the original firmware:
  1. From the mark: short plucks, always 1/8 of a sixteenth, then longer and longer.
  2. From about 3 to quarter to 4 (from 8 o'clock to 20 to 8 when reversed): each slice lasts exactly until the next hit, which cuts it off.
  3. Beyond: when the next hit comes, the slice turns back and fades out under it, for up to twice the time between two hits. Forward slices ring backwards, reversed ones ring forwards. At most 3 slices are heard at the same time, a bit lower so that they are not louder together.
- The tails are shorter when the loop fills almost all of the memory, or close to the end of a frozen recording.
- **Plain loop:** with DENSITY at noon and SIZE fully left or right, the loop plays straight, forwards or in reverse, from the next beat. SHAPE has no effect then.
- **SEED button:** with a clock patched, a press changes the variations when stuck, the stutters and the shuffled order, and swaps some slices. Holding it for 1 s restores the original pattern.
- **FREEZE:** keeps the recording. Only the delay of FEEDBACK works while frozen.
- **[A]:** a short press changes the quality, which clears the recording.
- **Input gain:** hold **[A]** and turn **FEEDBACK**, from 0 dB (fully left) to +32 dB. It is always set by hand, never automatically, and it is saved. The quality LED goes from green to red while you turn. The knob sets the gain directly, so it jumps to the position of the knob when you start turning. When too loud, the tapes saturate, and the other two qualities clip.
- DRY/WET, REVERB and the assignable CV work as before.
- **Dirty tape:** the wobble of the tape is only heard on the wet signal, slices and delay together. The dry signal stays in time and in tune. The wobble is not recorded back into the loop, so it does not add up.
- **Swing:** send a swung clock to SEED.

## Not there yet

Overdub, feedback modes, pattern capture, other slice grids, other clock rates, a reset input.

## Tests

    make -f beads/test/slicer.mk test
    make -f beads/test/restrung.mk test

The other tests come from beads-tuneup. Those covering grains, delay, automatic gain and the synth no longer apply.
Do not use `beads/build/build.sh`: it also builds a bootloader.
