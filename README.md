# Restrung

**Restrung turns your Beads into a clocked slicer.** It listens to whatever you play into it, cuts it into sixteenth notes, and puts the pieces back together in time with your clock: reordered, reversed, repeated, stuttering or falling apart.

Feed it a drum loop, a bass line or a whole song. It never changes the pitch or the speed, so what comes out still belongs to your track.

- **New rhythms** from your own audio: steady hits, or 11 patterns
- **Shuffled, swapped and backwards** beats
- **Stutters and stuck beats,** always on the clock
- **Short plucks, long tails,** and everything between them, forwards or in reverse
- **A filter or a wavefolder** which moves on every hit
- **A rolling delay** in time with the clock, which can build up into chaos
- **A plain looper,** up to 16 bars, whenever you want one

It is free, unofficial firmware for the Mutable Instruments Beads Eurorack module. It replaces the original granular, delay and synth modes, and you can go back at any time.

## Download

### [⬇ Download Restrung 21 (WAV, 19 MB)](firmware/restrung_21.wav?raw=true)

If your browser starts playing the file, save it instead. It is data, and sounds like loud noise.

**To install it,** you play the file into the module, as with official updates. It takes about three and a half minutes.

1. Connect the output of your computer or audio interface to **IN L**. Unplug everything else from Beads.
2. Turn **TIME fully left**. It sets the input level during the update.
3. Hold **FREEZE** while you turn on the power. FREEZE and SEED blink in turns: Beads is waiting.
4. Turn off all other sounds on the computer, and play the file to the end. The lights stay on while it is being written.
5. Beads restarts by itself. That's it.

**If all the lights blink together,** the update has failed, but nothing is broken. Press FREEZE once, wait until FREEZE and SEED blink in turns again, and play the file with another volume. From an audio interface with modular levels, about half volume has worked well.

**To go back,** install the original Beads firmware in the same way. Updates never touch the part of the module which receives them.

> Restrung is experimental. So far, it has only been used on one module. Install it at your own risk.

## What happens to the sound

```mermaid
flowchart LR
    IN(["Your audio"]) ==> REC["Record<br/>the last bars"]
    REC ==> CUT["Slice<br/>and rearrange"]
    CUT ==> SHAPE["Filter<br/>and fold"]
    SHAPE ==> DELAY["Delay"]
    DELAY ==> MIX["Mix with<br/>the original"]
    MIX ==> VERB["Reverb"]
    VERB ==> OUT(["Out"])
    SHAPE == "feedback" ==> REC
    CLOCK(["Your clock"]) -.-> CUT

    classDef audio fill:#bfdbfe,stroke:#1d4ed8,color:#1f2937
    classDef jack fill:#bbf7d0,stroke:#15803d,color:#1f2937
    class REC,CUT,SHAPE,DELAY,MIX,VERB audio
    class IN,OUT,CLOCK jack
```

Restrung records all the time, so the slices keep up with what you play. Press **FREEZE** to hold on to what is there.

## First steps

1. Patch a drum loop into **IN L**, and a clock with one pulse per sixteenth note into **SEED**. No clock? Tap quarter notes on the SEED button.
2. Turn **DRY/WET** fully right, and **FEEDBACK** and **REVERB** fully left.
3. Set **TIME**, **PITCH** and the four small knobs to noon, and **SHAPE** fully left.
4. Set **SIZE** to about half past 3, and **DENSITY** to half past 8. After the first bar, you hear your loop, almost as it was.
5. Now turn one knob at a time:
   - **DENSITY** right of noon, for a new rhythm
   - **SIZE** down to the mark on the panel, for short plucks
   - **TIME** right of noon, to change the order
   - **PITCH** past 3 o'clock, for stutters
   - **FEEDBACK** up to noon, with DENSITY at about 20 to 10, for the rolling delay
6. Press **SEED** for another variation. Hold it for a second to go back to the first one.

## The knobs

![Chart of what each knob does, by position from fully left to fully right](docs/restrung-knobs.svg)

### DENSITY: when slices play

| Position | What you hear |
|---|---|
| Fully left | Very fast hits, 1/64 notes |
| Towards noon | Slower and slower: 1/32, 1/16, 1/8, 1/4, 1/2, every bar, every 2 bars |
| Noon | Silence, or the plain loop when SIZE is fully left or right |
| Right of noon | 11 rhythms, from 3 hits per bar to a constant roll |

DENSITY also sets the time of the delay: the busier the rhythm, the shorter.

### TIME: which slices play

| Position | What you hear |
|---|---|
| Fully left | What you played one beat ago |
| Towards noon | Further and further back |
| Noon | The loop in its own order |
| Right of noon | Five ways to reorder each bar: half beats twice, beats swapped, backwards, double speed, shuffled |

### SIZE: how long each slice lasts

| Position | What you hear |
|---|---|
| The mark on the panel, at half past 10 | Short plucks |
| Right of the mark | Longer and longer |
| 3 o'clock to quarter to 4 | Each slice lasts exactly until the next one |
| Further right | Slices turn around, and ring under the next ones |
| Left of the mark | The same, but in reverse |

### SHAPE: how each slice changes while it plays

| Position | What you hear |
|---|---|
| Fully left | The slice as it was recorded |
| 10 o'clock | It gets darker, down to the bass |
| 2 o'clock | Wavefolding: it gets harsh and metallic, then clean again |
| Fully right | It gets thinner, and loses its bass |

Between these positions, you hear a bit of both. Folding is the only effect which adds new tones, above all on chords. The shapes printed around the knob don't apply. SHAPE has no effect on the plain loop.

### PITCH: breaks

PITCH does not change the pitch.

| Position | What you hear |
|---|---|
| Fully left | Only the last sixteenth of the loop, over and over |
| Towards noon | Longer parts: the last beat, the last bar, the last half |
| Noon | No breaks |
| Noon to 3 o'clock | The last beat of every 4 bars gets stuck: for a beat, then for longer and longer. Just before 3 o'clock, it stays stuck |
| From 3 o'clock | Some hits stutter, by repeating evenly |
| Fully right | Every hit stutters, faster and faster |

### FEEDBACK: delay, then build-up

| Position | What you hear |
|---|---|
| Fully left | Nothing added |
| 10 o'clock | A few repeats |
| Noon | A clear delay, and the loop starts to change |
| 3 o'clock | A long delay, and the loop records itself |
| Fully right | Everything builds up |

### DRY/WET and REVERB

They work as on the original. With DRY/WET fully left, you only hear your input.

### The four small knobs: movement

Each one moves the large knob above it: TIME, SIZE, SHAPE or PITCH. At noon, it does nothing.

| | Left | Right |
|---|---|---|
| **With a cable in its CV input** | The CV sets how random each hit is | The CV moves the knob |
| **Without a cable** | A slow, smooth drift | A new random value on every hit |

For happy accidents, unplug the cables and turn one of them a little to the right.

## The buttons

The quality button is the one below DENSITY, next to the coloured bars.

| Button | What it does |
|---|---|
| **FREEZE** | Stops recording, and keeps what is there |
| **SEED** | Deals another variation; hold it to go back. Without a clock, it taps the tempo |
| **Quality** | Changes the sound quality, and clears the recording |
| **Hold quality, turn FEEDBACK** | Sets the input gain |
| **Hold quality, turn TIME** | Makes the loop shorter |

## How long is the loop?

As long as it fits, up to 16 bars. Lower qualities and faster tempos fit more. At 120 BPM:

| Quality | Stereo | Only one input |
|---|---|---|
| Digital (cleanest) | 1 bar | 2 bars |
| Vintage | 2 bars | 4 bars |
| Clean tape | 4 bars | 8 bars |
| Dirty tape, which wobbles | 4 bars | 8 bars |

## If something is wrong

- **No sound?** Nothing plays until the first bar has been recorded, or when DENSITY is at noon. Check that DRY/WET is turned up.
- **Out of time?** The clock must send one pulse per sixteenth note: 4 per beat.
- **Too quiet, or distorted?** Hold the quality button and turn FEEDBACK to set the input gain.
- **Everything repeats a tiny piece?** PITCH is turned left. Noon is off.

## More

- **[The complete guide](RESTRUNG.md):** every detail of every knob
- **[Technical notes](docs/TECHNICAL.md):** detailed charts of the audio and the control, and how to build it yourself

## Credits

- Beads and its original firmware: Emilie Gillet, Mutable Instruments
- [beads-tuneup](https://github.com/insolentconstruct/eurorack), which Restrung is based on: Insolent Construct. See [README-BASE.md](README-BASE.md).

Restrung is not affiliated with or endorsed by Mutable Instruments, which is a registered trademark.

## License

MIT: see [LICENSE](LICENSE).

This applies to Restrung and to the Beads firmware. The repository also contains the code of other Mutable Instruments modules, which keeps its own licenses: GPL 3.0 for the AVR projects, and CC BY-SA 3.0 for hardware designs. See the original README in [README-MUTABLE.md](README-MUTABLE.md).
