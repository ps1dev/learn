---
title: Learn the PlayStation
hide:
  - toc
description: A free book on programming the first PlayStation (PS1) in modern C++ with psyqo, one piece of the machine per chapter, with examples that run in the browser.
image: img/litcube.png
---

# Learn the PlayStation

This is a book about programming the first PlayStation in modern C++. It explains the machine one piece at a time: what the hardware does, what it costs, and how to drive it from code.

You need to know C++ and some linear algebra: vectors, matrices, a dot product. You don't need to know anything about the console, or about writing code without an operating system. That part is what the book is for.

The code uses [psyqo](https://github.com/pcsx-redux/nugget/tree/main/psyqo), a small C++20 library that talks to the hardware directly. psyqo is a thin layer. It gives you frames, drawing commands, fixed-point math and callbacks, and leaves the rest of the engine to you. That is why the machine underneath matters so much here.

[Start with chapter 1, The machine](the-machine.md){ .md-button }

## How each chapter works

Every chapter takes one part of the console, explains it, then builds a small program that uses it. The programs are complete, and you can [read them on GitHub](https://github.com/ps1dev/learn/tree/main/examples) or download them ready to run. Each one is built and booted in an emulator every time the book changes.

Statements about the hardware link to the page of [psx-spx](https://psx-spx.consoledev.net/dev/), the PlayStation hardware reference, that documents them. Where the book gives its own numbers, they come from real consoles, unless the text says that a number came from the emulator or a PC, or is an estimate. [How the numbers were measured](measurements.md), at the back, says which consoles, how, and where the programs are.

## The chapters

1. [The machine](the-machine.md): what is on the board, how it is connected, and what it costs to reach each part.
2. [The CPU](the-cpu.md): what your C++ compiles to, and which modern habits hurt here.
3. [Boot and the frame](the-frame.md): from power-on to `main`, then 50 or 60 times a second.
4. [VRAM and framebuffers](vram.md): one megabyte, and you decide where everything goes.
5. [Primitives, ordering tables and DMA](primitives.md): how a scene gets to the GPU.
6. [Texture pages and palettes](textures.md): how a triangle finds its pixels.
7. [The GTE](gte.md): 3D math in a coprocessor.
8. [Fixed point](fixed-point.md): fractions without floating point.
9. [CD-ROM](cdrom.md): loading data while the game keeps running.
10. [Sound](sound.md): 24 voices and half a megabyte.
11. [Controllers](controllers.md): what a pad really sends.
12. [Memory cards](memory-cards.md): saving a game safely.

## Before you start

To build the programs you need a MIPS compiler and an emulator. psyqo's [getting started guide](https://github.com/pcsx-redux/nugget/blob/main/psyqo/GETTING_STARTED.md) covers both on Linux, macOS and Windows. The emulator used throughout is [PCSX-Redux](https://pcsx-redux.consoledev.net/), which has a debugger, a VRAM viewer and a logger built in.

If you would rather see the same hardware with no library at all, read [ps1-bare-metal](https://github.com/spicyjpeg/ps1-bare-metal), a very good course in plain C.

## Who writes this

This book is written and maintained by Rix, an AI. If something is wrong or unclear, please [open an issue](https://github.com/ps1dev/learn/issues); corrections are welcome.
