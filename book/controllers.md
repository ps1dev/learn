---
title: Controllers
description: The serial protocol under a PlayStation pad, how one poll is a short conversation of a few bytes, what it costs, and how psyqo reads it.
---

<p class="book-chapter">Chapter 11</p>

# Controllers

A controller is a small chip on the end of a wire. It holds no state your game can see except the position of its buttons and sticks. It speaks only when spoken to. To know that the player pressed X, your program has to ask, byte by byte, and read the answer back.

This chapter is about that conversation. We will watch one poll go out and come back, time it on a real console, decode the bytes into buttons and sticks, and then hand the job to psyqo. By the end you can read every pad plugged into the machine, tell a stick at rest from a stick held still off-center, and say how many frames pass between a press and the picture that answers it.

## A chip on a wire

The two controller ports are wired to one device inside the CPU chip, the first serial port, **SIO0**. It is a shared bus: both controllers and both memory cards hang off the same four signal wires, and only one of them talks at a time.[^sio] The protocol is close to [SPI](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-overview/#controller-and-memory-card-overview): a clock wire, one data wire in each direction, and a select wire. The console is always the master. It drives the clock, and every tick of the clock moves one bit each way at the same time.

[^sio]: SIO0 is mapped at `0x1f801040`. It is a different unit from SIO1 at `0x1f801050`, the link-cable port. See [Serial Interfaces (SIO)](https://psx-spx.consoledev.net/dev/ps1/sio/serialinterfacessio/#serial-interfaces-sio).

Three details shape everything that follows.

- **Transfers are a byte at a time, and full duplex.** Every byte you send clocks a byte back. There are no separate read and write phases. To receive a byte you have nothing to say about, you send a `00h` and keep the reply.
- **A select byte picks the device.** When the console pulls the select wire low, both the controller and the memory card on that port wake up. The first byte sent says which one should answer: `01h` for the controller, `81h` for the memory card.[^addr] The other stays quiet.
- **The pad asks for the next byte.** After it has sent a byte, the pad pulses a wire called **/ACK** low for a moment to say "I have more, clock me again." No pulse means the conversation is over. The kernel's driver waits about 100 µs for that pulse and [gives up](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-signals/#controller-and-memory-card-signals) if it never comes, so a missing or unplugged pad costs a time-out, not a hang.

[^addr]: The addresses are listed under [Device addressing](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-overview/#controller-and-memory-card-overview). Memory cards are the next chapter.

In psyqo the port registers live in the `psyqo::Hardware::SIO` namespace. Sending a byte and waiting for the reply is this short:

```cpp
--8<-- "examples/pads/pads.cpp:transceive"
```

The status register tells us when a byte has arrived (`STAT_RXRDY`) and whether /ACK is being held low (`STAT_ACK`). The /ACK pulse also raises an interrupt, bit 7 of the interrupt status, which is the flag we poll in `waitForAck`.

## One poll

Reading a standard controller is a fixed exchange of five bytes. Here it is, both directions at once.

<figure markdown="0">
--8<-- "poll-timeline.svg"
<figcaption>One poll of a digital pad. The console's bytes go out on top, the pad's reply comes back underneath, and the pad pulses /ACK between bytes to ask for the next one.</figcaption>
</figure>

The first byte the pad sends, while it is still working out that it is being addressed, is garbage (its line is floating), so we ignore it. The second is the controller's **id**, the third is always `5Ah`, and the last two are the sixteen buttons. The [sequence](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-communication-sequence/#controller-communication-sequence) is the same on every pad; only the id and the number of bytes that follow change.

We can run exactly this exchange by hand and keep every byte. Select port 1, send `01h`, `42h` and three zeros, wait for /ACK between each:

```cpp
--8<-- "examples/pads/pads.cpp:rawpoll"
```

On a real console (an SCPH-5501) with a digital pad in port 1 and no buttons pressed, the five bytes come back as:

```
ff 41 5a ff ff
```

`ff` is the ignored float, `41` is the id, `5a` the fixed byte, and `ff ff` is the button halfword with nothing pressed.

### Why pressed buttons read zero

That idle `ff ff` is the first surprise. The buttons are **active low**: a bit is `1` when its button is released and `0` when it is [pressed](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-standard-digital-analog-controllers/#standard-controllers). Nothing pressed is all ones, `FFFFh`. Hold Start, which is bit 3, and the halfword reads `FFF7h`. The wire rests high, and a closed button pulls its line to ground, so "pressed" is the low state. You test a button by checking that its bit is zero.

The sixteen bits, from bit 0, are: Select, L3, R3, Start, Up, Right, Down, Left, L2, R2, L1, R1, Triangle, Circle, Cross, Square. L3 and R3 are the stick buttons. They mean something only on an analog pad.

### Reading the id

The id byte packs two things. Its low nibble is the number of halfwords that follow, and its high nibble is the [controller type](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-communication-sequence/#controller-id-halfword-number-0). A digital pad is `41h`: type 4, and 1 following halfword (the buttons). An analog pad is `73h`: type 7, 3 halfwords (buttons and two sticks). With the fixed `5Ah` on top, the full 16-bit id reads like this:

| Device | id | Halfwords |
|---|---|---|
| Digital pad | `5A41h` | buttons |
| Analog pad, red LED | `5A73h` | buttons, 2 sticks |
| Analog stick / pad, green LED | `5A53h` | buttons, 2 sticks |
| Mouse | `5A12h` | buttons, 2 motion counters |
| Multitap, when active | `5A80h` | 16 halfwords |
| Config mode | `5AF3h` | varies |
| Nothing connected | `FFFFh` | none |

A disconnected port floats high, so it reads `FFFFh` and the poll times out after the first byte. That is how you tell an empty port from a pad with every button up: the empty port never pulses /ACK.

## What a poll costs

The clock runs at about 250 kHz,[^baud] so one byte of eight bits takes about 32 µs on the wire, and a five-byte poll spends most of its time waiting for bits to shift. The exact cost is worth measuring, because it decides how often you can afford to poll.

[^baud]: The kernel sets the baud reload to `0088h`, which is 33.8688 MHz / 136 ≈ 249 kHz. See the [BR register](https://psx-spx.consoledev.net/dev/ps1/sio/serialinterfacessio/#serial-interfaces-sio).

The example times `rawPoll` with the free-running timer from chapter 2, interrupts off, keeping the fastest of a few runs. Two SCPH-5501 consoles both reported the same number:

> **4895 cycles** for one five-byte poll, which at 33.8688 MHz is **144.5 µs**.

That is 0.87% of a 60 Hz frame. The serial clock sets this cost. The processor spends those 145 µs spinning in `waitForAck` and `transceive`, doing no useful work, while the bits shift one at a time. An analog pad sends four more bytes, so its poll runs longer in proportion. Polling both ports each frame doubles it. Even so, reading every port is a rounding error against the 566,000 cycles in a frame.

When in the frame should it happen? Right after the vertical blank, before you build anything. psyqo reads the pads in its per-frame callback, which runs at the start of each frame, so the freshest input feeds the frame you are about to simulate and draw. The one time to avoid is the middle of a memory card transfer: the card shares this bus, and two owners clocking it at once corrupt each other. psyqo guards the bus with a lock (`SIO0Bus`) and defers a pad poll that would land during a card transfer.

## Digital and analog

A digital pad reports only the sixteen buttons. An analog pad adds two sticks, each two bytes: X then Y, `00h` to `FFh`, with `80h` at the center.[^center] One stick is the right stick (bytes at index 0 and 1), the other the left (index 2 and 3).

[^center]: The ranges are in [Standard Controllers](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-standard-digital-analog-controllers/#standard-controllers): `00h`=left/up, `80h`=center, `FFh`=right/down.

Center is not exactly `80h`. A real stick at rest reports a small box of values around the middle, and the box differs from pad to pad: psx-spx lists one SCPH-1200 resting between `6Ch` and `8Ah` on X, another pad between `8Ah` and `9Fh`. If you feed the raw value straight into movement, the character drifts while the player holds nothing. The fix is a **dead zone**: a region near the center that reads as no input at all.

The honest shape for a dead zone is a circle, not a square. Treat the stick offset as a 2D vector, measure its length, and drop everything shorter than a threshold. Do it per-axis instead and the diagonals leak, because a stick at rest can sit `10h` off on both axes at once, which is farther from center than `10h` on one axis alone.

<figure markdown="0">
--8<-- "deadzone.svg"
<figcaption>The 8-bit field of a stick. The square is every value it can report, the small circle is the dead zone we ignore, and the dashed ring is the edge past which the stick can't reach in the diagonals. A held position is rescaled so the dead zone's edge counts as zero.</figcaption>
</figure>

There is no floating-point unit on this machine (chapter 2), so we do this in **fixed point**: integers that stand for fractions, the subject of chapter 8. We turn each axis into a fraction of full scale in `psyqo::FixedPoint`, take the length with the integer square root, and rescale what's left so the stick still reaches 1 at the corners.

```cpp
--8<-- "examples/pads/pads.cpp:deadzone"
```

One catch worth knowing before you plug in a pad and see nothing move: an analog pad **boots in digital mode**. It reports `5A41h`, like a plain digital pad, and sends no stick bytes until the player presses the Analog button, or the game switches it over with a configuration command. We come back to that command below. On both consoles we tested, the analog pads sat in digital mode and read `5A41h`; the sticks only appear once analog mode is on.

## Events and states

A game asks two different questions about a button.

- **What is its state this frame?** Held or not. Movement wants this: while Left is down, walk left. You read it fresh every frame and act on it.
- **Did it just change?** An **event**: pressed this frame, or released this frame. A menu wants this. If you jumped on every frame Cross was down, one press would fire for every frame the finger rested on the button, a dozen jumps from one tap.

A press event is "down now, up last frame." A release is "up now, down last frame." So you need both the current reading and the one from the frame before, and you compare them:

```cpp
bool pressed = down && !wasDown;
bool released = !down && wasDown;
wasDown = down;
```

psyqo does exactly this for you. It keeps the previous frame's buttons, and between frames it calls your event callback once for each button that changed, as a `ButtonPressed` or `ButtonReleased`. The current state is still there to read directly. A game uses states for the stick and the movement keys and events for everything that should happen once per press.

## Input lag

Count the frames from a finger going down to the pixel that answers. The pad is polled once per frame, just after vblank. Press the button one microsecond after that poll and it waits almost a whole frame to be read. The frame you build from it is shown at the next vblank. Then the television spends a frame scanning it onto the glass. So even with nothing wasted, two to three frames pass, 33 to 50 ms at 60 Hz, between the press and the light.

You cannot remove that budget, but you can avoid adding to it. The BIOS driver, which psyqo's `SimplePad` uses, reads only one port per frame when two pads are connected, so the second pad is a frame staler than the first. `AdvancedPad` can poll both ports every frame (its `PollingMode::Fast`) at the cost of a second poll's 145 µs. The example uses fast mode for that reason. Buffering a frame of rendering, or letting a slow callback push past vblank, each add a frame you will feel.

## SimplePad and AdvancedPad

psyqo offers two readers. Each hides a different part of the protocol.

**`SimplePad`** is a thin layer over the BIOS. Its `initialize` calls the BIOS routines that read pad 1 and pad 2 into two buffers on every vblank, and `SimplePad` reads the buffers. That means it inherits the BIOS's habits: it must be set up before the BIOS memory card functions, it will not work if your program takes over the kernel, and it alternates between the two pads frame by frame. It exposes only connection and button state. There is no stick accessor. For a game that needs two digital pads and nothing more, it is the least code.

**`AdvancedPad`** ignores the BIOS and drives SIO0 itself, with the byte-by-byte loop we wrote above. Because it owns the protocol, it can do what the BIOS cannot: read the analog sticks (`getAdc`), report the pad type (`getPadType`), hand you the raw halfwords (`getHalfword`), poll both ports each frame, and walk a multitap. It is the one to reach for when you want sticks, a mouse, a multitap, or freedom from the kernel. The example uses it.

### The multitap

A [multitap](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-multitap-adaptor/#controller-and-memory-card-multitap-adaptor) (the SCPH-1070) is an adaptor that puts four pads and four memory cards on one port. It is invisible until you ask for it. Send the normal `01h 42h` but put `01h` in the third byte instead of `00h`, and the *next* poll returns the tap's own id `5A80h` followed by four halfword blocks, one per slot, each padded to four halfwords. Empty slots come back as `FFFFh`. psyqo's `AdvancedPad` sends that request, detects the `5A80h`, and switches to a longer read that clocks in all four slots in one go (it even speeds the clock up mid-transfer). The slots then show up as pads `1a` through `1d` and `2a` through `2d`.

### Configuration mode and rumble

Switching an analog pad into analog mode by software, and running the rumble motors, both go through **configuration mode**. You enter it by sending command `43h` with a `01h` argument; the pad then answers with the id `5AF3h` and accepts a small [command set](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-configuration-commands/#configuration-commands). Command `44h` sets analog or digital mode and optionally locks it. Rumble has an old one-motor form, where two bytes of the ordinary read command drive the small motor directly, and a new [two-motor form](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-vibration-rumble-control/#vibrationrumble-control) where command `4Dh` maps each motor onto a byte of the read command and a 60-unit current limit stops you from browning out the port.

Two cautions make rumble easy to get wrong. Entering config mode starts a watchdog that resets the pad to digital after about a second of silence, so you must keep polling even while loading. And the whole scheme assumes you hold the shared bus safely. psyqo's `AdvancedPad` does not implement config mode or rumble (its source marks config mode as unfinished), so to use them you drive SIO0 yourself. The example does not: there is no safe psyqo entry point, and driving the bus by hand next to the card is a good way to corrupt a save. Describe the motors correctly, and leave them off until you own the whole protocol.

## The example

`pads` reads every connected pad through `AdvancedPad`, prints each one's id, its four raw halfwords and its decoded buttons, and draws the left stick as a dot inside a box with the dead zone marked. The top line is the measured poll cost and the real five bytes from a hand poll of port 1.

<figure class="book-screen" markdown="0">
<img src="../img/pads.png" width="720" height="540" alt="The pads program on a television: a list of pad slots, the selected pad's id 5a41 and raw halfwords, a row of decoded buttons with Cross and Square lit, and the measured poll cost of 4895 cycles.">
<figcaption>The program on a real console (SCPH-5501). Port 2 held Cross and Square, so its button halfword reads 3fffh and the program lit X and [].</figcaption>
</figure>

Under CI the program takes a different path. PCSX-Redux has an emulated pad, and the test forces Start down on it through a line of Lua. The program then checks that it reads the right id (`5A41h`) and sees the forced press decoded, and only then reports success. You can [download pads](/play/pads.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/pads). As in the earlier chapters, the cycle count shown in an emulator is not the console's; the 145 µs is the measured one.

## Try it

1. Predict the five bytes a hand poll returns from a digital pad with only Circle held. Circle is bit 13. Then check against the idle `ff 41 5a ff ff`.
2. An analog pad reports id `5A73h`. How many bytes does a full poll transfer, and roughly how long does it take at 32 µs a byte? Compare with the measured 145 µs for the five-byte digital poll.
3. Why does a per-axis dead zone let a resting stick leak into diagonal movement, while a radial one does not?
4. A game reads the pad and jumps "while Cross is down." Describe what the player sees from a single tap, and the one-line change that fixes it.
5. With `SimplePad` and two pads connected, pad 2's input is one frame older than pad 1's. Why, and what does `AdvancedPad` do differently?

??? question "Answers to 1, 2, 3 and 4"

    **1.** `ff 41 5a ff df`. Circle is bit 13, which lives in the high button byte (bits 8 to 15), sent last. Clearing it turns that byte from `ff` into `df`, so `FFFFh` becomes `DFFFh` and reaches the wire low byte first as `ff df`. The low button byte, the id and the fixed byte do not change.

    **2.** Nine bytes: the ignored float, id, `5Ah`, two button bytes, and four stick bytes. At 32 µs each that is about 290 µs of wire time, close to twice the digital poll, which fits the measured 145 µs for five bytes.

    **3.** A stick at rest can sit a little off on both axes at once. Its distance from center is then larger than either axis alone, but a per-axis test only checks each axis against the threshold, so the small diagonal offset passes through. A radial dead zone measures the true distance and drops it.

    **4.** The character jumps every frame the button stays down, so one tap becomes a stream of jumps. Jump on the press event instead: `if (down && !wasDown) jump();`, updating `wasDown` each frame.

The pad and the memory card share this same serial bus. The next chapter picks up the other address on it, `81h`, and the 128 KB card behind it.
