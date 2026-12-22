---
title: Sound
description: How the SPU turns small samples into 24 voices of sound, how ADPCM packs a waveform, and how to play notes with an envelope from the pad.
---

<p class="book-chapter">Chapter 10</p>

# Sound

A microphone measures air pressure, a converter turns each measurement into an integer, and a loudspeaker turns the integers back into pressure. An audio CD does this 44100 times a second, with a 16-bit number each time. The PlayStation's sound hardware runs at the same rate. Every 44100th of a second it has to produce one more number for the left channel and one for the right, forever, with no gap.

Now suppose a game wants 24 sounds at once: footsteps, an engine, the notes of its music. To mix them in software, the CPU would have to read each source, scale it by a volume, and add it in, for every output sample. That is 24 times 44100, a little over a million small jobs a second. Chapter 1 measured one read from main RAM at seven cycles, and each job also needs a multiply, an addition and some bookkeeping. At 30 cycles per job the total is 32 million cycles a second, and the CPU has [about 33.8 million](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#video-clock). Almost nothing would be left for the game.

So the PlayStation has a second processor for sound, the SPU. It mixes [24 voices](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview) into a 44100 Hz stereo signal by itself, and the CPU only tells it what to play. By the end you will encode a sound, send it to the SPU, play it as a note with a volume that changes over time, and read back from the hardware to check it did what you asked.

## A voice is a small machine

The SPU has 24 **voices**, and they all work the same way. A voice is a small machine with a few settings, each one a 16-bit register. These are the ones we need first:

| Register | Meaning |
|---|---|
| Start address | where in sound RAM the sample begins |
| Pitch | how fast to play it, 0x1000 for 44100 samples a second |
| Volume left, right | how loud, per side |
| ADSR | how the loudness changes over time, two more registers |

The voices live at [consecutive addresses](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview), sixteen bytes of registers each, starting at `0x1f801c00`. psyqo's `common/hardware/spu.h` lays them out as a struct, so voice 5's pitch is `SPU_VOICES[5].sampleRate`. You set a voice up by writing its registers, then set its bit in the **key on** register, and it starts.

A voice cannot read a sample from main RAM. The SPU has its own 512 KB of **sound RAM**, and like VRAM it is [not on the CPU's bus](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview). To play a sound you first copy it there, which we do later in the chapter. The start address of a voice is an address in that private memory.

## A sample, packed

The samples themselves are not stored as raw 16-bit numbers. The SPU reads [ADPCM](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-samples), a compressed form, and only ADPCM. It stores how far each sample is from a guess, in four bits.

A sample comes in 16-byte **blocks**. The first byte is a shift and a filter, the second is some flags, and the other fourteen hold 28 samples, one 4-bit step in each half of a byte.

<figure markdown="0">
--8<-- "adpcm-block.svg"
<figcaption>One ADPCM block. Fourteen data bytes carry 28 samples, the earlier of each pair in the low four bits.</figcaption>
</figure>

To decode one sample, the hardware makes a guess from the two samples it has already produced, adds the stored step, and clamps the result to 16 bits. The guess is a **filter**: a weighted sum of the last two samples, with one of five pairs of weights picked by the header. The step is a signed 4-bit number, from -8 to +7, scaled up by a **shift** that is also in the header. These are the weights and the decode, written out:

```cpp
--8<-- "examples/voices/adpcm.hh:decode"
```

The filter weights are the same ones the CD-ROM uses for its own ADPCM, which is why the SPU page calls the shift and filter [the same as for CD-XA](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-samples). Filter 0 ignores the past, so the first block of a sample can always use it: there is no past yet.

Now go the other way, and encode a block by hand. Take 28 samples that make one cycle of a sine wave, with a peak of 12000. Pick filter 0, so the guess is always zero and each step has to stand for the sample itself. The loudest sample is 12000, and a step can be at most 7, so the scale has to be at least 12000/7, about 1715. The shift gives a scale of 4096, divided by two that many times. Shift 1 is a scale of 2048, and 7 times 2048 is 14336, which is enough. Shift 2 would be 1024, too small. So the header is shift 1, filter 0, which is the byte `0x01`.

Then each sample is its value divided by 2048 and rounded: 0 becomes 0, 2670 becomes 1, 5207 becomes 3, 7482 becomes 4, and so on up to 12000, which becomes 6. The first data byte packs the first two steps, the earlier one low: step 1 over step 0 is `0x10`, and the next one is `0x43`.

Decode those steps again and 12000 comes back as 12288. Over the block, the typical error (the root of the mean square) is 678. The other filters can do better, because on a smooth wave the last samples say a lot about the next one. For this block the best choice is filter 1 with shift 3, and the typical error falls to 132. The encoder of the example finds it by trying every filter and every shift:

```cpp
--8<-- "examples/voices/adpcm.hh:encode"
```

Sixteen bytes carry 28 samples, where 28 raw samples would be 56 bytes, so ADPCM is 3.5 times smaller. It also fixes how much sound fits in the 512 KB of sound RAM. One second at 44100 Hz is 1575 blocks, or 25,200 bytes. A sample recorded at a lower rate has fewer blocks per second, and a lower pitch plays it at the right speed:

| Recorded at | Pitch | Seconds in 512 KB |
|---|---|---|
| 44100 Hz | 0x1000 | 20.8 |
| 22050 Hz | 0x0800 | 41.6 |
| 11025 Hz | 0x0400 | 83.2 |

A lower rate also loses the high frequencies: a recording at 11025 Hz holds nothing above 5512 Hz. That is acceptable for a voice and poor for a cymbal.

## Loops

The flag byte of each block says what to do when the block finishes. [Three bits](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-samples) matter:

```cpp
--8<-- "examples/voices/adpcm.hh:block"
```

When a voice starts a block with the loop start flag, it copies the address of that block into its **repeat address** register. When it finishes a block with the end flag, it jumps to the repeat address. It also sets its bit in the [ENDX register](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-voice-flags), so a program can tell that the end was reached.

The second end bit decides whether the voice is still heard after the jump. With both bits, value 3, the voice goes on, and a sample whose last block jumps back to its first is a tone that holds forever. With the end bit alone, value 1, the hardware sets the volume of the voice to zero at the jump. That is how you end a sound that plays once, like a footstep.

What if you forget the flags? The voice doesn't know how long your sample is. We played a single block with no flags. A tenth of a second later the voice was still going, well past the 28 samples of the block, reading on through whatever came next in sound RAM.

The example's tone is one cycle of a sine wave, twice over, in two blocks:

```cpp
--8<-- "examples/voices/voices.cpp:tone"
```

One block that jumps to itself would be enough for the hardware, and we checked that it holds its note. The version of PCSX-Redux we used silences such a voice, so the example uses two blocks and works in both.

## Pitch

A voice plays its sample at a speed set by the pitch register. The value [0x1000 means 44100 samples a second](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-pitch). Double it to 0x2000 and the sample plays twice as fast, an octave higher. Halve it to 0x0800 and it plays an octave lower. A piano has twelve keys per octave, and each multiplies the frequency by the twelfth root of two, about 1.0595. So a scale is a table of pitch values:

```cpp
--8<-- "examples/voices/voices.cpp:pitch"
```

One cycle of our tone is 28 samples, so at 0x1000 its frequency is 44100/28, or 1575 Hz. That is a shrill note. The keyboard starts two octaves lower, at 394 Hz.

There is a ceiling. Anything [above 0x3fff plays as 0x3fff](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-pitch), four times 44100. We played the same sample at 0x3fff and at 0x4000 and it ended after 5.2 ms both times.

Well before that ceiling, another limit applies. The SPU outputs 44100 samples a second whatever the pitch. At 0x4000 a voice moves four samples ahead for each one it outputs, and [the ones in between are skipped](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-adpcm-pitch). Fast detail in the sample then turns into tones that were never there. A smooth sine at four times its speed survives this, and a cymbal does not. If you need a sound over several octaves, store it at a low rate, so that most of its range is under 0x1000.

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

The shift and step together say how fast a phase moves. For a linear attack the [rule](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#envelope-operation-depending-on-shiftstepmodedirection) is short. With step 0, the level goes up by 7 at a time. At shift 11 that happens at every sample, 44100 times a second. Each shift above 11 doubles the wait between two steps, and each shift below 11 doubles the size of the step.

The top is 0x7fff, or 32767, which is 4681 steps of 7. So shift 11 should take 4681 samples, 106 ms, and shift 12 should take twice that. We will check both.

This is the envelope of the example's keys:

```cpp
--8<-- "examples/voices/voices.cpp:adsr"
```

## Key on, key off

You start and stop voices through four write-only registers: [key on](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-voice-flags) for the low 16 voices and for the high 8, and key off likewise. A one bit starts or releases the matching voice; a zero leaves it alone. So to play voices 0 and 3 at once you write `0b1001` to key on, and the other voices keep doing whatever they were doing.

Key on does not act at once. The SPU [looks at it every second sample, then stays silent for four more](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#key-on-latency) while it gets the first block. That is at most seven samples, under 0.2 ms. You won't hear it, but a program that reads the envelope right after a key on reads zero or the end of the previous note.

These are separate write-only registers, so you can set a bit in each in the same breath. The order the SPU sees them in is not the order you write them. It picks up key on [every second sample](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#key-on-latency), and a key off in the same window is handled together with it. We keyed a voice on, then off a fixed number of samples later, 32 times at each spacing. A key off in the same sample as the key on, or the next one, was lost every time, 0 of 32 heard; three samples later it took hold in about two thirds of the tries; four samples later, always. So a key off too close behind a key on does nothing, and the note holds.

You don't need a key off to play a voice again. Key on alone restarts the envelope from zero, which it did in all 32 tries on a voice that was holding a note.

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

How long does an upload take? The longer sample of the example, a low steady tone, is 512 bytes, or 128 words. The bus needs [4 cycles a word](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates), so about 500 cycles. But the SPU takes the data 16 words at a time, and after each group it needs [about 1000 cycles](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates) before it asks for more. Eight groups should then take around 8000 cycles, plus the waits before and after.

The whole call took about 10,300 cycles, 300 microseconds, the same on all four consoles. The transfer is a small part of it, and the waits are the rest. Seconds of sound take a noticeable time at this speed, so upload your samples while the game is loading, and use the version of `dmaWrite` that takes a callback if you have to upload during play.

## Reverb

The SPU can also add **reverb**, the echoes that make a sound seem to happen in a room. An echo is an old sound, so the SPU has to remember what it played. It does that in sound RAM, in a [work area](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-reverb-registers) that starts where you say and always ends at the last byte. The SPU goes round this area, writing the new sound mixed with weaker copies of the old, and reading echoes back.

Thirty-two registers set the delays and the strengths. You don't have to work them out: psx-spx lists [nine presets](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-reverb-examples), each with the size of its work area. This is the one called Room, which takes 9,920 bytes. Hall takes 44,512.

```cpp
--8<-- "examples/voices/reverb.hh:reverb"
```

The area has to be cleared first, or the SPU plays the garbage in it as an echo. This preset also [reads below its area](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-reverb-formula), so we clear that part too. The last function chooses the voices that feed the reverb. They are still heard directly, with the echoes added.

You can see it work without hearing it. We read the work area back before playing a note and after a fifth of a second with the reverb on. Before, every byte was zero; after, about 9,460 of its 9,920 bytes had been written.

## What CD audio shares

Music from the disc ends in the same place. The CD-ROM controller sends it [straight to the SPU](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-overview), over the short line in the drawing of chapter 1. It uses none of the 24 voices, and no sample memory apart from the capture buffers. The SPU has [a volume and a switch](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-control-and-status-register) for this input, and another switch that sends it through the reverb. Then it is added to the voices.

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

Until you press something the program plays the scale by itself. Each bar jumps up at key on, drops to the sustain level, and sinks to zero after key off.

<figure class="book-screen" markdown="0">
<img src="../img/voices.png" width="720" height="540" alt="The voices program on a television: the title, and a row of green bars of different heights, each the envelope of one voice.">
<figcaption>The program on a real console (an SCPH-1001). The newest note is on the right, and the older ones are fading.</figcaption>
</figure>

You can [download the program](/play/voices.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/voices) with `make`.

### What the console says

Built with `BOOK_CI=true`, the example measures itself and prints the results. Every number of ours in this chapter comes from there. It first reads the uploaded sample back from sound RAM with a DMA transfer the other way, and compares. On all four consoles the 512 bytes were identical.

Then it times the attack. It keys on a voice with a linear attack and reads the envelope register in a loop until it shows 0x7fff:

| Attack, linear, step 0 | Predicted | Measured |
|---|---|---|
| Shift 11 | 4681 samples, 106.1 ms | 4687 samples, 106.3 ms |
| Shift 12 | 9362 samples, 212.3 ms | 9367 samples, 212.4 ms |

The four consoles agreed to within a sample, and the emulator matched too. The measured counts are five or six samples over the prediction, the wait after key on. The step at shift 12 is half as frequent as at shift 11, so it takes twice as long, with no surprise at the larger shift.

## Try it

1. The longer sample is 32 blocks. How long does it last at pitch 0x1000? Which pitch makes it last one second?
2. You record a footstep and convert it to 40 blocks. Which flags do the blocks need? What will you hear if you leave them all at zero?
3. In the example's envelope, change the sustain level from 10 to 0 and hold a key. Is the voice silent once the decay is over?
4. You have a sample recorded at 22050 Hz. Which pitch plays it at its true speed? Which pitch plays it an octave higher, and are any samples skipped?
5. Predict the attack time for a linear attack with step 0 at shift 10, then at shift 13.

??? question "Answers"

    **1.** It has 32 times 28, or 896 samples, so it lasts 20.3 ms. To last one second it has to play 896 samples a second. The pitch is 0x1000 times 896/44100, which is 83, or 0x53. At that pitch we measured the sample running for 0.99 seconds.

    **2.** The last block needs the end flag alone, value 1. The others need none. With no flags at all the voice plays the footstep and then goes on through the rest of sound RAM, and you hear noise.

    **3.** No. The sustain level is [(N + 1) times 0x800](https://psx-spx.consoledev.net/dev/ps1/spu/soundprocessingunitspu/#spu-volume-and-adsr-generator), so 0 means 0x800, a sixteenth of the top. We measured 0x7f7 after half a second, and it stays there. To make a voice fade out by itself while the key is held, give the sustain phase a faster shift and let it fall.

    **4.** 0x0800, since 0x1000 means 44100 samples a second. An octave higher is 0x1000, which plays each sample once and skips none.

    **5.** At shift 10 the steps are 14, twice as big, so 2341 samples or 53.1 ms. At shift 13 there is one step of 7 every four samples, so 18,724 samples or 424.6 ms. We measured 2347 samples and 18,725.

The SPU waits for orders and then works alone. In the next chapter the orders come from the player: we read the controllers.
