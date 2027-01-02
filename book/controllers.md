---
title: Controllers
description: The serial protocol under a PlayStation pad, how one poll is a short conversation of a few bytes, what it costs, and how psyqo reads it.
image: img/pads.png
---

<p class="book-chapter">Chapter 11</p>

# Controllers

A controller is a small chip on the end of a wire. All it can tell your game is where its buttons and sticks are. To know that the player pressed Cross, your program has to ask, byte by byte, and read the answer back.

We will run that conversation once by hand, time it on a real console, decode the bytes into buttons and sticks, and then hand the job to psyqo. By the end you will be able to read every pad on the console, and ignore the wobble of a stick at rest. You will also know how many frames pass between a press and the picture that answers it.

## A chip on a wire

The two controller ports are wired to one device inside the CPU chip, the first serial port, **SIO0**. The two ports share most of their wires: the clock, the two data lines and a line called /ACK. Only the select wire is separate, one for each port. Each port has a place for a controller and one for a memory card.[^sio] The protocol is close to [SPI](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-overview/#controller-and-memory-card-overview), the chip-to-chip serial scheme: a clock wire, one data wire in each direction, and a select wire. The console is the master, which means it alone drives the clock, and every tick of the clock moves one bit each way at the same time.

[^sio]: SIO0 is mapped at `0x1f801040`. It is a different unit from SIO1 at `0x1f801050`, the link-cable port. A bit in the control register chooses which port's select wire the console pulls low. See [Serial Interfaces (SIO)](https://psx-spx.consoledev.net/dev/ps1/sio/serialinterfacessio/#serial-interfaces-sio).

The conversation has three rules:

- **Bytes go both ways at once.** For each byte you send, one comes back. This is called full duplex. There is no separate step for reading. When you only want to receive, you send `00h` and keep the reply. (`00h` is `0x00`. psx-spx writes hexadecimal numbers this way, and so do we in this chapter and the next.)
- **A select byte picks the device.** When the console pulls the select wire low, both the controller and the memory card on that port wake up. The first byte sent says which one should answer: `01h` for the controller, `81h` for the memory card.[^addr] The other stays quiet.
- **The pad asks for the next byte.** After it has sent a byte, the pad pulses a wire called **/ACK** low for a moment to say "I have more, clock me again." No pulse means the conversation is over. The kernel's driver waits about 100 µs for that pulse and [gives up](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-signals/#controller-and-memory-card-signals) if it never comes, so an empty port costs about that long.

[^addr]: The addresses are listed under [Device addressing](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-overview/#controller-and-memory-card-overview). Memory cards are the next chapter.

In psyqo the port registers live in the `psyqo::Hardware::SIO` namespace. Sending a byte and waiting for the reply is this short:

```cpp
--8<-- "examples/pads/pads.cpp:transceive"
```

The status register tells us when a byte has arrived (`STAT_RXRDY`) and whether /ACK is being held low (`STAT_ACK`). The /ACK pulse also raises an interrupt, bit 7 of the interrupt status, which is the flag we poll in `waitForAck`.

## One poll

Reading a standard controller is a fixed exchange of five bytes, in both directions at once.

<figure markdown="0">
--8<-- "poll-timeline.svg"
<figcaption>One poll of a digital pad. The console's bytes go out on top, the pad's reply comes back underneath, and the pad pulses /ACK between bytes to ask for the next one.</figcaption>
</figure>

The first byte that comes back means nothing. The pad doesn't know yet that we are talking to it, so nobody drives the wire. The figure marks this with hi-Z. We ignore that byte. The second is the controller's **id**, the third is normally `5Ah`, and the last two are the sixteen buttons. The [sequence](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-communication-sequence/#controller-communication-sequence) is the same on every pad; only the id and the number of bytes that follow change.

We can run exactly this exchange by hand and keep every byte. Select port 1, send `01h` to address the controller, `42h` to mean "send me your state", and three zeros to clock back the rest, waiting for /ACK between each. The register writes set the baud rate, an 8-bit word (`Mode = 0x0d`), and then pull the select wire low (`CTRL_DTR`) and enable the transmitter and the /ACK interrupt (`CTRL_TXEN`, `CTRL_ACKIRQEN`):

```cpp
--8<-- "examples/pads/pads.cpp:rawpoll"
```

On a real console with a digital pad in port 1 and no buttons pressed, the five bytes come back as:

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

The clock runs at about 250 kHz,[^baud] so one bit takes 136 cycles and one byte of eight bits takes 1088 cycles, which is 32.1 µs. We can work out the shortest possible time before we measure. Five bytes on the wire are 5 × 1088 = 5440 cycles, 160.6 µs. The pad then pulses /ACK between bytes, and our code waits for each pulse and for it to end, so four gaps come on top. We can't predict those. They depend on how fast the pad answers and how long it holds the line. So we measure the whole poll, and compare it with the time for the bytes alone.

[^baud]: The kernel sets the baud reload to `0088h`, which makes the serial clock high for `44h` cycles then low for `44h` cycles, so a bit is 136 cycles and the rate is 33.8688 MHz / 136 ≈ 249 kHz. See the [BR register](https://psx-spx.consoledev.net/dev/ps1/sio/serialinterfacessio/#serial-interfaces-sio).

The example times `rawPoll` with the timer from chapter 1, with interrupts off, and keeps the fastest of several tries. A try only counts if all five bytes arrived. Without that rule, a poll that gives up after one byte would win, because it is quick, and the time would be shorter than the bytes need on the wire. That is why it pays to work out the shortest time first.

With a digital pad in port 1, one poll takes about **8400 cycles**, or 248 µs. That is almost 3000 cycles more than the bytes alone. Each of the four gaps takes about 22 µs, while the pad gets its /ACK ready, holds it, and lets go.

The gaps depend on the controller, so with another one the time can differ by a few percent.

The serial clock sets most of the cost. The CPU waits in `transceive` and `waitForAck` while the bits go by one at a time. An analog pad sends four more bytes, so its poll runs longer in proportion. Polling both ports each frame doubles it. One poll is 1.5% of the 566,000 cycles in a frame, and two are 3%.

The best moment in the frame is right after the vertical blank, before you build anything. psyqo reads the pads in its per-frame callback, which runs at the start of each frame, so the freshest input feeds the frame you are about to simulate and draw. Never poll in the middle of a memory card transfer. The card shares this bus, and the two would corrupt each other. psyqo guards the bus with a lock (`SIO0Bus`). A pad poll that would land during a card transfer is held pending and run later, once the bus is idle.

## Digital and analog

A digital pad reports only the sixteen buttons. An analog pad adds two sticks, each two bytes: X then Y, `00h` to `FFh`, with `80h` at the center.[^center] One stick is the right stick (bytes at index 0 and 1), the other the left (index 2 and 3).

[^center]: The ranges are in [Standard Controllers](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-standard-digital-analog-controllers/#standard-controllers): `00h`=left/up, `80h`=center, `FFh`=right/down.

Center is not exactly `80h`. A real stick at rest reports a small box of values around the middle, and the box differs from pad to pad: psx-spx lists one pad resting between `6Ch` and `8Ah` on X, and another between `8Ah` and `9Fh`, which is `1Fh` (31 units) off center. If you feed the raw value straight into movement, the character drifts while the player holds nothing. The fix is a **dead zone**: a region near the center that reads as no input at all.

The best shape is a circle. Treat the stick offset as a 2D vector, measure its length, and drop everything shorter than a threshold. That ignores a disc around the center. You could also test each axis on its own. Then the ignored region is a cross. The wobble at rest is gone, but something else is too. If the player holds the stick hard up and pushes it a little to the side, the small push becomes zero, and the direction snaps to straight up. A circle treats every direction alike.

<figure markdown="0">
--8<-- "deadzone.svg"
<figcaption>The 8-bit field of a stick. The square is every value it can report, the small circle is the dead zone we ignore, and the dashed ring is the edge past which the stick can't reach in the diagonals. A held position is rescaled so the dead zone's edge counts as zero.</figcaption>
</figure>

There is no floating-point unit on this machine (chapter 2), so we do this in **fixed point**: integers that stand for fractions, the subject of chapter 8. We turn each axis into a fraction of full scale in `psyqo::FixedPoint`, take the length with the integer square root, and rescale what's left so a full push along one axis reaches 1. A corner is longer than that, so we clamp the result back onto the unit circle.

```cpp
--8<-- "examples/pads/pads.cpp:deadzone"
```

Our threshold is 0.25, which is 32 units off center. Some pads rest in a wider box than that. A game can use a larger zone, or ask the player to let go of the stick once and remember where it rests.

An analog pad **boots in digital mode**. It reports `5A41h`, like a plain digital pad, and sends no stick bytes until the player presses the Analog button, or, on a pad that supports it, the game switches it over with a configuration command. We come back to that command below. The id alone cannot tell a plain digital pad from an analog pad resting in digital mode: to find out, you send a configuration command and watch how the pad answers.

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

psyqo does this for you. It keeps the previous frame's buttons, and between frames it calls your event callback once for each button that changed, as a `ButtonPressed` or `ButtonReleased`. The current state is still there to read directly. A game uses states for the stick and the movement keys and events for everything that should happen once per press.

## SimplePad and AdvancedPad

psyqo offers two readers.

**`SimplePad`** is a thin layer over the BIOS. Its `initialize` calls the BIOS routines that read both pads into two buffers every vblank, and `SimplePad` reads the buffers. So it must be set up before the BIOS memory card functions, and it doesn't work if your program replaces the kernel. It tells you which pads are connected and which buttons are pressed, and nothing about sticks. If your game needs two digital pads and nothing more, this is the least code.

**`AdvancedPad`** ignores the BIOS and drives SIO0 itself, with the byte-by-byte loop we wrote above. So it can do more than `SimplePad`. It reads the analog sticks (`getAdc`), and tells you the type of the pad (`getPadType`) and the raw halfwords (`getHalfword`). It can also read a multitap. Use it when you want sticks, a mouse or a multitap. The example does.

### The multitap

A [multitap](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-multitap-adaptor/#controller-and-memory-card-multitap-adaptor) is an adaptor that puts four pads and four memory cards on one port. Until you ask for it, it behaves like the pad in its first slot. To ask, send `01h` as the third byte of a poll, where a normal poll has `00h`. The *next* poll then returns the tap's own id, `5A80h`, and four halfwords for each slot. An empty slot reads `FFFFh`. This only works if there is a controller in the first slot, because an empty slot ends the poll before the third byte. `AdvancedPad` does all of this for you. The slots show up as pads `1a` to `1d` and `2a` to `2d`.

### Configuration mode and rumble

A program can switch an analog pad into analog mode, and it can run the two motors. Both need **configuration mode**, which has its own [set of commands](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-configuration-commands/#configuration-commands). Command `43h` enters it, `44h` chooses analog or digital, and `4Dh` says which byte of a normal poll drives which motor. There is also [an older way](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-vibration-rumble-control/#vibrationrumble-control), for one motor only, that works without configuration mode.

Two things can surprise you. A pad that has been in configuration mode [goes back to digital](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controllers-configuration-commands/#normal-mode-command-43h-enterconfigmode) if you don't poll it for two or three seconds, so keep polling while you load. And the motors take a lot of current. Sony's library keeps the total of all pads under 600 mA. The hardware doesn't do that for you.

`AdvancedPad` can switch the pads for you. Call `defaultToAnalog()` once, and it puts each analog pad in analog mode when it finds it, and again if the pad has reset itself. The player can still press the Analog button, and psyqo leaves the pad in the mode they chose. The switch takes a few polls, and some older pads only have the button, so check that `getPadType` says `AnalogPad` each time you read the sticks. Our example doesn't call it, so you will see an analog pad start in digital mode. Press its Analog button to get the sticks.

psyqo has nothing for the motors. To run them, you drive SIO0 yourself, and you take the `SIO0Bus` lock first. If two pieces of code use the bus at the same time, they spoil each other's transfers. So the example doesn't use them.

## Input lag

How many frames pass from the moment a finger goes down to the moment the picture changes? The pad is polled once per frame, just after vblank. A press just before the poll is read almost at once. A press just after it waits almost a whole frame. This program draws directly, with `sendPrimitive`, so the frame it builds from the poll is shown at the next vblank. Then the beam needs up to one more frame to reach the place where the answer is. Together that is between one and three frames, 17 to 50 ms at 60 Hz.

A program that uses the ordering tables of chapter 5 needs one frame more. It fills a list in one frame, the GPU draws it in the next, and only then is it shown. That makes two to four frames, 33 to 67 ms.

You can't remove these frames, but you can avoid adding more. The BIOS driver, which psyqo's `SimplePad` uses, reads both ports every vblank, so neither pad is staler than the other. `AdvancedPad` is the one that chooses: by default (`PollingMode::Normal`) it polls one port per frame, so the port it skipped is a frame older; `PollingMode::Fast` polls both every frame, at the cost of a second poll's wire time. The example uses fast mode for that reason. And finish each frame before the vblank: a late one shows the answer a frame later.

## The example

`pads` reads every connected pad through `AdvancedPad`, prints each one's id, the raw halfwords psyqo keeps for it, and its decoded buttons, and draws the left stick as a dot inside a box with the dead zone marked. The top line is the measured poll cost and the five bytes from a hand poll of port 1, with a count of how many of them arrived. The first halfword psyqo reports (`4100` here) is its own bookkeeping: the type byte and a connected flag. The `5A41h` from the wire and the five wire bytes are on the second line.

<figure class="book-screen" markdown="0">
<img src="../img/pads.png" width="720" height="540" alt="The pads program on a television: a list of pad slots, the selected pad's id 5a41 and raw halfwords, a row of decoded buttons with Cross and Square lit, and the measured poll cost in cycles and microseconds.">
<figcaption>The program on a real console. Port 2 held Cross and Square, so its button halfword reads 3fffh and the program lit X and [].</figcaption>
</figure>

<p class="book-run">
<a class="md-button" data-pad target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/pads.ps-exe">Run pads</a>
</p>

You can [download pads](/play/pads.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/pads). As in the earlier chapters, the cycle count shown in an emulator is not the console's; the microsecond figure above is the measured one.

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
