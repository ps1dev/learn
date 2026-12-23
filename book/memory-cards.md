---
title: Memory cards
description: How a PlayStation memory card is laid out, read and written, and how to store a save the BIOS shell can show, while keeping the previous one.
image: img/cardtalk.png
---

<p class="book-chapter">Chapter 12</p>

# Memory cards

Turn a PlayStation off, and everything in its memory is gone. To keep something, such as the player's progress, you write it to a memory card. A card holds 128 KB, a sixteenth of main RAM, and all of the player's games share it.

The player can pull the card out at any time, even while your program is writing to it. So this chapter has two halves. In the first, we learn how a card is laid out, and how to read and write it. In the second, we save a game in such a way that an interrupted write doesn't cost the player the save they already had.

## The other device on the wire

In chapter 11 we talked to a controller over the serial port SIO0. The memory card slots are wired to the same port. When the console selects a slot, the pad and the card in it both listen, and the first byte says which of them should answer: `01h` for the pad, [`81h` for the card](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/controller-and-memory-card-overview/#device-addressing).

The rest works as it did for the pad. For each byte you send, one comes back. After each byte the card pulls the acknowledge line low for a moment, which means "send the next one". When no acknowledge comes, the conversation is over.

psyqo has two classes for this. `psyqo::MemoryCard` reads and writes one small piece of the card at a time, and knows nothing about files. `psyqo::MemoryCardFileSystem` uses it to read and write files in the format of the BIOS shell, the program that runs when you start a console without a disc, and which lets the player copy and delete saves. In a program that uses a card, read the pads with `AdvancedPad`, which takes turns with the card on the port. The filesystem doesn't work with `SimplePad`.

## How the card is laid out

The card is divided into 1024 **frames** of 128 bytes. This has nothing to do with the frames of your game. A frame is what one conversation transfers, so you always read or write a whole one. 64 frames make a **block** of 8 KB, and the card has 16 blocks. Block 0 is a directory. Blocks 1 to 15 hold files, and a file takes one or more whole blocks.

<figure markdown="0">
--8<-- "card-map.svg"
<figcaption>Block 0 is the directory and a few housekeeping areas. The other 15 blocks hold files.</figcaption>
</figure>

Frames are numbered from 0 to 1023 across the whole card, so block *b* starts at frame 64 × *b*.

Frame 0 is the [**header**](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#header-frame-block-0-frame-0): the two letters `MC`, then zeros, then a checksum in the last byte. If the letters aren't there, the card is not formatted.

Frames 1 to 15 are the **directory**, with one entry for each of the 15 file blocks. [An entry](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#directory-frames-block-0-frame-115) starts with a state:

| State | Meaning |
|---|---|
| `51h` | In use, the first or only block of a file |
| `52h` | In use, a middle block |
| `53h` | In use, the last block |
| `A0h` | Free, never used |
| `A1h`, `A2h`, `A3h` | Free, was the first, a middle or the last block of a deleted file |

A file of three blocks has three entries, and they form a linked list. Each entry holds the number of the next block, minus one, or `FFFFh` at the end of the file. The first entry also holds the name and the size, and we will call it the head of the file.

To delete a file, psyqo changes the `5` of each state to an `A` and leaves the names and links alone. The data stays on the card until another file needs the blocks.

Block 0 also has a list of [broken frames](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#broken-sector-list-block-0-frame-1635), and 20 spare frames to use in their place. psyqo creates the list when it formats a card, and doesn't consult it afterward.

## Reading a frame

[Reading a frame](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#reading-data-from-memory-card) takes 140 byte pairs: ten to open the conversation, 128 of data, and two to end it.

<figure markdown="0">
--8<-- "read-frame.svg"
<figcaption>Reading frame 0. Each column is one byte sent and the byte that came back with it.</figcaption>
</figure>

This chapter has two programs. The first, `cardtalk`, reads a frame by hand and shows both sides of the conversation. It never writes to the card. This function exchanges one byte:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:exchange"
```

`s_timerCount` is a timer that counts CPU cycles, as in chapter 1. The controller's interrupt flag is how the acknowledge reaches us. We clear it, send a byte, wait until the reply is in, and then wait for the flag.

To read a frame, we select the slot, send the six opening bytes, and then send zeros. We stop after 140 bytes, or earlier if the card stops acknowledging:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:talk"
```

`CTRL_DTR` selects, and `CTRL_PORTSEL` chooses slot 2. The `wait` gives the card 30 microseconds to get ready.

<figure class="book-screen" markdown="0">
<img src="../img/cardtalk.png" width="720" height="540" alt="The cardtalk program on a television: a table headed Slot 1, frame 0, 222271 cycles, with a row for each of 14 of the 140 bytes showing what the console sent, what the card replied, and the cycle count, and the line The checksum is right at the bottom.">
<figcaption>The program on a real console (SCPH-5501), with a card in slot 1.</figcaption>
</figure>

Read the screen from the top. The numbers count from 1.

**Byte 1** is the address. No device has been chosen yet, so nobody drives the reply line, and the `ff` means nothing.

**Byte 2** is the command, `52h`, the letter `R` for read. The reply that comes with it is called the **FLAG byte**. Here it is `08h`. That bit is [set when the card gets power, and cleared by a write](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#flag-byte). Reading leaves it set: the program reads the card once a second, and it stays at `08h`. If your game has written to the card, and later finds the bit set again, the player has pulled the card and may have put in another one. psyqo doesn't pass the FLAG byte on to you, so to use it you have to read it by hand, as we do here.

**Bytes 3 and 4** bring `5Ah` and `5Dh`, which every memory card answers. **Bytes 5 and 6** send the frame number. **Bytes 7 and 8** bring the acknowledgment of the command, `5Ch` and `5Dh`. In **bytes 9 and 10** the card repeats the frame number, so you know that it heard the right one.

**Bytes 11 to 138** are the data. The first two are `4Dh` and `43h`, the letters `MC`. This card is formatted.

**Byte 139** is a **checksum**: the frame number and the 128 data bytes, all combined with XOR. We compute the same thing from what we received and compare. Here it is zero, and that is right for this frame. The header already ends in a checksum of its own, so all its bytes together XOR to zero, and the frame number is zero too.

**Byte 140** is `47h`, the letter `G`, for good.

The whole check fits in a few lines. The checksum itself is included in the loop, so the result has to be zero:

```cpp
--8<-- "examples/cardtalk/cardtalk.cpp:check"
```

What if you ask for a frame past 1023? A Sony card answers `FFFFh` as the frame number and stops. Third-party cards typically drop the extra bits and [send you another frame](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#reading-data-from-memory-card). Ours did that: asked for frame 1024, it sent frame 0. psyqo refuses such a number before it reaches the card.

[Writing](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#writing-data-to-memory-card) takes 138 byte pairs. The command is `57h`, the letter `W`. You send the frame number, the data and the checksum, and the card checks them. Its last byte is `47h` if all went well, `4Eh` for a wrong checksum, and `FFh` for a bad frame number.

## How long a save takes

At 250 kHz, a byte takes 32 microseconds, so 140 of them take 4.5 milliseconds. Then add the time the card needs to acknowledge. On the screen above, each acknowledge comes about 1,500 to 1,640 cycles after the start of its byte, and the byte itself takes 1,088 of those. The whole frame took 222,000 cycles, or 6.6 milliseconds.

A Sony card is a little slower. It [waits about 31,000 cycles](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-read-write-commands/#timings), almost a millisecond, before it acknowledges the seventh byte of a read. Our card showed no such pause, so it is probably from another manufacturer.

psyqo also leaves the card alone for 16.7 milliseconds after each frame. A comment in its source gives the reason: some slow third-party cards, selected again too soon, send old data with a valid checksum.

Now predict how long psyqo takes to read a block. Each frame takes 6.6 milliseconds and a pause of 16.7, together 23.3. For 64 frames that makes 1.5 seconds. On the same console, it took 1.8 seconds, or 28 milliseconds a frame. We don't know where the other 4.6 milliseconds go. psyqo handles each byte in an interrupt, which costs more than our loop, but we haven't measured how much.

With 28 milliseconds a frame, we can estimate a save. To write a new file of one block, psyqo reads the header, the 15 directory entries, and one more frame to check the size of the card. Then it writes the 64 frames of the block and one directory entry. That is 82 frames, about 2.3 seconds. The second program of this chapter reads 42 more frames before it writes, for reasons we will come to, so it needs about 3.5 seconds.[^estimate]

[^estimate]: These two are estimates from the time of a read. We didn't write to a memory card on a console.

That is a long time for the player to wait, and a long time in which to pull the card. So tell them. Put a message on the screen before you touch the card, say which slot it is and that the card has to stay in, and take the message away when the last frame is done.

Our program calls the functions of psyqo whose names end in `Blocking`. They return when the work is finished, so the game stands still until then. The filesystem functions also exist in a form that takes a callback and returns at once. With those, your game can go on drawing during a save.

## What goes into a save

The BIOS shell shows each file with a title and a small picture. It finds them in the first frames of the file.

The first one is the [**title frame**](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#title-frame-block-115-frame-0-in-first-block-of-file-only). It starts with the letters `SC`. The next byte is `11h` if the icon is a still picture, or `12h` or `13h` if it is an animation of two or three. Then come the title and the 16 colors of the icon. The pictures follow, one frame each, and after them the rest of the file is yours.

### The title

The title is written in [Shift-JIS](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#shift-jis-character-set-16bit-used-in-title-frames), a Japanese text encoding, on consoles from every region. It has its own wide versions of the Latin letters, which take two bytes each. A capital `A` is `82h 60h`, and a space is `81h 40h`. The title has 64 bytes, so there is room for 32 characters.

psyqo does the conversion. You give it an ordinary string, and it writes the wide letters. For a title in Japanese, call `registerFullTitleEncoder` once at the start. It adds the full table to your program, which is left out otherwise because of its size.

### The icon

The icon has 16 by 16 pixels, with 4 bits for each. That fills one frame of the card. It has a palette of 16 colors, like the 4-bit textures of chapter 6. The one in our program is a yellow dot on blue:

```cpp
--8<-- "examples/save/save.cpp:icon"
```

### The name

A file also has a name, which the player doesn't see. It has up to 20 characters, and games [build it the same way](https://psx-spx.consoledev.net/dev/ps1/sio/controllersandmemorycards/memory-card-data-format/#filename-notes):

- two letters for the region: `BA` for America, `BE` for Europe, `BI` for Japan;
- ten characters for the product code of the game, such as `SLUS-99999`;
- up to eight characters of your choice.

The product code keeps the files of different games apart. We made ours up, and use the last character for something we need next.

## Keeping the old save

Our second program is `save`. You move a dot around the screen with the arrows, and it leaves a trail. Cross saves the game, and Triangle loads it. This is what it has to store:

```cpp
--8<-- "examples/save/save.cpp:state"
```

Suppose we put this in one file, and replace the file at each save. What happens to the old save then depends on how full the card is. If a block is free, psyqo's `writeFile` puts the new file there, and deletes the old one when the new one is complete. If no block is free, the new file has to go where the old one is. psyqo first deletes the old entry from the directory, and then writes for about two seconds. During that time there is no save on the card. If the card is pulled then, the player loses the old save and the new one.

The free block may be there today, and tomorrow another game takes it. So we use two files, which keep the second block for us, and always write to the older one. The newer one isn't touched.

<figure markdown="0">
--8<-- "two-copies.svg"
<figcaption>One save, on a full card. At every moment, at least one of the two files is good.</figcaption>
</figure>

This needs only one thing from the filesystem: that writing one file leaves the others alone. What it does to the file being written, and in what order, no longer matters to us.

Which one is older? Each save carries a counter, and each new save gets the next number. That is the `counter` in the structure.

### Is this a good save?

A program can't trust every file it finds. Our state takes three frames. Suppose that a write stopped after the first of them, and the file is still in the directory. It then has a new beginning and an old end. psyqo doesn't leave such a file behind, because it only puts a file in the directory when all of its data is written. But a program that writes single frames can, and you may write one yourself, as in exercise 4. A card can also be worn out, and lose some of what it stored.

The checksum of the card doesn't help here. It says that one frame crossed the wire intact. In a mixed file, each frame is fine by itself, and the card reports no error.

This is what `magic` and `check` are for. `magic` says that the data is ours. `check` is computed from all the other words. If the frames come from two different saves, it no longer matches. A plain sum would be weaker: when one word grows by 5 and another shrinks by 5, the sum stays the same. So we multiply at each step, which makes the place of each word count too. A wrong save can still pass by chance, about once in four billion:

```cpp
--8<-- "examples/save/save.cpp:valid"
```

### Loading

First, a function that reads one of the two files:

```cpp
--8<-- "examples/save/save.cpp:read"
```

There are two ways to come back without a save, and they mean different things. If the file is missing or damaged, there is nothing good in it, and we can go on with the other. If the read failed, we don't know what is in it.

Loading reads both files and takes the higher counter:

```cpp
--8<-- "examples/save/save.cpp:load"
```

If one of the reads fails, `load` stops and returns the error, even if the other file was good. The file we couldn't read may be the newer one. If we loaded the other without a word, the player would be back at an earlier point in the game and wouldn't know why. With the error on the screen, they can push the card in properly and try again.

### Saving

To save, we need to know which file is the older one, so we load first:

```cpp
--8<-- "examples/save/save.cpp:save"
```

Here too, a failed read ends the attempt. Otherwise we could write over the newest save by mistake. Those are the extra frames we counted before: one to see if there is a card, one for its header, and 20 for each file.

Now go through a save and pull the card at each step:

- While we read, nothing on the card changes.
- While we write, the older file may be missing. The next load finds the newer one, and the next save writes the missing one again.
- After the last frame, both files are good, and the one we wrote is the newest.

The player loses at most the save that was interrupted. The price is a second block on the card.

### Before you write

A card belongs to the player, and it holds the saves of their other games. Formatting erases all of them. So `save` checks the card each time, and never formats it without asking:

```cpp
--8<-- "examples/save/save.cpp:ask"
```

On an unformatted card, the first press of Cross only asks the question. To say yes, the player holds Start and presses Cross again.

<figure class="book-screen" markdown="0">
<img src="../img/save.png" width="960" height="720" alt="The save program: a yellow dot at the end of a dotted trail, and below it the lines This card is not formatted, and Start plus X erases it and formats it.">
<figcaption>The program in PCSX-Redux, with an empty card file in slot 1.</figcaption>
</figure>

## Running them

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/cardtalk.ps-exe">Run cardtalk</a>
<a class="md-button" data-pad target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/save.ps-exe">Run save</a>
</p>

Download [cardtalk](/play/cardtalk.ps-exe) and [save](/play/save.ps-exe), or build them from [their](https://github.com/ps1dev/learn/tree/main/examples/cardtalk) [sources](https://github.com/ps1dev/learn/tree/main/examples/save). PCSX-Redux has two memory cards, which are files on your computer, so you can try `save` there without risk. The one in this page keeps its cards in your browser, and they are still there after you reload it. Pull the card while it writes: the desktop emulator's Memory Card Manager has a box called *Memory Card 1 inserted*.

If the card goes away in the middle of a frame, no acknowledge comes any more. psyqo waits for about a quarter of a second, tries again, and then reports that there is no card. The other save is still good.

We test the program in the same way each time the book changes. A script holds the buttons of the emulated pad. It answers the question about formatting, and saves twice. It pulls the card between two frames of a load, and in the middle of a frame of a save. It puts the card back and saves once more. Then it copies the middle frame of the older file into the newer one, and checks that Triangle brings back the older save.

## Try it

1. In `cardtalk`, set `c_frameToRead` to 1, the first directory entry. On a freshly formatted card, what will bytes 11 and 139 be?
2. A game saves a level of 2 KB and a header of 256 bytes, with a still icon. How many blocks does the file take? How many frames of it are left over?
3. The checksum of the card is one byte, so many different frames have the same one. Why is that good enough here, but not for a file you download?
4. The player's card has one free block, so there is no room for two files. Find a way to keep two copies anyway. You can use `listFiles`, which tells you the first block of each file, and `writeSector`, which writes a single frame. What does it cost?
5. Write the title "HI 42" as the bytes of a title frame. The digits start at `82h 4Fh` for `0`, and the capitals at `82h 60h` for `A`.

??? question "Answers"

    **1.** Byte 11 is `A0h`: free, never used. Byte 139, the checksum, is `01h`. A directory entry ends in a checksum of its own, like the header, so its bytes XOR to zero. What remains is the frame number, 1.

    **2.** One block. The title and the icon take 2 frames, and 2304 bytes of data take 18. That leaves 44 of the 64 frames unused.

    **3.** XOR always catches a single wrong byte, and most larger errors. A frame is small, and you can read it again at once. A download has more data and more ways to go wrong, and somebody may change it on purpose. For that you need a longer checksum, or a cryptographic one.

    **4.** Put both copies in one file. The title and the icon take 2 frames of the block, and 62 remain, so each copy can have 31 frames, or 3,968 bytes. Create the file with `writeFile` once. After that, find its block with `listFiles`, and write only the frames of the older copy with `writeSector`. The directory and the newer copy are never written. An interrupted write leaves a mixed copy here, and `check` is what finds it. It costs you half of the space.

    **5.** `H` is `82h 67h`, `I` is `82h 68h`, the space is `81h 40h`, `4` is `82h 53h` and `2` is `82h 51h`. The rest of the 64 bytes are zeros.

## Where you are now

In chapter 1 you drew the block diagram of the console from memory. Try it once more, and see how much more you know about each box.

The CPU runs your code, and you can count its cycles (chapter 2). It starts in the BIOS, and then follows the vertical blank, 50 or 60 times a second (chapter 3). The GPU shows a part of VRAM while you draw in another (chapter 4), takes its orders from a list in main RAM (chapter 5), and fills triangles with textures (chapter 6). The GTE turns points in space into points on the screen (chapter 7), with fractions made from integers (chapter 8). The CD-ROM controller brings in the next level while the game goes on (chapter 9), and the SPU plays 24 voices from its own memory (chapter 10). The serial port reads the pads (chapter 11), and now it keeps the player's progress. The timers, the interrupts and the DMA controller had no chapter of their own, because you used them in almost all of them.

Three boxes are left. The [MDEC](https://psx-spx.consoledev.net/dev/ps1/cpu/mdec/macroblockdecodermdec/) decompresses video, the second serial port talks to another console over a cable, and the expansion port is on the back of the older models. You know how to find out about them: read the page, write a small program, and measure.

But first, make a game of your own. Here is one that is small enough to finish. Things fall from the top of the screen, and the player moves a basket left and right to catch them. Miss three and it's over. Build it in this order, and run it after every step:

1. A rectangle that moves with the pad.
2. One rectangle that falls, and a test for whether it was caught.
3. Several of them, a score, and an end.
4. Textures in place of the rectangles.
5. A sound for a catch, and another for a miss.
6. The best score, on the memory card, in two copies.

After step 3 you have a game, and after step 6 you have used most of this book. Then give it to somebody, on a real console if you can, and watch them play.
