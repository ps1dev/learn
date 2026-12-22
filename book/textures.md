---
title: Texture pages and palettes
description: How the GPU reads a picture out of VRAM, how a few colors share one image, why textures bend on this console, and what makes the texture cache miss.
image: img/affine.png
---

<p class="book-chapter">Chapter 6</p>

# Texture pages and palettes

The rectangles in chapter 5 had one flat color. Here is one with a picture on it:

```cpp
--8<-- "examples/palettes/palettes.cpp:sprite"
```

That draws a 32 by 32 enemy. The program for this chapter, `palettes`, draws five of them in five colors, and a gray ghost that drifts in front of them. All six come from one picture, which holds the enemy in two poses and takes 1024 bytes of VRAM. To see how that works, we start with the way a picture is stored.

## Texels and cells

The dots of a texture are called **texels**, to tell them apart from the pixels on the screen. Chapter 4 described VRAM as a sheet of cells, 16 bits each. A framebuffer keeps one pixel in each cell. A texture can keep more than one texel there, and the GPU knows [three ways](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-bitmaps) of doing it:

- **15-bit**, one texel per cell. The texel is a color, with five bits each for red, green and blue, as in a framebuffer.
- **8-bit**, two texels per cell. Each texel is a number from 0 to 255.
- **4-bit**, four texels per cell. Each texel is a number from 0 to 15.

In the last two, the number is a position in a separate table of colors. We'll come to that table after the texture page.

Our picture is 4-bit and has 64 by 32 texels. That makes 64 × 32 / 4 = 512 cells, or 1024 bytes. In 15-bit it would need four times as much. Here are the three modes for a texture of 256 by 256 texels:

| Mode | Texels per cell | Size | Cells across | Rows |
|---|---|---|---|---|
| 4-bit | 4 | 32 KB | 64 | 256 |
| 8-bit | 2 | 64 KB | 128 | 256 |
| 15-bit | 1 | 128 KB | 256 | 256 |

Only the width changes. A square 4-bit texture is a tall, narrow block on the sheet, a quarter as wide as it is high.

## The texture page

A textured primitive reads its texels from one region of VRAM, called a **texture page**. A page is always [256 texels wide and 256 texels high](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-bitmaps). The size comes from the way a primitive names a texel. It gives two coordinates, **U** across and **V** down, counted from the top left corner of the page. Each of them is [one byte](https://psx-spx.consoledev.net/dev/ps1/gpu/render-rectangle-commands/), so it goes from 0 to 255.

The left edge of a page is [a multiple of 64 cells](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#gp0e1h-draw-mode-setting-aka-tpage), and its top edge is row 0 or row 256. That gives sixteen possible places across the sheet and two down. These are the blocks that chapter 4 counted in the free space, 64 cells by 256 rows, 32 KB each.

A 4-bit page fills exactly one of these blocks. An 8-bit page is twice as wide in VRAM and covers two of them, and a 15-bit page covers four. One 4-bit page has room for 64 pictures of 32 by 32 texels, eight across and eight down.

<figure markdown="0">
--8<-- "texture-page.svg"
<figcaption>VRAM to scale, with the two framebuffers, one page of each mode, and some palettes in the strip under the first buffer.</figcaption>
</figure>

## The palette

The table that turns the numbers into colors is called the **CLUT**, for color lookup table. Most people call it a palette, and so will we.

It is kept in VRAM too, as [a single row of cells](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-palettes-clut-color-lookup-table). A 4-bit texture needs 16 cells, one for each number a texel can hold. An 8-bit texture needs 256. Each cell is a color in the same format as a framebuffer pixel. So a 4-bit palette is 32 bytes, and an 8-bit one is 512.

The left edge of a palette is [a multiple of 16 cells](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#clut-attribute-color-lookup-table-aka-palette), and it can be on any row. That makes palettes a good use for the two strips of 16 rows that chapter 4 left over under the framebuffers. With buffers 320 cells wide, one row of a strip holds 320 / 16 = 20 palettes for 4-bit textures.

Nothing in VRAM says which cells are a texture and which are a palette. The commands that read them do. If you give the GPU the wrong position for a palette, it takes whatever is there as colors, and you see the right shapes in the wrong colors.

## Naming the page and the palette

The GPU has to be told which page to read from and which palette to use. Each of the two is packed into one 16-bit word.

The **page word** names the page and the color mode. psyqo builds it through `TPageAttr`:

- bits 0 to 3, the page's left edge in units of 64 cells, so 0 to 15;
- bit 4, the page's top edge, 0 or 256;
- bits 5 and 6, the semi-transparency mode, which we'll use further down;
- bits 7 and 8, the color mode: 0 for 4-bit, 1 for 8-bit, 2 for 15-bit.

The **palette word** has the palette's left edge in its low 6 bits, in units of 16 cells, and its row in the next 9. In psyqo it is a `ClutIndex`. You can make one from an ordinary vertex, and it divides the x by 16 for you.

Look at `drawEnemy` again. A **sprite** is the rectangle of chapter 5 with one more word, which psyqo calls `texInfo`. It holds the palette word and the U and V of the sprite's top left corner. The two poses are side by side in the picture, 32 texels apart, so `pose * 32` picks one of them.

The page isn't in there. A rectangle [uses the page of the last page word](https://psx-spx.consoledev.net/dev/ps1/gpu/render-rectangle-commands/) that the GPU has received. psyqo's font has a page of its own and leaves it set after printing, so our program sends this in every frame, before its first sprite:

```cpp
--8<-- "examples/palettes/palettes.cpp:page"
```

A textured polygon brings its page word along, in the same word as its second U and V. We'll use that for the walls further down.

## One texture, many palettes

The enemy's texels say "color 2 here, color 5 there". They don't say what color 2 is. Draw the sprite with one palette and the enemy is green. Give it another palette and the same texels come out red. Each new color costs 32 bytes, where a second picture would cost 1024.

The art is a PNG file with 16 colors. A small script in the repository, `tools/png2tex.py`, packs its texels four to a cell and writes its colors in the GPU's format. Four of the colors are the shades of the body. For each enemy, the program copies the artist's palette and replaces those four:

```cpp
--8<-- "examples/palettes/palettes.cpp:palettes"
```

The picture and the palettes start out in main RAM. `uploadToVRAM` has the DMA controller copy them to a rectangle of cells. For a palette, that rectangle is one row high:

```cpp
--8<-- "examples/palettes/palettes.cpp:upload"
```

When an enemy is hit, it flashes. That is one more palette, in which every color except number 0 is white. Number 0 is special, and we'll get to it in the next section.

The test build reads five enemies and the ghost back from VRAM. It looks up each texel in its palette and compares the color with the pixel on the screen. On an SCPH-7001 and an SCPH-1001, all 6 × 32 × 32 = 6144 pixels were right.

### Palette animation

A palette can also change while the program runs. The water at the bottom of the screen is a second small texture, 32 by 32 texels, with the numbers 1 to 8 in wavy bands. In every frame the program writes its palette again, and every sixth frame the eight blues in it move on by one place:

```cpp
--8<-- "examples/palettes/palettes.cpp:cycle"
```

The texels stay as they are, and the waves travel down the screen. The cost is one upload of 32 bytes per frame. Many games of the time used this for waterfalls, lava and blinking lights.

## Transparent black and semi-transparency

The enemy is round, but a sprite is a rectangle. In the picture, everything around the enemy has the number 0, and the program puts the color `0x0000` there in every palette.

A texel whose color is `0x0000` [is not drawn](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-color-black-limitations). The pixel behind it stays. This holds in all three modes. In a 15-bit texture the GPU looks at the texel itself, and in the other two at the color it finds in the palette.

But `0x0000` is also black. If you want black that covers what is behind it, use `0x8000`, which is black with bit 15 set.

Bit 15 of a color has another use. Chapter 5 drew a pane of glass with `setSemiTrans()`, and the whole rectangle was mixed with what was behind it. A textured primitive decides this for each texel. When its semi-transparency is on, the texels with bit 15 set are [mixed with the pixel behind them](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#semi-transparency), and the others are drawn solid. When it is off, all texels are solid and bit 15 makes no difference to the color.

There are four ways of mixing, and the page word chooses one. Ours is `HalfBackAndHalfFront`, half of the old color plus half of the new.

The ghost is the same picture again. Its palette has bit 15 set on every color except the two of the eyes:

```cpp
--8<-- "examples/palettes/palettes.cpp:ghost"
```

`drawEnemy` calls `setSemiTrans()` for it, so you can see the scene through its body while the eyes stay solid. The test build checks this too. It reads the pixels before and after drawing the ghost, at a moment when it overlaps the red enemy, and works out the mixture itself.

Mixing takes time, because the GPU reads each pixel before it writes it. Chapter 5 measured this on a flat rectangle the size of the screen: about 41,000 cycles opaque, about 62,000 semi-transparent. A sprite pays the same way, over its own smaller area.

## The texture window

The water covers 320 by 52 pixels, and its texture is only 32 by 32 texels. The GPU can repeat a small tile like this by itself, with the **texture window**.

The command is [GP0(E2h)](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#gp0e2h-texture-window-setting). It takes a mask and an offset for U, and the same for V, all in units of 8 texels. The mask says which bits of the coordinate the GPU should replace, and the offset says what to put there. Our mask is `0x1c`, or 224 texels, which is the upper three bits of the byte. The lower five are left alone. They count from 0 to 31 and start again, and so the tile repeats:

```cpp
--8<-- "examples/palettes/palettes.cpp:window"
```

The window stays set until another one replaces it, and it would apply to the enemies too. So the last line sends a window with a mask of zero, which replaces nothing.

## Why textures bend

Take a wall that goes away from you, with one edge near and the other far. Draw it as one textured quad, and the picture on it looks wrong: straight lines in the texture break. The second program, `affine`, shows this with a corridor of two brick walls. The left wall is one quad. The right wall is cut into a grid of smaller quads.

<figure class="book-screen" markdown="0">
<img src="../img/affine.png" width="720" height="540" alt="A brick corridor on a television, seen down its length. The left wall is one quad: its rows of bricks are straight above the diagonal and break there; below it they are squeezed and point another way. The right wall is a 16 by 16 grid of quads: its rows of bricks run straight to the vanishing point. Text reads 16 by 16, off by 1, 130136 cycles.">
<figcaption>The corridor on a real console (SCPH-7001). The left wall is one quad, and its brick courses break along the diagonal. The right wall is a 16 by 16 grid, and its courses run straight.</figcaption>
</figure>

The GPU has [no depth to work with](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#perspective-in-correct-rendering) while it fills a quad. For each corner, it knows a position on the screen and a texture coordinate. Between the corners, it moves both in equal steps. For the screen position that is right. The far end of the wall is smaller, and the GPU draws it smaller. The texture coordinate moves in equal steps too, and across a receding wall it should not. A strip of wall near you shows fewer texels than an equally wide strip far away. The GPU gives them the same count, so the bricks stretch where they should shrink. Chapter 5 said that a quad is drawn as two triangles. Equal steps keep a line straight inside each triangle. But the two triangles take different steps, so every mortar line breaks where they meet, at the diagonal of the quad.

The cure is to cut the wall into pieces and to compute the right texture coordinate for every new corner. Inside a small piece the error is small. The wall has to be cut both ways: with vertical strips alone, the edges between columns become straight, but the rows of bricks stay broken. The example cuts it into a square grid:

```cpp
--8<-- "examples/affine/affine.cpp:wall"
```

It draws the wall as a 1 by 1 grid, then 2 by 2, and up to 16 by 16. Each time it reads the wall back from VRAM and measures two errors: how far the edges between columns of bricks are from where perspective puts them, and the same for the edges between rows, which bricklayers call courses:

```cpp
--8<-- "examples/affine/affine.cpp:measure"
```

| Grid | Column off by | Course off by | Cycles to draw |
|---|---|---|---|
| 1 x 1 | 40 px | 45 px | 19,384 |
| 2 x 2 | 22 px | 19 px | 20,968 |
| 4 x 4 | 10 px | 8 px | 26,512 |
| 8 x 8 | 3 px | 3 px | 45,472 |
| 16 x 16 | 0 px | 1 px | 130,136 |

These are the numbers of an SCPH-7001. An SCPH-1001 agreed to within a pixel and a percent. Each doubling of the grid makes both errors at least half as large. The price is drawing time. The 16 by 16 wall is 256 quads, and each of them pays its own setup and rows. It costs almost seven times as much as the single quad, and nearly a quarter of an NTSC frame for one wall. The 4 by 4 wall costs only a third more than the single quad, so start there, and add pieces until you can't see the bend.

Cutting has one side effect. Along the edge to a neighboring polygon there can be [a gap of up to one pixel](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#gaps-between-subdivided-polygons), because every new corner is rounded to a whole pixel on its own. The same section of psx-spx has a cure from Sony's documentation, which fills such gaps with thin triangles.

## The texture cache

A textured primitive reads VRAM for every pixel it draws, and VRAM is slow. So the GPU has a [2 KB texture cache](https://psx-spx.consoledev.net/dev/ps1/gpu/texture-caching/), a small and fast memory for texels it has read before. When a texel it needs is already in the cache, it uses that copy. When the texel is not there, it reads it from VRAM, which is a **miss**.

The third program, `texcache`, measures the difference. It draws a sprite, empties the cache with the [clear-cache command](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#clear-cache) so the first draw has to miss everything, times that draw, then times a second draw that finds its texels waiting:

```cpp
--8<-- "examples/texcache/texcache.cpp:shape"
```

The timing reads the cycle counter around the four command words, through the uncached part of the address space, so that a status read cannot overtake them. Chapter 1 met the same rule for device registers:

```cpp
--8<-- "examples/texcache/texcache.cpp:time"
```

psx-spx gives [the price of a rectangle](https://psx-spx.consoledev.net/dev/ps1/gpu/drawing-timings/#v2-gpu-scph-1001-scph-7001) as three numbers: a setup cost, a cost for each row, and a cost for each pixel. The three depend on the texture and on whether the texels are cached. An uncached 4-bit sprite is 50 for setup, 1 per row, and 1.21 per pixel. A 64 by 64 sprite has 64 rows and 4096 pixels:

    50 + 64 x 1 + 4096 x 1.21 = 5070 cycles

Once the texels are cached, a rectangle costs 50 for setup, 2 per row, and 0.53 per pixel, whatever its texture:

    50 + 64 x 2 + 4096 x 0.53 = 2349 cycles

The console drew the first in 4815 and the second in 2271.

The second draw is only cheap if the texels of the sprite are still in the cache. For the cache, a texture page is divided into **cache blocks**, and their size follows the color mode: [64 by 64 texels at 4-bit, 64 by 32 at 8-bit, 32 by 32 at 15-bit](https://psx-spx.consoledev.net/dev/ps1/gpu/texture-caching/). Each is 2 KB, as large as the whole cache. If a sprite fits inside one cache block, all of it stays in the cache, and drawing it again is cheap. If it is wider or taller, it reaches into the next one. A cache block is split into [numbered entries](https://psx-spx.consoledev.net/dev/ps1/gpu/texture-caching/#cache-entries), and the cache holds only one entry of each number at a time. Two texels in different cache blocks that share an entry number cannot both stay. Such a sprite pushes its own texels out of the cache, and the second draw misses almost as often as the first.

So the example draws six sprites, one that fits its cache block and one that doesn't, for each of the three modes:

```cpp
--8<-- "examples/texcache/texcache.cpp:shapes"
```

On an SCPH-7001:

| Sprite | Fits a cache block | First draw | Redraw |
|---|---|---|---|
| 4-bit 64 x 64 | yes | 4815 | 2271 |
| 4-bit 128 x 32 | no | 4764 | 4746 |
| 8-bit 64 x 32 | yes | 3972 | 1182 |
| 8-bit 32 x 64 | no | 4017 | 3756 |
| 15-bit 32 x 32 | yes | 3072 | 669 |
| 15-bit 64 x 32 | no | 5970 | 5979 |

An SCPH-1001 gave the same figures to within a few cycles per draw. The three sprites that fit a cache block are two to five times cheaper the second time. For the three that don't, the second draw saves 7% at best. A 64 by 32 sprite and a 32 by 64 one have the same number of texels, and at 8-bit the first is cached and the second isn't. So the shape of a sprite matters as much as its size.

The same collision happens between two different sprites. The example draws a pair of 32 by 32 sprites in turn, sixteen draws in all. When the two read different columns of one cache block, they share the cache, and the sixteen draws cost 12,218 cycles. Then we move the second sprite to the next cache block, where its texels have the same entry numbers. Now each draw pushes the other's texels out, and the same sixteen draws cost 21,694. So put textures that you draw together into the same cache block.

The test build also reads every drawn sprite back from VRAM and checks it against the texels and palette it should hold: 15,360 pixels, none wrong, on both consoles.

## Running it

<figure class="book-screen" markdown="0">
<img src="../img/palettes.png" width="720" height="540" alt="The palettes program on a television: five round enemies in green, red, blue, gold and purple standing on a band of blue water, with a gray semi-transparent ghost, and three lines of text: creatures 1024 bytes, water 512 bytes, eight palettes 256 bytes.">
<figcaption>The palettes program on a real console (SCPH-7001). The five enemies and the ghost use the same 1024 bytes of texels.</figcaption>
</figure>

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/palettes.ps-exe">Run palettes</a>
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/affine.ps-exe">Run affine</a>
</p>

Download [palettes](/play/palettes.ps-exe), [affine](/play/affine.ps-exe) and [texcache](/play/texcache.ps-exe), or build them from [their](https://github.com/ps1dev/learn/tree/main/examples/palettes) [three](https://github.com/ps1dev/learn/tree/main/examples/affine) [sources](https://github.com/ps1dev/learn/tree/main/examples/texcache). `affine` and `texcache` do the measurements, and their numbers only mean something on a real console. To see textures used without any library, ps1-bare-metal has programs for [textures](https://github.com/spicyjpeg/ps1-bare-metal/tree/main/src/04_textures) and [palettes](https://github.com/spicyjpeg/ps1-bare-metal/tree/main/src/05_palettes).

## Try it

1. You have a texture of 128 by 128 texels at 8-bit. How many cells wide is it on the sheet, and how many kilobytes does it take? Its palette has 256 colors. Does that fit in one of chapter 4's strips, under a buffer 320 cells wide?
2. In `palettes`, how many bytes of VRAM do the five enemies take, with their palettes? How many would they take if each had a picture of its own and they all shared one palette?
3. You draw a 4-bit sprite of 48 by 48 texels twice in a row, starting at U and V 0. Is the second draw cheaper? What about a 15-bit sprite of the same size?
4. Work out both draws of the 15-bit 32 by 32 sprite from the price list, and compare them with the table.

??? question "Answers"

    **1.** Two texels per cell make it 64 cells wide. With 128 rows, that is 64 × 128 = 8192 cells, or 16 KB. The palette is 256 cells wide and one row high, so it fits in a strip of 320 cells, at x = 0, 16, 32, 48 or 64.

    **2.** The picture is 1024 bytes and the five palettes are 5 × 32 = 160, which makes 1184 bytes. Five pictures and one palette would be 5 × 1024 + 32 = 5152.

    **3.** At 4-bit, yes. The sprite lies inside one cache block of 64 by 64 texels, so all of it is still in the cache. At 15-bit a cache block is 32 by 32, and the sprite reaches into four of them. Only the entries that a single cache block uses can stay. The texels from 16 to 31, across and down, have entry numbers that nothing else in the sprite uses, and so they are still there. In the rest, texels 32 apart use the same entries. The second draw is cheaper, but only by a little.

    **4.** The first draw is 50 + 32 × 3 + 1024 × 3.03 = 3249 cycles, and the console took 3072. The second is 50 + 32 × 2 + 1024 × 0.53 = 657, and the console took 669.

In this chapter the corners of our walls came from a small division in the program. The next chapter is about the GTE, the part of the CPU chip that does this work for thousands of corners in every frame.
