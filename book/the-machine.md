---
title: The machine
description: What is inside a PlayStation, how the parts are connected, and what it costs the CPU to reach each of them.
---

<p class="book-chapter">Chapter 1</p>

# The machine

A PlayStation has one processor. It runs one program, yours, at just under 34 million cycles per second.[^clock] There is no operating system scheduling anything behind your back, no second core, and no graphics driver. Everything else on the board is a device, and nothing happens on any device until your program asks for it.

That makes the machine small enough to know completely. This chapter is the map. We will look at what is on the board, how the parts are wired together, and how long it takes to reach each of them. The last part matters most: nearly every design decision in a PlayStation game comes from it.

[^clock]: 33.8688 MHz, which is 768 times the 44100 Hz sample rate of an audio CD. See [Video Clock](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#video-clock).

## What is on the board

<figure markdown="0">
--8<-- "machine.svg"
<figcaption>The console, as your program sees it. Green parts sit on wide, fast buses. Orange parts share one narrow, slow bus.</figcaption>
</figure>

Start in the middle. The chip Sony labels "CPU" holds [much more than a processor](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/). Next to the core are:

- the **GTE**, which does the matrix and vector math for 3D;
- the **MDEC**, which decompresses video;
- the **DMA controller**, which copies data between memory and devices without the core's help;
- the **timers**, the **interrupt controller**, and the **serial ports** that talk to the controllers and memory cards.

Outside that chip there are three big parts. The **GPU** draws and produces the video signal. The **SPU** plays sound. The **CD-ROM** controller runs the drive. The **BIOS ROM** holds the code that runs at power-on.

Now look at the memory. There are three separate ones:

| Memory | Size | Belongs to |
|---|---|---|
| Main RAM | 2 MB | the CPU |
| VRAM | 1 MB | the GPU |
| Sound RAM | 512 KB | the SPU |

Your code and your variables live in main RAM. The CPU [cannot address the other two](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#additional-memory-not-mapped-to-the-cpu-bus). No pointer leads to a pixel. To put a texture in VRAM you send it to the GPU, and to put a sample in sound RAM you send it to the SPU.

## Everything is an address

So how does a program talk to a device? By reading and writing memory addresses that aren't memory.

Each device has a few **registers**: small slots with fixed addresses. A load from such an address asks the device a question. A store to it gives the device an order. The GPU, for example, has [only two](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gpu-io-ports-0x1f801810-0x1f801814), and everything ever drawn on a PlayStation went through them.

The [memory map](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#memory-map) is short:

| Address | What answers |
|---|---|
| `0x00000000` | Main RAM. The first 64 KB belong to the BIOS. |
| `0x1f000000` | Expansion port |
| `0x1f800000` | Scratchpad, 1 KB of very fast memory inside the CPU chip |
| `0x1f801000` | Device registers |
| `0x1fc00000` | BIOS ROM |

Main RAM and the BIOS ROM also appear a second and a third time, at `0x80000000` and at `0xa0000000` above these addresses. It is the same memory. Code that runs through the first two goes through the instruction cache, and through the third it doesn't. Your program will normally run at `0x80010000`, which is main RAM, just past the BIOS's 64 KB. Device registers appear at the third place too, so the address `0x1f801814` and the address `0xbf801814` reach the same GPU register.

In C++, a register is a `volatile` reference to a fixed address. `volatile` tells the compiler that every read and every write must really happen, in order:

```cpp
--8<-- "examples/tour/tour.cpp:timer"
```

That is one of the three hardware timers. Reading `s_timerCount` twice gives two different numbers, because the timer counts by itself. psyqo wraps the registers you need most often in the `psyqo::Hardware` namespace. Underneath, they are the same kind of reference.

## What a read costs

Here is a question you can answer with that timer: how long does it take to read one value from each part of the machine?

The program for this chapter does it. First, a list of places to visit:

```cpp
--8<-- "examples/tour/tour.cpp:stops"
```

Then it reads the timer, does 32 loads in a row, and reads the timer again:

```cpp
--8<-- "examples/tour/tour.cpp:measure"
```

`.rept 32` makes the assembler write the load 32 times, so there is no loop to pay for. The `None` case does no load at all. It measures what reading the timer costs by itself, and we subtract that later.

<figure markdown="0">
--8<-- "read-costs.svg"
<figcaption>CPU cycles for one read, measured with this program on four consoles. Dashed: the cost after the BIOS has read a disc.</figcaption>
</figure>

Read the chart slowly, because it is the most useful picture in this chapter.

**The scratchpad costs one cycle.** It is inside the CPU chip and nothing is faster, but there is only 1 KB of it.

**Main RAM costs seven.** That surprises people who come from modern machines, where a data cache hides most of the cost of memory. This CPU has a cache for instructions and [none for data](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#load-timing). The CPU stops at every load until RAM answers.

**Registers inside the CPU chip, and the GPU, cost five.** Asking the GPU a question is cheaper than reading a variable.

**Everything in orange is slow.** The SPU, the CD-ROM controller and the BIOS ROM share the [system bus](https://psx-spx.consoledev.net/dev/ps1/pinouts/cpu-pinouts/), which is 16 bits wide and [stretched to suit each chip](https://psx-spx.consoledev.net/dev/ps1/system/memorycontrol/). The ROM is worse still, because it gives out 8 bits at a time: one 32-bit read takes four trips.

Why do the orange parts have two numbers each? The program ran on four consoles. Three of them (SCPH-1001, 5501 and 7001) received it over a serial cable, and agreed to the cycle. The fourth (SCPH-9002) started from a disc. It matched the others on the green parts and was slower on the orange ones. The BIOS [changes the bus timings when it reads a disc](https://psx-spx.consoledev.net/dev/ps1/system/memorycontrol/#1f801020h-com_delay-common_delay-00031125h-or-0000132ch-or-00001325h) and doesn't put them back. Your game will start from a disc too, so expect the larger numbers.

So the board has two sides. The fast side is main RAM and the GPU, each on its own 32-bit bus. The slow side is everything on the system bus. That split is worth memorizing. Pictures and geometry can flow every frame. Sound and disc data trickle, and you plan around them.

## Moving data without the CPU

A television in the Americas or Japan shows about 60 pictures a second, which gives your program [about 566,000 cycles](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#horizontal-timings) for each one. European televisions show 50, with more time for each. Now try to spend them.

A full 320 by 240 picture at 16 bits per pixel is 38,400 words of 32 bits. Suppose the CPU copies it from main RAM to the GPU. Reading alone takes 7 cycles per word, 268,800 cycles in all. That is almost half of the frame.

The DMA controller exists for this job. You give it an address, a length and a direction, and it does the copy by itself, at [about one cycle per word](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates). The same picture takes some 41,000 cycles, if the GPU can keep up. DMA is faster than the CPU here because it reads RAM in long runs, while the CPU has to ask for each word from scratch.

It isn't free. While a transfer is using the bus, the CPU [can only go on as long as it stays inside its own chip](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#cpu-operation-during-dma): code already in the instruction cache, the scratchpad, the GTE. The first load from main RAM makes it wait for the bus.

This shapes how PlayStation programs are written. The CPU prepares a batch of work in main RAM, starts a DMA transfer, and gets on with the next batch. You will do this for drawing commands in chapter 5, for textures in chapter 6, for the disc in chapter 9 and for sound in chapter 10.

## Knowing when something is done

One processor, one program, and several devices working at once. How do you find out that a transfer has finished, or that a sector has arrived from the disc?

You can ask again and again, by reading a status register in a loop. That is called **polling**. The CPU can do nothing else in the meantime. Or the device can tell you. An **interrupt** is a signal that makes the CPU stop where it is, run a short piece of code called a handler, and go back as if nothing had happened. There are [eleven sources](https://psx-spx.consoledev.net/dev/ps1/system/interrupts/), and the most important is the one the GPU sends each time a picture has been shown: the **vertical blank**.

psyqo installs the handlers and turns them into something easier: a `frame` method called once per picture, and callbacks for the rest. They run on the same CPU as everything else, so a slow one still delays your game. There are no threads here, only turns.

## Running the tour

The rest of the program sets up the screen and shows the results. This is the whole of its frame code:

```cpp
--8<-- "examples/tour/tour.cpp:frame"
```

Two details are worth stopping for. `fastEnterCriticalSection` turns interrupts off, because a handler running in the middle of a measurement would be counted in it. And each measurement runs twice, with the first result thrown away. The first time through, the CPU has to fetch the code itself from main RAM, and we want to time the loads alone.

<figure class="book-screen" markdown="0">
<img src="../img/tour.png" width="720" height="540" alt="The tour program on a television: a list of seven names with their cost in cycles, from 1 for the scratchpad to 27 for the BIOS ROM.">
<figcaption>The program on a real console (SCPH-7001), started over a serial cable.</figcaption>
</figure>

You can [download the program](/play/tour.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/tour) with `make`. In PCSX-Redux, use *File, Load binary*. The numbers there will be wrong: every line shows two or three cycles. The emulator does the same work as the console, but it charges each instruction a rough average cost. When a cycle count matters, measure it on a real console.

## Try it

1. Close this page and draw the block diagram from memory. Put the three memories on it, mark the fast side and the slow side, then check.
2. Add a stop to the tour at `0x1f801080`, a register of the DMA controller. Before running it, decide which other stop it should match.
3. The scratchpad is seven times faster than main RAM but holds 1 KB. Think of a loop you have written that reads the same small table over and over. How large is the table?
4. The drawing in this chapter puts the MDEC inside the CPU chip. If a video frame goes from the disc to the screen, which parts does it pass through, and which buses?

??? question "Answers to 2 and 4"

    **2.** It should match the interrupt status: both registers are inside the CPU chip, and every register there answers in the same time.

    **4.** From the CD-ROM controller over the system bus to main RAM, from main RAM to the MDEC and back to main RAM inside the CPU chip, then over the GPU's bus to VRAM. Each of those four steps is a DMA transfer.

The next chapter looks at the CPU itself: what your C++ turns into, and which habits from modern machines will hurt here.
