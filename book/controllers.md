---
title: Controllers
description: The serial protocol under a PlayStation pad, how one poll is a short conversation of a few bytes, what it costs, and how psyqo reads it.
---

<p class="book-chapter">Chapter 11</p>

# Controllers

A controller is a small chip on the end of a wire. It holds no state your game can see except the position of its buttons and sticks. To know that the player pressed Cross, your program has to ask, byte by byte, and read the answer back.

This chapter is about that conversation. We will watch one poll go out and come back, time it on a real console, decode the bytes into buttons and sticks, and then hand the job to psyqo. By the end you can read every pad plugged into the machine, ignore the wobble of a stick at rest, and say how many frames pass between a press and the picture that answers it.

## A chip on a wire

The two controller ports are wired to one device inside the CPU chip, the first serial port, **SIO0**. It is a shared bus. The two ports share the clock line, the two data lines and the /ACK line, and each port has its own select wire; a controller and a memory card hang off each.[^sio] The protocol is close to [SPI](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-overview/#controller-and-memory-card-overview), the chip-to-chip serial scheme: a clock wire, one data wire in each direction, and a select wire. The console is the master, which means it alone drives the clock, and every tick of the clock moves one bit each way at the same time.

[^sio]: SIO0 is mapped at `0x1f801040`. It is a different unit from SIO1 at `0x1f801050`, the link-cable port. A bit in the control register chooses which port's select wire the console pulls low. See [Serial Interfaces (SIO)](https://psx-spx.consoledev.net/dev/ps1/sio/serialinterfacessio/#serial-interfaces-sio).

Three rules:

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

The first byte the pad sends, while it is still working out that it is being addressed, is garbage (its line is floating), so we ignore it. The figure's hi-Z marks that floating wire, driven by nobody. The second is the controller's **id**, the third is normally `5Ah`, and the last two are the sixteen buttons. The [sequence](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-communication-sequence/#controller-communication-sequence) is the same on every pad; only the id and the number of bytes that follow change.

We can run exactly this exchange by hand and keep every byte. Select port 1, send `01h` to address the controller, `42h` to mean "send me your state", and three zeros to clock back the rest, waiting for /ACK between each. The register writes set the baud rate, an 8-bit word (`Mode = 0x0d`), and then pull the select wire low (`CTRL_DTR`) and enable the transmitter and the /ACK interrupt (`CTRL_TXEN`, `CTRL_ACKIRQEN`):

```cpp
--8<-- "examples/pads/pads.cpp:rawpoll"
```

On a real console (an SCPH-5501) with a digital pad in port 1 and no buttons pressed, the five bytes come back as:

```
ff 41 5a ff ff
```

`ff` is the ignored float, `41` is the id, `5a` the fixed byte, and `ff ff` is the button halfword with nothing pressed.

### Why pressed buttons read zero

The buttons are **active low**: a bit is `1` when its button is released and `0` when it is [pressed](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-standard-digital-analog-controllers/#standard-controllers). Nothing pressed is all ones, `FFFFh`. Hold Start, which is bit 3, and the halfword reads `FFF7h`. You test a button by checking that its bit is zero.

The sixteen bits, from bit 0, are: Select, L3, R3, Start, Up, Right, Down, Left, L2, R2, L1, R1, Triangle, Circle, Cross, Square. L3 and R3 are the stick buttons. They report presses only on an analog pad in analog mode.

### Reading the id

The id byte packs two things. Its low nibble (its low four bits) is the number of halfwords that follow, and its high nibble is the [controller type](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-communication-sequence/#controller-id-halfword-number-0). A digital pad is `41h`: type 4, and 1 following halfword (the buttons). An analog pad is `73h`: type 7, 3 halfwords (buttons and two sticks). A low nibble of 0 is the exception: it means 16. With the fixed `5Ah` on top, the full 16-bit id reads like this:

| Device | id | Halfwords |
|---|---|---|
| Digital pad | `5A41h` | buttons |
| Analog pad, red LED | `5A73h` | buttons, 2 sticks |
| Analog stick / pad, green LED | `5A53h` | buttons, 2 sticks |
| Mouse | `5A12h` | buttons, motion (x, y) |
| Multitap, when active | `5A80h` | 16 halfwords |
| Config mode | `5AF3h` | 3 halfwords |
| Nothing connected | `FFFFh` | none |

A disconnected port floats high, so it reads `FFFFh` and the poll times out after the first byte. That is how you tell an empty port from a pad with every button up: the empty port never pulses /ACK.

## What a poll costs

The clock runs at about 250 kHz,[^baud] so one bit takes 136 cycles and one byte of eight bits takes 1088 cycles, which is 32.1 µs. We can predict the floor before we measure. Five bytes on the wire are 5 × 1088 = 5440 cycles, 160.6 µs. The pad then pulses /ACK between bytes, and our code waits for each pulse and for it to end, so four more gaps come on top. Those gaps are harder to predict, since they depend on how fast the pad answers and how long it holds the line, so we measure the whole poll and see how far above the floor it sits.

[^baud]: The kernel sets the baud reload to `0088h`, which makes the serial clock high for `44h` cycles then low for `44h` cycles, so a bit is 136 cycles and the rate is 33.8688 MHz / 136 ≈ 249 kHz. See the [BR register](https://psx-spx.consoledev.net/dev/ps1/sio/serialinterfacessio/#serial-interfaces-sio).

The first version of this measurement reported 4895 cycles, 144.5 µs. That is below the 5440 cycles the five bytes alone must take, so it cannot be the time of a whole poll. It was the time of a poll that stopped early: the old code broke out of the loop when a pad failed to raise /ACK but still returned the elapsed time, and the measurement kept the fastest of several tries, so a short, failed poll won. The fix is to count the bytes a poll received and time only the ones that got all five. `rawPoll` now returns that count, and `start` keeps the fastest complete poll together with the bytes it read, so the number and the bytes on the screen come from the same poll.

The example times `rawPoll` with the free-running timer from chapter 1, interrupts off, keeping the fastest complete run. On an SCPH-5501 with a digital pad in port 1:

> **8410 cycles** for one complete five-byte poll, which at 33.8688 MHz is **248.3 µs**.

That is above the floor, by about 2970 cycles. The four /ACK gaps take that much between them, roughly 22 µs each, which is more than the /ACK pulse alone: each gap waits for the pulse to arrive, then for it to clear, before the next byte clocks.

The number is not the same on every console, because the same program polls whatever is in port 1, and different controllers hold /ACK for different lengths of time (psx-spx gives 60 to 155 cycles, by model). The five bytes were complete each time, but the gaps differed: one console with a neGcon in port 1 measured 8139 cycles, another with a light gun 7989, against the digital pad's 8410. The floor of 5440 held on all of them; only the /ACK gaps moved.

The serial clock sets most of the cost. The processor spends those microseconds spinning in `waitForAck` and `transceive` while the bits shift one at a time. An analog pad sends four more bytes, so its poll runs longer in proportion. Polling both ports each frame doubles it. Even so, one poll is under 1.5% of the 566,000 cycles in a frame, and two are under 3%.

When in the frame should it happen? Right after the vertical blank, before you build anything. psyqo reads the pads in its per-frame callback, which runs at the start of each frame, so the freshest input feeds the frame you are about to simulate and draw. The one time to avoid is the middle of a memory card transfer: the card shares this bus, and two owners clocking it at once corrupt each other. psyqo guards the bus with a lock (`SIO0Bus`). A pad poll that would land during a card transfer is held pending and run later, once the bus is idle.

## Digital and analog

A digital pad reports only the sixteen buttons. An analog pad adds two sticks, each two bytes: X then Y, `00h` to `FFh`, with `80h` at the center.[^center] One stick is the right stick (bytes at index 0 and 1), the other the left (index 2 and 3).

[^center]: The ranges are in [Standard Controllers](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-standard-digital-analog-controllers/#standard-controllers): `00h`=left/up, `80h`=center, `FFh`=right/down.

Center is not exactly `80h`. A real stick at rest reports a small box of values around the middle, and the box differs from pad to pad: psx-spx lists one SCPH-1200 resting between `6Ch` and `8Ah` on X, one SCPH-110 between `8Ah` and `9Fh`, which is `1Fh` (31 units) off center. If you feed the raw value straight into movement, the character drifts while the player holds nothing. The fix is a **dead zone**: a region near the center that reads as no input at all.

Use a circle for the dead zone. Treat the stick offset as a 2D vector, measure its length, and drop everything shorter than a threshold. That ignores a disc around the center. Testing each axis on its own instead ignores a cross-shaped band: it still kills the wobble at rest, but it also zeroes a small sideways push while the stick is held hard up or down, so a gentle diagonal snaps onto the nearest axis. A circle treats every direction alike.

<figure markdown="0">
--8<-- "deadzone.svg"
<figcaption>The 8-bit field of a stick. The square is every value it can report, the small circle is the dead zone we ignore, and the dashed ring is the edge past which the stick can't reach in the diagonals. A held position is rescaled so the dead zone's edge counts as zero.</figcaption>
</figure>

There is no floating-point unit on this machine (chapter 2), so we do this in **fixed point**: integers that stand for fractions, the subject of chapter 8. We turn each axis into a fraction of full scale in `psyqo::FixedPoint`, take the length with the integer square root, and rescale what's left so a full push along one axis reaches 1. A corner is longer than that, so we clamp the result back onto the unit circle.

```cpp
--8<-- "examples/pads/pads.cpp:deadzone"
```

Our threshold is 0.25, which is 32 units off center. Some pads rest in a wider box than that, so a real game often wants a larger zone or a calibration step that learns each pad's rest point.

An analog pad **boots in digital mode**. It reports `5A41h`, like a plain digital pad, and sends no stick bytes until the player presses the Analog button, or, on a pad that supports it, the game switches it over with a configuration command. We come back to that command below. The pads on our consoles read `5A41h`, and one port held a neGcon reading `5A23h`. The id alone cannot tell a plain digital pad from an analog pad resting in digital mode: to find out, you send a configuration command and watch how the pad answers.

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

Count the frames from a finger going down to the pixel that answers. The pad is polled once per frame, just after vblank. A press one microsecond after that poll waits almost a whole frame to be read; a press just before the poll is read almost at once. The frame you build from it is shown at the next vblank. Then the television spends a frame scanning it onto the glass. So between one and three frames pass, 17 to 50 ms at 60 Hz, between the press and the light.

You cannot remove that budget, but you can avoid adding to it. The BIOS driver, which psyqo's `SimplePad` uses, reads both ports every vblank, so neither pad is staler than the other. `AdvancedPad` is the one that chooses: by default (`PollingMode::Normal`) it polls one port per frame, so the port it skipped is a frame older; `PollingMode::Fast` polls both every frame, at the cost of a second poll's wire time. The example uses fast mode for that reason. Buffering a frame of rendering, or letting a slow callback push past vblank, each add a frame you will feel.

## SimplePad and AdvancedPad

psyqo offers two readers. Each hides a different part of the protocol.

**`SimplePad`** is a thin layer over the BIOS. Its `initialize` calls the BIOS routines that read both pads into two buffers every vblank, and `SimplePad` reads the buffers. That means it inherits the BIOS's habits: it must be set up before the BIOS memory card functions, and it will not work if your program takes over the kernel. It exposes only connection and button state. There is no stick accessor. For a game that needs two digital pads and nothing more, it is the least code.

**`AdvancedPad`** ignores the BIOS and drives SIO0 itself, with the byte-by-byte loop we wrote above. Because it owns the protocol, it can do what `SimplePad` does not: read the analog sticks (`getAdc`), report the pad type (`getPadType`), hand you the raw halfwords (`getHalfword`), poll both ports each frame, and walk a multitap. It is the one to reach for when you want sticks, a mouse, a multitap, or freedom from the kernel. The example uses it.

### The multitap

A [multitap](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-multitap-adaptor/#controller-and-memory-card-multitap-adaptor) (the SCPH-1070) is an adaptor that puts four pads and four memory cards on one port. It is invisible until you ask for it. Send the normal `01h 42h` but put `01h` in the third byte instead of `00h`, and the *next* poll returns the tap's own id `5A80h` followed by four halfword blocks, one per slot, each padded to four halfwords. Empty slots come back as `FFFFh`. The request only takes if slot A holds a controller, since an empty slot A aborts the poll before the third byte is sent. psyqo's `AdvancedPad` sends that request, detects the `5A80h`, and switches to a longer read that clocks in all four slots in one go (it even speeds the clock up mid-transfer). The slots then show up as pads `1a` through `1d` and `2a` through `2d`.

### Configuration mode and rumble

Switching an analog pad into analog mode by software, and driving two motors, go through **configuration mode**. You enter it by sending command `43h` with a `01h` argument, and the pad answers with the id `5AF3h` and accepts a small [command set](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-configuration-commands/#configuration-commands). Command `44h` sets analog or digital mode and optionally locks it. The old one-motor [rumble form](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-vibration-rumble-control/#vibrationrumble-control) does not use config mode at all: two bytes of the ordinary read command drive the small motor. The new two-motor form does, with command `4Dh` mapping each motor onto a byte of the read command. Sony's library caps the total motor current at 60 units (600 mA, one unit is 10 mA) in software, once per frame. Command `4Dh` does not enforce that limit, so your own code must.

Entering config mode starts a watchdog that resets the pad to digital after about a second of silence, so you must keep polling even while loading. psyqo's `AdvancedPad` implements neither config mode (its source marks it unfinished) nor rumble, so to use them you drive SIO0 yourself, taking the `SIO0Bus` lock first. Two owners clocking the shared bus at once corrupt each other's transfers, so the example leaves the motors alone.

## The example

`pads` reads every connected pad through `AdvancedPad`, prints each one's id, the raw halfwords psyqo keeps for it, and its decoded buttons, and draws the left stick as a dot inside a box with the dead zone marked. The top line is the measured poll cost and the five bytes from a hand poll of port 1, with a count of how many of them arrived. The first halfword psyqo reports (`4100` here) is its own bookkeeping: the type byte and a connected flag. The `5A41h` from the wire and the five wire bytes are on the second line.

<figure class="book-screen" markdown="0">
<img src="../img/pads.png" width="720" height="540" alt="The pads program on a television: a list of pad slots, the selected pad's id 5a41 and raw halfwords, a row of decoded buttons with Cross and Square lit, and the measured poll cost in cycles and microseconds.">
<figcaption>The program on a real console (SCPH-5501). Port 2 held Cross and Square, so its button halfword reads 3fffh and the program lit X and [].</figcaption>
</figure>

Under CI the program takes a different path. PCSX-Redux has an emulated pad, and the test forces Start down on it through a line of Lua. The program then checks that it reads the right id (`5A41h`), sees the forced press decoded, and confirms that the hand poll clocked all five bytes with the id and the fixed `5Ah` in place, and only then reports success. You can [download pads](/play/pads.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/pads). As in the earlier chapters, the cycle count shown in an emulator is not the console's; the microsecond figure above is the measured one.

## Try it

1. Predict the five bytes a hand poll returns from a digital pad with only Circle held. Circle is bit 13. Then check against the idle `ff 41 5a ff ff`.
2. An analog pad reports id `5A73h`. How many bytes does a full poll transfer, and roughly how long does it take at 32 µs a byte? Compare with the wire time of the five-byte digital poll.
3. The stick is pushed to raw `(20h, 70h)`, with a threshold of `28h` from a center of `80h`. What does a radial dead zone return, and what does a per-axis one return? Which matches the player's intent?
4. A game reads the pad and jumps "while Cross is down." Describe what the player sees from a single tap, and the change that fixes it.
5. You read two pads through `SimplePad`, and a friend says pad 2's input is always a frame older than pad 1's. Is that true? What about `AdvancedPad` in its default mode?

??? question "Answers"

    **1.** `ff 41 5a ff df`. Circle is bit 13, which lives in the high button byte (bits 8 to 15), sent last. Clearing it turns that byte from `ff` into `df`, so `FFFFh` becomes `DFFFh` and reaches the wire low byte first as `ff df`. The low button byte, the id and the fixed byte do not change.

    **2.** Nine bytes: the ignored float, id, `5Ah`, two button bytes, and four stick bytes. At 32 µs each that is about 290 µs of wire time, close to twice the 160 µs of wire time in the five-byte digital poll.

    **3.** The offset from center is `(20h − 80h, 70h − 80h) = (−60h, −10h)`, that is `(−96, −16)` units. Its length is `sqrt(96² + 16²) ≈ 97`, well past the `28h` (40) threshold, so the radial zone keeps it and returns the full diagonal, mostly left with a little up. The per-axis zone checks each axis against 40: the X offset of 96 passes, but the Y offset of 16 is under 40 and is zeroed, so it returns pure left. The player pushed up and to the left, so the radial result matches the intent and the per-axis one drops the upward part.

    **4.** The character jumps every frame the button stays down, so one tap becomes a stream of jumps. Jump on the press event instead: `if (down && !wasDown) jump();`, and update `wasDown = down;` each frame.

    **5.** Not true for `SimplePad`. It reads the BIOS buffers, and the BIOS reads both ports every vblank, so the two pads are equally fresh. `AdvancedPad` is where it can happen: its default `PollingMode::Normal` polls one port per frame, so whichever port it skipped this frame is a frame older. `PollingMode::Fast` reads both every frame and removes the gap.

The pad and the memory card share this same serial bus. The next chapter picks up the other address on it, `81h`, and the 128 KB card behind it.
