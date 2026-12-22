---
title: The GTE
description: The PlayStation's 3D math unit, from one vertex worked out by hand to a lit, sorted, spinning cube.
---

<p class="book-chapter">Chapter 7</p>

# The GTE

To draw a cube, you have to find out where its corners land on the screen. For each corner that is a rotation, a translation and a division. You know this math already, so here it is in C++:

```cpp
--8<-- "examples/gtetime/gtetime.cpp:cpp"
```

On a real console this takes 277 cycles per corner, or 831 per triangle. A thousand triangles would need 831,000 cycles, and chapter 1 gave us 566,000 for a whole NTSC frame. Nothing is drawn yet, and there is no light.

The **GTE**, the geometry transformation engine, does the same three corners in 23 cycles. This chapter is about how to ask it.

## A second set of registers

The GTE sits inside the CPU chip, but it has [no address](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-operation). You can't reach it with a pointer, as you would reach the GPU. It is a **coprocessor**: a unit with its own registers and its own instructions. Those instructions sit in your program among the others, and the CPU passes them on.

There are 64 registers. Half of them, the [control registers](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-control-register-summary-cop2r32-63), hold what stays the same for many vertices, such as a matrix. The other half, the [data registers](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-data-register-summary-cop2r0-31), hold what changes: the vertices going in and the results coming out.

Using it always takes three steps. You write registers, you issue a **command**, and you read registers. A command is one CPU instruction, and there are 22 of them. Our cube needs five.

Here is the math from the C++ above, with the register that holds each part:

| Math | Registers | Format |
|---|---|---|
| Rotation matrix | `R11` to `R33` | 16 bits, 4096 means one |
| Translation | `TRX`, `TRY`, `TRZ` | 32 bits, whole units |
| Up to three vertices | `VXY0`, `VZ0` to `VXY2`, `VZ2` | 16 bits per coordinate, whole units |
| Distance from eye to screen | `H` | 16 bits, whole pixels |
| Center of the screen | `OFX`, `OFY` | 32 bits, 65536 means one pixel |

"4096 means one" is how a machine without floats writes fractions. The matrix entry 0.5 is stored as 2048. After multiplying by it, the GTE divides by 4096, with a shift right by 12 bits, and the result is back in whole units. Chapter 8 explains how to choose such formats. For now, remember that a rotation matrix is an ordinary one with every entry multiplied by 4096.

A "unit" is whatever you decide. Our cube has corners at 60 units from its center along each axis.

## One vertex, by hand

The command for a single vertex is **RTPS**, for rotate, translate, perspective, single. The first two steps are the matrix and the translation. They give the position of the vertex as seen from the eye: `x` to the right, `y` down, and `z` away from you.

The third step makes distant things small.

<figure markdown="0">
--8<-- "projection.svg"
<figcaption>Seen from the side. The line from the eye to the vertex crosses the screen at x · H / z, because the two triangles have the same shape.</figcaption>
</figure>

This is the [whole command](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#cop2-0180001h-15-cycles-rtps-perspective-transformation-single), without its limits, which we will come to:

```
x  = TRX + (R11 * VX0 + R12 * VY0 + R13 * VZ0) / 4096
y  = TRY + (R21 * VX0 + R22 * VY0 + R23 * VZ0) / 4096
z  = TRZ + (R31 * VX0 + R32 * VY0 + R33 * VZ0) / 4096

sx = (OFX + x * (H * 65536 / z)) / 65536
sy = (OFY + y * (H * 65536 / z)) / 65536
```

There is one division, `H / z`, and it is used twice.

Take a real corner through it. The vertex is (60, -60, -60), the upper right corner of the cube's front. We turn the cube by 30 degrees around its vertical axis, and place it 400 units away. The cosine of 30 degrees is 0.866, stored as 3547. The sine is 0.5, stored as 2048. `H` is 256, and the center of the screen is (160, 120).

```
x  =   0 + (3547 * 60 - 2048 * -60) / 4096  =  81.96   ->  81
y  =   0 + (4096 * -60) / 4096              = -60
z  = 400 + (2048 * 60 + 3547 * -60) / 4096  = 378.04   -> 378

sx = 160 + 81 * 256 / 378                   = 214.86   -> 214
sy = 120 - 60 * 256 / 378                   =  79.37   ->  79
```

Everything rounds down, because a shift to the right does. The vertex should land on pixel (214, 79), at depth 378.

Now ask the GTE. In psyqo, it looks like this:

```cpp
--8<-- "examples/litcube/litcube.cpp:rtps"
```

It answers (214, 79) and 378, on all four of our consoles. The example's test compares these numbers with what the GTE returns, and does the same for the other results we will work out by hand in the coming sections.

The results are in `SXY2` and `SZ3`. `SXY2` holds both screen coordinates in one word, `x` in the low half and `y` in the high half. That is exactly the word [a triangle packet needs](https://psx-spx.consoledev.net/dev/ps1/gpu/render-polygon-commands/) from chapter 5, so it can go to memory as it is. The names end in 2 and 3 because these registers are the last places of two queues.

One warning about the division. The GTE computes `H / z` with [a fast approximation](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-division-inaccuracy) from a small table. It is close enough that our C++, which divides exactly, got the same pixel for all 96 corners we tried, but it isn't guaranteed to. Chapter 8 looks at the error.

## Three vertices at once

The PlayStation draws triangles, so there is a command that does three vertices: **RTPT**, with T for triple. It reads `V0`, `V1` and `V2`, and takes 23 cycles, where three RTPS would take 45.

Its three results have to go somewhere. Each new result enters its queue at one end and pushes the older ones along. Such a queue is called a **FIFO**, for first in, first out. [There are two here](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#screen-xyz-coordinate-fifos): one for screen coordinates with three places, and one for depths with four.

<figure markdown="0">
--8<-- "gte-fifo.svg"
<figcaption>Both queues after each RTPS. An RTPT does the first three steps in one command. Faded places hold values from before.</figcaption>
</figure>

After an RTPT, the screen coordinates of the triangle are in `SXY0`, `SXY1` and `SXY2`, in the order you gave the vertices. The depths are in `SZ1`, `SZ2` and `SZ3`. This is the reason why the depth of a single vertex was in `SZ3`.

The fourth depth is there for shapes with four corners. Do three with an RTPT, then the last with an RTPS. All four depths are still in the queue, but the first screen coordinate has fallen out of it. You have to store that one before the RTPS.

## Facing away

A cube has six sides, and you never see more than three. Drawing the others would cost the GPU time for pixels that end up covered.

There is a cheap way to tell. List the three corners of each triangle clockwise, as seen from outside the cube. When the triangle turns its back to you, you see the same three corners from the other side, and they run counterclockwise. The sign of the triangle's area tells the two apart.

**NCLIP** computes that from the [three screen coordinates in the queue](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#cop2-1400006h-8-cycles-nclip-normal-clipping):

```
MAC0 = SX0 * SY1 + SX1 * SY2 + SX2 * SY0
     - SX0 * SY2 - SX1 * SY0 - SX2 * SY1
```

`MAC0` is a 32-bit result register. The value is twice the area of the triangle in pixels, and with `y` pointing down it is positive when the corners run clockwise. For the first triangle of our cube, turned as before, the corners land on (142, 71), (214, 79) and (142, 168). That gives 6984. It is positive, so we draw it. If the result is zero or negative, we go on to the next triangle.

The vertices are ready in the right registers, so this test costs 8 cycles and no loading.

## How far away

Chapter 5 sorted primitives with an ordering table: an array of buckets, drawn from the farthest to the nearest. Now we need a bucket number for each triangle. The usual choice is the average depth of its corners.

**AVSZ3** computes it from [the last three depths](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#cop2-158002dh-5-cycles-avsz3-average-of-three-z-values-for-triangles):

```
OTZ = ZSF3 * (SZ1 + SZ2 + SZ3) / 4096
```

`ZSF3` is a scale that you set once. With 4096 / 3 you would get the plain average. Our table has 256 buckets, and our scene fits between depth 0 and 1023, so we want a quarter of the average. That makes 4096 / 3 / 4, or 341.

```cpp
--8<-- "examples/litcube/litcube.cpp:setup"
```

For the same triangle, the depths are 318, 378 and 318. The average is 338, a quarter of it is 84.5, and `OTZ` holds 84.

AVSZ4 does the same with all four depths and `ZSF4`. An average is a rough answer, and two triangles in the same bucket aren't sorted at all.

## Light

So far each side of the cube would have one flat color, and a turning cube would look like a paper cutout. Light makes the sides differ.

The simplest rule for a lit surface is this: it is brightest when it faces the light, and gets darker as it turns away. To say where a surface faces, give it a **normal**, a vector of length one that points straight out of it. Give the light a direction too, a vector of length one that points towards it. The dot product of the two is 1 when they agree, and 0 when the light only grazes the surface. A negative one means the light is behind.

**NCCS** does this for up to three lights, with colors, [in three steps](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-color-calculation-commands):

1. Multiply the normal, taken from `V0`, by the **light matrix**. Each row is the direction of one light, so the result is three dot products: how strongly each light hits the surface. Negative ones become 0.
2. Multiply those three strengths by the **color matrix**, and add the **background color**. Each column is the color of one light. The result is how much red, green and blue light arrives. The background color is what arrives when no light hits at all, so that the dark sides aren't black.
3. Multiply by the color of the surface itself, from the register `RGBC`.

Our scene has two lights:

```cpp
--8<-- "examples/litcube/litcube.cpp:lights"
```

`_fp` turns a constant into psyqo's fixed-point type while compiling, so `0.8_fp` is stored as 3277, which is 0.8 times 4096. The color matrix and the background color have to be set only once:

```cpp
--8<-- "examples/litcube/litcube.cpp:lightSetup"
```

Work one out. The normal of the front is (0, 0, -1), stored as -4096: it points at you. The cube isn't turned this time. Its color is (230, 120, 60).

| Step | Red | Green | Blue |
|---|---|---|---|
| First light, strength 0.8 | 0.75 · 0.8 | 0.6875 · 0.8 | 0.5625 · 0.8 |
| Second light, strength 0.6 | 0.0625 · 0.6 | 0.125 · 0.6 | 0.3125 · 0.6 |
| Background | 0.125 | 0.125 | 0.15625 |
| Sum | 0.7625 | 0.75 | 0.79375 |
| Times the surface color | 175.4 | 90 | 47.6 |

NCCS returns (175, 90, 47).

The result goes into a third queue, `RGB0` to `RGB2`, and enters at `RGB2`. There is a triple version here too, NCCT. It lights three normals, one per corner, for triangles whose color changes smoothly from corner to corner. A flat side needs one normal and one NCCS.

### Whose directions?

There is a trap. The cube turns, so its normals turn with it, but NCCS reads them straight from the model, unturned. The light directions are in the world. A dot product between the two means nothing.

You could rotate each normal first. It is cheaper to turn the lights the other way. If `L` is the light matrix, `R` the rotation and `n` a normal, then `L · (R · n)` equals `(L · R) · n`. So we multiply the two matrices once per object and give the GTE the product. Then every normal can be used as it is.

This has to be done again whenever the object turns. If you forget it, the light seems to be glued to the cube, and each side keeps its color as it spins.

## A cube

Every triangle goes through the same four commands. First, the shape:

```cpp
--8<-- "examples/litcube/litcube.cpp:model"
```

A `Point` is laid out as the GTE wants it, `x` and `y` in one word and `z` in the next, so each vertex is two loads. Each side is two triangles, both clockwise.

```cpp
--8<-- "examples/litcube/litcube.cpp:load"
```

And this draws a cube:

```cpp
--8<-- "examples/litcube/litcube.cpp:draw"
```

Look at the order. RTPT leaves the coordinates where NCLIP reads them, and the depths where AVSZ3 reads them. The normal overwrites `V0`, which nobody needs any more. The coordinates wait in their queue until the packet is written. We load three vertices and one normal, and nothing has to be loaded twice.

NCCS comes after NCLIP, so that no light is computed for a triangle we won't draw.

The frame builds a rotation, sets the position, and calls it. We draw two cubes, one circling the other, so that there is something to sort:

```cpp
--8<-- "examples/litcube/litcube.cpp:place"
```

`multiplyMatrix33(a, b, &out)` in psyqo gives the matrix that applies `a` first and `b` second. That is why the rotation comes first in `drawCube`, too.

<figure class="book-screen" markdown="0">
<img src="../img/litcube.png" width="720" height="540" alt="Two lit cubes on a television, a large orange one and a small blue one. A white square marks one corner. Text shows that corner before and after the transform.">
<figcaption>The program on a real console (SCPH-7001). The white square marks the corner whose numbers are shown above.</figcaption>
</figure>

The top line is the corner as the model has it, and it never changes. The line below is what RTPS makes of it. Watch the third number, the depth: it grows as the marked corner turns away from you. The square is always drawn on top, so you can follow it around the back.

[Download the program](/play/litcube.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/litcube).

## When numbers don't fit

The results go into registers of 16 bits or fewer, and sometimes they don't fit. The GTE then stores the nearest value that does. This is called **saturation**. A screen coordinate, for example, [stays between -1024 and 1023](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-saturation), and a depth between 0 and 65535.

Saturating is better than wrapping around, but the result is still wrong. The case you will meet is a vertex behind the eye. Put one at `x` = 100 and depth -200, with `H` at 256:

- The depth can't be negative, so `SZ` becomes 0.
- `H / 0` has no answer. The GTE uses the largest scale it has, a little under 2.
- `sx` becomes 160 + 100 · 2, which ends up as 359.

That is a valid coordinate, near the right edge of the picture. Nothing about it says that the vertex is behind you.

So each command also fills a register called `FLAG`, with [one bit for each thing that can go wrong](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#cop2r63-cnt31-flag-returns-any-calculation-errors). Here, bit 18 says that a depth was saturated, and bit 17 that the division overflowed. Bit 31 is set when any of the serious ones are. It is the sign bit, so one comparison is enough:

```cpp
if (int32_t(GTE::readRaw<Register::FLAG>()) < 0) continue;
```

One `FLAG` covers all three vertices of an RTPT. The next command clears it, so read it before NCLIP.

The division overflows earlier than you might expect. The scale has to stay under 2, so [`z` must be more than half of `H`](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#cop2-0280030h-23-cycles-rtpt-perspective-transformation-triple). With `H` at 256, anything nearer than 128 units is lost. Our example skips such triangles, so a wall would vanish as you walk up to it. One cure is to cut large polygons into smaller ones near the camera, so that less disappears at once.

## Safe and Unsafe

Every psyqo function that writes a GTE register comes in two versions. To see why, we move a vertex from depth 400 to depth 800, and transform it right away:

```cpp
--8<-- "examples/gtetime/gtetime.cpp:soon"
```

`ctc2` is the instruction that writes a control register, and `nop` does nothing for one cycle. On all four consoles:

| Instructions in between | Depth used |
|---|---|
| 0 | 400 |
| 1 | 400 |
| 2 | 800 |

A write to a GTE register [takes two cycles to arrive](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-load-delay-slots). A command that comes too early uses the old value, and nothing tells you. The GTE doesn't read all its inputs at once, so some registers may be written later than others. psx-spx has a table of which ones.

psyqo's `Safe` adds two `nop` after the write, which is enough for every command. `Unsafe` adds nothing. The compiler knows nothing about this delay, so the choice is yours. The habit to take is the one in `loadTriangle`: `Unsafe` for each write but the last, and `Safe` for the last one before a command. The writes that follow give the earlier ones their time.

Reading is simpler. If a command is still running when you ask for its result, the CPU [waits for it](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-load-delay-slots). The value then reaches the CPU's register one instruction late, like a load in chapter 2, and `readRaw` takes care of that.

### How psyqo names things

Two headers cover the whole GTE:

- `gte-registers.hh` has the registers, as `Register::VXY0` and so on. `write` takes a value, or a pointer to load from. `read` stores to memory, and `readRaw` returns the value. A `PseudoRegister`, such as `Rotation`, `Light` or `V0`, is a group of registers that you write with one matrix or vector.
- `gte-kernels.hh` has the commands, under their usual names in lower case: `Kernels::rtpt()`, `Kernels::nccs()`. Each is one instruction. They take no arguments and return nothing, because everything goes through the registers.

One more rule. An interrupt handler can arrive between your RTPT and your NCLIP. [The kernel doesn't save the GTE's registers](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-load-delay-slots) when that happens, so don't use the GTE in a handler.

## What it costs

Each command takes [a fixed number of cycles](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-opcode-summary). The second example of this chapter, `gtetime`, issues each command and reads a result immediately after:

| Command | What it does | Cycles | With the read |
|---|---|---|---|
| RTPS | Transform one vertex | 15 | 17 |
| RTPT | Transform three | 23 | 25 |
| NCLIP | Which way it faces | 8 | 10 |
| AVSZ3 | Average depth | 5 | 7 |
| NCCS | Light one normal | 17 | 19 |
| NCCT | Light three | 39 | 41 |

The last column is measured, on four consoles, and rounded. It is always two more. A drawn triangle needs an RTPT, an NCLIP, an AVSZ3 and an NCCS, 53 cycles of work for the GTE.

### Using the wait

While the GTE works, the CPU is free to go on. It stops only when it needs the GTE again. So what happens if we put other instructions between an RTPT and the read?

| Instructions in between | Cycles for all of it |
|---|---|
| 0 | 25 |
| 10 | 25 |
| 20 | 25 |
| 22 | 24 |
| 24 | 26 |
| 30 | 32 |

Up to 22 instructions are free. At exactly 22 the read arrives when the result is ready and doesn't have to wait at all, which saves one more cycle.

What could you do in that time? Load the next triangle. The GTE [copies its inputs](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/gtepipelinetimings/#the-gte-snapshots-its-inputs-early) in the first few cycles of a command, and after that you may overwrite them. For RTPT, `VXY1` is the last vertex register to be read, and [three instructions are enough](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/gtepipelinetimings/#perspective-transforms) before writing it.

So here are two versions of the loop. The first loads, transforms and stores:

```cpp
--8<-- "examples/gtetime/gtetime.cpp:gte"
```

The second always works on two triangles, one in the GTE and one being loaded:

```cpp
--8<-- "examples/gtetime/gtetime.cpp:overlap"
```

`load` writes `V0` first, which takes four instructions, and only then `VXY1`. That keeps us out of trouble: both loops gave the same 96 corners as the C++, on all four consoles.

<figure markdown="0">
--8<-- "gte-overlap.svg"
<figcaption>One triangle in each version of the loop. In the second, the GTE works while the CPU waits for RAM.</figcaption>
</figure>

We can predict these from chapter 2. One turn is 21 instructions, and six of them load from main RAM, waiting 6 cycles each. That makes 57. The first version also waits 23 cycles for the RTPT, so 80. In the second, loading takes longer than the RTPT, so there is nothing left to wait for.

| Three corners, from main RAM | Predicted | Measured |
|---|---|---|
| Plain C++ | under 909 | 831 |
| Plain C++, everything in the scratchpad | | 534 |
| GTE | 80 | 82 |
| GTE, overlapped | 57 | 58 |

For the C++, the count per corner is 78 instructions, 18 loads that wait 6 cycles, 11 multiplications that wait 6 or 9, and a division that waits 36. That is 303, or 909 for three. As in chapter 2, the simple count is an upper limit, because some of the waiting overlaps.

The RTPT itself is 36 times faster than the C++. With loads and stores included, the GTE is 10 times faster, and 14 times with the overlap. In that last version the GTE is idle more than half of the time. The math has become so cheap that reading the vertices from RAM costs more.

As with the other examples, [run gtetime](/play/gtetime.ps-exe) on a console if you can. An emulator's cycle counts will differ. [Its source](https://github.com/ps1dev/learn/tree/main/examples/gtetime) is next to the cube's.

## Try it

1. Work out by hand where RTPS puts the corner (60, 60, -60), with the matrix, position and `H` of our worked example. How much of the earlier work can you reuse?
2. Remove the NCLIP test from `drawCube`. Predict what happens to the picture and to the number of triangles, then try it.
3. The two triangles of a side share two corners, and we transform those twice. How would you do a whole side with one RTPT and one RTPS? Which registers hold what at the end?
4. Bring the large cube closer by lowering `TRZ`. At which value does the first triangle disappear, in the worst position of the cube?

??? question "Answers"

    **1.** Only `y` changes, and the matrix leaves `y` alone. So `sx` is still 214 and the depth is still 378. `sy` is 120 + 60 · 256 / 378, which is 160.63, so 160.

    **2.** All 24 triangles are drawn, and the picture hardly changes. The sides facing away are farther than the ones facing you, so the ordering table draws them first and the others cover them. You pay for them without seeing them. Look closely at the small cube, though: some wrong pixels show at its edges. It is so small that its front and back can share a bucket.

    **3.** Transform corners 0, 1 and 2 with an RTPT. Do the NCLIP, and store `SXY0`, which is corner 0. Then put corner 3 in `V0` and do an RTPS. Now `SXY0` to `SXY2` hold corners 1, 2 and 3, and `SZ0` to `SZ3` hold the depths of all four, ready for AVSZ4. That takes 38 cycles for the transforms in place of 46, and the GPU can draw the side as one four-cornered primitive. psyqo's `cube` example does this.

    **4.** At 232. The worst position is a corner pointing straight at you. It is 60 · √3 units from the center, almost 104. The depth has to be more than 128, half of `H`. We tried it with such a matrix: 233 leaves the corner at depth 129 and works. At 232 it is at 128, and `FLAG` reports a division overflow.

All of this rests on numbers where 4096 means one, and we have been careful to stay within their limits. The next chapter is about those limits, and about choosing a format on purpose.
