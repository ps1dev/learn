---
title: Memory cards
description: How a PlayStation memory card is wired, laid out and written, and how to store a save the BIOS shell will show without ever risking the player's old data.
---

<p class="book-chapter">Chapter 12</p>

# Memory cards

A memory card is the one place a PlayStation can keep anything after the power goes off. It holds 128 KB. That is small: the whole card is a sixteenth of main RAM. A game gets a handful of 8 KB blocks, often just one, and has to make a save fit.

It is also the one device a player can pull out while your game is talking to it. A save that goes wrong does not crash a frame and vanish. It stays on the card, and the player finds it next week. So this chapter covers the bytes, and then the order you write them in, the second copy you keep, and the question you ask before you erase anything.

The card hangs off a part of the machine you already met. Of the two serial ports in chapter 1, it is on the one the controllers use. Chapter 11 drove that port to read a pad. This chapter drives it again, to a different device on the same wires.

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

A file can span several blocks, so each entry holds a link: the number of the next block minus one, or `FFFFh` if this is the last. The entries form linked lists, one per file, and the first entry of a file also carries the size and the file name. The high nibble of the state, `5` or `A`, separates a live block from a free one. psyqo deletes a file by flipping `5` to `A` and leaving the name and the links in place, so a deleted save can be recovered until its blocks are reused.

The frames after the directory matter less day to day. Frames 16 to 35 are the **broken-sector list**: if a frame on the card has gone bad, its number is recorded here, and a replacement frame further along (36 to 55) stands in for it. Frame 63 is a write-test frame. You rarely touch any of these by hand, but it helps to know that block 0 is not all directory.

## Reading and writing a frame

To read a frame you send a short opening and then clock out zeros while the card feeds you the answer. The whole [read command](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#reading-data-from-memory-card) is 140 byte pairs.

<figure markdown="0">
--8<-- "read-frame.svg"
<figcaption>Reading one frame. The console's bytes are on top, the card's on the bottom; a column is one byte pair. After the command and the frame number, the card acknowledges, echoes the number, and sends 128 data bytes, a checksum, and an end byte.</figcaption>
</figure>

The example for this chapter, `cardtalk`, does exactly this by hand, so you can watch both sides. It never writes. One byte goes out and one comes back inside a single function:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:exchange"
```

Reading a frame is sending the opening bytes and then zeros, keeping each reply, until the card stops acknowledging:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:talk"
```

Run it on a console with a card and it prints the conversation, one byte pair to a row. The first reply byte is high impedance, because no device is selected until the address byte has gone by. The second, the card's answer to the `R` command, is the **FLAG byte**. On a freshly inserted card it reads `08h`: [bit 3 is set when the card gets power, and a write clears it](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#flag-byte). Reading does not. A game that has written to a card and later sees the bit set again knows that the card was pulled, and maybe swapped. On the one console we reached with a card in it, our third read still showed `FLAG=08`.

Two reply bytes near the start, `5Ah` and `5Dh`, are a fixed identifier. Two more, `5Ch` and `5Dh`, acknowledge the command. The card then echoes back the frame number you asked for. That is how you know it heard you. Then come the 128 data bytes, a checksum, and an end byte.

The **checksum** is the simplest kind: every byte of the frame number and the data, XORed together into one byte. The card sends its own version, and you compare. If they differ, a bit was lost on the wire and the frame is no good. Writing works the same way in reverse: you send the 128 bytes and a checksum you computed, and the card answers with an end byte of `47h`, ASCII `G` for Good, or an error code. Checking a read is one XOR over the reply:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:check"
```

The byte count tells you where each part sits:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:layout"
```

Ask for a frame that does not exist, past 1023, and a genuine Sony card replies with `FFFFh` as the echoed number and sends no data. Third-party cards typically mask the number into range and return that frame instead. psx-spx [describes both](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#reading-data-from-memory-card), and the third-party card we tested did the second, echoing frame 0 for a request of frame `400h` and sending all 140 bytes. psyqo never asks: it refuses a frame number past 1023 with a `BadSector` error.

### How long a save takes

A frame is 140 byte pairs. At 250 kHz a bit takes 4 microseconds, a byte takes 32, and 140 of them take 4.5 milliseconds. The acknowledges add to that. psx-spx puts each one [about 1,500 CPU cycles after the start of its byte](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#timings), where the byte itself takes 1,088. A Sony card also makes one long pause of about 31,000 cycles, near a millisecond, after the seventh byte of a read.

We ran `cardtalk` on an SCPH-5501 with a third-party card in slot 1. The acknowledges we printed came 1,490 to 1,640 cycles after their bytes were sent, and there was no long pause after the seventh. The 140 waits add up to 222,000 cycles, or 6.6 milliseconds, and the checksum was right.

psyqo leaves a gap between frames. After each one it keeps the card deselected for 263 horizontal lines, one NTSC field, or 16.7 milliseconds. The comment in its source gives the reason: a slow third-party card that is selected again too soon can send stale data with a valid checksum.

So predict the time for one block. The gap and the wire time add up to 23.3 milliseconds a frame, and 64 frames should take 1.5 seconds, or 89 vertical blanks. On the same console, reading 64 frames through psyqo took 107 vertical blanks, 1.8 seconds. That is 28 milliseconds a frame, 4.6 more than we predicted. psyqo handles each byte from an interrupt where `cardtalk` waits in a loop, but we did not measure how much of the difference that explains.

Now count the frames in a save. To write a one-block file, psyqo reads the header, one frame to check the size of the card, and the 15 directory entries. Then it writes 64 frames of data and one directory entry. That is 82 frames. At 28 milliseconds each, it is about 2.3 seconds. This is an estimate: we did not write to a card on a console, and the figure comes from reads.

The player can pull the card at any moment in those seconds. So put a message on the screen before the first frame moves, say that the card is in use and must stay in, and remove it when the last write is done.

<figure class="book-screen" markdown="0">
<img src="../img/cardtalk.png" width="720" height="540" alt="The cardtalk program on a television: a table headed Slot 1, frame 0, 222271 cycles, with a row per byte showing what the console sent, what the card replied, and the cycle count, and the line The checksum is right at the bottom.">
<figcaption>The program on a real console (SCPH-5501), with a third-party card in slot 1.</figcaption>
</figure>

## A save the shell understands

A raw file is blocks of your bytes. To make it show up in the BIOS memory card manager, with a name and a little picture, its first block has to start with a **title frame** the shell knows how to read.

[That frame](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#title-frame-block-115-frame-0-in-first-block-of-file-only) begins with the letters `SC`, then a flag that says how many animation frames the icon has (`11h` for a still icon, `12h` or `13h` for two or three frames that cycle), then the title, then the icon's 16-color palette. The icon bitmaps follow in the next one to three frames.

The **title** is stored in Shift-JIS, a Japanese text encoding. The BIOS shell draws titles with [its Shift-JIS character set](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#shift-jis-character-set-16bit-used-in-title-frames), in every region, so an English title is usually written in it too. The shell also accepts plain one-byte ASCII, but it shows at most 32 characters either way. Shift-JIS has a "fullwidth" range for the Latin letters, two bytes each: a capital `A` is `82h 60h`, a space is `81h 40h`. A title is 64 bytes, so 32 of these characters. To write "LEARN", you look each letter up in the fullwidth table and store the pairs. psyqo does this for you: its filesystem takes a plain string and runs it through an encoder that promotes ASCII to fullwidth. A program that needs real Japanese calls `registerFullTitleEncoder` once to swap in the full table; by default only the small ASCII table is linked, which keeps the program small.

The **icon** is a 16 by 16 image at 4 bits per pixel, so 16 colors, two pixels to a byte. Its palette is 16 entries of BGR555, the same 15-bit color the GPU uses, from chapter 6. psyqo's `Icon` struct holds the palette and up to three bitmap frames. Building one is filling in pixels and colors:

```cpp
--8<-- "examples/save/save.cpp:icon"
```

The file's **name** is not the title. It is a short ASCII name, up to 20 characters, and by convention it [encodes the region and the game](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#filename-notes). Two letters for the region, `BA` for America, `BE` for Europe, `BI` for Japan, then a ten-character product code in the form of the disc's serial, then up to eight characters of your own. A real game uses its real serial so that its saves never collide with another game's. We use a made-up one and put the copy number last.

## Writing without losing the old save

At any moment the player may pull the card, or the console may lose power. Whatever you were in the middle of, the save that was already on the card must survive. A half-written save is worse than no save, because the player trusts it.

When psyqo's filesystem writes a new file, it writes the data blocks first and the directory after them. Within the directory it writes the file's head last. The head is the entry marked `51h` that names the file. Until it is written, the directory does not name the file. If the power goes before that, psyqo counts the blocks as free, because no head leads to them. A delete runs the other way: it cuts the head first, so the file is gone from the directory before the rest of its entries change.

Replacing a file is weaker. psyqo puts the new data in never-used blocks if it can. When none are left it reuses freed ones, and those can be the old file's own blocks, which the directory on the card still names. Pull the card then, and you have a named file with half-written data.

So never replace the only good save. Keep two copies and a counter. The `save` example writes a small game state, the position of a dot and how far it has moved, into a tiny structure with a magic number and a running counter:

```cpp
--8<-- "examples/save/save.cpp:state"
```

Loading reads both copies and keeps the valid one with the higher counter:

```cpp
--8<-- "examples/save/save.cpp:load"
```

Saving writes over the older copy and gives it a counter one higher. If the write is interrupted, the newer copy is untouched. When it finishes, the copy it wrote is the newest. If either copy can't be read, because the card was pulled or a transfer failed, the save stops there. The copy we couldn't read may be the newest one:

```cpp
--8<-- "examples/save/save.cpp:save"
```

The structure has its own checksum, separate from the card's. The card's checksum catches a byte lost on the wire during one transfer. Ours catches a save that was never finished: `load` ignores a copy whose magic or sum is wrong and uses the other one.

Two more habits, and the example follows both. **Never format without asking.** Formatting erases the directory, and with it every game's files. The `save` example first says that the card is not formatted. It formats only if the player then presses Cross again with Start held down. **Never write to a card you have not checked.** Before each save, the example probes for a card and asks the filesystem whether it is formatted.

To run it by hand, move the dot with the arrows, save with Cross and load with Triangle. The test build runs the whole cycle with no player, in an emulator with a memory card of its own. It formats that card, saves twice so that each copy carries a different counter, reads back and confirms the newer one wins, then corrupts the newer copy on purpose, with a bad internal checksum and even a higher counter, and confirms that the loader rejects it and falls back to the older good save. The test passes only if the counter and the position it recovers are those of the older save.

## Try it

1. `cardtalk` reads frame 0. Change it to read frame 1, the first directory entry, and look at the first data byte, number 11. On a freshly formatted card, what state will it show, and what does that value mean?
2. A save holds a 2 KB level plus a 256-byte header. How many 8 KB blocks does its file take, and how many 128-byte frames inside the first block come before your own data begins?
3. The card's checksum is a single XOR byte. Two different frames can have the same checksum. Why is that acceptable here, when it would not be for, say, a download over a network?
4. The `save` example keeps two copies. Suppose a player's card has one free block, so there is room for only one file. Describe a save sequence that still never loses the old save, and say what it costs.
5. Write the title "HI 42" as the title frame stores it, in Shift-JIS fullwidth bytes. Use the fullwidth table: space is `81h 40h`, digits `0` to `9` are `82h 4Fh` upward, capitals `A` to `Z` are `82h 60h` upward.

??? question "Answers"

    **1.** `A0h`. The high nibble `A` means the block is free, and the low nibble `0` means it was never used, where `A1h` to `A3h` mark a deleted one. All 15 entries start this way.

    **2.** The header and level are 2304 bytes, which fits in one 8 KB block, so the file is one block. Inside it the title frame and one icon frame come first, so 2 frames, 256 bytes, before your data. If you asked psyqo for an animated icon with three frames, it would be 4 frames, 512 bytes.

    **3.** The card's checksum only has to catch a byte dropped or flipped on a short, slow, local wire during one transfer, and you verify it immediately and can read again. A single XOR catches any single-byte error, which is the failure that wire has. A network carries adversaries and long odds of collision, so it needs a wide checksum, or a cryptographic one.

    **4.** Put both copies inside the one file. A block has 64 frames, and the title and one icon frame take 2, so 62 are left: 31 for each copy, or 3,968 bytes. `writeFile` rewrites the whole block, so use it only to create the file. After that, find the block with `listFiles`, and write only the frames of the older copy with `writeSector`. The directory and the newer copy are never touched. The cost is half of the space, and a save that has to fit in 31 frames.

    **5.** `H`=`82h 67h`, `I`=`82h 68h`, space=`81h 40h`, `4`=`82h 53h`, `2`=`82h 51h`. So the five characters are `82 67 82 68 81 40 82 53 82 51`, then `00h` bytes to fill the 64-byte field.

## What you can now build

Go back to the block diagram from chapter 1. The CPU was chapter 2, and chapter 3 started it and gave it a clock to run on. The GPU and VRAM were chapters 4 to 6, and the GTE and its fixed-point numbers were chapters 7 and 8. The CD-ROM controller was chapter 9 and the SPU was chapter 10. One serial port served both the pads in chapter 11 and the cards here. Some boxes are left for you to explore: the [MDEC](https://psx-spx.consoledev.net/dev/ps1/cpu/mdec/macroblockdecodermdec/), the serial port for the link cable, and the expansion port.

You can build a whole game with the rest. It boots through the BIOS into your `main`, sets up its framebuffers in VRAM, and runs a loop on the vertical blank. Each frame it reads the pad, moves the world in fixed point, transforms it on the GTE, and sends the drawing to the GPU by DMA. It loads levels from the disc while the picture keeps moving, and plays its sounds on the SPU. When the player asks, it writes a save to the memory card, and the old save stays there until the new one is whole.
