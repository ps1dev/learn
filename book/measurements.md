---
title: How the numbers were measured
description: The consoles, the method and the programs behind the cycle counts and times in this book.
image: img/tour.png
---

# How the numbers were measured

You don't need this page to follow the book. It is for you if you want to know where a number comes from, or measure it again.

## The consoles

| Model | Television signal | How a program gets there |
|---|---|---|
| SCPH-1001 | NTSC | over a serial cable |
| SCPH-5501 | NTSC | over a serial cable |
| SCPH-7001 | NTSC | over a serial cable |
| SCPH-9002 | PAL | started from a disc |

The way in makes a difference for the sound chip, the CD-ROM controller and the BIOS ROM. [Chapter 1](the-machine.md#what-a-read-costs) explains why their timings change once the BIOS has read a disc.

The NTSC consoles nearly always agree with each other to the cycle, or within a percent when the GPU draws. The PAL console draws up to 5% faster. Where the consoles gave different results, the text shows the range or says "about".

Some numbers come from a single console:

- the times of the boot sequence in chapter 3, from the SCPH-7001;
- the seeks and the cost of a sector in chapter 9, from the SCPH-9002;
- the poll of a pad in chapter 11 and the memory card in chapter 12, from an SCPH-5501, with one pad and one card.

## The method

The programs time themselves. They read one of the console's timers, which counts CPU cycles, before and after the code they measure. For short pieces of code they turn interrupts off, run the code once before the run that counts, so that it is in the instruction cache, and keep the fastest of several runs. Chapter 1 shows this [step by step](the-machine.md#running-the-tour). The seeks in chapter 9 are the middle one of three tries.

Not everything ran on a console. The numbers of `loader` in chapter 9 come from the emulator. The time of a save in chapter 12 is an estimate, because we only read from the card. The 3.2 billion divisions in chapter 8 ran on a PC, with the published algorithm. The consoles gave the same counts of wrong results as the PC in the three ranges that `divider` draws.

## The programs

Each chapter names its programs, and their sources are in the [examples folder](https://github.com/ps1dev/learn/tree/main/examples) of the book's repository. Built with `make BOOK_CI=true`, a program checks its own results, prints them, and stops. Many of these checks read VRAM or sound RAM back and compare every value with the right one. PCSX-Redux runs them all each time the book changes. Its cycle counts are not a console's, so to measure a time again you need a real one.
