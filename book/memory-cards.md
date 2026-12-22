---
title: Memory cards
description: How a PlayStation memory card is wired, laid out and written, and how to store a save the BIOS shell will show without ever risking the player's old data.
---

<p class="book-chapter">Chapter 12</p>

# Memory cards

A memory card is the one place a PlayStation can keep anything after the power goes off. It holds 128 KB. That is small: the whole card is a sixteenth of main RAM. A game gets a handful of 8 KB blocks, often just one, and has to make a save fit.

It is also the one device a player can pull out while your game is talking to it. A save that goes wrong does not crash a frame and vanish. It stays on the card, and the player finds it next week. So this chapter is as much about care as about bytes: the order you write things in, the copy you keep, and the question you ask before you erase anything.

The card hangs off a part of the machine you already met. In the chapter 1 block diagram it is one of the two serial ports, the same one the controllers use. Chapter 11 drove that port to read a pad. This chapter drives it again, to a different device on the same wires.

## Same wire, a different device

A controller and a memory card share one bus, called SIO0. The console asserts a select line, and then sends one byte. That first byte is an address: `01h` wakes a controller, [`81h` wakes a memory card](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-overview/#device-addressing). Both devices sit on the same lines and watch that byte go past. Only the one it names answers.

The rest works as it did for the pad. The clock runs at about 250 kHz. On each tick the console shifts out one bit and shifts one in, so every byte you send brings a byte back on the same clock. After a byte the device pulls an acknowledge line low for a moment to say "send the next one", and the console waits for that before it clocks again. When the device stops acknowledging, the conversation is over. Chapter 11 covered the signals; here we use them.

psyqo wraps all of this in two classes, both read from their source for this chapter. `psyqo::MemoryCard` is the low level: it moves one 128-byte frame at a time and knows nothing about files. `psyqo::MemoryCardFileSystem` sits on top and speaks the format the BIOS shell understands. We will build up to the second through the first.

## How the card is laid out

The card is a flat array of **frames**. A frame is 128 bytes, and there are 1024 of them. They group into 16 **blocks** of 8 KB, each block holding 64 frames. Block 0 is a directory that describes the card. Blocks 1 to 15 hold files, one or more whole blocks each.

<figure markdown="0">
--8<-- "card-map.svg"
<figcaption>The card is 16 blocks of 8 KB. Block 0 is the directory and a few housekeeping areas; the other 15 hold files. Everything is counted in 128-byte frames.</figcaption>
</figure>

These sizes are fixed. psyqo spells them out as constants, and they are worth keeping in your head:

| Name | Value |
|---|---|
| Frame (one transfer) | 128 bytes |
| Block | 8 KB, 64 frames |
| Card | 128 KB, 16 blocks, 1024 frames |

Block 0 is itself [a set of frames with jobs](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#data-size). Frame 0 is the **header**: the two ASCII letters `MC`, then zeros, then a one-byte checksum. If those first two bytes are not `MC`, the card is not formatted, and nothing else on it can be trusted.

Frames 1 to 15 are the **directory**, one entry per file block. [Each entry](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#directory-frames-block-0-frame-115) begins with a state word that says whether the block is in use and where it sits in its file:

| State | Meaning |
|---|---|
| `51h` | In use, first or only block of a file |
| `52h` | In use, a middle block |
| `53h` | In use, the last block |
| `A0h` | Free, never used |
| `A1h`, `A2h`, `A3h` | Free, but a deleted first, middle or last block |

A file can span several blocks, so each entry holds a link: the number of the next block, or `FFFFh` if this is the last. The entries form linked lists, one per file, and the first entry of a file also carries the size and the file name. The high nibble of the state, `5` or `A`, is the only thing that separates a live block from a free one. Deleting a file flips `5` to `A` and leaves the links in place, which is why a deleted save can sometimes be recovered.

The frames after the directory matter less day to day. Frames 16 to 35 are the **broken-sector list**: if a frame on the card has gone bad, its number is recorded here, and a replacement frame lower down (36 to 55) stands in for it. Frame 63 is a write-test frame. You rarely touch any of these by hand, but it helps to know that block 0 is not all directory.

## Reading and writing a frame

To read a frame you send a short opening and then clock out zeros while the card feeds you the answer. The whole [read command](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#reading-data-from-memory-card) is 140 byte-pairs.

<figure markdown="0">
--8<-- "read-frame.svg"
<figcaption>Reading one frame. The console's bytes are on top, the card's on the bottom; a column is one clock. After the command and the frame number, the card echoes the number, sends 128 data bytes, a checksum, and an end byte.</figcaption>
</figure>

The example for this chapter, `cardtalk`, does exactly this by hand, so you can watch both sides. It never writes. One byte goes out and one comes back inside a single function:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:exchange"
```

Reading a frame is sending the opening bytes and then zeros, keeping each reply, until the card stops acknowledging:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:talk"
```

Run it on a console with a card and it prints the conversation, column by column. The first reply byte is high impedance, because no device is selected until the address byte has gone by. The second, the card's answer to the `R` command, is the **FLAG byte**. On a freshly inserted card it reads `08h`: [bit 3 means the directory has not been read since the card appeared](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#flag-byte). That bit is how a game senses that the card may have been swapped. On the console we reached with a card in it, the first read shows `FLAG=08`, as the documentation says.

Two reply bytes near the start, `5Ah` and `5Dh`, are a fixed identifier. The card then echoes back the frame number you asked for. That is how you know it heard you. Then come the 128 data bytes, a checksum, and an end byte.

The **checksum** is the simplest kind: every byte of the frame number and the data, XORed together into one byte. The card sends its own version, and you compare. If they differ, a bit was lost on the wire and the frame is no good. Writing works the same way in reverse: you send the 128 bytes and a checksum you computed, and the card answers with an end byte of `47h`, ASCII `G` for Good, or an error code. Checking a read is one XOR over the reply:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:check"
```

The byte count tells you where each part sits:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:layout"
```

Ask for a frame that does not exist, past 1023, and a genuine Sony card replies with `FFFFh` as the echoed number and sends no data, which psyqo turns into a `BadSector` error. Third-party cards differ: they mask the number into range and return that frame instead. psx-spx [describes both](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#reading-data-from-memory-card), and the third-party card we tested did the second, returning frame 0 for a request of frame `400h`.

### How long a save takes

A frame is 140 byte-pairs. At 250 kHz each byte is 8 clocks, so about 32 microseconds, and 140 of them is roughly 4.5 milliseconds of pure shifting. There is also a pause: on a Sony card, [the acknowledge after the seventh byte of a read comes about 31,000 CPU cycles late](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#timings), near a millisecond, while the card finds the data. Per byte, the acknowledge arrives around 1,500 cycles after it is sent. So one frame on the wire is a few milliseconds, and a block is 64 frames.

We ran `cardtalk` on an SCPH-5501 with a card in slot 1. The card was a third-party one, so the Sony-only delay did not appear: every byte's acknowledge came about 1,600 CPU cycles after it was sent, with no long gap in the middle, and the whole 140-byte frame took 222,000 cycles, about 6.6 milliseconds. The card's first read showed `FLAG=08`, and the checksum matched. That is one frame.

psyqo does not pack frames back to back. Read from its source, the driver holds the bus deselected for a recovery window of 263 horizontal lines, one NTSC field or about 16.8 milliseconds, before it selects the card for the next frame. A slow card that is reselected too soon can serve stale data, and this gap prevents it. So frames come about one per displayed video frame, and the wire time of 6.6 milliseconds disappears inside that gap. Reading all 64 frames of a block through the driver on the same console took 107 vertical blanks, about 1.8 seconds at 60 Hz. A one-block save writes about as many frames plus the directory, so a save is around two seconds. That is why games show a "saving, do not remove the card" message: not because the chip is slow, but because the driver spaces the frames out to be safe, and the player must not pull the card during those seconds.

<figure class="book-screen" markdown="0">
<img src="../img/cardtalk.png" width="720" height="540" alt="The cardtalk program on a television: a table headed Slot 1, frame 0, 222271 cycles, with a row per byte showing what the console sent, what the card replied, and the cycle count, and the line The checksum is right at the bottom.">
<figcaption>`cardtalk` on a real console (SCPH-5501) with a third-party card in slot 1.</figcaption>
</figure>

## A save the shell understands

A raw file is just blocks of your bytes. To make it show up in the BIOS memory card manager, with a name and a little picture, its first block has to start with a **title frame** the shell knows how to read.

[That frame](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#title-frame-block-115-frame-0-in-first-block-of-file-only) begins with the letters `SC`, then a flag that says how many animation frames the icon has (`11h` for a still icon, `12h` or `13h` for two or three frames that cycle), then the title, then the icon's 16-color palette. The icon bitmaps follow in the next one to three frames.

The **title** is stored in Shift-JIS, a Japanese text encoding. This is not a choice the game makes; the BIOS shell carries a Shift-JIS font and nothing else for titles, so even an English title has to be written in it. Shift-JIS puts the Latin letters in its "fullwidth" range, as two bytes each: a capital `A` is `82h 60h`, a space is `81h 40h`. A title is 64 bytes, so 32 of these characters. To write "LEARN", you look each letter up in the fullwidth table and store the pairs. psyqo does this for you: its filesystem takes a plain string and runs it through an encoder that promotes ASCII to fullwidth. A program that needs real Japanese calls `registerFullTitleEncoder` once to swap in the full table; by default only the small ASCII table is linked, which keeps the program small.

The **icon** is a 16 by 16 image at 4 bits per pixel, so 16 colors, two pixels to a byte. Its palette is 16 entries of BGR555, the same 15-bit color the GPU uses, that you met in chapter 6. psyqo's `Icon` struct holds the palette and up to three bitmap frames. Building one is filling in pixels and colors:

```cpp
--8<-- "examples/save/save.cpp:icon"
```

The file's **name** is not the title. It is a short ASCII name, up to 20 characters, and by convention it [encodes the region and the game](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#filename-notes). Two letters for the region, `BA` for America, `BE` for Europe, `BI` for Japan, then a ten-character product code in the form of the disc's serial, then a few free characters of your own. A real game uses its real serial so that its saves never collide with another game's. We use a made-up one and put the copy number last.

## Writing without losing the old save

Here is the rule that matters most. At any moment the player may pull the card, or the console may lose power. Whatever you were in the middle of, the save that was already on the card must survive. A half-written save is worse than no save, because the player trusts it.

psyqo's filesystem is built for this. When it writes a file it [writes the data blocks first and the directory entry last](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#directory-frames-block-0-frame-115), and within the directory it writes the file's head block last of all. The head is the entry marked `51h` that names the file. Until the head is written, the file does not exist as far as the directory is concerned. So a power loss partway through leaves orphaned blocks that read as free, never a named file pointing at half-written data. A delete runs the other way: it cuts the head first, so the file is gone from the directory before its blocks are touched.

That protects one file. It does not protect against overwriting the one good save you have. For that, keep two copies and a counter. The `save` example writes a small game state, the position of a dot and how far it has moved, into a tiny structure with a magic number and a running counter:

```cpp
--8<-- "examples/save/save.cpp:state"
```

Loading reads both copies and keeps the valid one with the higher counter:

```cpp
--8<-- "examples/save/save.cpp:load"
```

Saving writes to whichever copy does not hold the newest good save, and gives it a counter one higher. If the write is interrupted, the copy it clobbered was the older one, and the newer one is still there. When the write finishes, the copy it wrote becomes the newest, because its counter is higher:

```cpp
--8<-- "examples/save/save.cpp:save"
```

The checksum inside the structure is not the card's checksum. The card's checksum catches a byte lost on the wire during one transfer. This one catches a save that was never finished: a copy whose magic or sum does not add up is ignored, and the other copy is used. The two defenses stack.

Two more habits round this out, and the example follows both. **Never format without asking.** Formatting erases every file on the card, every game's, not only your own save. The `save` example refuses to format unless the player holds a second button to confirm, and it says so on screen first. **Never write to a card you have not checked.** Before it writes, the example probes that a card is present and asks the filesystem whether it is formatted; an unformatted card is left alone unless the player agrees to format it. A game that writes blindly to whatever is in the slot will one day erase the wrong card.

The example runs by hand: arrows move the dot, Cross saves, Triangle loads. Under the test build it runs the whole cycle with no player. It formats a fresh card, saves twice so that each copy carries a different counter, reads back and confirms the newer one wins, then corrupts the newer copy on purpose, with a bad internal checksum and even a higher counter, and confirms that the loader rejects it and falls back to the older good save. That last step is the whole point of two copies, so it is what the test checks. In the emulator, which creates its memory cards in its own home directory, the run prints the recovered counter and position and passes only when they are the older save's, not the corrupted one's.

## Try it

1. `cardtalk` reads frame 0. Change it to read frame 1, the first directory entry, and look at the first byte of the reply. On a formatted card with no files, what state will it show, and what does that value mean?
2. A save holds a 2 KB level plus a 256-byte header. How many 8 KB blocks does its file take, and how many 128-byte frames inside the first block come before your level data begins?
3. The card's checksum is a single XOR byte. Two different frames can have the same checksum. Why is that acceptable here, when it would not be for, say, a download over a network?
4. The `save` example keeps two copies. Suppose a player's card has room for only one. Describe a save sequence that still never loses the old save, and say what it costs.
5. Write the title "HI 42" as the title frame stores it, in Shift-JIS fullwidth bytes. Use the fullwidth table: space is `81h 40h`, digits `0` to `9` are `82h 4Fh` upward, capitals `A` to `Z` are `82h 60h` upward.

??? question "Answers to 1, 2, 3 and 5"

    **1.** `A0h`. The high nibble `A` means the block is free, and the low nibble `0` means it was never used, as opposed to `A1h` to `A3h` for a deleted block. A freshly formatted card has `A0h` in every directory entry.

    **2.** The header and level are 2304 bytes, which fits in one 8 KB block, so the file is one block. Inside it the title frame and one icon frame come first, so 2 frames, 256 bytes, before your data. If you asked psyqo for an animated icon with three frames, it would be 4 frames, 512 bytes.

    **3.** The card's checksum only has to catch a byte dropped or flipped on a short, slow, local wire during one transfer, and you verify it immediately and can read again. A single XOR catches any single-byte error, which is the failure that wire has. A network carries adversaries and long odds of collision, so it needs a cryptographic or wide checksum. Matching the check to the threat is the point.

    **5.** `H`=`82h 67h`, `I`=`82h 68h`, space=`81h 40h`, `4`=`82h 53h`, `2`=`82h 51h`. So the five characters are `82 67 82 68 81 40 82 53 82 51`, then `00h` bytes to fill the 64-byte field.

## What you can now build

Go back to the block diagram from chapter 1 and look at it again. Every box on it has a chapter now. The CPU and its caches were chapters 2 and 3. Main RAM, the GPU and VRAM were chapters 4 through 6, with the GTE and fixed point in 7 and 8 feeding them geometry. The CD-ROM controller was chapter 9 and the SPU chapter 10. The two serial ports were the pad in chapter 11 and the memory card here. The DMA controller, the interrupts and the timers ran under all of it.

So you can build a whole game now, in the shape the machine actually has. It boots through the BIOS into your `main`, sets up a framebuffer in VRAM, and runs a loop on the vertical blank. Each frame it reads the pad, moves the world with fixed-point math, transforms it through the GTE, and sends the drawing to the GPU over a DMA chain while it prepares the next batch. It streams levels and audio from the disc without stalling, mixes voices on the SPU, and when the player asks, it writes a save to the memory card, carefully, keeping the old one until the new one is whole. None of that is a mystery any more. You have driven every part of it, measured what it costs, and seen it run on real hardware. The machine is small enough to know completely, and now you do.
