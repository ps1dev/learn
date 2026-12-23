---
title: Sound
description: How the SPU turns small samples into 24 voices of sound, how ADPCM packs a waveform, and how to play notes with an envelope from the pad.
image: img/voices.png
---

<p class="book-chapter">Chapter 10</p>

# Sound

A microphone measures air pressure, a converter turns each measurement into an integer, and a loudspeaker turns the integers back into pressure. An audio CD does this 44100 times a second, with a 16-bit number each time. The PlayStation's sound hardware runs at the same rate. Every 44100th of a second it has to produce one number for the left channel and one for the right, for as long as the console is on.

Now suppose a game wants 24 sounds at once: footsteps, an engine, the notes of its music. To mix them in software, the CPU would have to read each source, scale it by a volume, and add it in, for every output sample. That is 24 times 44100, a little over a million small jobs a second. Chapter 1 measured one read from main RAM at seven cycles, and each job also needs a multiply, an addition and some bookkeeping. At 30 cycles per job the total is 32 million cycles a second, and the CPU has [about 33.9 million](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#video-clock). Almost nothing would be left for the game.

So the PlayStation has a second processor for sound, the SPU. It mixes [24 voices](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview) into a 44100 Hz stereo signal by itself, and the CPU only tells it what to play. In this chapter you will encode a sound, send it to the SPU, and play it as a note whose volume changes over time. Then we will read the hardware back, to check that it did what we asked.

## A voice is a small machine

The SPU has 24 **voices**, and they all work the same way. A voice is a small machine with a few settings, each one a 16-bit register. These are the ones we need first:

| Register | Meaning |
|---|---|
| Start address | where in sound RAM the sample begins |
| Pitch | how fast to play it, 0x1000 for 44100 samples a second |
| Volume left, right | how loud, per side |
| ADSR | how the loudness changes during a note, in two registers |

The voices live at [consecutive addresses](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview), sixteen bytes of registers each, starting at `0x1f801c00`. psyqo's `common/hardware/spu.h` lays them out as a struct, so voice 5's pitch is `SPU_VOICES[5].sampleRate`. You set a voice up by writing its registers, then set its bit in the **key on** register, and it starts.

A voice cannot read a sample from main RAM. The SPU has its own 512 KB of **sound RAM**, and like VRAM it is [not on the CPU's bus](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview). To play a sound you first copy it there, which we do later in the chapter. The start address of a voice is an address in that private memory.

## A sample, packed

A sample is stored in a compressed form called [ADPCM](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-samples), and the SPU reads nothing else. The name is short for adaptive differential pulse-code modulation. The idea is that sound is partly predictable. While the SPU plays a sample, it guesses each number from the ones that came before it. The stored data only has to correct that guess, and a correction takes four bits in place of sixteen.

A sample comes in 16-byte **blocks**. The first byte holds two settings, the shift and the filter, which we will explain next. The second holds some flags. The other fourteen hold 28 corrections, one in each half of a byte. We will call each of these 4-bit numbers a **step**.

<figure markdown="0">
--8<-- "adpcm-block.svg"
<figcaption>One ADPCM block. Fourteen data bytes carry 28 samples, the earlier of each pair in the low four bits.</figcaption>
</figure>

To decode one sample, the hardware makes its guess from the two samples it has produced last, adds the step, and clamps the result to 16 bits. The guess is a weighted sum of those two samples. There are five pairs of weights to choose from. Each pair is called a **filter**, and the first byte of the block says which one to use. The step is a signed number, from -8 to +7, which is too small to correct a 16-bit sample. So it is multiplied by a scale, and the **shift** in the same byte sets that scale. These are the weights and the decoder, written out:

```cpp
--8<-- "examples/voices/adpcm.hh:decode"
```

The CD-ROM controller has an ADPCM format of its own, with [the first four of these five filters](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#posneg-tables). Filter 0 has weights of zero, so its guess is always zero, whatever came before.

Now go the other way, and encode a block by hand. Take 28 samples that make one cycle of a sine wave, with a peak of 12000. Pick filter 0. The guess is always zero, so each step has to stand for the whole sample. The loudest sample is 12000, and a step can be at most 7, so the scale has to be at least 12000/7, about 1715. The scale is 4096 divided by two as many times as the shift says. Shift 1 gives 2048, and 7 times 2048 is 14336, which is enough. Shift 2 gives 1024, which is too small. So we need shift 1 and filter 0, and the first byte of the block is `0x01`.

Each step is then the sample divided by 2048 and rounded: 0 becomes 0, 2670 becomes 1, 5207 becomes 3, 7482 becomes 4, and so on up to 12000, which becomes 6. The first data byte packs the first two steps, with the earlier one in the low half. Steps 0 and 1 make `0x10`, and steps 3 and 4 make `0x43`.

Decode those steps again and 12000 comes back as 12288. Over the whole block, the typical error (the root of the mean square) is 678.

Filter 1 does better because it guesses that each sample is 60/64 of the one before, which on a smooth wave is close to the truth, so the steps only have to cover the small difference that is left. On our block that difference is never more than 2832, where filter 0 had to cover 12000. A scale of 512 is enough for it, which is shift 3. The steps are four times finer than before, and the typical error falls to 132.

The encoder of the example finds this by trying every filter with every shift, and keeping the pair with the smallest error:

```cpp
--8<-- "examples/voices/adpcm.hh:encode"
```

Sixteen bytes carry 28 samples. As plain 16-bit numbers they would take 56 bytes, so ADPCM is 3.5 times smaller. One second at 44100 Hz is 1575 blocks, or 25,200 bytes, and the 512 KB of sound RAM hold about 20 seconds of it. To fit more, record at a lower rate. The sample then has fewer blocks per second, and a lower pitch plays it at the right speed:

| Recorded at | Pitch | Seconds in 512 KB |
|---|---|---|
| 44100 Hz | 0x1000 | 20.8 |
| 22050 Hz | 0x0800 | 41.6 |
| 11025 Hz | 0x0400 | 83.2 |

The price is in the high frequencies. A recording at 11025 Hz holds nothing above 5512 Hz, half its rate. A voice stays easy to understand, but a cymbal loses most of its sound.

## Loops

The flag byte of each block says what to do when the block finishes. [Three bits](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-samples) matter:

```cpp
--8<-- "examples/voices/adpcm.hh:block"
```

When a voice starts a block with the loop start flag, it copies the address of that block into its **repeat address** register. When it finishes a block with the end flag, it jumps to the repeat address. It also sets its bit in the [ENDX register](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-voice-flags), so a program can tell that the end was reached.

The next bit, called loop repeat, decides whether the voice is still heard after that jump. With both bits set, value 3, the voice goes on. A sample whose last block jumps back to its first is a tone that can hold for as long as you like. With the end bit alone, value 1, the hardware sets the volume of the voice to zero at the jump. That is how you end a sound that plays once, like a footstep.

What if you forget the flags? The voice doesn't know how long your sample is. At the end of your last block it goes on to the next 16 bytes of sound RAM, and treats whatever is there as another block. We played a single block with no flags on four consoles, and what happened depended on what had been left behind it. On an SCPH-9002 the next 255 blocks had no end flag, and the voice was still reading a tenth of a second later. On the other three the second block after ours had an end flag by chance. On an SCPH-1001 and an SCPH-5501 its byte also had the repeat and loop start bits set, so the voice repeated that block of garbage from then on. On an SCPH-7001 the loop start bit was missing. The voice jumped to the repeat address we had set beforehand, which was a silent block, and the sound stopped. A mistake like this one can sound fine on your console and wrong on another.

The example's tone is one cycle of a sine wave, twice over, in two blocks:

```cpp
--8<-- "examples/voices/voices.cpp:tone"
```

The encoder gives filter 0 to the block where the loop starts. The voice arrives there from two places, the start of the note and the end of the loop, and the samples that came before are different each time. Filter 0 uses neither, so the block decodes the same way on every turn. The first block of this tone is therefore the one we encoded by hand.

One block that jumps to itself would be enough for the hardware, and we checked on the consoles that it holds its note. The version of PCSX-Redux we used silences such a voice, so the example uses two blocks and works in both.

## Pitch

A voice plays its sample at a speed set by the pitch register. The value [0x1000 means 44100 samples a second](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-pitch). Double it to 0x2000 and the sample plays twice as fast, an octave higher. Halve it to 0x0800 and it plays an octave lower. A piano has twelve keys per octave, and each multiplies the frequency by the twelfth root of two, about 1.0595. So a scale is a table of pitch values:

```cpp
--8<-- "examples/voices/voices.cpp:pitch"
```

One cycle of our tone is 28 samples, so at 0x1000 its frequency is 44100/28, or 1575 Hz. That is a shrill note. The keyboard of the example starts two octaves lower, at 394 Hz.

There is a ceiling. Anything [above 0x3fff plays as 0x3fff](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-pitch), four times 44100. We played the longer sample of the example, 896 samples, at 0x3fff and then at 0x8000. It took 5.2 ms to reach its end both times. Without the ceiling, the second one would have taken half as long.

There is another limit, well below that one. The SPU outputs 44100 samples a second whatever the pitch. At 0x3fff a voice moves four samples ahead for each one it outputs, and [the ones in between are skipped](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#maximum-sound-frequency). A smooth sine survives this. A sound with fast detail comes out with tones in it that were never recorded. If you need a sound over several octaves, store it at a low rate, so that most of its range is under 0x1000.

## The envelope

Strike a piano key and the note is loud at once. It weakens while you hold the key, and dies away when you let go. Our tone has none of that, because it is the same cycle over and over. The SPU can add it, by changing the volume of each voice over time. This is the **ADSR envelope**, named after its four phases: attack, decay, sustain and release.

<figure markdown="0">
--8<-- "adsr.svg"
<figcaption>An ADSR envelope. Key on starts the attack. Key off, whenever it comes, starts the release.</figcaption>
</figure>

When you key a voice on, the envelope starts at zero and the **attack** raises it to the top. Then the **decay** brings it down to a chosen **sustain** level, where it holds. It holds until you key the voice off, and then the **release** brings it back to zero. Each phase has its own speed. The decay follows a curve, and the other three can follow a straight line or a curve. The speeds and shapes live in two 16-bit registers, [laid out](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-volume-and-adsr-generator) like this:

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

The sustain level is stored as a number N from 0 to 15, which means [(N + 1) times 0x800](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-volume-and-adsr-generator). The top of the envelope is 0x7fff, so level 15 is the top itself, and there is no level for silence.

The shift and step together say how fast a phase moves. For a linear attack the [rule](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#envelope-operation-depending-on-shiftstepmodedirection) is short. With step 0, the level goes up by 7 at a time. At shift 11 that happens at every sample, 44100 times a second. Each shift above 11 doubles the wait between two steps, and each shift below 11 doubles the size of the step.

From zero to the top, 32767, is 4681 steps of 7. So shift 11 should take 4681 samples, 106 ms, and shift 12 should take twice that. We will check both.

This is the envelope of the example's keys:

```cpp
--8<-- "examples/voices/voices.cpp:adsr"
```

## Key on, key off

You start and stop voices through four write-only registers: [key on](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-voice-flags) for the low 16 voices and for the high 8, and key off likewise. A one bit starts or releases the matching voice, and a zero bit leaves it alone. So to play voices 0 and 3 at once you write `0b1001` to key on, and the other voices keep doing whatever they were doing.

Key on does not act at once. The SPU [looks for it at every second sample](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#key-on-latency), so yours can wait for up to two samples. The voice then stays silent for four samples while it gets its first block, and the attack starts on the next one. That makes seven samples at most, under 0.2 ms. You won't hear the delay, but a program that reads the envelope right after a key on reads zero, or the end of the previous note.

If you write the same key on register twice before the SPU looks, only the second value counts. So don't start voices 0 and 3 with two writes in a row, because voice 0 may never play. Put both bits in one write. If you start your voices with psyqo's `playADPCM`, it does this for you: it writes the bits of a recent key on again, together with the new one.

What if you key a voice on and off again right away? On the consoles we wrote the two registers one after the other, in both orders, and the voice played every time. The key off was lost even when it came last. Then we left a gap between the key on and the key off, and tried each gap 32 times on each of four consoles:

| Samples between key on and key off | Key offs that worked, out of 32 |
|---|---|
| 0 or 1 | 0 |
| 2 | 0 to 2 |
| 3 | 12 to 20 |
| 4 to 8 | 32 |

So a key off that comes less than four samples after its key on can be lost, and the note then holds until you send another. One frame is more than 700 samples, so a key off sent in a later frame is safe. PCSX-Redux accepted every key off in this test, so you will only meet the problem on a console.

You don't need a key off to play a voice again. Key on alone restarts the envelope from zero. We did it 32 times on a voice that was holding a note, and it restarted every time.

## Sending a sample to sound RAM

Before any of this plays, the sample has to be in sound RAM. You can write it to the SPU a few halfwords at a time, or use DMA, the copying hardware of chapter 1. The SPU is [DMA channel 4](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates). `SPU::dmaWrite` does the whole transfer, with the mode changes and the waits that the SPU needs:

```cpp
--8<-- "examples/voices/voices.cpp:upload"
```

The [first 4 KB are capture buffers](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview): the hardware writes the CD audio it is playing, and the output of voices 1 and 3, into them continuously, so a program can read them back. Your samples go after that. psyqo keeps a silent block at 0x1000, so the first free address is 0x1010.

<figure markdown="0">
--8<-- "sound-ram.svg"
<figcaption>Sound RAM, with address 0 at the top. The sizes are not to scale.</figcaption>
</figure>

How long does an upload take? The longer sample of the example, a low steady tone, is 512 bytes, or 128 words. The bus needs [4 cycles a word](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates), so about 500 cycles. But the SPU takes the data 16 words at a time, and after each group it needs [about 1000 cycles](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates) before it asks for more. Eight groups should then take around 8000 cycles, and `dmaWrite` also waits for the SPU before the transfer and after it.

On the four consoles the whole call took from about 9,900 to 10,500 cycles over several runs, or 300 microseconds. Only about 500 of them move the data. The rest is waiting.

A longer sample takes longer in proportion. One second of sound at 44100 Hz is 394 groups, so about 400,000 cycles, or 12 ms. That is most of a frame. Upload your samples while the game is loading. If you have to upload during play, there is a version of `dmaWrite` that returns at once and calls you back at the end. Call `SPU::initAsync` once before you use it.

## Reverb

The SPU can also add **reverb**, the echoes that make a sound seem to happen in a room. An echo is an old sound, so the SPU has to remember what it played. It does that in sound RAM, in a [work area](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-reverb-registers) that starts where you say and always ends at the last byte. The SPU goes round this area, writing the new sound mixed with weaker copies of the old, and reading echoes back.

Thirty-two registers set the delays and the strengths. You don't have to work them out: psx-spx lists [nine presets](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-reverb-examples), each with the size of its work area. This is the one called Room, which takes 9,920 bytes. Hall takes 44,512.

```cpp
--8<-- "examples/voices/reverb.hh:reverb"
```

The area has to be cleared first, or the SPU plays the garbage in it as an echo. This preset also [reads below its area](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-reverb-formula), so we clear that part too. The last function chooses the voices that feed the reverb. They are still heard directly, with the echoes added.

To check that the reverb runs, we read the work area back twice: before playing a note, and after a fifth of a second of a note with the reverb on. The first time every byte was zero. The second time about 9,460 of the 9,920 bytes had changed.

## What CD audio shares

Music from the disc ends in the same place. The CD-ROM controller sends it [straight to the SPU](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview), over the short line in the drawing of chapter 1. It uses none of the 24 voices, and no sample memory apart from the capture buffers. The SPU has [a volume and a switch](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-control-and-status-register) for this input, and another switch that sends it through the reverb. The music is then added to the voices.

So a game can play its music from the disc and keep all 24 voices for effects, as long as the drive has nothing else to read. Chapter 9 showed how to start the music.

## The example

The example, `voices`, is a small keyboard. The direction and shape buttons are the eight notes of a major scale. L1 and R1 change the octave, Start holds the longer sample, and Select turns the reverb on and off. For every key it draws a bar as tall as the envelope of its voice, read from the SPU:

```cpp
--8<-- "examples/voices/voices.cpp:envx"
```

Playing a note is one psyqo call, which writes the registers of the voice and keys it on:

```cpp
--8<-- "examples/voices/voices.cpp:play"
```

Until you press something the program plays the scale by itself, from left to right. At key on a bar jumps up to its sustain level. The attack and decay of this envelope take about 17 ms together, about one picture, so you will hardly see them. After key off the bar sinks to zero in about a second. A new note starts every 24 frames, so the last few notes are still sinking when the next one begins.

<figure class="book-screen" markdown="0">
<img src="../img/voices.png" width="720" height="540" alt="The voices program on a television: a title and three green bars. The first two keys on the left have tall bars, the second taller than the first, and the last key on the right has a very short one.">
<figcaption>The program on a real console (an SCPH-1001). The scale has started again from the left. The second key is the latest note, the first key came before it, and the short bar on the right is the eighth key, from the end of the previous scale. All three have been released and are sinking.</figcaption>
</figure>

<p class="book-run">
<a class="md-button" data-pad target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/voices.ps-exe">Run voices</a>
</p>

You can [download the program](/play/voices.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/voices) with `make`.

### What the console says

Built with `BOOK_CI=true`, the example measures the SPU and prints the results. Every console measurement in this chapter comes from there. It first reads the uploaded sample back from sound RAM with a DMA transfer the other way, and compares. On all four consoles the 512 bytes were identical.

Then it times the attack. It keys on a voice with a linear attack and reads the envelope register in a loop until it shows 0x7fff:

| Attack, linear, step 0 | Predicted | Measured |
|---|---|---|
| Shift 11 | 4681 samples, 106.1 ms | 4686 samples, 106.3 ms |
| Shift 12 | 9362 samples, 212.3 ms | 9366 samples, 212.4 ms |

The four consoles agreed to the sample. The measured counts are four or five samples over the prediction, which is the wait after key on. At shift 12 the steps come half as often as at shift 11, and the attack took twice as long. PCSX-Redux came within two samples of the consoles.

## Try it

1. The longer sample is 32 blocks. How long does it last at pitch 0x1000? Which pitch makes it last one second?
2. You record a footstep and convert it to 40 blocks. Which flags do the blocks need? What will you hear if you leave them all at zero?
3. In the example's envelope, change the sustain level from 10 to 0 and hold a key. Is the voice silent once the decay is over?
4. You have a sample recorded at 22050 Hz. Which pitch plays it at its true speed? Which pitch plays it an octave higher, and are any samples skipped?
5. Predict the attack time for a linear attack with step 0 at shift 10, then at shift 13.

??? question "Answers"

    **1.** It has 32 times 28, or 896 samples, so it lasts 20.3 ms. To last one second it has to play 896 samples a second. The pitch is 0x1000 times 896/44100, which is 83, or 0x53. At that pitch we measured the sample running for 0.99 seconds.

    **2.** The last block needs the end flag alone, value 1. The others need none. With no flags at all the voice plays the footstep and then goes on through whatever follows in sound RAM, until it meets a block with an end flag. You hear the footstep, and then probably some noise.

    **3.** No. Level 0 means 0x800, a sixteenth of the top. After half a second the consoles still showed 0x7f7 or 0x7ff, because this sustain falls at the slowest setting. To make a voice fade out by itself while the key is held, give the sustain phase a faster shift and let it fall.

    **4.** 0x0800, since 0x1000 means 44100 samples a second. An octave higher is 0x1000, which plays each sample once and skips none.

    **5.** At shift 10 the steps are 14, twice as big, so 2341 samples or 53.1 ms. At shift 13 there is one step of 7 every four samples, so 18,724 samples or 424.6 ms. We measured 2347 samples, and between 18,725 and 18,729.

The example learned about its buttons from a psyqo class, `SimplePad`. In the next chapter we do that part ourselves, and look at what a controller sends.
