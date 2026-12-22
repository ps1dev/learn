---
title: Boot and the frame
description: What happens between power-on and main, what a picture is on a television, and how much time your program has for each one.
image: img/boot.png
---

<p class="book-chapter">Chapter 3</p>

# Boot and the frame

Here is a small experiment. A program does some pretend work for each picture it shows, and we can turn the amount up and down. On an NTSC console, one that shows about 60 pictures a second, a picture lasts 263 lines of the television's beam. We set the work, drawing included, to 242 lines. It fits, and the console shows 59.8 pictures a second.

Now we add 50 lines of work. The frame is a little more than 10% too long. How many pictures a second do we get?

You might expect about 10% fewer. The answer is 29.9, half of what we had. There is also a second answer, 53.2, and that one comes with a broken picture. By the end of this chapter you will be able to choose between them. First we need to know how your program got to run at all.

## From power-on to your program

When you switch the console on, the CPU starts reading instructions [at address `0xbfc00000`](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#exception-vectors-depending-on-bev-bit-in-sr-register). Chapter 1's map tells you what is there: the BIOS ROM, seen through the uncached copy of memory.

The [BIOS](https://psx-spx.consoledev.net/dev/ps1/kernelbios/overview/) does four things that matter to you.

1. It copies parts of itself into the first 64 KB of RAM. They stay there while your game runs, and offer functions that your program can call. This part is called the **kernel**.
2. It shows the Sony intro, and checks that the disc is a licensed one for the console's region.
3. It reads a small text file from the disc, called `SYSTEM.CNF`.
4. It loads the program named in that file, and jumps to it.

[`SYSTEM.CNF`](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromfileformats/executables/#systemcnf) looks like this:

```
BOOT = cdrom:\MYGAME.EXE;1
TCB = 4
EVENT = 10
STACK = 801FFF00
```

`BOOT` is the file to run. The `;1` is a version number that every file on such a disc has. The next two lines are the sizes of two tables that the BIOS keeps for its own functions. Our programs hardly use those functions, so the usual values will do. All the numbers are hexadecimal: `EVENT = 10` means 16. `STACK` is the address where the stack starts. The stack is the memory where functions keep their return addresses and the local variables that don't fit in registers.

### The PS-EXE file

A PlayStation program is a [PS-EXE](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromfileformats/executables/#psxexe-boot-executable-default-filename-when-systemcnf-doesnt-exist) file. It has a header of 2048 bytes, followed by code and data. The size isn't an accident: a disc is read in sectors, and [a sector of data](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#setmode-command-0ehmode-acknowledgestat) holds 2048 bytes. The header answers these questions:

| Offset | Question | Usual answer |
|---|---|---|
| `0x10` | At which address does the program start? | `0x80010000` |
| `0x18` | Where in RAM does it go? | `0x80010000` |
| `0x1c` | How many bytes are there to load? | a multiple of 2048 |
| `0x30` | Where does the stack start? (`STACK` wins if there is one) | near the end of RAM |

The BIOS copies the bytes to the address, sets the stack pointer, and jumps. It never has to look for a free place, because at that point everything after its own 64 KB is free.

<figure markdown="0">
--8<-- "loading.svg"
<figcaption>Loading a program. The file holds the code and the data. The rest of RAM is up to the program. Heights are not to scale.</figcaption>
</figure>

The drive delivers [150 sectors a second](https://psx-spx.consoledev.net/dev/ps1/cdr/cdromdrive/#cdrom-incoming-data-buffer-overrun-timings) at its double speed, 300 KB. So 1 MB of program takes at least 3.4 seconds to load. The largest of our examples so far is 40 KB, 20 sectors.

### Before main

The first instruction of your program isn't in `main`. It belongs to **crt0**, short for "C runtime, part zero": a few lines of assembly and a small C function, which the linker puts at `0x80010000`. They prepare what C++ takes for granted:

- They write zeros over the global variables that start at zero. Those aren't in the file, because storing thousands of zeros on a disc would be a waste of loading time.
- They run the constructors of your global objects, one by one.
- They call `main`.

That second step has a consequence. The constructor of a global object runs before psyqo has set anything up. Give your members their values there, and leave the GPU, the sound and the controllers for later.

## From main to the first frame

Every `main` in this book has the same single line, `return frames.run();` or its like. This is what the class behind it looks like, in the first of this chapter's three programs:

```cpp
--8<-- "examples/frames/frames.cpp:application"
```

`Application` is the whole program. A `Scene` is one of its states: a title screen, a menu, a level. You write the methods, and psyqo calls them:

| Method | When | What it is for |
|---|---|---|
| `Application::prepare` | once, with interrupts off | configuring the GPU |
| `Application::start` | once, with interrupts on | things that need interrupts |
| `Application::createScene` | when there is no scene | loading what the scenes share, pushing the first scene |
| `Scene::start` | each time the scene becomes the active one | setting up that scene |
| `Scene::frame` | again and again | the game |

The scenes are kept on a stack, and only the top one is active. To pause a game, you push a pause scene. When you pop it, the game underneath gets `start` again, with an argument that says it is being resumed.

`prepare` and `createScene` are almost the same in every example so far:

```cpp
--8<-- "examples/frames/frames.cpp:prepare"
```

The program `boot` writes down the time each of these calls happens. These are the CPU cycles between one call and the next, on an SCPH-7001:

| From | To | Cycles | What happens in between |
|---|---|---|---|
| first constructor | `main` | 7,856 | the other constructors |
| `main` | `prepare` | 629,208 | psyqo resets the sound chip, DMA and interrupts, and prints a greeting |
| `prepare` | `Application::start` | 271,584 | our `prepare` calls `gpu().initialize`, which also clears VRAM |
| `Application::start` | `createScene` | 1,560 | |
| `createScene` | `Scene::start` | 454,864 | our `createScene` unpacks the font and sends it to VRAM |
| `Scene::start` | first `frame` | 2,216 | |

The greeting is text for the developer. On this console it left over a serial cable. The three lines have about 100 characters, and printing one line of that length took 128,448 cycles. That is about a fifth of the second row.

All together it makes 1.37 million cycles, 40 milliseconds. You will never notice them. What you wait for when you start a game is the BIOS's intro and the disc.

## What a picture is



A television of the PlayStation's time has a tube with a beam that lights one spot of the screen. The beam runs from left to right and draws a line. It jumps back, moves down a little, and draws the next one. When it reaches the bottom, it goes back to the top and starts over. The console has to deliver the color of each spot at the moment the beam is there. So the GPU reads your picture out of VRAM line by line, all the time, at the speed of the television.

Two short breaks are part of this. After each line, while the beam jumps back, there is the **horizontal blank**. After the last line you can see, there is a longer one, the **vertical blank**, or **vblank**. The beam goes on counting lines during that time, but they show nothing.

<figure markdown="0">
--8<-- "picture.svg"
<figcaption>One picture, counted in lines, for the 240-line mode this book uses. The interrupt comes right after the last line of the picture, where the blank begins.</figcaption>
</figure>

### Why 50 or 60

There were two families of television signal. **NTSC** was used in Japan and the Americas, and **PAL** in most of Europe and in Australia. They draw their lines at almost the same speed. A PAL picture has [more lines](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#vertical-video-timings), so it takes longer, and there are fewer pictures per second.

You can count this yourself. Two of the console's timers are enough. Timer 1 [can count lines](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#vertical-timings), and psyqo sets it up that way. Timer 2 counts CPU cycles, as in chapter 1.

```cpp
--8<-- "examples/frames/frames.cpp:timers"
```

The loop in `readLines` is there because this counter follows the GPU's clock and not the CPU's. A read [at the wrong moment](https://psx-spx.consoledev.net/dev/ps1/system/timers/#dotclockhblank) can catch it while it changes.

Then `frames` counts the lines between two vblanks, and the cycles in 200 lines:

```cpp
--8<-- "examples/frames/frames.cpp:measure"
```

Here is what the consoles say. The three NTSC models we tried, SCPH-1001, 5501 and 7001, gave the same numbers. The PAL one is an SCPH-9002.

| | NTSC | PAL |
|---|---|---|
| Lines per picture | 263 | 314 |
| CPU cycles per line | 2152.5 | 2167.5 |
| CPU cycles per picture | 566,107 | 680,595 |
| Pictures per second | 59.82 | 49.76 |

So "50 Hz" and "60 Hz" are both rounded up a little.[^interlace] If you need a clock that is right after an hour, remember that they are off by 0.3% and 0.5%.

[^interlace]: The modes with 480 lines work with half pictures of two different lengths, and come out at [59.94 and 50.00 Hz](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#vertical-refresh-rates).

How does the program know where it is? `VideoMode::AUTO`, in `prepare`, looks at the [version text in the BIOS ROM](https://psx-spx.consoledev.net/dev/ps1/kernelbios/versions/#bootmenuintro-versions). It ends with a letter for the region, and `E` stands for Europe. psyqo then sets the GPU to PAL, and `getRefreshRate()` returns 50. In every other case it is NTSC and 60. You could also ask for one or the other by name, but the television may not show it, and [on at least one SCPH-1001](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#horizontal-timings) selecting PAL stops the vblanks too, so a program that waits for one waits forever. Leave it on `AUTO`.

## The clock of the game

The vblank is the best moment to change the picture. No part of the picture is being drawn then, so nobody can see the change happen.

That is why games keep two pictures in VRAM. The GPU shows one while you draw the other. In the vblank they trade places. This is **double buffering**, and chapter 4 shows where the two live. For now, one fact is enough: trading them is one write to a GPU register that says where in VRAM the shown picture starts. It costs next to nothing.

The vblank comes with an [interrupt](https://psx-spx.consoledev.net/dev/ps1/system/interrupts/#1f801070h-i_stat-interrupt-status-register-rstatus-wacknowledge), the first in the console's list. psyqo's handler for it does one thing: it adds 1 to a counter. Everything else happens in the main loop. Leaving out the setup you have already seen, `Application::run` is this:

```cpp
while (true) {
    frame();
    m_gpu.flip();
}
```

`frame` calls the `frame` method of the active scene. Then `flip()` does the following:

1. It waits until two things are true: the vblank counter has changed since the last flip, and the GPU has received all the drawing commands queued by the flip before. While it waits, it runs callbacks that are due, such as timers.
2. It makes the GPU show the picture you have finished, and directs new drawing to the other one.
3. It starts sending the drawing commands that your `frame` has queued, if you use that method. The examples up to here draw directly, and chapter 5 changes that.

If your `frame` is done early, `flip()` waits for the vblank, and your method runs once per picture. The console does the timekeeping for you.

Look at the first condition again, though. It asks whether a vblank **has happened** since the last flip. One that is long over counts too.

## The budget

The time from one vblank to the next is all you have. On an NTSC console that is 566,107 cycles, or 263 lines. Lines are a handy unit for this. They are easy to read from timer 1, one of them is about 0.4% of the picture, and you can think of the beam: a function that takes 20 lines keeps the CPU busy while the beam draws 20 lines.

The third program, `budget`, spends lines on purpose:

```cpp
--8<-- "examples/budget/budget.cpp:work"
```

Its `frame` method measures itself with the same counter:

```cpp
--8<-- "examples/budget/budget.cpp:frame"
```

`m_work` is the part you control with the directional pad. The rest, mostly the drawing of the text, adds between 40 and 55 lines on a console. `m_used` is the sum. The Cross button changes `m_wait`, which decides how the frame ends.

### Missing the vblank

The program starts with `m_wait` off. Press Cross once, so that the last line on the screen reads "wait for vblank". The function that `m_wait` turns on is short:

```cpp
--8<-- "examples/budget/budget.cpp:wait"
```

If no vblank has come since the frame began, the work was short enough, and `flip()` will do the waiting. If one has come, we were too late for it, and we wait for the next.

What should we expect? A picture can only change at a vblank. If the work takes a little more than one picture's time, the new frame has missed its vblank and has to stay in VRAM until the next. The old one is shown twice. So each frame lasts two pictures, and the rate is half.

<figure markdown="0">
--8<-- "over-budget.svg"
<figcaption>Four pictures of an NTSC television, with frames that take 243 lines and 343 lines. In the last row, all three flips come while the beam is drawing.</figcaption>
</figure>

Here is the measurement on an SCPH-5501. Work and frame are in lines. The prediction is 59.8 divided by the number of vblanks that the frame needs.

| Work | Frame | Predicted | Measured |
|---|---|---|---|
| 200 | 242 | 59.8 | 59.8 |
| 250 | 305 | 29.9 | 29.9 |
| 300 | 342 | 29.9 | 29.9 |
| 400 | 443 | 29.9 | 29.9 |
| 500 | 555 | 19.9 | 19.9 |
| 650 | 693 | 19.9 | 19.9 |

The SCPH-1001 and the SCPH-7001 gave the same rates.

There is nothing between 59.8 and 29.9. The rate falls in steps, and the first edge is at 263 lines. A frame of 305 lines and one of 443 look the same to the player, and the first spends 221 lines on waiting.

The same work on the PAL console:

| Work | Frame | Predicted | Measured |
|---|---|---|---|
| 200 | 242 | 49.8 | 49.8 |
| 250 | 292 | 49.8 | 49.8 |
| 300 | 348 | 24.9 | 24.9 |
| 400 | 442 | 24.9 | 24.9 |
| 500 | 542 | 24.9 | 24.9 |
| 650 | 692 | 16.6 | 16.6 |

A PAL picture is 314 lines, so the edge comes later. The work of 250 lines that was too long for NTSC fits here, and so does 500 lines in two vblanks. The steps are wider and lower.

This has two practical results. If a frame takes 443 lines, making it 100 lines faster changes nothing that anybody can see. If it takes 280, saving 30 lines doubles the rate. And a game that is sometimes above the edge and sometimes below jumps between the two rates, and players see the stutter. A steady 30 looks better than that. To hold it, wait until two vblanks have passed since the last flip, also when the work was done in one, and spend the second one on a richer scene.

### What flip() does by itself

Press Cross again, so that nothing but `flip()` ends the frame. Work that fits behaves as before. Work that doesn't gives this on the SCPH-5501, in pictures per second:

| Work | Frame | Waiting | `flip()` alone |
|---|---|---|---|
| 200 | 242 | 59.8 | 59.8 |
| 250 | 294 | 29.9 | 53.2 |
| 300 | 345 | 29.9 | 45.5 |
| 400 | 444 | 29.9 | 35.4 |
| 500 | 544 | 19.9 | 28.9 |
| 650 | 697 | 19.9 | 22.6 |

Now the rate falls smoothly: a frame of 345 lines takes 345 lines. The reason is in `flip()`'s condition, that a vblank has happened since the last flip. When the work is too long, that is already true when `flip()` looks, so it doesn't wait. It trades the pictures at once, wherever the beam is.

The GPU doesn't wait either. We checked this on all four consoles by moving the start of the shown picture while the beam was in the middle of the screen, and watching a [status bit](https://psx-spx.consoledev.net/dev/ps1/gpu/status-register/#0x1f801814-gp1-gpu-status-register-when-read) that tells odd rows of VRAM from even ones. The new start counted from the very next line.

So the beam draws the top of the screen from the old frame, and the rest from the new one. Where they meet, everything that moves is cut in two. This is called **tearing**:

<figure class="book-screen" markdown="0">
<img src="../img/tear.png" width="720" height="540" alt="The budget program on a television. The tall gray bar at the right is cut a little above the middle of the screen, and its lower part stands one bar's width further to the right than its upper part.">
<figcaption>A torn picture on a real console (SCPH-7001), with 300 lines of work and flip() alone. The gray bar is a plain rectangle. The part above the cut belongs to the old frame, the part below to the new one.</figcaption>
</figure>

Which one should you use? If you do nothing, you get the second behavior. It shows more frames, and in a scene with little sideways motion you may never notice the cut. The wait gives whole pictures, and pays for them with time. The function is five lines, so you can try both on your own game. Within the budget, both behave the same.

## Moving at the same speed everywhere

The program also moves two squares. The orange one gets 2 pixels in each call of `frame`. On an NTSC console at full rate, that is about 120 pixels a second. What does it do on a PAL console? There it is called 50 times a second, so it moves 100 pixels. The whole game is a sixth slower. And when a frame misses its vblank and waits for the next, the square loses half of its speed on any console.

The cure is to ask how much time has passed, and move by that much. The vblank counter is a clock that you already have. `getFrameCount()` returns its value at the last flip. The difference from the call before is `passed`, in the `frame` method above. It is 1 when all is well, and 2 after a missed vblank.

Then we want `120 * passed / rate` pixels. On PAL that is 2.4 for one vblank. If we rounded it to 2 each time, we would lose the 0.4 again and again, and be back at 100 pixels per second. So don't divide yet. Add up the part above the line, and keep it whole:

```cpp
--8<-- "examples/budget/budget.cpp:move"
```

`m_byTime` counts in units of a sixtieth of a pixel on NTSC, and a fiftieth on PAL. Only when we need a position on the screen do we divide:

```cpp
--8<-- "examples/budget/budget.cpp:distance"
```

On PAL, the square is now at pixel 2, 4, 7, 9 and 12 after five calls. The steps differ by one pixel, and the speed is right. Counting in small units is an idea you will see again in chapter 8.

We let both squares run for 12 calls, with 300 lines of work and waiting for the vblank, and turned the distances into speeds:

| Console | "2 pixels per call" | "120 pixels per second" |
|---|---|---|
| NTSC, 29.9 pictures a second | 60 px/s | 120 px/s |
| PAL, 24.9 pictures a second | 50 px/s | 120 px/s |

The by-call square runs at a different speed on each console, and slower still whenever the work grows and a vblank is missed. The by-time square keeps to 120 pixels a second through all of it.

Two warnings about `passed`:

- **Limit it.** If you load something for three seconds inside a frame, the next `passed` is 180, and everything jumps by three seconds of motion, perhaps through a wall. Cut it off at 4 or so.
- **A larger step isn't the same as two small ones** for motion that bends, such as a jump with gravity. If it has to be the same, call your update function `passed` times, with a fixed step in each. That costs time again, so it only helps if the drawing is what makes your frames long.

PAL has one more difference that you can see. Its television has room for [about 288 lines](https://psx-spx.consoledev.net/dev/ps1/gpu/display-control-commands-gp1/#gp107h-vertical-display-range-on-screen), so a 240-line picture leaves 48 of them black, above and below. If you have played the PAL version of an NTSC game, you may remember both: the bars, and everything moving a sixth slower.

## Running it

<figure class="book-screen" markdown="0">
<img src="../img/boot.png" width="720" height="540" alt="The boot program on a television: the addresses of _start and main, and the list of calls from the first constructor to the second frame, with the cycles between them.">
<figcaption>The boot program on a real console (SCPH-7001). The numbers change a little from run to run, so they aren't exactly those of the table.</figcaption>
</figure>

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/frames.ps-exe">Run frames</a>
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/boot.ps-exe">Run boot</a>
<a class="md-button" data-pad target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/budget.ps-exe">Run budget</a>
</p>

Download [frames](/play/frames.ps-exe), [boot](/play/boot.ps-exe) and [budget](/play/budget.ps-exe), or build them from [their](https://github.com/ps1dev/learn/tree/main/examples/frames) [three](https://github.com/ps1dev/learn/tree/main/examples/boot) [sources](https://github.com/ps1dev/learn/tree/main/examples/budget). In `budget`, hold Up until the horizontal gauge passes its first mark, which is one picture's time, and then press Cross a few times. Watch the tall gray bar and the two squares. An emulator shows the steps too, so you can explore this one without a console. Its cycle counts are still approximate, and it may not show the tear.

## Try it

1. In `budget`, with the wait on, we set the work to 450 lines. How many pictures a second does an NTSC console show, and how many a PAL one?
2. Add `uint8_t buffer[100000];` as a global variable to `frames`, and use it somewhere. How much larger does the `.ps-exe` get? What if you write `= {1}` after it?
3. A door in your game takes 90 calls of `frame` to open. How long is that on each kind of console, if no vblank is missed? Rewrite it so that it takes 1.5 seconds on both.
4. With the wait on, what is the largest work that still gives 59.8 pictures a second on an NTSC console? Work it out before you try.

??? question "Answers"

    **1.** The drawing adds 40 to 55 lines, so the frame takes 490 to 505. Two vblanks are 526 lines on NTSC and 628 on PAL, and it fits both: 29.9 and 24.9.

    **2.** Not at all. crt0 fills the buffer with zeros, so the file doesn't contain it. With `= {1}`, one byte isn't zero, and the whole array has to be in the file. Ours went from 26,624 bytes to 126,976. That is 49 more sectors, about a third of a second of loading.

    **3.** 90 calls take 1.5 seconds on NTSC and 1.8 on PAL. Add up `passed`, and the door is open when the sum reaches `rate * 3 / 2`: 90 on NTSC, 75 on PAL.

    **4.** The budget is 263 lines, and the rest of the frame takes 40 to 55, so the edge is somewhere between 208 and 223. We tried it in small steps on an SCPH-1001. With 212 lines of work the frame took 254 lines and the rate was 59.8. With 214 it took 263, missed the vblank, and the rate fell to 29.9.

You know now when a picture has to be ready. The next chapter is about where it is kept: how VRAM is laid out, and where to put the two pictures that trade places.
