# Restrung

Unofficial firmware which turns the Beads Eurorack module into a clocked slicer.

Restrung records the input all the time, cuts it into sixteenth notes, and puts the slices back together in time with your clock: reordered, reversed, repeated or broken. Audio always plays at its original speed.

- **Rhythms:** steady hits from every 2 bars to 1/64, or 11 patterns
- **Order:** shifted by beats, swapped, backwards, at double speed or shuffled
- **Slices:** forwards, reversed or endless, with a filter or a wavefolder that moves on each hit
- **Breaks:** repeats a smaller and smaller part of the loop, gets stuck on a beat, or stutters, always on the clock
- **Feedback:** a clocked delay with a decaying tail, then the loop recording itself
- **Loops:** up to 16 bars, as far as they fit in the memory
- **Modulation:** each small knob is an attenuator, a random source or a slow LFO

## Status

Experimental. It has been installed on one module. The processor load stayed below half there before slices could overlap; it has not been measured since. Most features have mainly been tested on a desktop computer. Install it at your own risk.

Restrung replaces the original granular, delay and synth modes.

## Getting started

1. Patch a drum loop into **IN L**, and a clock with one pulse per sixteenth note into **SEED**. Without a clock, tap quarter notes on the SEED button.
2. Turn FEEDBACK and REVERB fully left, and DRY/WET fully right.
3. Set TIME, PITCH and the four small knobs to noon, and SHAPE fully left.
4. Set SIZE to between 3 and quarter to 4, where each slice lasts until the next one.
5. Turn DENSITY left of noon for steady hits, or right for patterns.
6. Turn TIME either way to change the order of the slices, and PITCH to repeat the end of the loop (left) or to get stuck on a beat, then stutter (right). Press SEED for a new set, and hold it for a second to go back.
7. Turn FEEDBACK up slowly: a delay tail comes first, then the loop starts to change.

You will hear nothing while the first bar is being recorded.

## Controls

![Chart of what each knob does, by position from fully left to fully right](docs/restrung-knobs.svg)

The same in words:

| Control | Left | Noon | Right |
|---|---|---|---|
| **DENSITY** | Steady hits, faster towards the end | Silent | Patterns, sparse to busy |
| **TIME** | Closer and closer to now, down to one beat ago | One loop ago, order as recorded | Repeat, swap, backwards, double speed, shuffle |
| **SIZE** | Longer, reversed, then ringing under the next hits | Medium; the short pluck is at the mark on the panel, at half past 10 | Longer, then ringing under the next hits |
| **SHAPE** | Fully left: untouched; then slices lose their highs | Half filter, half wavefolder; mostly folds at 2 o'clock | Fully right: slices lose their lows |
| **PITCH** | Only the last half of the loop, then a quarter, and so on | No breaks | Stuck on a beat, then stutters from 3 o'clock |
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

## How it works

Thick arrows carry audio, dotted arrows carry control. Green: inputs and outputs. Yellow: knobs and buttons. Purple: decisions. Blue: audio.

### Audio

```mermaid
flowchart TB
    IN(["IN L / IN R<br/>one input feeds both sides"]) ==> GAIN["Input gain<br/>the tapes saturate"]
    GAIN ==> SUM(("+"))
    SUM ==> LIMIT["Limiter<br/>and saturation, except in digital"]
    LIMIT ==> REC[("Recording<br/>cut into sixteenths<br/>up to 16 bars")]
    REC ==> SLICES["Slices<br/>short fades, folds and a filter on each hit<br/>up to 3 at once when they ring"]
    SLICES ==> DELAY["Delay<br/>1 to 4 sixteenths, darker repeats"]
    SLICES ==> FBL["Loop feedback<br/>a bit darker"]
    FBL == "recorded again" ==> SUM
    DELAY ==> WOBBLE["Tape wobble<br/>dirty tape only"]
    WOBBLE == "wet" ==> MIX["Dry/wet mix"]
    GAIN == "dry" ==> MIX
    MIX ==> LIM1["Limiter"] ==> VERB["Reverb"] ==> LIM2["Limiter"] ==> OUT(["OUT L / OUT R"])

    AGAIN(["Hold [A] + FEEDBACK<br/>0 to +32 dB"]) -.-> GAIN
    FREEZE(["FREEZE<br/>button or input"]) -. "stops" .-> REC
    QUALITY(["[A]: quality"]) -. "resolution,<br/>longest loop" .-> REC
    SEQ["Sequencer<br/>see below"] -. "what to play" .-> SLICES
    SEQ -. "pauses<br/>while stuck" .-> REC
    SEQ -. "time" .-> DELAY
    FEEDBACK(["FEEDBACK"]) -. "first" .-> DELAY
    FEEDBACK -. "then" .-> FBL
    DRYWET(["DRY/WET"]) -.-> MIX
    REVK(["REVERB"]) -.-> VERB

    classDef knob fill:#fde68a,stroke:#b45309,color:#1f2937
    classDef audio fill:#bfdbfe,stroke:#1d4ed8,color:#1f2937
    classDef logic fill:#ddd6fe,stroke:#6d28d9,color:#1f2937
    classDef jack fill:#bbf7d0,stroke:#15803d,color:#1f2937
    class AGAIN,FREEZE,QUALITY,FEEDBACK,DRYWET,REVK knob
    class GAIN,SUM,LIMIT,REC,SLICES,FBL,DELAY,WOBBLE,MIX,LIM1,VERB,LIM2 audio
    class SEQ logic
    class IN,OUT jack
```

- **FEEDBACK drives two loops.** The delay repeats what has been played, without touching the recording. The loop feedback is recorded along with the input, and comes back when that part of the loop is played again.
- **The wobble comes after both,** so it never builds up in the delay or in the recording.
- **While frozen,** nothing is recorded, so only the delay of FEEDBACK works.
- The assignable CV moves FEEDBACK, DRY/WET or REVERB.

### Control

```mermaid
flowchart TB
    SEEDIN(["SEED input<br/>1 pulse per sixteenth"]) -.-> CLOCK["Clock<br/>120 BPM until told otherwise"]
    SEEDB(["SEED button"]) -. "no cable in SEED:<br/>taps the tempo" .-> CLOCK
    SEEDB -. "cable in SEED:<br/>new variation, or<br/>hold for the original" .-> WHICH

    CLOCK -. "on each sixteenth" .-> STUCK{"Stuck<br/>on a beat?"}
    PITCH(["PITCH"]) -. "noon to 3 o'clock" .-> STUCK
    STUCK -. "yes" .-> CAUGHT["Repeat the caught beat<br/>pause the recording"]
    STUCK -. "no" .-> HIT{"A hit on this<br/>sixteenth?"}
    DENSITY(["DENSITY<br/>knob + CV"]) -. "rhythm" .-> HIT
    HIT -. "no" .-> ON["Let the last slice go on<br/>until its end"]
    HIT -. "yes" .-> WHICH["Choose the slice"]
    PITCH -. "left of noon:<br/>only the end of the loop" .-> WHICH
    TIME(["TIME"]) -. "position<br/>and order" .-> WHICH
    WHICH -.-> LENGTH["Choose its length<br/>and direction"]
    SIZE(["SIZE"]) -.-> LENGTH
    PITCH -. "from 3 o'clock:<br/>stutters" .-> LENGTH
    LENGTH -.-> FILTER["Choose how it folds<br/>and filters"]
    SHAPE(["SHAPE"]) -.-> FILTER
    FILTER -.-> PLAY["Slices<br/>see above"]
    CAUGHT -.-> FILTER

    classDef knob fill:#fde68a,stroke:#b45309,color:#1f2937
    classDef audio fill:#bfdbfe,stroke:#1d4ed8,color:#1f2937
    classDef logic fill:#ddd6fe,stroke:#6d28d9,color:#1f2937
    classDef jack fill:#bbf7d0,stroke:#15803d,color:#1f2937
    class SEEDB,PITCH,DENSITY,TIME,SIZE,SHAPE knob
    class CLOCK,STUCK,HIT,WHICH,LENGTH,FILTER,CAUGHT,ON logic
    class PLAY audio
    class SEEDIN jack
```

- **TIME, SIZE, SHAPE and PITCH** are first moved by their small knob: by the CV input, by a random value on each hit, or by a slow LFO.
- **DENSITY** also sets the time between the repeats of the delay.
- With DENSITY at noon there are no hits: either silence, or the plain loop when SIZE is fully left or right.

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
