---
title: The machine
description: What is inside a PlayStation, how the parts are connected, and what it costs the CPU to reach each of them.
image: img/tour.png
---

<p class="book-chapter">Chapter 1</p>

# The machine

A PlayStation has one processor you can program. It runs one program, yours, at just under 34 million cycles per second.[^clock] There is no operating system scheduling anything behind your back, no second core, and no graphics driver. Everything else on the board is a device that your program sets up and controls.

That makes the machine small enough to know completely. This chapter is the map. We will look at what is on the board, how the parts are wired together, and how long it takes to reach each of them. That last part explains many of the design decisions in PlayStation games, and in the rest of this book.

[^clock]: 33.8688 MHz, which is 768 times the 44100 Hz sample rate of an audio CD. See [Video Clock](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#video-clock).

## What is on the board

Chips exchange data over a **bus**, a set of wires they share. The width of a bus is how many bits move at once. This is the whole console, with its buses:

<figure markdown="0">
--8<-- "machine.svg"
<figcaption>The console, as your program sees it. Green parts sit on wide, fast buses. Orange parts share one narrow, slow bus.</figcaption>
</figure>

Start in the middle. The chip everyone calls the CPU holds [much more than a processor](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/). Next to the core are:

- the **GTE**, or geometry transformation engine, which does the matrix and vector math for 3D;
- the **MDEC**, or motion decoder, which decompresses video;
- the **DMA controller**, which copies data between memory and devices. DMA stands for direct memory access: the copy goes directly, without the core carrying each word;
- three **timers**, which count cycles;
- the **interrupt controller**, which collects signals from the devices;
- two **serial ports**, one for the controllers and memory cards, one for a link cable.

Outside that chip there are four more parts, not counting memory. The **GPU** draws, and produces the video signal. The **SPU**, the sound processing unit, plays samples and mixes them. The **CD-ROM** controller runs the drive. The **BIOS ROM** holds the code that runs at power-on. There is also an **expansion port** on the back of the older models, which games almost never use.

Now look at the memory. There are three big ones:

| Memory | Size | Belongs to |
|---|---|---|
| Main RAM | 2 MB | the CPU |
| VRAM, or video RAM | 1 MB | the GPU |
| Sound RAM | 512 KB | the SPU |

Your code and your variables live in main RAM. The CPU [cannot address the other two](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#additional-memory-not-mapped-to-the-cpu-bus). No pointer leads to a pixel. To put a texture in VRAM you send it to the GPU, and to put a sample in sound RAM you send it to the SPU.

## Everything is an address

So how does a program talk to a device? By reading and writing addresses that have a device behind them instead of memory.

Each device has a few **registers**: small slots with fixed addresses. A load from such an address asks the device a question. A store to it gives the device an order. The GPU, for example, has [only two](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gpu-io-ports-0x1f801810-0x1f801814), and everything ever drawn on a PlayStation went through them.

The [memory map](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#memory-map) is short:

| Address | What answers |
|---|---|
| `0x00000000` | Main RAM. The first 64 KB belong to the BIOS. |
| `0x1f000000` | Expansion port |
| `0x1f800000` | Scratchpad, 1 KB of very fast memory inside the CPU chip |
| `0x1f801000` | Device registers |
| `0x1fc00000` | BIOS ROM |

This map appears three times in the address space: once at `0x00000000`, once more at `0x80000000`, and once more at `0xa0000000`. The same byte of main RAM answers at `0x00010000`, `0x80010000` and `0xa0010000`. What changes is how the CPU treats the access:

- Through the first two, code uses the instruction cache, a small fast memory for recently run code. Programs normally run at `0x80010000`, just past the BIOS's 64 KB.
- Through the third, nothing is cached or delayed. This is the one to use for device registers. The first two let the CPU [put writes in a queue](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#write-queue) and go on, so a later read can overtake them, and a device may see your orders out of sequence.

That is why the GPU's second register, `0x1f801814` in the table's terms, is written `0xbf801814` in the code below. The scratchpad is the exception: it [doesn't appear in the third copy](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#memory-mirrors), so it keeps its short address.

In C++, a register is a `volatile` reference to a fixed address. `volatile` tells the compiler that every read and every write must really happen, in the order you wrote them:

```cpp
--8<-- "examples/tour/tour.cpp:timer"
```

That is one of the three timers. Writing 0 to `s_timerMode` makes it count CPU cycles, one by one. Reading `s_timerCount` twice then gives two different numbers, because the timer keeps counting by itself. psyqo wraps the registers you need most often in the `psyqo::Hardware` namespace. Underneath, they are the same kind of reference.

## What a read costs

Here is a question you can answer with that timer: how long does it take to read one value from each part of the machine?

The program for this chapter does it. First, a list of places to visit. The ones called "status" are registers that say what a device is doing. We only care about how fast they answer.

```cpp
--8<-- "examples/tour/tour.cpp:stops"
```

Then it reads the timer, does 32 loads in a row, and reads the timer again:

```cpp
--8<-- "examples/tour/tour.cpp:measure"
```

The middle of the macro is assembly, because we want exactly 32 loads and nothing else. `lbu`, `lhu` and `lw` are the CPU's instructions for loading 8, 16 and 32 bits. `.rept 32` writes the instruction 32 times, so there is no loop to pay for. The two lines after it tell the compiler that `%0` stands for the variable `value`, which receives the result, and `%1` for `address`.

The `None` case does no load at all. It measures what reading the timer costs by itself, and we subtract that later.

<figure markdown="0">
--8<-- "read-costs.svg"
<figcaption>CPU cycles for one read, measured with this program on four consoles. Dashed: the cost after the BIOS has read a disc.</figcaption>
</figure>

**The scratchpad costs one cycle.** It sits right beside the core and nothing is faster, but there is only 1 KB of it.

**Main RAM costs seven.** That surprises people who come from modern machines, where a data cache hides most of the cost of memory. This CPU has a cache for instructions and [none for data](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#load-timing). When your code does one load after another, each of them waits for RAM.

**Device registers inside the CPU chip cost five**, and so do the GPU's. They go through more logic than the scratchpad, but no slow chip. Asking the GPU a question is cheaper than reading a variable.

**Everything in orange is slow.** The SPU, the CD-ROM controller and the BIOS ROM share the [system bus](https://psx-spx.consoledev.net/dev/ps1/pinouts/cpu-pinouts/), which is 16 bits wide and [adjusted to the speed of each chip](https://psx-spx.consoledev.net/dev/ps1/system/memorycontrol/). The ROM is only 8 bits wide, so a 32-bit read has to collect four bytes, one after another.

Why do the orange parts have two numbers each? Because the BIOS [changes the timings of that bus when it reads a disc](https://psx-spx.consoledev.net/dev/ps1/system/memorycontrol/#1f80101ch-dev8-delaysize-usually-00070777h-128-bytes-8bit-bus), and leaves them changed. Three of our consoles (models SCPH-1001, 5501 and 7001) received the program over a serial cable, and agreed to the cycle on the lower numbers. The fourth (SCPH-9002) started it from a disc, and showed the higher ones. To be sure of the cause, we wrote the BIOS's two settings by hand on the SCPH-7001, and it gave the higher numbers too. Your game will start from a disc, so expect those.

So the board has two sides. The fast side is main RAM and the GPU, each on its own 32-bit bus. The slow side is everything on the system bus. Pictures and geometry can move from one to the other every frame. Sound and disc data move more slowly, so games load them ahead of time.

The short line between the CD-ROM and the SPU in the drawing is for music. Music played straight from the disc goes [from the CD-ROM controller to the SPU](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive-overview/) on a connection of its own, and costs the buses nothing.

## Moving data without the CPU

An NTSC console, the kind sold in Japan and the Americas, shows about 60 pictures a second. One picture lasts 263 lines of [2152.5 cycles each](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#horizontal-timings), so your program has about 566,000 cycles to prepare the next one. A European PAL console shows 50 pictures a second and leaves more time for each. Now try to spend those cycles.

A full 320 by 240 picture at 16 bits per pixel is 38,400 words of 32 bits. Suppose the CPU copies it from main RAM to the GPU. Reading alone takes 7 cycles per word, 268,800 cycles in all. That is almost half of the frame.

The DMA controller exists for this job. You give it an address, a length and a direction, and it does the copy by itself, at [17 cycles for every 16 words](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates). The same picture takes 40,800 cycles, if the GPU can keep up. DMA is faster here because it reads RAM in long runs, while the CPU has to ask for each word from scratch. Slower devices, like the CD-ROM drive in chapter 9, take longer per word.

It isn't free. While a transfer is using the bus, the CPU [can only go on with what needs no bus](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#cpu-operation-during-dma): code already in the instruction cache, the scratchpad, the GTE. A read from main RAM or from any device register waits. But most transfers are cut into blocks, with a pause after each one while the device deals with what it got. In those pauses the CPU has the bus to itself.

This shapes how PlayStation programs are written. The CPU prepares a batch of work in main RAM, starts a DMA transfer, and builds the next batch in the pauses. You will do this for drawing commands in chapter 5. Textures and sound go by DMA too, in chapters 6 and 10, but the programs there wait for each transfer to finish.

## Knowing when something is done

One processor, one program, and several devices working at once. How do you find out that a transfer has finished, or that a piece of data has arrived from the disc?

You can ask again and again, by reading a status register in a loop. That is called **polling**. The CPU can do nothing else in the meantime.

Or the device can tell you. An **interrupt** is a signal that makes the CPU stop where it is, run a short piece of code called a handler, and go back to what it was doing. There are [eleven sources](https://psx-spx.consoledev.net/dev/ps1/system/interrupts/) of them, and the most important is the **vertical blank**. The GPU sends it each time it has finished showing a picture.

psyqo installs the handlers and turns them into something easier: a `frame` method called once per picture, and callbacks for the rest. They run on the same CPU as everything else, so a slow callback delays your game like any other slow function.

## Running the tour

The rest of the program sets up the screen and shows the results. This is its frame code:

```cpp
--8<-- "examples/tour/tour.cpp:frame"
```

It takes three precautions:

- `fastEnterCriticalSection` turns interrupts off, because a handler running in the middle of a measurement would be counted in it.
- Each measurement runs twice, and the first result is thrown away. The first time through, the CPU has to fetch the code itself from main RAM, and we want to time the loads alone.
- It keeps the fastest run it has ever seen. RAM has to pause now and then to refresh its contents, and a run that meets a pause takes longer.

<figure class="book-screen" markdown="0">
<img src="../img/tour.png" width="720" height="540" alt="The tour program on a television: a list of seven names with their cost in cycles, from 1 for the scratchpad to 27 for the BIOS ROM.">
<figcaption>The program on a real console (SCPH-7001), started over a serial cable.</figcaption>
</figure>

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/tour.ps-exe">Run it in your browser</a>
</p>

You can [download the program](/play/tour.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/tour) with `make`. In PCSX-Redux, use *File, Load binary*. The numbers there will be wrong: every line shows two or three cycles. The emulator charges each instruction a rough average cost, whatever it reads. When a cycle count matters, measure it on a real console.

## Try it

1. Close this page and draw the block diagram from memory. Put the three memories on it, mark the fast side and the slow side, then check.
2. Suppose you add a stop to the tour at `0xbf801080`, a register of the DMA controller, with `Width::Word`. How many cycles would a real console show?
3. The scratchpad is seven times faster than main RAM but holds 1 KB. Think of a loop you have written that reads the same small table over and over. Would the table fit?
4. Games play video from the disc. Follow one picture from the CD-ROM controller to the television. Which parts does it go through, and over which buses?

??? question "Answers to 2 and 4"

    **2.** Five, like the interrupt status. The DMA controller is inside the CPU chip, and [every register there answers in the same time](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#load-timing).

    **4.** It goes from the CD-ROM controller over the system bus into main RAM. The CPU does a first step of unpacking there. Then it goes over the RAM bus into the MDEC, which decompresses it, and back over the RAM bus into main RAM. Finally it goes over the GPU's bus to the GPU, which stores it in VRAM and shows it. Four DMA transfers, and main RAM is at one end of each.

The next chapter looks at the CPU itself: what your C++ turns into, and which habits from modern machines will hurt here.
