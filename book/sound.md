---
title: Sound
description: How the SPU turns small samples into 24 voices of sound, how ADPCM packs a waveform, and how to play notes with an envelope from the pad.
---

<p class="book-chapter">Chapter 10</p>

# Sound

Sound is a number repeated. A microphone measures air pressure, a converter turns each measurement into an integer, and a loudspeaker turns the integers back into pressure. An audio CD does this 44100 times a second, with a 16-bit number each time. The PlayStation's sound hardware runs at the same rate. Every 44100th of a second it has to produce one more number for the left channel and one for the right, forever, with no gap.

That rate is the whole problem. Chapter 1 measured a read from main RAM at seven CPU cycles. A game wants two dozen sounds at once: footsteps, music, a voice, an engine. Mixing 24 of them in software means, for every output sample, reading each source, scaling it by a volume, and adding it in. Two dozen voices, 44100 times a second, is over a million voice-samples a second. At even thirty cycles each, which is optimistic once you count the reads and the multiplies, that is 32 million cycles a second, and the CPU has [about 33.8 million](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#video-clock). Mixing would leave nothing for the game.

So the PlayStation has a second processor for sound, the SPU. It mixes [24 voices](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview) into a 44100 Hz stereo signal by itself, and the CPU only tells it what to play. This chapter is about that conversation. By the end you will encode a sound, send it to the SPU, play it as a note with a volume that changes over time, and read back from the hardware to check it did what you asked.

## A voice is a small machine

The SPU has 24 **voices**, and they all work the same way. A voice is a small machine with a few settings, each one a 16-bit register. The settings that matter first are these:

| Register | Meaning |
|---|---|
| Start address | where in sound RAM the sample begins |
| Pitch | how fast to play it, 0x1000 for its native rate |
| Volume left, right | how loud, per side |
| ADSR | how the loudness changes over time, two more registers |

The voices live at [consecutive addresses](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview), sixteen bytes of registers each, starting at `0x1f801c00`. psyqo's `common/hardware/spu.h` lays them out as a struct, so voice 5's pitch is `SPU_VOICES[5].sampleRate`. You set a voice up by writing its registers, then set its bit in the **key on** register, and it starts.

One thing a voice cannot do is read a sample from main RAM. The SPU has its own 512 KB of **sound RAM**, and like VRAM it is [not on the CPU's bus](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview). No pointer reaches it. To play a sound you first copy it there, which we do near the end of the chapter. The address a voice plays from is an address in that private memory.

## A sample, packed

The samples themselves are not stored as raw 16-bit numbers. The SPU reads [ADPCM](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-samples), a compressed form, and only ADPCM. The idea is simple: instead of storing each sample, store how much it changed from a guess, in four bits.

A sample comes in 16-byte **blocks**. The first byte is a shift and a filter, the second is some flags, and the other fourteen hold 28 samples, one 4-bit step in each half of a byte.

<figure markdown="0">
--8<-- "adpcm-block.svg"
<figcaption>One ADPCM block. Fourteen data bytes carry 28 samples, the earlier of each pair in the low four bits.</figcaption>
</figure>

To decode one sample, the hardware makes a guess from the two samples it has already produced, adds the stored step, and clamps the result to 16 bits. The guess is a **filter**: a weighted sum of the last two samples, with one of five pairs of weights picked by the header. The step is a signed 4-bit number, from -8 to +7, scaled up by a **shift** that is also in the header. These are the weights and the decode, written out:

```cpp
--8<-- "examples/voices/adpcm.hh:decode"
```

The filter weights are the same ones the CD-ROM uses for its own ADPCM, which is why the SPU page calls the shift and filter [the same as for CD-XA](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-samples). Filter 0 ignores the past, which is why the very first block of a sample uses it: there is no past yet.

Now go the other way, and encode a block by hand. Take 28 samples of a sine wave, with a peak of 12000. Pick filter 0, so the guess is always zero and each step has to stand for the sample itself. The loudest sample is 12000, and a step can be at most 7, so the scale has to be at least 12000/7, about 1715. The shifts give scales that are powers of two: a shift of 1 means a scale of 4096/2 = 2048, and 2048 times 7 is 14336, enough. So the header is shift 1, filter 0, which is the byte `0x01`.

Then each sample is its value divided by 2048 and rounded: 0 becomes 0, 2670 becomes 1, 5207 becomes 3, 7482 becomes 4, and so on up to 12000, which becomes 6. The first data byte packs the first two steps, the earlier one low: step 1 over step 0 is `0x10`. The encoder does exactly this, trying every filter and shift and keeping the one with the smallest total error:

```cpp
--8<-- "examples/voices/adpcm.hh:encode"
```

That is the whole format. Sixteen bytes carry 28 samples, where 28 raw samples would be 56 bytes, so ADPCM is 3.5 times smaller. It also fixes how much sound fits in the 512 KB of sound RAM. One second at the native 44100 Hz is 44100 samples, which is 1575 blocks, which is about 25 KB. So the whole memory holds around 20 seconds at full rate, and more at lower rates, because a lower pitch stretches the same blocks over more time:

| Rate | Pitch | Seconds in 512 KB |
|---|---|---|
| 44100 Hz | 0x1000 | 20.8 |
| 22050 Hz | 0x0800 | 41.6 |
| 11025 Hz | 0x0400 | 83.2 |

A game that wants a lot of speech plays it at a lower rate and spends the quality to buy the length.

## Loops

A sample does not have to play once and stop. The flag byte in each block's header says what to do when the block finishes. Two bits matter: one marks the **loop end**, the other marks the **loop start**. When a voice reaches a block flagged as the end, it jumps back to the block last flagged as the start and keeps going, and it sets a bit in the [ENDX register](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-voice-flags) so you can tell it looped. The jump target is kept in a per-voice **repeat address** register, which the loop-start flag fills in automatically.

```cpp
--8<-- "examples/voices/adpcm.hh:block"
```

A tone that holds forever is a sample whose last block loops back to the first. A sound that plays once, a footstep, has no loop-start flag; but it still cannot truly stop, because [the SPU never halts a voice](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-samples). A one-shot sample has to end with a silent block that loops on itself, or the voice runs on into whatever bytes follow and plays them as noise.

One warning from building the example: a single block that is its own loop, both start and end, did not hold on the hardware we tested; the voice fell silent at once. A loop needs a real second block to come back to. So the playable tone here is that one sine cycle written down twice, and the loop runs from the end of the second copy to the start of the first:

```cpp
--8<-- "examples/voices/voices.cpp:tone"
```

## Pitch

A voice plays its sample at a speed set by the pitch register. The value [0x1000 means the native rate](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-pitch), 44100 Hz, the rate the sample was written for. Double it to 0x2000 and the sample plays twice as fast, an octave higher. Halve it to 0x0800 and it plays an octave lower. A musical scale is a table of pitch values, each the one below times the ratio of a semitone.

There is a ceiling. The pitch register goes up to 0xffff, but anything [above 0x3fff is clamped to 0x3fff](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-pitch), which is four times the native rate. And four times is already too fast for the output: the mixer runs at 44100 Hz, so it cannot produce every sample of a voice going faster than that. Past about 0x1000 against a 44100 Hz sample it starts skipping samples, and the sound grows rough. If you need a sound an octave or two up, store it at a lower rate so there is room to speed it up. Pushing the pitch past the native rate of a full-rate sample only coarsens it.

## The envelope

A note that comes in at full volume and stops dead sounds like a machine. Real sounds swell and fade. The SPU shapes each voice's volume over time with an **ADSR envelope**, four phases named attack, decay, sustain, release.

<figure markdown="0">
--8<-- "adsr.svg"
<figcaption>An ADSR envelope. Key on starts the attack; key off, whenever it comes, starts the release.</figcaption>
</figure>

When you key a voice on, the envelope starts at zero and the **attack** climbs it to the top. Then the **decay** brings it down to a chosen **sustain** level, where it holds. It holds until you key the voice off, and then the **release** brings it back to zero. Each phase has its own speed, and some can be a straight line or a curve. The speeds and shapes live in two 16-bit registers, [laid out](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-volume-and-adsr-generator) like this:

| Field | Register, bits | Meaning |
|---|---|---|
| Attack mode | ADSR1, 15 | linear or exponential |
| Attack shift | ADSR1, 14-10 | speed, 0 fast to 0x1f slow |
| Attack step | ADSR1, 9-8 | step size, +7 to +4 |
| Decay shift | ADSR1, 7-4 | speed |
| Sustain level | ADSR1, 3-0 | where decay stops |
| Sustain mode, direction, shift, step | ADSR2, 15-6 | how sustain drifts |
| Release mode | ADSR2, 5 | linear or exponential |
| Release shift | ADSR2, 4-0 | speed |

The shift and step together say how fast a phase moves. Each phase keeps a counter; every so many 44100 Hz ticks it adds a step to the level. For a linear attack with shift 11 and step 0, the counter steps every tick and each step adds 7, so the level climbs from 0 to its top of 0x7fff in 0x7fff/7 steps, about 4681 ticks. At 44100 ticks a second that is 106 ms. We measure it below.

## Key on, key off

You start and stop voices through four write-only registers: [key on](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-voice-flags) for the low 16 voices and for the high 8, and key off likewise. A one bit starts or releases the matching voice; a zero leaves it alone. So to play voices 0 and 3 at once you write `0b1001` to key on, and the other voices keep doing whatever they were doing.

Key on does not act the instant you write it. The SPU [services it on a two-sample grid](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-voice-flags), so the note can wait up to two samples, and then stays silent for four more while it reads the first block's header. That is under a fifth of a millisecond, below a frame, but it is why you cannot key a voice on and read a useful envelope from it in the same breath.

Writing key on and key off for the same voice in one go is a question worth asking, and the answer is that they are separate registers: a write to one does not touch the other. If you want to retrigger a voice that is already playing, key it off and then key it on, which psyqo's `playADPCM` does for you when you ask it to. Keying a voice on alone, without an off first, restarts its envelope from zero while it may still be mid-release from before.

## Sending a sample to sound RAM

Before any of this plays, the sample has to be in sound RAM, and the only way in is a transfer. You can feed the SPU a word at a time, but the fast way is DMA, the same direct-memory-access engine chapter 1 used for the screen. The SPU is [DMA channel 4](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates). psyqo wraps the whole dance, the mode switches and the waits, in `SPU::dmaWrite`:

```cpp
--8<-- "examples/voices/voices.cpp:upload"
```

Sound RAM is not empty to begin with. The [first 4 KB are capture buffers](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview): the hardware writes the CD audio it is playing, and the output of voices 1 and 3, into them continuously, so you can read back what is being mixed. Your samples go above that. psyqo keeps a silent block at 0x1000 and hands out space from 0x1010 up.

<figure markdown="0">
--8<-- "sound-ram.svg"
<figcaption>Sound RAM. The capture buffers at the bottom, your samples above, and the reverb work area at the top.</figcaption>
</figure>

How long does an upload take? We timed the 512-byte pad sample on three consoles. The transfer itself is [4 cycles a word](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates), which for 128 words is about 500 cycles, 15 microseconds. But the SPU asks for the data a 16-word block at a time and pauses between blocks, and psyqo waits for the last bytes to land after the DMA says it is done. With all of that, the call took about 10,300 cycles, 300 microseconds, on an SCPH-1001 and an SCPH-5501. The transfer is a small part of it, and the waiting is most of it. So upload your samples once, at the start of the program.

## Reverb

The SPU can also add **reverb**, the wash of reflections that makes a sound seem to happen in a room. It works in a region at the top of sound RAM, the [reverb work area](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-reverb-registers), writing delayed and attenuated copies of the mix back into that memory and reading them out again. You give it the start of the region in the ESA register, mark which voices feed it, and fill in a set of coefficients.

Those coefficients are not something you compute by feel. psx-spx gives [measured presets](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-reverb-examples) with names like Room and Hall, each a block of register values and a size for the work area. You pick one, copy its 32 values into the reverb registers, set ESA so the area fits, zero-fill the area first so it does not start with garbage, and turn the master reverb bit on. Reverb trades sound RAM for the effect: Hall wants about 44 KB of the 512, so budget for it alongside your samples.

## What CD audio shares

The reverb, the mixer, and the output are shared with the disc. The CD-ROM drive can play an audio track or decode its own ADPCM, and it [sends that straight to the SPU](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview) over the private wire chapter 1 drew, without touching sound RAM or using a voice. The SPU has a volume for that CD input, can send it through the same reverb, and mixes it into the same stereo output as the voices. So a game's music from the disc and its sound effects from the voices meet in one place, the SPU's final mix. Chapter 9 covered getting the drive to play; here it is enough to know the two streams share the last stage.

## The example

The example, `voices`, is a small synthesizer. It encodes two samples at compile time, a one-cycle tone and a longer pad, uploads them, and plays the tone from the pad buttons as a keyboard. Each of the eight face and direction buttons is a note of a scale; L1 and R1 shift the octave. For every voice it draws a bar as tall as that voice's current envelope, read straight from the hardware:

```cpp
--8<-- "examples/voices/voices.cpp:envx"
```

Playing a note is setting the voice's registers and keying it on, which is one psyqo call:

```cpp
--8<-- "examples/voices/voices.cpp:play"
```

With no pad connected the program plays the scale by itself, so there is always something to see and hear. The bars rise as each note attacks and fall as it releases.

<figure class="book-screen" markdown="0">
<img src="../img/voices.png" width="720" height="540" alt="The voices program on a television: the title, and a row of green bars of different heights, each the live envelope of one voice.">
<figcaption>The program on a real console (SCPH-1001). Each bar is one voice's envelope, read back from the SPU.</figcaption>
</figure>

### What the console says

The program proves two things when it runs under CI, and neither trusts the emulator for the answer. First, it uploads the pad sample, reads sound RAM back with a DMA transfer the other way, and compares. On an SCPH-1001 and an SCPH-5501 all 512 bytes matched: what we sent is what the SPU holds.

Second, it measures the attack. It keys a voice on with a linear attack, shift 11, step 0, which the envelope registers say should climb to full in 4681 samples, 106 ms. Then it reads the envelope register in a loop until it reaches the top, timing the climb with the cycle counter.

| | Attack to full |
|---|---|
| Predicted from psx-spx | 106.1 ms |
| Measured, SCPH-1001 | _(console)_ |
| Measured, SCPH-7001 | _(console)_ |
| Emulator | 106.2 ms |

The prediction and the measurement agree. One caution came out of this: the same reasoning for shift 12 predicts 212 ms, but every machine we tried, two consoles and the emulator, gave 85 ms instead, faster than shift 11 rather than slower. The envelope counter does something past shift 11 that the published formula does not capture, and psx-spx itself notes the counter "has very strange behaviour" at large shifts. Measure the exact timing you need rather than trusting the formula there.

## Try it

1. The pad sample is 32 blocks. How many samples is that, and how many seconds at the native rate? At what pitch would it last a full second?
2. You want a one-shot sound that does not loop. What must its last block be, and what happens if you forget it?
3. A note is keyed on with a sustain level of 0, every other ADSR field unchanged. Describe the envelope. When is the voice silent?
4. You have a sample recorded for 22050 Hz. What pitch value plays it at its true rate, and what pitch plays it an octave up? Which of those two is safe?
5. Predict the attack time for a linear attack with shift 10, step 0, and check it against the table above for shift 11.

??? question "Answers"

    **1.** 32 blocks times 28 samples is 896 samples, which at 44100 Hz is 20 milliseconds. To stretch it to a full second you would play it about 44 times slower, a pitch of about 0x1000/44, which is below the useful range; a one-second sound needs far more than 32 blocks.

    **2.** Its last block must have both loop flags set and its data all zero, a silent block that loops on itself. Without it the voice keeps reading past the sample into whatever bytes follow and plays them as noise, because a voice never stops on its own.

    **3.** The attack climbs to full, then the decay falls straight to zero, because the sustain level is zero. The voice is silent from the end of decay onward, even though it is still playing; a key off only matters if the level has not already reached zero.

    **4.** A pitch of 0x1000 plays any sample at its native rate, whatever that rate is, so 0x1000 plays the 22050 Hz sample at 22050 Hz. An octave up is 0x2000, which plays it at 44100 Hz. That is safe, because 44100 is the output rate; the same trick on a 44100 Hz sample would ask for 88200 and skip samples.

    **5.** Shift 10 steps the level by 14 every sample, twice as fast as shift 11, so it reaches full in about 53 ms, half the 106 ms of shift 11. The example measured shift 11 at close to the predicted 106; shift 10 is the row above it, doubled in speed.

The SPU takes its orders through registers and plays by itself, like every device on this board. The next chapter reads the one device that sends orders the other way, the controller in your hands.
