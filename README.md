# Restrung

Unofficial firmware which turns the Beads Eurorack module into a clocked slicer.

Restrung records the input all the time, cuts it into sixteenth notes, and puts the slices back together in time with your clock: reordered, reversed, repeated or broken. Audio always plays at its original speed.

- **Rhythms:** steady hits from every 2 bars to 1/64, or 11 patterns
- **Order:** shifted by beats, swapped, backwards, at double speed or shuffled
- **Slices:** forwards, reversed or endless, with a filter that moves on each hit
- **Breaks:** repeats a smaller and smaller part of the loop, or gets stuck on a beat, always on the clock
- **Feedback:** a clocked delay with a decaying tail, then the loop recording itself
- **Loops:** up to 16 bars, as far as they fit in the memory
- **Modulation:** each small knob is an attenuator, a random source or a slow LFO

## Status

Experimental. It has been installed on one module. The processor load has not been measured there yet, and most features have only been tested on a desktop computer. Install it at your own risk.

Restrung replaces the original granular, delay and synth modes.

## Getting started

1. Patch a drum loop into **IN L**, and a clock with one pulse per sixteenth note into **SEED**. Without a clock, tap quarter notes on the SEED button.
2. Turn FEEDBACK and REVERB fully left, and DRY/WET fully right.
3. Set TIME, PITCH and the four small knobs to noon, and SHAPE fully left.
4. Set SIZE to between half past 3 and 4 o'clock, where each slice lasts until the next one.
5. Turn DENSITY left of noon for steady hits, or right for patterns.
6. Turn TIME either way to change the order of the slices, and PITCH to repeat the end of the loop (left) or to get stuck on a beat (right). Press SEED for a new set, and hold it for a second to go back.
7. Turn FEEDBACK up slowly: a delay tail comes first, then the loop starts to change.

You will hear nothing while the first bar is being recorded.

## Controls

| Control | Left | Noon | Right |
|---|---|---|---|
| **DENSITY** | Steady hits, faster towards the end | Silent | Patterns, sparse to busy |
| **TIME** | Closer and closer to now, down to one beat ago | One loop ago, order as recorded | Repeat, swap, backwards, double speed, shuffle |
| **SIZE** | Longer, reversed, then ringing under the next hits | Short pluck | Longer, then ringing under the next hits |
| **SHAPE** | Fully left: untouched; then slices get darker | Bright in the middle | Fully right: slices get brighter |
| **PITCH** | Only the last half of the loop, then a quarter, and so on | No breaks | Stuck on a beat |
| **FEEDBACK** | Off | Delay tail | Tail and loop build up |

| Small knobs | Left | Right |
|---|---|---|
| **CV patched** | The CV sets the amount of randomness | Attenuates the CV |
| **Nothing patched** | Slow random LFO | New random value on each hit |

| Button | |
|---|---|
| **FREEZE** | Keeps the recording |
| **SEED** | Changes the pattern; hold to restore it. Without a clock: tap tempo |
| **[A]** | Changes the audio quality, which clears the recording |
| **Hold [A] and turn TIME** | A shorter loop than the longest which fits |
| **Hold [A] and turn FEEDBACK** | Input gain, 0 to +32 dB |

With DENSITY at noon and SIZE fully left or right, Restrung is a plain looper.

**[RESTRUNG.md](RESTRUNG.md)** has all the details, including how long a loop fits at each quality.

## Installing

There are no ready-made firmware files here yet: you need to build one. It is installed by playing a WAV file into the module, as with official updates:

1. Turn TIME fully left. It sets the input level during the update.
2. Hold FREEZE while powering on.
3. Play the WAV file into **IN L**, with all sound effects and notifications turned off on the computer.
4. The module restarts by itself at the end. If all LEDs blink, the update has failed: go back to step 1, with another playback level.

## Building

Get the submodules, then build with GCC for ARM 8-2019-q3. Other versions have not been tried with Restrung.

    git submodule update --init stmlib stm_audio_bootloader
    make -f beads/makefile TOOLCHAIN_PATH=/path/to/gcc-arm-none-eabi-8-2019-q3-update/ \
        PROJECT_CONFIGURATION=-Wno-error=maybe-uninitialized \
        -o beads/resources.cc -o beads/resources.h bin

Then turn the result into a WAV file, with Python 3 and NumPy:

    PYTHONPATH=. python3 stm_audio_bootloader/qpsk/encoder.py -t stm32h7 -k \
        -s 48000 -b 12000 -c 6000 -p 256 -o restrung.wav build/beads/beads.bin

Do not use `beads/build/build.sh`: it also builds a bootloader, which Restrung does not need.

Tests on a desktop computer:

    make -f beads/test/slicer.mk test
    make -f beads/test/restrung.mk test

## Credits

- Beads and its original firmware: Emilie Gillet, Mutable Instruments
- [beads-tuneup](https://github.com/insolentconstruct/eurorack), which Restrung is based on: Insolent Construct. See [README-BASE.md](README-BASE.md).

Restrung is not affiliated with or endorsed by Mutable Instruments, which is a registered trademark.

## License

MIT: see [LICENSE](LICENSE).

This applies to Restrung and to the Beads firmware. The repository also contains the code of other Mutable Instruments modules, which keeps its own licenses: GPL 3.0 for the AVR projects, and CC BY-SA 3.0 for hardware designs. See the original README in [README-MUTABLE.md](README-MUTABLE.md).
