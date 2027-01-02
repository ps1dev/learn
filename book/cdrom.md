---
title: CD-ROM
description: How a disc is laid out, what a read and a seek cost, and how to load a file while the picture keeps moving.
image: img/loader.png
---

<p class="book-chapter">Chapter 9</p>

# CD-ROM

Main RAM holds 2 MB. A disc holds over 300 times that, so sooner or later your game has to stop and fetch the next level. How long will the player wait?

You can work that out before you write any code. In this chapter we do the sums and check them on a console. Then we write a loader that reads 300 KB from the disc while the picture keeps moving, and starts the music when it is done.

## Sectors

A CD was made for music. It is one long spiral, cut into **sectors**, and [75 sectors pass under the laser every second](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#minutesecondsector-stored-in-subchannel-and-in-data-sectors-bcd-format). Each one holds 2352 bytes, which is 1/75 of a second of stereo sound.

If a scratch damages a few bytes of music, you hear a click at worst. The same damage in a program can crash it. So a sector of data gives up part of its room to protect the rest:

<figure markdown="0">
--8<-- "cd-sector.svg"
<figcaption>One sector of a data track, with sizes in bytes. "Head" is its address on the disc, "sub" says what kind of sector it is.</figcaption>
</figure>

The [last two fields](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#mode2form1-cd-xa) are for errors. The EDC, or error detection code, is a checksum. The ECC, or error correction code, is redundant data from which wrong bytes can be repaired. The drive's electronics deal with both, and your program receives the 2048 bytes in the middle.

A read always starts at the beginning of a sector and delivers whole sectors. A file of 2049 bytes takes two, and the buffer you read it into needs room for 4096 bytes. psyqo also wants the buffer to start at a multiple of 4.

The drive can also spin at double speed, which gives 150 sectors per second. psyqo reads data at that speed unless you tell it otherwise. One sector takes 6.7 ms, and one second of loading brings 300 KB:

| What | Sectors | At double speed |
|---|---|---|
| A picture of 320 by 240 at 16 bits | 75 | 0.5 s |
| The file in this chapter, 300 KB | 150 | 1.0 s |
| All of main RAM, 2 MB | 1024 | 6.8 s |

These are the shortest times possible. A real read takes a few percent longer, because the drive has to find the first sector and stop after the last.

There are two ways to write a position on the disc. The drive counts in minutes, seconds and sectors, like a music player: 02:30:10 is sector 10 of second 30 of minute 2. Files and psyqo count sectors from 0. That number is called the **LBA**, for logical block address. The two are 150 sectors apart, because the data starts [two seconds into the disc](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#setloc-command-02hammassasect-acknowledgestat). psyqo converts for you.

## The cost of asking

The table assumes that the head is already in the right place and the data is flowing. How much does it cost to get there?

Here is an experiment to predict. We read 150 sectors that follow each other on the disc. First we ask for all of them at once. Then we ask for them one at a time, 150 requests for one sector each. The sectors are the same, in the same order. How much slower is the second way?

The program `seektime` tries it, with a function that splits the 150 sectors into any number of requests:

```cpp
--8<-- "examples/seektime/seektime.cpp:way"
```

Here is what a real console needs. The times in this section and the next come from one console and one disc, so take them as rough sizes. The predictions count the data alone:

| Requests | Predicted | Measured |
|---|---|---|
| 1 | 1.0 s | 1.06 s |
| 10 | 1.0 s | 1.65 s |
| 150 | 1.0 s | 10.79 s |
| 1, at single speed | 2.0 s | 2.17 s |

One long read is close to the sum. Reading sector by sector is ten times slower: 72 ms for each sector, of which 6.7 ms is the sector.

<figure markdown="0">
--8<-- "cd-reads.svg"
<figcaption>The same 150 sectors, drawn on the same scale. Green is data arriving. The pause is from psx-spx, and the 27 ms is what remains of the 72.</figcaption>
</figure>

The disc doesn't stop turning when your request ends. The drive has to be told to pause, and [a pause after a single sector takes 35 to 42 ms](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#pause-command-09h-acknowledgestat-completestat) at double speed, the time of five or six sectors. By then the next sector has gone past. The next request has to bring the head back, wait for the right place to come round, and start again. [One turn of the disc](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#time-until-the-first-sector) is about 9.5 sectors there, or 63 ms. So each request loses one turn, and then reads for one sector.

This is called a **seek**. In our experiment the next sector was always close by. When the data is elsewhere on the disc, the head also has to travel. This is the time to read one sector, starting from sector 16. Each row is the middle one of three tries:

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

The same seek doesn't always take the same time. For 10 sectors it can be 106 ms or 224, and one of the tries at 4500 took 1.6 seconds. Leave room for that in your plans.

In the ten-request row of the first table, every extra request costs about 65 ms, and the head hardly has to travel. In that time the drive could have read nearly ten sectors, or 20 KB. The longest seek in the table costs as much as 110 sectors. Three rules for laying out a disc follow from this:

- **Put everything a level needs in one file.** Forty small files need 39 more requests than one big file, and the player waits about 2.5 seconds longer.
- **Put files that are loaded together next to each other.** Tools that write disc images place files in the order you list them.
- **Read through small gaps.** If two things you want have fewer than nine sectors between them, one request that includes the gap is faster than two.

A 74-minute CD has room for 333,000 sectors, over 600 MB. If two levels share a texture, store it twice, once in each level's file.

## The other computer

The drive has [a microcontroller of its own](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive-overview/), a small computer with its own program in ROM. It moves the head and controls the motor. Your program sends it commands, and it answers when it is ready.

A command is one byte, with a few bytes of parameters. The drive replies through the interrupts you met in chapter 1. A read needs [three commands](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#setloc-read-pause), `Setloc`, `ReadN` and `Pause`. psyqo also sends `Setmode`, to set the speed:

<figure markdown="0">
--8<-- "cd-talk.svg"
<figcaption>One read, from left to right. Not to scale: the gaps between commands are short, and the seek is long.</figcaption>
</figure>

1. `Setloc` gives the position. The drive only remembers it.
2. `Setmode` chooses the speed and the sector size.
3. `ReadN` starts the seek, then the reading. From here on, the drive raises an interrupt each time a sector is ready, and it doesn't stop by itself.
4. `Pause` ends it, and the drive reports once more when the reading has stopped.

Even the simplest command is [answered after 1.5 ms on average](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#first-response). That is 50,000 CPU cycles, almost a tenth of an NTSC frame. If your program waited in a loop for a whole file, the picture would stand still for a second or more.

### What a sector costs the CPU

When a sector is ready, it sits in a buffer inside the drive. psyqo's interrupt handler starts a DMA transfer that copies its 512 words to main RAM. The CD-ROM is on the slow bus, and psx-spx says that [one word takes 24 cycles](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates) with the settings the BIOS starts with. That makes 12,288 cycles per sector. With 150 sectors per second, a load should take 5% of the CPU.

`seektime` checks that. It counts how often a small calculation fits into half a second, with and without a read going on. The read takes 8.6%, more than we predicted.

To find the rest, the program watches timer 2 during a read. It looks at the timer again and again. Two looks are normally a few cycles apart. When a sector arrives, the interrupt takes the CPU away, and the next look comes thousands of cycles later:

```cpp
--8<-- "examples/seektime/seektime.cpp:interrupts"
```

`s_interrupts` and `s_handlerCycles` come from two small handlers of our own, one that runs right before psyqo's and one right after. They count the interrupts and read the same timer, so we also know how long psyqo's part takes. Last, the program times one transfer of 512 words by itself. These are the cycles for one sector:

| Part | Cycles |
|---|---|
| The DMA transfer | 16,426 |
| The rest of psyqo's handler | about 700 |
| The BIOS, which receives the interrupt and calls the handlers | about 2,000 |
| Everything | 19,155 |

150 times 19,155 cycles per second is 8.5% of the CPU, close to the share we saw. The handlers are a small part of it. The transfer takes 32 cycles for each word, and we had counted 24.

You met the cause in chapter 1: the BIOS changes the timings of the slow bus when it reads a disc. In [the new ones](https://psx-spx.consoledev.net/dev/ps1/system/memorycontrol/#1f80101ch-dev8-delaysize-usually-00070777h-128-bytes-8bit-bus) there is a longer pause between bytes, and a transfer with them takes 35,000 cycles, 68 for each word. So psyqo sets a shorter pause for each transfer. Afterwards it puts the longer one back, because the sound chip shares the setting, and misses some writes with the short one. With the settings from before the disc was read, the transfer takes about 12,500 cycles, close to the prediction. But we only timed that with no sector waiting in the drive, so we don't know whether real data arrives intact at that speed.

What does this mean for a frame? The transfer has no pauses in it, so the CPU stands still for about half a millisecond each time. A sector comes every 6.7 ms and an NTSC picture lasts 16.7 ms, so two or three of them fall into each frame. Three take about 57,500 cycles, or 27 of the 263 lines. If the frames of your loading screen take less than 236 lines, they should still be on time during a read.

### Answering in time

The drive [doesn't queue sectors for you](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#cdrom-incoming-data-buffer-overrun-timings). If you leave one interrupt unanswered for two sector periods, 13 ms, a sector is skipped, and nothing tells you. A long `frame` method doesn't cause this, because the interrupt handler runs in the middle of it. Turning interrupts off for that long does.

## Finding a file

The drive only knows sectors. Files come from **ISO9660**, the standard layout for data CDs. To find a file, you start at a sector whose place is fixed and follow two arrows:

<figure markdown="0">
--8<-- "cd-iso.svg"
<figcaption>The start of the disc for this chapter's loader, with the LBA of each part.</figcaption>
</figure>

Sector 16 always holds the [volume descriptor](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#primary-volume-descriptor-sector-16-on-psx-disks). It starts with the letters `CD001` after one byte, and at offset 156 it says where the root directory is. A directory is a list of [records](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#format-of-a-directory-record), each with a name, a first sector and a size in bytes. A file is never split up, so those two numbers are all you need to read it.

psyqo's `ISO9660Parser` follows them for you. `initialize` reads sector 16 and the root directory, and `getDirentry` searches for a path. When you call `getDirentry`:

- Names are in capitals, and files end in a version number. The file is called `LEVEL.DAT;1`.
- If the file doesn't exist, the call still reports success, because the disc was read without trouble. Look at the `type` of the entry: it is `FILE` only if the file was found.

Each step is a request, and costs tens of milliseconds. Finding a file takes two of them before the first byte of it arrives. Look up all your files once, when the game starts, and keep the numbers.

## Three ways to write it

Loading a file is now a chain: initialize the parser, find the entry, read the sectors. Each link starts something and gets its answer many frames later. How do you write that in C++?

The program `styles` does the same job in the three ways psyqo offers. It loads `SYSTEM.CNF`, the small text file from chapter 3 that tells the BIOS which program to start. psyqo has a version of each function for each way. For the read they are `readSectors`, which takes a callback, `scheduleReadRequest`, which makes a step for a task queue, and `readSectorsForCoroutine`. A fourth, `readSectorsBlocking`, returns only when the read is over. `seektime` uses that one, because it has nothing else to do.

### Callbacks

```cpp
--8<-- "examples/styles/styles.cpp:callbacks"
```

Every call returns at once. The lambda you pass runs later, when the drive has answered. psyqo calls it from the main program, outside the interrupt handler, so it can share variables with your game without turning interrupts off.

For a single read, this is the shortest of the three. In a chain, each step nests inside the previous one, and each has to handle failure for itself.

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

This is the one we use for the rest of the chapter, because loops and `if` work as they always do, and a retry is a loop. You need the compiler option `-fcoroutines`, and you have to keep the `Coroutine` object alive until it is done. If you destroy it while it waits for a read, it never continues, but the read does, and still writes to its buffer. Its variables live on the heap, the part of RAM that is handed out while the program runs, so each start allocates a little memory. Once per load, as here, that is fine. Don't start a new one in every frame.

All three send the same commands to the drive, so they take the same time.

## Keeping the picture moving

The program `loader` puts this together. It turns a ring of dots while it reads a picture of 640 by 240 pixels, then scrolls that picture and plays a tune.

```cpp
--8<-- "examples/loader/loader.cpp:load"
```

While the coroutine is stopped at the read, `frame` runs as usual. The loader checks this by counting the frames that came late:

```cpp
--8<-- "examples/loader/loader.cpp:missed"
```

`getFrameCount` counts vertical blanks. If it goes up by two between two calls of `frame`, the television has shown the same picture twice. In PCSX-Redux the count is zero at the end of the load. That proves less than it would on a console, because in the emulator a read takes almost no time from the CPU, 1% in place of 8.6%. All the numbers of `loader` in this chapter are the emulator's. If you run it on a console, look at the count.

<figure class="book-screen" markdown="0">
<img src="../img/loader-reading.png" width="720" height="540" alt="The loader while it reads: a ring of dots, the words Loading LEVEL.DAT, a progress bar a little over half full, and the line frame 93, missed 0.">
<figcaption>A little past the middle of the file, in the emulator.</figcaption>
</figure>

### How far along?

psyqo calls you once, when the whole read is over. For a progress bar you could split the file into ten requests, and each one after the first would cost you another 65 ms. You can find out without asking the drive. The DMA controller has a register with the address of its last transfer, and for the CD-ROM this register [keeps the start address](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#1f801080hn10h-d_madr-dma-base-address-channel-06-rw), even after the transfer is over. So it tells us which sector came last:

```cpp
--8<-- "examples/loader/loader.cpp:progress"
```

### Leave the GPU to the frame

The coroutine doesn't upload the picture. It sets `m_loaded`, and `frame` does the work:

```cpp
--8<-- "examples/loader/loader.cpp:upload"
```

If you put the upload in the coroutine, the program can stop with this message:

```
Only one GPU DMA transfer at a time is permitted
```

psyqo runs your callbacks while it waits, and some of that waiting is inside its own functions. `font.print` sends the text by DMA and waits for the end of the transfer. If the disc finishes at that moment, your callback runs in the middle of `font.print`, while the GPU is busy. So let a callback store the result, and do the drawing from `frame`.

### Cut up the work

During the read, most of the CPU is free. The work that comes after it needs more care. A checksum over 300 KB, or unpacking a level, is one long calculation, and a frame that contains it will be late. The loader does eight sectors, waits 20 ms with `co_await gpu().delay(20_ms)`, and does the next eight. The `co_await` lets `frame` run in between.

## When it goes wrong

Discs get scratched, and players open the lid. `ReadN` [tries again by itself](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#readn-command-06h-acknowledgestat-data-readystat-datablock) when a sector is hard to read, so you never see most errors. What remains arrives as an [error interrupt](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#status-code-stat), with a byte that gives the reason: `0x08` when the lid was opened, or `0x80` when the drive can't answer yet. You also get `0x80` when there is no disc.

psyqo turns all of them into `false`. With no disc in the drive, the reset still succeeds, and the read fails after about a millisecond. To tell the player what is wrong, ask the drive. `getStatus` says whether the lid is open. The first answer after the lid was closed still says open, so you also notice a lid that was opened and closed between two calls. `getDiscID` says what kind of disc is in the drive. Call `reset` before it, and again each time the lid was opened.

What should your program do then? The loader shows the usual answer. It waits a second, resets the drive, and starts again from the directory, because the player may have put in another disc. It does that forever. The picture keeps moving and the status line says what is going on, so the player can see that the console hasn't crashed.

A worn drive can also fail to answer at all. psyqo doesn't know how long you are ready to wait, so the read then goes on forever. To set a limit, start a timer together with the read, and call `cancel` when it fires. The read then reports `false` like any other failure, and the next step is a `reset`, which needs a limit of its own. Stop the timer when the read is over, because `cancel` ends whatever the drive is doing at that moment. Make the limit long, because a drive can try for many seconds before it gives up on a bad sector.

If the file isn't on the disc, trying again won't make it appear, so the loader says so and stops.

The checksum at the end covers what the drive can't report, such as a skipped sector. We computed it on the PC when the disc was built, and it is compiled into the program. While you develop, a check like this tells you about a bad load at once. Without it, you may first notice when the game does something strange minutes later.

## Music from the same drive

A disc can carry ordinary audio tracks after the data. They play straight to the sound chip and cost neither CPU time nor memory. The loader starts track 2 when the file has arrived:

```cpp
--8<-- "examples/loader/loader.cpp:audio"
```

The sound goes [through the SPU](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#cdrom-cd-audio-commands), which chapter 10 explains. psyqo opens that path when the program starts. It calls the callback of `playCDDATrack` twice: once when the track starts, and once when it ends. On the second call we start it again, and the music loops. You will hear a short silence there, because the head has to go back to the beginning.

The drive has only one head. While a track plays, you can't read data. The audio also has to play at single speed, and data is read at double. psyqo stops your program if you call `readSectors` during playback. Call `pauseCDDA` first, and read when the callback has reported the end.

That leaves a game three choices:

- Load everything first, then play the track. This is what the loader does.
- Play the music on the SPU, from samples in sound RAM. The drive is then free. That is chapter 10.
- Use **XA** audio. This is compressed sound, stored in sectors that are [mixed in between others](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromformat/#audiovideo-interleave-multiple-fileschannels). At double speed, a stereo track needs one sector in eight. The other seven can hold data or video, as long as they were laid out to be read in that order. Films in games work this way.

## Running it

<figure class="book-screen" markdown="0">
<img src="../img/loader.png" width="720" height="540" alt="The loader after the read: a sunset over purple hills, with the lines Playing track 2, missed 0, 150 sectors in 1092 ms, and 7.281 ms per sector.">
<figcaption>The file has arrived, and track 2 is playing. In the emulator.</figcaption>
</figure>

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?cue=https://learn.consoledev.net/play/loader.cue">Run loader</a>
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?cue=https://learn.consoledev.net/play/styles.cue">Run styles</a>
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?cue=https://learn.consoledev.net/play/seektime.cue">Run seektime</a>
</p>

These programs need a disc. A disc image is two files, a small `.cue` that describes the tracks and a `.bin` with the data, and you have to keep them in the same folder:

- `loader`: [loader.cue](/play/loader.cue) and [loader.bin](/play/loader.bin)
- `styles`: [styles.cue](/play/styles.cue) and [styles.bin](/play/styles.bin)
- `seektime`: [seektime.cue](/play/seektime.cue) and [seektime.bin](/play/seektime.bin)

Open the `.cue` in PCSX-Redux with *File, Open Disk Image*. You can also build the images from [their](https://github.com/ps1dev/learn/tree/main/examples/loader) [three](https://github.com/ps1dev/learn/tree/main/examples/styles) [sources](https://github.com/ps1dev/learn/tree/main/examples/seektime) with `make`. The image is written by a [short Python script](https://github.com/ps1dev/learn/blob/main/tools/make-disc.py), which is also a readable description of everything in the sections on sectors and files. A real console needs a disc burned from the image, and must be able to start burned discs.

In PCSX-Redux, `seektime` shows about 1.09 s for one long read, close to the console's 1.06. Don't trust the emulator for seeks or for the CPU's share. On our image, a sector 75 places away costs the same there as the next one.

## Try it

1. A level is 1.4 MB. How long does it take to load as one file at double speed? How long as 40 files of equal size, stored one after the other?
2. In the loader, replace the `co_await` on the read with `cdrom.readSectorsBlocking(entry.LBA, c_levelSectors, s_level, gpu())`. Predict the number of missed frames, then run it in the emulator.
3. You need two pieces of a file. Between them are 12 KB that you don't need. One request or two?
4. Start a read in `loader` while the music is playing. What happens, and how do you fix it?

??? question "Answers"

    **1.** 1.4 MB is about 717 sectors, so 4.8 seconds, plus one seek. Forty files are 40 requests. Each of the 39 extra ones adds about 65 ms, so 2.5 seconds more, and a little for the last sector of each file, which is only partly used.

    **2.** The read takes about 1.1 seconds, and the picture stands still for all of it. That should be around 65 frames at 60 per second. The emulator counts 64.

    **3.** One. 12 KB are 6 sectors, 40 ms. A second request costs about 65 ms.

    **4.** The program stops with a message that `readSectors` was called with a pending action. Call `pauseCDDA`, wait for the second call of the playback callback, and start the read there. The music has to start again afterwards.

Next comes the sound chip, which can play music and effects while the drive is busy with something else.
