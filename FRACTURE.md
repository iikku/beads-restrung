# FRACTURE

Clocked slicer firmware for Mutable Instruments Beads, based on beads-tuneup. It records the input continuously, cuts it into sixteenths, and plays the slices back in time with a clock. Audio always plays at its original speed.

**Untested on a module.** Only desktop tests have been run.

## Clock

- **SEED input:** one pulse per sixteenth note. The first pulse after a stop of 1.5 s or more is the first beat.
- **Nothing in SEED:** an internal clock runs at 120 BPM, or carries on at the last tempo. Tap quarter notes on the SEED button to set it.
- The SEED LED is lit during the first sixteenth of each beat.
- Output is about 4.5 ms later than the clock.

The loop is one bar. If a bar doesn't fit in the buffer, it drops to 8, 4, 2 or 1 sixteenths. At the best quality in stereo, that happens below about 68 BPM.

## Controls

| Control | Counter-clockwise | Noon | Clockwise |
|---|---|---|---|
| DENSITY | From noon outwards: one hit every 2 bars, 1/1, 1/2, 1/4, 1/8, 1/16, 1/32, 1/64 | Silent, or the plain loop when SIZE is infinite | Eleven patterns, sparse to busy; the last one is 1/32 notes with a 1/64 roll |
| TIME | No offset | Half a loop | Offset of almost one loop |
| SIZE | Longer, reversed; infinite at the end | 1/8 of a sixteenth | Longer, up to a bar; infinite at the end |
| SHAPE | Bounces: repeats get closer and quieter | One hit | Even repeats: 2, 3, 4, 6, 8; from 4, they spread to the left and right |
| PITCH (FILL) | Drops the end of each 4-bar phrase | Off | Rolls at the end of each phrase |
| TIME attenurandomizer (DISORDER) | Swaps in nearby slices | Off | Swaps in any slice |
| SIZE attenurandomizer (DEVIATION) | Late hits | Off | Random lengths |
| PITCH attenurandomizer (SWING) | Swing | Off | Swing (same as left) |
| SHAPE attenurandomizer (EVOLUTION) | Changes, then returns each phrase | Holds the pattern | Keeps changing |

- **Infinite SIZE:** what is played goes on through the loop until the next hit. With DENSITY at noon, the loop plays straight, forwards or in reverse, from the next beat. SHAPE has no effect then.
- **Bounces** last up to a beat, or until the next hit. SIZE sets how long each one plays.
- **Stereo spread:** the first repeat stays in the centre, the others alternate between left and right. Fully clockwise, a quarter of the level stays on the other side. Patch both outputs to hear it.
- **SIZE** at about 72% of its travel plays exactly one sixteenth. A new hit always cuts off the previous one.
- **CV:** when a CV is patched, its attenurandomizer sets the CV depth, and the function in brackets keeps its last value.
- **SEED button:** with a clock patched, a press changes the pattern. Holding it for 1 s restores the original pattern.
- **FREEZE:** keeps the last bar recorded. Feedback isn't recorded while frozen.
- **[A]:** a short press changes the quality, which clears the recording.
- FEEDBACK, DRY/WET, REVERB and the assignable CV work as before.

## Not there yet

Overdub, feedback modes, pattern capture, other loop lengths and slice grids, other clock rates, a reset input.

## Tests

    make -f beads/test/slicer.mk test
    make -f beads/test/fracture.mk test

The other tests come from beads-tuneup. Those covering grains, delay, gain and the synth no longer apply.
Do not use `beads/build/build.sh`: it also builds a bootloader.
