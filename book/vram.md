---
title: VRAM and framebuffers
description: How the PlayStation keeps its pictures in one megabyte of video memory, why it needs two of them, and how much room each resolution leaves for textures.
image: img/vram-map.png
---

<p class="book-chapter">Chapter 4</p>

# VRAM and framebuffers

Take a program that draws 24 cards on a dark background, 60 times a second, moving them a little each time. The code is correct. This is what a television shows:

<figure class="book-screen" markdown="0">
<img src="../img/vram-one.png" width="720" height="540" alt="A row of overlapping colored cards. Their top edges go down like a staircase from left to right, and the upper right of the picture is empty.">
<figcaption>The tops of the cards descend in a staircase, and the upper right stays empty.</figcaption>
</figure>

Every card is 200 pixels high. Yet the ones on the right seem to have lost their tops, more and more of them, in a neat staircase. To explain this picture, and to fix it, we need to know where pictures live and how they get to the screen.

## A sheet of paper

Chapter 1 listed the GPU's own memory, VRAM: 1 MB that the CPU cannot address. The GPU doesn't treat it as a list of bytes either. It treats it as a sheet of squared paper, 1024 cells wide and 512 rows high. Each cell holds 16 bits, and its address is a pair of numbers, x from 0 to 1023 and y from 0 to 511, starting in the top left corner.

A useful number to remember: a column one cell wide and 512 rows high is 1024 bytes. So if you know how many full columns are free, you know how many kilobytes you have.

Nothing is marked on the paper. No part of it is reserved for the screen, for textures or for fonts. You decide what goes where, and you tell the GPU by giving it coordinates. If two things overlap, the GPU won't complain. The second one overwrites the first, and you find a piece of your texture on the screen, or a piece of your screen in a texture.

A picture that is meant for the screen is called a **framebuffer**.

### What a cell holds

In a framebuffer, one cell is [one pixel](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#framebuffer). Its 16 bits are divided like this:

| Bits | Content |
|---|---|
| 0 to 4 | Red, 0 to 31 |
| 5 to 9 | Green, 0 to 31 |
| 10 to 14 | Blue, 0 to 31 |
| 15 | The mask bit |

Pure red is `0x001f`, pure green is `0x03e0`, pure blue is `0x7c00`. In drawing commands you still give 8 bits per color, as in `{.r = 0xff, .g = 0, .b = 0}`. The GPU keeps the upper five.

The **mask bit** has no color. It can protect a pixel. The command [GP0(E6h)](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#gp0e6h-mask-bit-setting) has two switches: one makes everything you draw set the bit, the other makes the GPU skip every pixel where the bit is already set. With them you can draw a cockpit first, and then the landscape, without touching the cockpit. The fast fill, the command that clears a buffer, [ignores the mask](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#gp0e6h-mask-bit-setting), so an old cockpit doesn't survive into the next frame. In psyqo the command is `Prim::MaskControl`. Both switches start out off.

There is also a mode where the screen shows 24 bits per pixel, packed in three bytes. The GPU [can show such a picture but can't draw one](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#framebuffer). It is used for video.

## Two rectangles

The GPU does two jobs at the same time. It sends a picture to the television, without ever stopping, and it draws what you ask. Each job has its own rectangle on the sheet.

The **display area** is the rectangle being shown. The **drawing area** is the rectangle where drawing is allowed. They are set by different commands, and nothing ties them together. They can be the same, overlap, or be far apart.

### What is shown

Commands that control the display go to the GPU's second register. They are called GP1, and the byte at the top of the word says which one it is. This is [GP1(05h)](https://psx-spx.consoledev.net/dev/ps1/gpu/display-control-commands-gp1/#gp105h-start-of-display-area-in-vram), which sets the top left corner of the display area:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:show"
```

One store to one register, and the television shows another part of VRAM. No pixel is copied.

The size of the display area comes from the video mode, [GP1(08h)](https://psx-spx.consoledev.net/dev/ps1/gpu/display-control-commands-gp1/#gp108h-display-mode). It offers five widths, 256, 320, 368, 512 and 640 pixels, and two heights, 240 and 480 lines. Every width fills about the same width of the television. More pixels means narrower pixels.

Two more commands, [GP1(06h)](https://psx-spx.consoledev.net/dev/ps1/gpu/display-control-commands-gp1/#gp106h-horizontal-display-range-on-screen) and [GP1(07h)](https://psx-spx.consoledev.net/dev/ps1/gpu/display-control-commands-gp1/#gp107h-vertical-display-range-on-screen), say where on the glass the picture goes. They have nothing to do with VRAM coordinates. psyqo sets all of this from the configuration you pass to `initialize`:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:prepare"
```

Don't put anything important at the very edge of the picture. Many televisions hide a border, and [often show only 224 of the 240 lines](https://psx-spx.consoledev.net/dev/ps1/gpu/display-control-commands-gp1/#gp107h-vertical-display-range-on-screen).

### What can be drawn on

Drawing commands go to the GPU's first register, and are called GP0. Three of them describe the drawing area:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:drawInto"
```

The first two set [the corners](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#gp0e3h-set-drawing-area-top-left-x1y1). Pixels outside are cut off, which is called **clipping**. psyqo names this rectangle a **scissor**, the common name for a clipping rectangle, which is what the code above declares with `Prim::Scissor`. You can draw something half off the screen, and the rest won't spill into your textures. The hardware wants the last cell inside the area, 319 for a width of 320. psyqo's `DrawingAreaEnd` subtracts the 1 for you.

The third is [the drawing offset](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#gp0e5h-set-drawing-offset-xy). The GPU adds it to the coordinates of everything you draw. With an offset of (0, 256), a rectangle at (10, 20) is drawn into the cells from (10, 276) on. So your drawing code can always count from the corner of its own picture, wherever that picture is on the sheet.

Some commands ignore all three. Filling a rectangle quickly, copying a piece of VRAM, and sending or reading pixels take [absolute VRAM coordinates](https://psx-spx.consoledev.net/dev/ps1/gpu/memory-transfer-commands/#notes), and don't clip. In psyqo those are `Prim::FastFill`, `uploadToVRAM` and `downloadFromVRAM`. A wrong number there can damage any part of the sheet.

## The staircase

Now back to the cards. The program uses one framebuffer, and shows it while drawing into it. For each frame it paints the background, then the cards from left to right:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:single"
```

The television draws the picture line by line, from top to bottom, and the GPU reads each line from VRAM at the moment it is needed. An NTSC picture takes [263 lines](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#vertical-video-timings). Of these, 240 are visible. The other 23 are the vertical blank, and that is when our drawing starts.

How fast is the drawing? psx-spx has [measured the GPU](https://psx-spx.consoledev.net/dev/ps1/gpu/drawing-timings/#v2-gpu-scph-1001-scph-7001): a plain rectangle costs 50 cycles, plus 2 per row, plus 0.53 per pixel. One line of the television lasts [2152.5 cycles](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#video-clock). So:

- The background is 320 by 240 pixels, about 41,200 cycles or 19 lines. It is done before the visible part begins.
- A card is 90 by 200 pixels, about 10,000 cycles or 4.6 lines. All 24 take 111 lines.

The total is 130 lines, half a frame. The program measures its own time on a console, and it says 130 too.

A PAL console draws the same cards in about the same time, 126 lines. Its picture has [314 lines](https://psx-spx.consoledev.net/dev/ps1/gpu/timings/#vertical-video-timings), and psyqo still shows 240 of them, so its vertical blank runs 74 lines where NTSC's is 23. The longer blank covers more of the staircase, so there it looks shorter. The numbers below are for NTSC.

So the drawing takes much less than a frame, and the picture is still wrong. The television has started reading while we are still drawing. When it shows the first line, only the first card is there. Each next card arrives 4.6 lines later, so each next card has lost about that much more of its top. By our sums, the GPU starts the last one 126 lines after the beginning of the blank, when the television is at line 103 of the picture. Look at the picture again: the steps are 4.6 lines high on average, and the last card begins at line 106. Our 4.6 lines a card is an average, so the computed line and the measured one differ by three.

This is the **tearing** of chapter 3, one picture on the screen made of two moments. Chapter 3 showed it as a single clean cut between two whole frames. Our single buffer is drawn while it is shown, so the seam runs down the whole picture as a staircase. It stands still because the program does the same work in every frame. In a game the amount of work changes, and the tear jumps up and down or flickers.

Could we draw everything during the vertical blank? It lasts 23 lines, about 49,500 cycles. The background can be made cheaper: the GPU has a [fast fill](https://psx-spx.consoledev.net/dev/ps1/gpu/drawing-timings/#v2-gpu-scph-1001-scph-7001) that needs only about 7,400 cycles for it. That leaves room for four cards. We have 24.

## Two buffers

Chapter 3 named the fix double buffering. You keep two framebuffers, show one while you draw the other, and trade them at the vertical blank, where no one can see the change. The trade is cheap: one store to GP1(05h), and new values for the drawing area.

<figure markdown="0">
--8<-- "two-buffers.svg"
<figcaption>Each buffer is drawn during one picture and shown during the next.</figcaption>
</figure>

For this chapter the cost that matters is room. The second buffer takes another 150 KB of VRAM. What you draw is shown one picture later, a sixtieth of a second.

psyqo does this for you. When your `frame` method returns, it waits for the vertical blank, exchanges the buffers, and calls `frame` again. The code becomes shorter:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:twoBuffers"
```

<figure class="book-screen" markdown="0">
<img src="../img/vram-two.png" width="720" height="540" alt="The same row of cards, all complete, with straight tops.">
<figcaption>The same cards, with two buffers.</figcaption>
</figure>

### Where psyqo puts them

With 240 lines, psyqo's first buffer starts at (0, 0) and its second at (0, 256), whatever the width. It sets the drawing area and the offset for the buffer you are drawing into. So you draw with coordinates from (0, 0) to (319, 239) in every frame, and never need to know which buffer it is. When you do need to know, `gpu().getParity()` returns 0 while you draw into the first and 1 while you draw into the second.

`gpu().clear()` uses the fast fill, which ignores the drawing area, so psyqo computes its absolute position for you. If you send a `Prim::FastFill` yourself, you have to do that.

Here is the sheet with a 320 by 240 program on it:

<figure markdown="0">
--8<-- "vram-map.svg"
<figcaption>VRAM to scale, with psyqo's two buffers and its font. Orange is free.</figcaption>
</figure>

Why does the second buffer start at 256, and not right below the first, at 240? A texture has to lie inside a block that [starts at row 0 or row 256](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-bitmaps). Chapter 6 explains those blocks. With both buffers aligned to them, the free space on the right is made of whole blocks. The strips of 16 rows are left over. They are a good place for color palettes, which are one row high.

psyqo's built-in font takes 64 by 48 cells, 6 KB, in the bottom right corner. `uploadSystemFont` puts it there, at (960, 464), unless you give it another position.

### When a frame is late

Double buffering works because the exchange happens during the vertical blank. What if your frame takes longer than one picture?

By the time the drawing is finished, a vertical blank has already passed. psyqo doesn't wait for another one. It exchanges the buffers right away, wherever the television is in its picture. The program has a part that is late on purpose, by 120 lines:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:late"
```

<figure class="book-screen" markdown="0">
<img src="../img/vram-late.png" width="720" height="540" alt="The row of cards, cut horizontally: the upper and lower parts are shifted against each other.">
<figcaption>Two complete pictures, exchanged in the middle of the screen.</figcaption>
</figure>

The exchange comes 120 lines after the start of the vertical blank. The first 23 of those are blank, so the cut should be at line 97 of the picture. On the television it is at line 98. Above it you see the older picture, below it the newer one. The cards move two pixels per picture, and that is the size of the step. Faster motion makes a bigger step.

To get rid of the cut, wait for the next vertical blank before you return from `frame`. The counter `gpu().getLiveFrameCount()` goes up at each one:

```cpp
uint32_t picture = gpu().getLiveFrameCount();
while (gpu().getLiveFrameCount() == picture);
```

psyqo sees that a vertical blank has begun, and exchanges at once, while the screen is still blank. The wait of chapter 3 gives the same result. With these two lines at the end of both parts, the part that is on time still makes 60 frames in 60 pictures, so there the wait costs nothing. The late part has no cut any more, but it needs about 120 pictures for 60 frames. That is the trade: a late frame now stays on the screen for two pictures.

## Choosing a resolution

You now have what you need to plan a sheet. After the buffers, what is left for textures?

Take 320 by 240. Each buffer is 320 × 240 × 2 bytes, 150 KB. Two of them are 300 KB, and 724 KB are free. Of those, 704 KB are the 704 full columns on the right, and 20 KB are the two strips. A texture block of 256 by 256 pixels with 16 colors [takes 32 KB](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-bitmaps), so 22 of them fit in the columns.

| Mode | Two buffers | Full columns free | Strips | Total free | 16-color blocks |
|---|---|---|---|---|---|
| 256&nbsp;×&nbsp;240 | 240 KB | 768 KB | 16 KB | 784 KB | 24 |
| 320&nbsp;×&nbsp;240 | 300 KB | 704 KB | 20 KB | 724 KB | 22 |
| 368&nbsp;×&nbsp;240 | 345 KB | 656 KB | 23 KB | 679 KB | 20 |
| 512&nbsp;×&nbsp;240 | 480 KB | 512 KB | 32 KB | 544 KB | 16 |
| 640&nbsp;×&nbsp;240 | 600 KB | 384 KB | 40 KB | 424 KB | 12 |

The font is not counted, and neither are palettes.

Going from 320 to 640 costs 300 KB of textures. It also doubles the number of pixels to draw, and the GPU's speed doesn't change. This book stays with 320. 512 is a good choice for menus and text, where thin pixels make letters sharper.

Here is an empty sheet, ruled every 64 cells. Print it, or copy it on squared paper, and draw your own program on it before you write it.

<figure markdown="0">
--8<-- "vram-blank.svg"
<figcaption>An empty map. The heavy lines are every 256 cells.</figcaption>
</figure>

### 480 lines

The television signal has room for about 240 lines per picture. To show 480, the console uses **interlacing**: one picture carries the even lines, the next one the odd lines, and your eye mixes them. Each line is refreshed only 30 times a second, 25 on PAL, so thin horizontal details [flicker](https://psx-spx.consoledev.net/dev/ps1/gpu/display-control-commands-gp1/#gp108h-display-mode).

A buffer of 480 lines nearly fills the height of the sheet. A second one can only go beside the first:

| Mode | One buffer | Free | Two buffers | Free |
|---|---|---|---|---|
| 256&nbsp;×&nbsp;480 | 240 KB | 784 KB | 480 KB | 544 KB |
| 320&nbsp;×&nbsp;480 | 300 KB | 724 KB | 600 KB | 424 KB |
| 368&nbsp;×&nbsp;480 | 345 KB | 679 KB | 690 KB | 334 KB |
| 512&nbsp;×&nbsp;480 | 480 KB | 544 KB | 960 KB | 64 KB |
| 640&nbsp;×&nbsp;480 | 600 KB | 424 KB | don't fit | |

There is a way to live with one. Half of the lines are not being shown at any moment. By default the GPU, in this mode, [skips the lines of the half being shown](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#draw-to-display-enable) when it draws. So the picture is its own second buffer. This is what psyqo does when you choose `Interlace::INTERLACED`: one buffer at (0, 0), at every width.

Each frame draws only half of the lines, so you must draw the whole scene again for every picture, 60 times a second. When a frame is late, one half shows an old moment and the other a new one. So 480 lines suit a title screen or a menu, where a frame is cheap.

## Seeing all of it

The display area can start anywhere, so nothing stops us from showing the parts that aren't meant for the screen. The next part of the program moves it around the whole sheet:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:walk"
```

<figure class="book-screen" markdown="0">
<img src="../img/vram-walk.png" width="720" height="540" alt="Colored squares with their coordinates written in them, instead of the cards.">
<figcaption>The display area at (352, 0). There is no picture here, only the free part of VRAM.</figcaption>
</figure>

Run it and follow the tour. First you leave the buffers and cross the free space. The program has covered it with squares of 64 by 64 cells, each with its coordinates in it. In the bottom right corner comes the font. It looks like noise with narrow shapes in it, because it is stored with 4 bits per pixel, and the screen shows each group of four as one color. Then you come back along the bottom, and meet the second buffer. The cards keep moving in both buffers, but only every other picture, since each one is drawn every second time.

The program drew those squares with `gpu().disableScissor()`, which makes all of VRAM the drawing area and sets the offset to zero.

The last part shows the entire sheet at once. The GPU can use any part of VRAM as a texture, including the picture on the screen:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:tiles"
```

Don't worry about the texture settings, chapter 6 covers them.

<figure class="book-screen" markdown="0">
<img src="../img/vram-map.png" width="720" height="540" alt="A small picture of all of VRAM on the screen: two buffers on the left, which contain the same small picture again, and colored squares on the right.">
<figcaption>VRAM, live, at a quarter of its size. Each buffer contains the map, which contains each buffer.</figcaption>
</figure>

This part runs in slow motion, four frames per second, so that you can watch the exchange. The white frame marks the buffer you are looking at. The other one is the one to be drawn next.

## Is it really there?

We can also ask VRAM directly. The command [GP0(C0h)](https://psx-spx.consoledev.net/dev/ps1/gpu/memory-transfer-commands/#vram-to-cpu-blitting-command-6-110) sends a rectangle of cells back to the CPU:

```cpp
--8<-- "examples/vrammap/vrammap.cpp:readCell"
```

The loop waits for bit 27 of the status register, which says that data is ready. Each word carries two cells, and we keep the lower one. For more than a few cells, psyqo's `downloadFromVRAM` has the DMA controller bring a whole rectangle to main RAM.

When the program is built for testing, it draws with psyqo's drawing area and reads the result. It does this in two frames in a row, one for each buffer. This is what it finds on a real console:

| We draw | We read | Value |
|---|---|---|
| Red at (100, 100) | This buffer, (100, 100) | `0x001f`, red |
| | The other buffer, same place | Unchanged |
| Green, from x = 300 to 399 | Column 319 | `0x03e0`, green |
| | Column 320 | Unchanged |
| Blue, from y = 230 to 329 | Row 239 | `0x7c00`, blue |
| | Row 240 | Unchanged |
| Red, setting the mask bit | (100, 100) | `0x801f`, red and the mask |
| Blue, respecting the mask bit | (100, 100) | `0x801f`, still red |
| Blue, with both switches off | (100, 100) | `0x7c00`, blue |

The clipping is exact to the cell, and the offset put the same drawing in two different places.

Reading back is good for tests and rare tricks. In a game, avoid it: the CPU has to wait until the GPU has finished everything before it.

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/vrammap.ps-exe">Run vrammap</a>
</p>

Download [vrammap](/play/vrammap.ps-exe) or build it from [its source](https://github.com/ps1dev/learn/tree/main/examples/vrammap). PCSX-Redux draws almost at once: the first part reports 2 lines there. So it shows whole cards in the first part, and it shows no cut in the third. For those two you need a console, or the pictures on this page.

## Try it

1. Draw the map of a game that runs at 512 by 240 with two buffers, where psyqo's font has to stay. How many blocks of 64 by 256 cells are completely free?
2. In the first part of the program, the cards are drawn from left to right. Predict what the television shows if they are drawn from right to left. Then try it.
3. A program sends `Prim::FastFill` with a rectangle at (0, 0), 320 by 240, at the start of each frame, in place of `gpu().clear()`. What do you see?
4. PAL televisions show more lines, and [many PAL games use 256 of them](https://psx-spx.consoledev.net/dev/ps1/gpu/display-control-commands-gp1/#gp107h-vertical-display-range-on-screen). psyqo always sets up 240. Suppose you change the display range and the drawing area yourself, keep psyqo's two starting points, and stay with this book's 320-wide buffers. Does it fit? What did you lose?

??? question "Answers"

    **1.** Two buffers cover columns 0 to 511. On the right there are 512 columns, which make 8 blocks on the top row and 8 on the bottom. The font sits in the last one of the bottom row, so 15 are completely free.

    **2.** The staircase goes the other way: the cards on the right are complete, and the ones on the left lose their tops. The cards also overlap the other way around, since a later drawing covers an earlier one.

    **3.** The fill takes absolute coordinates, so it always clears the first buffer. In every other frame, that is the buffer about to be shown. The fill ends during the vertical blank, so the television shows an empty background. The second buffer is never cleared, and each frame is drawn on top of the older ones in it. You see the two in turn, 30 times a second: a flickering picture where moving things leave trails.

    **4.** It fits exactly. The first buffer covers rows 0 to 255 and the second rows 256 to 511. You lose the two strips, 20 KB at 320 wide, and the palettes must go into the columns on the right.

We have drawn everything so far by sending rectangles to the GPU one by one, and waiting. The next chapter looks at the commands themselves, and hands them over in one batch.
