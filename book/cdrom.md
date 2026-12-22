---
title: CD-ROM
description: How a disc is laid out, what a read and a seek cost, and how to load a file while the picture keeps moving.
---

<p class="book-chapter">Chapter 9</p>

# CD-ROM

Main RAM holds 2 MB. A disc holds over 300 times that, so sooner or later your game has to stop and fetch the next level. How long will the player wait?

You can work that out before you write any code. In this chapter we do the sums, then write a loader that reads 300 KB from the disc without missing a frame, and starts the music when it is done.

## Sectors

A CD was made for music. It is one long spiral, cut into **sectors**, and [75 sectors pass under the laser every second](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#minutesecondsector-stored-in-subchannel-and-in-data-sectors-bcd-format). Each one holds 2352 bytes, which is 1/75 of a second of stereo sound.

A scratch in music is a click. A scratch in a program is a crash. So a sector of data gives up part of its room for safety:

<figure markdown="0">
--8<-- "cd-sector.svg"
<figcaption>One sector of a data track, with sizes in bytes. "Head" is its address on the disc, "sub" says what kind of sector it is.</figcaption>
</figure>

The [last two fields](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#mode2form1-cd-xa) are for errors. The EDC, or error detection code, is a checksum. The ECC, or error correction code, is redundant data from which wrong bytes can be repaired. The drive's electronics deal with both, and your program receives the 2048 bytes in the middle.

A read always starts at the beginning of a sector and delivers whole sectors. A file of 2049 bytes takes two, and the buffer you read it into needs room for 4096 bytes.

The drive can also spin at double speed, which gives 150 sectors per second. psyqo reads data at that speed unless you tell it otherwise. One sector takes 6.7 ms, and one second of loading brings 300 KB:

| What | Sectors | At double speed |
|---|---|---|
| A picture of 320 by 240 at 16 bits | 75 | 0.5 s |
| The file in this chapter, 300 KB | 150 | 1.0 s |
| All of main RAM, 2 MB | 1024 | 6.8 s |

There are two ways to write a position on the disc. The drive counts in minutes, seconds and sectors, like a music player: 02:30:10 is sector 10 of second 30 of minute 2. Files and psyqo count sectors from 0. That number is called the **LBA**, for logical block address. The two are 150 sectors apart, because the data starts [two seconds into the disc](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#setloc-command-02hammassasect-acknowledgestat). psyqo converts for you.

## The cost of asking

The table assumes that the head is already in the right place and the data is flowing. How much does it cost to get there?

Predict this one. We read 150 sectors that follow each other on the disc. First we ask for all of them at once. Then we ask for them one at a time, 150 requests for one sector each. The sectors are the same, in the same order. How much slower is the second way?

The program `seektime` tries it, with a function that splits the 150 sectors into any number of requests:

```cpp
--8<-- "examples/seektime/seektime.cpp:way"
```

On an SCPH-9002, it gave this. The predictions count the data alone:

| Requests | Speed | Predicted | Measured |
|---|---|---|---|
| 1 | double | 1.0 s | 1.06 s |
| 10 | double | 1.0 s | 1.65 s |
| 150 | double | 1.0 s | 10.79 s |
| 1 | single | 2.0 s | 2.17 s |

One long read is close to the sum. Reading sector by sector is ten times slower: 72 ms for each sector, of which 6.7 ms is the sector.

<figure markdown="0">
--8<-- "cd-reads.svg"
<figcaption>The same 150 sectors, drawn on the same scale. Green is data arriving. The pause is from psx-spx, and the 33 ms is what remains of the 72.</figcaption>
</figure>

The disc doesn't stop turning when your request ends. The drive has to be told to pause, and [a pause at double speed takes about 32 ms](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#second-response), the time of five sectors. By then the next sector has gone past. The next request has to bring the head back, wait for the right place to come round, and start again.

That is a **seek**, and here the head had nowhere to go. When the data is elsewhere on the disc, the head also has to travel. This is the time to read one sector, starting from sector 16, on the same console. Each row is the middle one of three tries:

| Distance in sectors | Time |
|---|---|
| 1 | 45 ms |
| 10 | 132 ms |
| 75 | 147 ms |
| 750 | 135 ms |
| 4500 | 373 ms |
| 22,500 | 441 ms |
| 45,000 | 521 ms |
| 90,000 | 615 ms |
| 130,000 | 741 ms |

The three tries can differ a lot. For 10 sectors we saw 106, 132 and 223 ms, and one of the tries at 4500 took 1.6 seconds. So treat these as rough sizes, for one console and one disc.

In the ten-request row of the first table, every extra request cost about 65 ms, and the head didn't travel at all. In that time the drive could have read nearly ten sectors, or 20 KB. A long seek costs as much as 100 sectors. That gives us three rules for laying out a disc:

- **Put everything a level needs in one file.** Forty small files cost 40 requests, which is 2.6 seconds of nothing.
- **Put files that are loaded together next to each other.** Tools that write disc images place files in the order you list them.
- **Read through small gaps.** If two things you want have fewer than nine sectors between them, one request that includes the gap is faster than two.

Space is cheap on a CD. If two levels share a texture, store it twice, once in each level's file.

## The other computer

The drive isn't a device that your program steers. It has [a microcontroller of its own](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive-overview/), a small computer with its own program in ROM, that moves the head and controls the motor. You send it commands, and it answers when it is ready.

A command is one byte, with a few bytes of parameters. The drive replies through the interrupts you met in chapter 1. A read needs [three commands](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#setloc-read-pause), and psyqo sends one more to set the speed:

<figure markdown="0">
--8<-- "cd-talk.svg"
<figcaption>One read, from left to right. Not to scale: the gaps between commands are short, and the seek is long.</figcaption>
</figure>

1. `Setloc` gives the position. The drive only remembers it.
2. `Setmode` chooses the speed and the sector size.
3. `ReadN` starts the seek, then the reading. From here on, the drive raises an interrupt each time a sector is ready, and it doesn't stop by itself.
4. `Pause` ends it, and the drive reports once more when the reading has stopped.

Even the simplest command is [answered after 1.5 ms on average](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#first-response). That is 50,000 CPU cycles. Waiting for it in a loop would be a waste, and waiting a whole second for a file would freeze the picture.

When a sector is ready, it sits in a buffer inside the drive. psyqo's interrupt handler starts a DMA transfer that copies its 512 words to main RAM. The CD-ROM is on the slow bus, and [one word takes 24 cycles](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates). That makes 12,288 cycles per sector, and 150 sectors per second, so we predicted that a load would take 5% of the CPU. Then `seektime` counted how often a small calculation fits into half a second, with and without a read going on. On the SCPH-9002, the read took 17%. Our prediction leaves out the interrupt handler and everything around it, and we haven't measured the parts separately. Plan for the 17%: a load screen that needs nearly all of the frame will drop some.

The interrupt can't wait for long. The drive [doesn't queue sectors for you](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#cdrom-incoming-data-buffer-overrun-timings): if you leave one interrupt unanswered for two sector periods, 13 ms, a sector is skipped, and nothing tells you. A long frame is harmless, because the handler interrupts it. Code that turns interrupts off for that long is not.

## Finding a file

The drive knows nothing about files. It knows sectors. The files come from **ISO9660**, the standard layout for data CDs, and to find one you follow two numbers:

<figure markdown="0">
--8<-- "cd-iso.svg"
<figcaption>The start of the disc for this chapter's loader, with the LBA of each part.</figcaption>
</figure>

Sector 16 always holds the [volume descriptor](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#primary-volume-descriptor-sector-16-on-psx-disks). It starts with the letters `CD001` after one byte, and at offset 156 it says where the root directory is. A directory is a list of [records](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#format-of-a-directory-record), each with a name, a first sector and a size in bytes. A file is never split up, so those two numbers are all you need to read it.

psyqo's `ISO9660Parser` follows them for you. `initialize` reads sector 16 and the root directory, and `getDirentry` searches for a path. Two things to know when you call it:

- Names are in capitals, and files end in a version number. The file is called `LEVEL.DAT;1`.
- If the file doesn't exist, `getDirentry` still reports success, because the disc was read without trouble. Look at the `type` of the entry: it is `FILE` only if the file was found.

Each step is a request, and you know what a request costs. Finding a file takes two reads before the first byte of it arrives. Look up all your files once, when the game starts, and keep the numbers.

## Three ways to write it

Loading a file is now a chain: initialize the parser, find the entry, read the sectors. Each link starts something and gets its answer many frames later. How do you write that in C++?

The program `styles` does the same job in the three ways psyqo offers. It loads `SYSTEM.CNF`, the small text file that tells the console which program to start.

### Callbacks

```cpp
--8<-- "examples/styles/styles.cpp:callbacks"
```

Every call returns at once. The lambda you pass runs later, when the drive has answered. psyqo calls it from the main program, outside the interrupt handler, so it can share variables with your game without turning interrupts off.

There is nothing between you and the drive here. For a single read it is the shortest of the three. For a chain, each step nests inside the previous one, and each has to handle failure for itself.

### A task queue

```cpp
--8<-- "examples/styles/styles.cpp:tasks"
```

A `TaskQueue` is a list of steps. Each step says when it is finished, by calling `resolve`, `reject`, or `complete` with a success flag. The queue then goes on to the next step or jumps to `butCatch`. The functions of psyqo that begin with `schedule` make such steps for you.

The steps read from top to bottom, and there is one place for errors. But the whole list is built before anything runs. The third step has to be a lambda because its question, whether the file was found, has no answer yet when the list is made. For the same reason the read takes a pointer to `m_request`, which gets filled in along the way. The queue and the request must stay alive until the end, so both are members of the scene.

### A coroutine

```cpp
--8<-- "examples/styles/styles.cpp:coroutine"
```

A coroutine is a function that can stop in the middle and continue later. At each `co_await` it hands control back to the program, and psyqo resumes it when the answer is there. Local variables survive the pause. The compiler builds the same kind of callback that you would have written by hand.

This is the one we use for the rest of the chapter, because loops and `if` work as they always do, and a retry is a loop. You need the compiler option `-fcoroutines`, and you have to keep the `Coroutine` object alive until it is done. Its variables live on the heap, so each start allocates a little memory.

All three send the same commands to the drive, so they take the same time.

## Keeping the picture moving

Now the real loader. It turns a ring of dots while it reads a picture of 640 by 240 pixels, then scrolls that picture and plays a tune.

```cpp
--8<-- "examples/loader/loader.cpp:load"
```

While the coroutine is stopped at the read, `frame` runs as usual. The loader checks this by counting the frames that came late:

```cpp
--8<-- "examples/loader/loader.cpp:missed"
```

`getFrameCount` counts vertical blanks. If it goes up by two between two calls of `frame`, the television has shown the same picture twice. In PCSX-Redux the count is zero at the end of the load. We could not run this program on a console, because its disc is not in ours.

<figure class="book-screen" markdown="0">
<img src="../img/loader-reading.png" width="720" height="540" alt="The loader while it reads: a ring of dots, the words Loading LEVEL.DAT, a progress bar a little over half full, and the line frame 93, missed 0.">
<figcaption>Halfway through the file, in the emulator.</figcaption>
</figure>

### How far along?

psyqo calls you once, when the whole read is over. For a progress bar you could split the file into ten requests, and each would cost you another 65 ms. There is a free way. The DMA controller has a register with the address of its last transfer, and for the CD-ROM this register [keeps the start address](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#1f801080hn10h-d_madr-dma-base-address-channel-06-rw), even after the transfer is over. So it tells us which sector came last:

```cpp
--8<-- "examples/loader/loader.cpp:progress"
```

### Leave the GPU to the frame

The coroutine doesn't upload the picture. It sets `m_loaded`, and `frame` does the work:

```cpp
--8<-- "examples/loader/loader.cpp:upload"
```

Our first version had the upload in the coroutine, and it stopped with this message:

```
Only one GPU DMA transfer at a time is permitted
```

psyqo runs your callbacks while it waits, and some of that waiting is inside its own functions. `font.print` sends the text by DMA and waits for the end of the transfer. If the disc finishes at that moment, your callback runs in the middle of `font.print`, while the GPU is busy. So let a callback store the result, and do the drawing from `frame`.

### Cut up the work

The disc takes a second to deliver the file, and in that time most of the CPU is free. What comes after can be worse. A checksum over 300 KB, or unpacking a level, is one long calculation, and a frame that contains it will be late. The loader does eight sectors, waits 20 ms with `co_await gpu().delay(20_ms)`, and does the next eight. The `co_await` lets `frame` run in between.

## When it goes wrong

Discs get scratched, and players open the lid. `ReadN` [tries again by itself](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#readn-command-06h-acknowledgestat-data-readystat-datablock) when a sector is hard to read, so you never see most errors. What remains arrives as an [error interrupt](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#status-code-stat), with a byte that gives the reason: `0x80` when there is no disc, `0x08` when the lid was opened.

psyqo turns all of them into `false`. We ran a read on an SCPH-7001 with no disc in it. The reset still worked, and the read failed after one millisecond.

What should your program do then? The loader shows the usual answer. It waits a second, resets the drive, and starts again from the directory, because the player may have put in another disc. It does that forever. The picture keeps moving and the status line says what is going on, so the player can see that the console hasn't crashed.

A missing file is different. Trying again won't make it appear, so the loader says so and stops.

The checksum at the end covers what the drive can't report, such as a skipped sector. We computed it on the PC when the disc was built, and it is compiled into the program. While you develop, a check like this turns a strange bug three minutes later into a clear message now.

## Music from the same drive

A disc can carry ordinary audio tracks after the data. They play straight to the sound chip and cost neither CPU time nor memory. The loader starts track 2 when the file has arrived:

```cpp
--8<-- "examples/loader/loader.cpp:audio"
```

The first five lines open the path [through the SPU](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#cdrom-cd-audio-commands), whose volumes chapter 10 explains. psyqo calls the callback of `playCDDATrack` twice: once when the track starts, and once when it ends. On the second call we start it again, and the music loops. You will hear a short silence there, because the head has to go back to the beginning.

There is one drive and one head. While a track plays, you can't read data. The audio also has to play at single speed, and data is read at double. psyqo stops your program if you call `readSectors` during playback. Call `pauseCDDA` first, and read when the callback has reported the end.

That leaves a game three choices:

- Load everything first, then play the track. This is what the loader does.
- Play the music on the SPU, from samples in sound RAM. The drive is then free. That is chapter 10.
- Use **XA** audio. This is compressed sound, stored in sectors that are [mixed in between others](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#audiovideo-interleave-multiple-fileschannels). At double speed, a stereo track needs one sector in eight. The other seven can hold data or video, as long as they were laid out to be read in that order. Films in games work this way.

## Running it

<figure class="book-screen" markdown="0">
<img src="../img/loader.png" width="720" height="540" alt="The loader after the read: a sunset over purple hills, with the lines Playing track 2, missed 0, and 150 sectors in 1092 ms.">
<figcaption>The file has arrived, and track 2 is playing. In the emulator.</figcaption>
</figure>

These programs need a disc, so there is no single file to download. Build [loader](https://github.com/ps1dev/learn/tree/main/examples/loader), [styles](https://github.com/ps1dev/learn/tree/main/examples/styles) or [seektime](https://github.com/ps1dev/learn/tree/main/examples/seektime) with `make`, and open the `.cue` file in PCSX-Redux with *File, Open Disk Image*. The image is written by a [short Python script](https://github.com/ps1dev/learn/blob/main/tools/make-disc.py), which is also a readable description of everything in the sections on sectors and files. A real console needs a disc burned from the image, and must be able to start burned discs.

The emulator's time for one long read is close to the sums above. Don't trust it for seeks: on our image, a sector 75 places away costs the same there as the next one.

## Try it

1. A level is 1.4 MB. How long does it take to load as one file at double speed? How long as 40 files of equal size, stored one after the other?
2. In the loader, replace the `co_await` on the read with `cdrom.readSectorsBlocking(entry.LBA, c_levelSectors, s_level, gpu())`. Predict the number of missed frames, then look.
3. You need two pieces of a file. Between them are 12 KB that you don't need. One request or two?
4. Start a read in `loader` while the music is playing. What happens, and how do you fix it?

??? question "Answers"

    **1.** 1.4 MB is about 717 sectors, so 4.8 seconds, plus one seek. Forty files are 40 requests. Each of the 39 extra ones adds about 65 ms, so 2.5 seconds more, and a little for the last sector of each file, which is only partly used.

    **2.** The read takes about 1.1 seconds, and the picture stands still for all of it. That should be around 65 frames at 60 per second. The emulator counts 64.

    **3.** One. 12 KB are 6 sectors, 40 ms. A second request costs 65 ms or more.

    **4.** The program stops with a message that `readSectors` was called with a pending action. Call `pauseCDDA`, wait for the second call of the playback callback, and start the read there. The music has to start again afterwards.

Next comes the sound chip, which can play music and effects while the drive is busy with something else.
