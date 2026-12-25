# Restrung

Clocked slicer firmware for Mutable Instruments Beads, based on beads-tuneup. It records the input continuously, cuts it into sixteenths, and plays the slices back in time with a clock. Audio always plays at its original speed.

The timing was checked on a module with the first version, under a light load. The delay, glitches, reordering, modulation and long loops have only been tested on a desktop computer.

## Clock

- **SEED input:** one pulse per sixteenth note. The first pulse after a stop of 1.5 s or more is the first beat.
- **Nothing in SEED:** an internal clock runs at 120 BPM, or carries on at the last tempo. Tap quarter notes on the SEED button to set it.
- The SEED LED is lit during the first sixteenth of each beat.
- Output is about 4.5 ms later than the clock.

## Loop length

Hold **[A]** (quality) and turn **TIME**: 1/4, 1/2, 1, 2, 4, 8 or 16 bars. The three small LEDs show the setting while you turn: each one is dim, then bright, so 1 bar is one bright LED and 4 bars are two. It starts at 4 bars at every power-up; it isn't saved.

The loop is shortened to what fits in the memory. At 120 BPM, that is at most:

| Quality | Stereo | One input |
|---|---|---|
| Dirty tape | 4 bars | 8 bars |
| Clean tape | 4 bars | 8 bars |
| Vintage | 2 bars | 4 bars |
| Digital (best) | 1 bar | 2 bars |

Digital in stereo fits 2 bars from about 128 BPM. While frozen, a shorter setting repeats the end of the recording, and a longer one brings the rest back. Until a long loop has been recorded, the missing bars are filled with the ones already there.

## Controls

| Control | Counter-clockwise | Noon | Clockwise |
|---|---|---|---|
| DENSITY | From noon outwards: one hit every 2 bars, 1/1, 1/2, 1/4, 1/8, 1/16, 1/32, 1/64 | Silent, or the plain loop when SIZE is infinite | Eleven patterns, sparse to busy; the last one is 1/32 notes with a 1/64 roll |
| TIME (ORDER) | Shifts back by whole beats, further and further | As recorded | Reorders each bar: five areas, from mild to wild |
| SIZE | Longer, reversed; infinite at the end | 1/8 of a sixteenth | Longer, up to a bar; infinite at the end |
| SHAPE | Bounces: repeats get closer and quieter | One hit | Even repeats: 2, 3, 4, 6, 8; from 4, they spread to the left and right |
| PITCH (GLITCH) | Rhythmic: stutter, then also reverse, then also chop | Off | Broken: cut short, then also crushed, then also buzz |

### Order

- **Left of noon:** each hit plays what was recorded one beat ago, then two beats ago, and so on up to almost a whole loop. The shift goes by half bars in an 8-bar loop, by bars in a 16-bar loop, and by a quarter of the loop when it is shorter than a bar.
- **Noon:** the same step of the loop. While recording, that is one whole loop ago.
- **Right of noon,** in this order:
  1. the first half of each beat, twice
  2. beats swapped in pairs: 2 1 4 3
  3. the steps of each bar backwards; each slice still plays forwards
  4. every other step, so each bar plays twice as fast, two times
  5. all steps of the bar shuffled; the SEED button shuffles them again
- **Small TIME knob and CV:** they move by single steps from there, through the whole loop. With the small knob fully clockwise, a CV of about 5 V covers the loop once, then starts again.
- Everything also works on the plain loop and while frozen.

### Glitches

- Each side has three areas. The first third of the travel adds its first kind of glitch to more and more hits, the next third adds the second kind, and the last one the third. At the end, every hit has one.
- Glitches are part of the pattern: they come back on the same steps in each bar. The SEED button deals new ones.
- All hits stay on the clock. Stutters, chops and buzzes divide the step evenly, and replace the repeats of SHAPE.
- They also work on the plain loop (DENSITY at noon, SIZE infinite).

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
| 1/16, 1/8, 1/4 | 3 |
| 1/2 and slower | 4 |
| Noon | 3 |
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

- **Infinite SIZE:** what is played goes on through the loop until the next hit. With DENSITY at noon, the loop plays straight, forwards or in reverse, from the next beat. SHAPE has no effect then.
- **Bounces** last up to a beat, or until the next hit. SIZE sets how long each one plays.
- **Stereo spread:** the first repeat stays in the centre, the others alternate between left and right. Fully clockwise, a quarter of the level stays on the other side. Patch both outputs to hear it.
- **SIZE** at about 72% of its travel plays exactly one sixteenth. A new hit always cuts off the previous one.
- **SEED button:** with a clock patched, a press changes the glitches and the shuffled order, and swaps some slices. Holding it for 1 s restores the original pattern.
- **FREEZE:** keeps the recording. Only the delay of FEEDBACK works while frozen.
- **[A]:** a short press changes the quality, which clears the recording.
- **Input gain:** hold **[A]** and turn **FEEDBACK**, from 0 dB (fully left) to +32 dB. It is always set by hand, never automatically, and it is saved. The quality LED goes from green to red while you turn. The knob sets the gain directly, so it jumps to the position of the knob when you start turning. When too loud, the tapes saturate, and the other two qualities clip.
- DRY/WET, REVERB and the assignable CV work as before.
- **Swing:** send a swung clock to SEED.

## Not there yet

Overdub, feedback modes, pattern capture, other slice grids, other clock rates, a reset input.

## Tests

    make -f beads/test/slicer.mk test
    make -f beads/test/restrung.mk test

The other tests come from beads-tuneup. Those covering grains, delay, automatic gain and the synth no longer apply.
Do not use `beads/build/build.sh`: it also builds a bootloader.
