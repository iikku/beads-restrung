# Restrung: technical notes

For what the knobs do, see the [README](../README.md) and the [guide](../RESTRUNG.md).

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
