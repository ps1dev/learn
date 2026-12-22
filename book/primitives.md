---
title: Primitives, ordering tables and DMA
description: What a drawing command looks like word by word, how to send thousands of them without waiting, and how to decide what ends up in front.
---

<p class="book-chapter">Chapter 5</p>

# Primitives, ordering tables and DMA

Draw a red rectangle, then a green one that overlaps it. Which one is in front?

On the PlayStation, always the green one, because it was drawn last. The GPU stores the color of each pixel, [but not its distance](https://psx-spx.consoledev.net/dev/ps1/gpu/depth-ordering/#absent-depth-buffer). It has no idea how far away a shape was meant to be. Putting things in the right order is the job of your program, sixty times a second, for every shape on the screen.

Before we can put things in order we need to know what those things are, so we start with one triangle.

## One triangle, four words

Everything you draw goes through one register of the GPU, called **GP0**. A second one, **GP1**, takes control commands when you write to it, and tells you what the GPU is doing when you read it. These are the two registers from chapter 1:

```cpp
--8<-- "examples/packets/packets.cpp:registers"
```

Here is an orange triangle, written to GP0 by hand:

```cpp
--8<-- "examples/packets/packets.cpp:by-hand"
```

The `while` waits until the GPU is free. Then come four words, and the triangle is on the screen. A shape that the GPU can draw is called a **primitive**, and the words that describe it are a **packet**. This is what is in ours:

<figure markdown="0">
--8<-- "triangle-packet.svg"
<figcaption>The four words, decoded. The orange part tells the GPU what kind of shape to draw.</figcaption>
</figure>

The top byte of the first word is the command. Its first three bits [choose the kind of primitive](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gpu-command-summary): 1 for a polygon, 2 for a line, 3 for a rectangle. The other five are [options of the polygon](https://psx-spx.consoledev.net/dev/ps1/gpu/render-polygon-commands/), and here they are all off. The ones about textures belong to the next chapter, and we'll get to transparency further down. The rest of the word is the color, with 8 bits each for blue, green and red. The picture in VRAM has 5 bits for each, so for a flat triangle the lowest three are lost.

Then there is one word for each corner, with y in the upper half and x in the lower half. Both can be negative. They count from the drawing offset you met in chapter 4, so the same packet works in either of the two buffers.

Nobody wants to write games in hexadecimal. This is the same triangle with psyqo:

```cpp
--8<-- "examples/packets/packets.cpp:with-psyqo"
```

A `psyqo::Prim::Triangle` is a structure of exactly four words, with the same content. `gpu().sendPrimitive(triangle)` waits for the GPU and copies the words to GP0, as we did. The program for this section, `packets`, draws the triangle by hand on even frames and with psyqo on odd ones, and it doesn't flicker.

## The other shapes

Turn on the options one by one and you get the rest of the family. The most useful is **Gouraud shading**, named after Henri Gouraud. Each corner has its own color, and the GPU blends them across the triangle:

```cpp
--8<-- "examples/packets/packets.cpp:gouraud"
```

The packet is now six words, because the second and third corners each bring a color. These are the shapes without a texture:

| Shape | In `psyqo::Prim` | First byte | Words |
|---|---|---|---|
| Triangle | `Triangle` | `0x20` | 4 |
| Shaded triangle | `GouraudTriangle` | `0x30` | 6 |
| Quad | `Quad` | `0x28` | 5 |
| Shaded quad | `GouraudQuad` | `0x38` | 8 |
| Line | `Line` | `0x40` | 3 |
| Chain of N lines | `PolyLine<N>` | `0x48` | N + 3 |
| Rectangle | `Rectangle` | `0x60` | 3 |
| 16 by 16 rectangle | `Rectangle16x16` | `0x78` | 2 |

A few rules will save you an evening of confusion:

- A **quad** is [drawn as two triangles](https://psx-spx.consoledev.net/dev/ps1/gpu/render-polygon-commands/#notes), corners 1, 2, 3 and then 2, 3, 4. Give the corners in the order of a Z: top left, top right, bottom left, bottom right. If you walk around the edge instead, you get a bow tie.
- A **polygon** leaves out the pixels on its right and bottom edges. Two triangles that share an edge therefore don't draw it twice. A **line** [includes its last pixel](https://psx-spx.consoledev.net/dev/ps1/gpu/render-line-commands/#note).
- A **rectangle** is [always upright](https://psx-spx.consoledev.net/dev/ps1/gpu/render-rectangle-commands/) and has one color. Its third word is the size.
- No edge of a polygon can be [longer than 1023 pixels across or 511 down](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#vertex-parameter-for-polygon-line-rectangle-commands). The GPU skips a triangle that breaks this, without telling you.

Textures add more words to polygons and rectangles, as you'll see in the next chapter.

## The GPU is a queue

The GPU works on its own. Once it has a packet it draws, and the CPU can go on. So what happens if you send a second triangle right after the first?

We tried it with a big one, 192 pixels on each of its two short sides. Sending the first took the CPU 69 cycles. Sending the second took about 9,730. The code was the same both times, and so were the four words. The difference is the `while` loop at the top, which waited for the GPU to finish the first triangle.

That number is no surprise if you know what a triangle costs. psx-spx has [a table of measured prices](https://psx-spx.consoledev.net/dev/ps1/gpu/drawing-timings/#v2-gpu-scph-1001-scph-7001). For a flat triangle on all but the earliest consoles, it is 50 cycles to set up, 2 for each row of pixels, and 0.52 for each pixel. Ours has 192 rows and 18,528 pixels:

    50 + 192 × 2 + 18,528 × 0.52 = 10,069 cycles

The console took 9,752 to send it and draw it, 3% less.

Waiting for the GPU to be completely free is wasteful, because it also has a waiting line. Words written to GP0 go into a **FIFO**, a queue where the first in is the first out, with [room for 16 words](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gp0-write-fifo). The GPU takes the next packet from there when it's done with the current one.

You have to watch that queue yourself. If you write to it when it's full, the GPU doesn't make you wait. The new words overwrite old ones, and the drawing is ruined. Bit 25 of GP1 can tell you if there is room:

```cpp
--8<-- "examples/sending/sending.cpp:by-queue"
```

This keeps the GPU busy, but look at what the CPU does. The queue fills up after two or three triangles. From then on, the CPU spends its time in the inner `while`, handing over a word whenever there's a free place. It moves at the speed of the GPU, and no game logic runs in the meantime.

## Letting the DMA carry the words

Chapter 1 introduced the DMA controller, which copies data without the CPU. For drawing it has [a special mode](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#linked-list-dma), made for lists of packets that are scattered all over memory.

Put one extra word in front of each packet. Its low 24 bits are the address of the next packet, and its high 8 bits say how many words this one has. The address `0xffffff` marks the end. That's a **linked list**, and the DMA can follow it. For each packet it reads the extra word, sends the words behind it to GP0, and moves on to the next address. In between it waits until the GPU is ready for more.

In psyqo, a packet with its extra word is called a **fragment**. `SimpleFragment<Prim::Triangle>` is a `head` followed by the four words of the triangle. Here is a function that links an array of them, and one that starts the DMA on the first:

```cpp
--8<-- "examples/sending/sending.cpp:by-dma"
```

The DMA controller has seven channels, one for each device or job. Each has three registers:

```cpp
--8<-- "examples/packets/packets.cpp:dma-registers"
```

Channel 2 is the one for the GPU. It takes an address, a count, which this mode doesn't use, and a control word that says "linked list, from memory to the device, go". The `dmaReleaseBarrier` before them is a message to the compiler: whatever you still have to write to memory, write it now, because someone else is about to read it.

We now have three ways of sending. We timed them on 200 triangles with short sides of 16 pixels, on four consoles. These are the cycles on the three NTSC ones, which agreed with each other. The fourth, a PAL console, was up to 5% faster.

| 200 small triangles | CPU busy | All drawn after |
|---|---|---|
| Waiting until the GPU is free | 40,300 | 40,400 |
| Waiting for room in the queue | 22,100 | 22,300 |
| Linked list and DMA | 1,320 | 23,600 |

The first way, which is also how `sendPrimitive` works, is the slowest in both columns. It loses about 90 cycles on each triangle. The GPU has finished, and the CPU still has to notice and send the next one.

The other two finish drawing at about the same time. The DMA is a little later, because the CPU links all the packets before the first one leaves. But look at the middle column. After 1,320 cycles the CPU is free, and the remaining 22,000 are yours.

Are they really free? DMA and CPU share main RAM, after all. We let the CPU do some work while the list was being sent. A loop that only used the CPU's own registers took exactly as long as before. A loop that read main RAM all the time became 2% slower. A packet of four words crosses the bus in a few cycles, and then the DMA waits for the GPU to draw it.

One warning about the size of a packet. The DMA asks the GPU if it's ready [only between packets](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gp0-write-fifo), never in the middle of one. A list entry of more than 17 words can overflow the queue while the GPU is still drawing, and you lose part of the picture. An emulator may not show this. Give each shape its own entry, and you'll never come close.

### Large or small?

The same program draws one large triangle, then cuts it into 4, 16 and up to 1024 smaller ones. They cover the same 18,528 pixels each time. The price list predicts what happens. The pixels cost the same, and every extra triangle adds its setup and its rows:

| Triangles | Short side | Predicted | Measured |
|---|---|---|---|
| 1 | 192 | 10,100 | 9,800 |
| 4 | 96 | 10,600 | 10,200 |
| 16 | 48 | 12,000 | 11,200 |
| 64 | 24 | 15,900 | 13,400 |
| 256 | 12 | 28,600 | 18,600 |
| 1024 | 6 | 73,100 | 44,600 |

The direction is right, but small triangles are cheaper than predicted, by roughly 30 to 50 cycles each. The prices in the table are for a triangle sent alone to an idle GPU. In a list the next packet is already in the queue, so it seems that part of its setup overlaps with the drawing before it. The console doesn't let us look inside to be sure.

Two things to remember for your own scenes. Large shapes cost pixels: a flat rectangle over the whole screen takes about 41,000 cycles, so about 13 of those fill the 566,000 cycles of an NTSC frame. Small shapes cost setup, and below about 12 pixels on a side you pay more for the number of triangles than for what they cover.

## What goes in front

Now we can send a lot of shapes. In what order?

A painter has the same problem as our GPU. Paint covers what was there before. So a painter starts with the sky, then adds the mountains, then the trees, and does the person in front last. Drawing from far to near is called the **painter's algorithm**, and it's how 3D scenes are drawn on this console.

It means sorting the shapes by distance in every frame. A classic sort compares elements and moves them around, and each comparison reads main RAM. For a thousand shapes that adds up. But look at what we already have. The packets are in a linked list, so nothing has to move. We only have to decide where in the list each one goes.

### A list of lists

Divide the distance into a few ranges, called **buckets**. Bucket 0 is the nearest. For each bucket, keep a small list of the packets that belong there. An array holds the start of each list. This array is the **ordering table**, or OT.

```cpp
--8<-- "examples/packets/packets.cpp:table"
```

Look at what an empty table contains. Each entry is itself a list entry with zero words, which points to the bucket below it. Bucket 3 leads to bucket 2, then 1, then 0, and then comes the end. Give this to the DMA and it walks through the whole table and draws nothing.

To insert a packet, we put it between its bucket and whatever the bucket pointed to:

```cpp
--8<-- "examples/packets/packets.cpp:insert"
```

Two assignments. The cost is the same with ten shapes or a thousand. Put a red rectangle in bucket 3, a green one in bucket 1, and a blue one in bucket 1 as well:

<figure markdown="0">
--8<-- "ordering-table.svg"
<figcaption>The table, before and after. The DMA follows the arrows, and draws what it meets.</figcaption>
</figure>

Follow the arrows on the right. Red is drawn first, then blue, then green. The empty buckets cost [nearly nothing](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gp0-write-fifo), because there is nothing to send for them.

Blue and green share a bucket, and there the last one inserted is [the first one drawn](https://psx-spx.consoledev.net/dev/ps1/gpu/depth-ordering/#inserting-entries-passing-gte-data-to-the-ot-by-software). Green was in the list when blue came in, so blue went before it, and green ends up in front. A bucket isn't sorted inside. If two shapes in the same bucket overlap, their order depends on your code, not on their distance. More buckets make this rarer, at 4 bytes each.

This is the memory itself, from the program running on a console. The addresses in yours may differ.

| Address | What it is | After the clear | After the inserts |
|---|---|---|---|
| `0x01a7f0` | red | | `0x0301a828` |
| `0x01a800` | green | | `0x0301a820` |
| `0x01a810` | blue | | `0x0301a800` |
| `0x01a820` | bucket 0 | `0x00ffffff` | `0x00ffffff` |
| `0x01a824` | bucket 1 | `0x0001a820` | `0x0001a810` |
| `0x01a828` | bucket 2 | `0x0001a824` | `0x0001a824` |
| `0x01a82c` | bucket 3 | `0x0001a828` | `0x0001a7f0` |

Start at the bottom row, where the DMA starts, and walk the list with your finger. The `03` at the front of the three rectangles is their size in words. The buckets have `00`.

### Clearing and sending

The table has to be emptied for every frame. A loop could do it, but the DMA controller has a whole channel, number 6, that [does nothing else](https://psx-spx.consoledev.net/dev/ps1/gpu/depth-ordering/#initializing-an-empty-ot-via-dma6). It starts at the last entry and works its way down. In each entry it writes the address of the one below, and in the lowest one it writes the end marker. That takes [about one cycle for each entry](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates).

```cpp
--8<-- "examples/packets/packets.cpp:clear"
```

Sending is what we did before, starting at the farthest bucket:

```cpp
--8<-- "examples/packets/packets.cpp:send"
```

psyqo uses these two channels as well, and gets an interrupt when they finish. So the program turns off their interrupts, does its own work, and turns them back on. In between is this:

```cpp
--8<-- "examples/packets/packets.cpp:build"
```

The program changes the buckets every three seconds and prints the list as the DMA sees it:

<figure class="book-screen" markdown="0">
<img src="../img/packets.png" width="720" height="540" alt="The packets program on a television. On top an orange triangle, a shaded triangle, a green quad, a zigzag line and a blue rectangle. Below, a red, a green and a blue rectangle that overlap, with green in front, beside the list of buckets and packets with their link words.">
<figcaption>The packets program on a real console (SCPH-7001), with the shapes in the buckets of the drawing above.</figcaption>
</figure>

### Where it fails

The painter's algorithm sorts whole shapes, so it can't get everything right. Think of two triangles that pass through each other. Part of each should be in front, but one of them is drawn last and wins everywhere. Three long shapes can also overlap in a circle, like the flaps of a closed cardboard box, and then no order is correct. The usual cure is to cut large shapes into smaller ones, at the price we measured. When two polygons flicker through each other in a PlayStation game, a likely cause is a sort that goes one way in one frame and the other way in the next.

## The same thing with psyqo

You won't write to the DMA registers in your own programs, because psyqo does it. The second program, `painter`, has 17 cards that turn in two rings, and a pane of glass in the middle. A card is one structure made of two quads, a dark one for the edge and a smaller one on top:

```cpp
--8<-- "examples/painter/painter.cpp:primitives"
```

These are the members of the scene. Ignore the `[2]` for now.

```cpp
--8<-- "examples/painter/painter.cpp:members"
```

And this is the start of its frame code:

```cpp
--8<-- "examples/painter/painter.cpp:frame"
```

`placeOf` works out where a card is at this moment, how large it looks, and its bucket, and `setDiamond` puts the four corners around that place. `insert` does the two assignments you know. It also moves a bucket that is out of range to the nearest valid one. `chain` adds something to the list for the next frame. The program chains the fill that clears the screen first, so it's drawn first. After the loop, it chains the table:

```cpp
--8<-- "examples/painter/painter.cpp:chain"
```

Nothing is sent yet. When `frame` returns, psyqo waits for the vertical blank, swaps the buffers and starts the DMA on the list. When the list has been sent, it clears the table with channel 6, so you never call `clear` yourself.

An `OrderingTable<64>` has 65 entries. The extra one, below bucket 0, is where psyqo attaches whatever you chain after the table. The program's text goes there.

### Glass comes later

What about the glass? A **semi-transparent** shape mixes its color with [the pixel that is already there](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#semi-transparency). For that to look right, everything behind it must have been drawn, and nothing in front. So it goes into the table like everything else, at its own distance:

```cpp
--8<-- "examples/painter/painter.cpp:glass"
```

There are four ways of mixing, and the choice isn't part of the rectangle's packet. It is a setting of the GPU that stays until something changes it. That is why `Glass` has a `TPage` word before the rectangle. In a sorted list you can't know what came before you, so a fragment that needs a setting should bring it along.

Mixing means reading VRAM as well as writing it, so it costs more. The full-screen rectangle that takes 41,000 cycles takes about 62,000 when it's semi-transparent.

Every four seconds, the program puts everything into bucket 0. The code is the same and the shapes are the same. Only the order is lost:

<figure class="book-screen" markdown="0">
<img src="../img/painter.png" width="720" height="540" alt="The painter program on a television: two rings of colored cards seen from above at an angle. Near cards cover far ones, and a pane of glass tints the cards behind it.">
<figcaption>Sorted. The glass tints the cards behind it, and the near cards cover the glass.</figcaption>
</figure>

<figure class="book-screen" markdown="0">
<img src="../img/painter-unsorted.png" width="720" height="540" alt="The same program with everything in bucket 0: some far cards cover near ones, and no card is tinted by the glass, which was drawn before all of them.">
<figcaption>Everything in one bucket. Some far cards cover near ones, and the glass, inserted last, is behind them all.</figcaption>
</figure>

## Two of everything

Now for that `[2]`. After the swap, psyqo starts the DMA and calls your `frame` method without waiting for the drawing to finish. That is the whole point, since the CPU can work while the GPU draws. But it means that the GPU is reading the list from the last frame while you build the next one.

If both were the same list, you would be rewriting packets under the DMA's nose. You would move a corner of a card that is about to be drawn, or change a link the DMA is about to follow. So there are two sets of everything the DMA reads. One is yours to fill, and the other belongs to the GPU:

<figure markdown="0">
--8<-- "two-sets.svg"
<figcaption>Each set is filled in one frame, drawn in the next, and visible in the one after that.</figcaption>
</figure>

`getParity` returns 0 or 1, and changes at every swap. Use it to pick the set, for the table and for every fragment you put in it. The double buffer from chapter 4 protects the picture while it's drawn, and this one protects the instructions for drawing it.

You can see what happens without this. We changed one line of `painter`, so that both frames used set 0, and ran it on a console. It drew the first card and never got any further.

Look at `insert` again to see why. The first card goes into the farthest bucket. When the next frame begins, the DMA has barely started on the list. The table hasn't been cleared, and that bucket still points to the same card. The CPU inserts the card again, and gives it the old content of the bucket as its link. Now the card links to itself. The DMA goes around in a circle, and the program waits for the end of a list that has no end.

In PCSX-Redux, the same broken program looks perfect. The transfer there is over before the CPU gets a chance to interfere.

The price is memory, twice the packets, and one frame of delay between your code and the screen.

## Running it

Download [packets](/play/packets.ps-exe), [painter](/play/painter.ps-exe) and [sending](/play/sending.ps-exe), or build them from [their](https://github.com/ps1dev/learn/tree/main/examples/packets) [three](https://github.com/ps1dev/learn/tree/main/examples/painter) [sources](https://github.com/ps1dev/learn/tree/main/examples/sending). `sending` does the measurements. As before, its numbers only mean something on a real console. If you'd like to see the same hardware driven without psyqo, ps1-bare-metal has programs for [the linked list](https://github.com/spicyjpeg/ps1-bare-metal/tree/main/src/03_dmaChain) and [the ordering table](https://github.com/spicyjpeg/ps1-bare-metal/tree/main/src/07_orderingTable).

## Try it

1. Write down the three words of a blue rectangle, 40 wide and 48 high, with its corner at x = 264, y = 40. The color is red `0x40`, green `0x70`, blue `0xe8`.
2. In `packets`, the shapes are inserted in the order red, green, blue. Turn the loop around, so that blue comes first. Which rectangle is in front in the first of the three arrangements?
3. How many full-screen semi-transparent rectangles could you draw in one NTSC frame, if you drew nothing else? Take 0.78 cycles for each pixel, 8 for each row and 50 for the setup.
4. In `painter`, don't insert the glass into the table. Write `gpu().chain(glass)` after `gpu().chain(table)` instead. What changes on the screen?

??? question "Answers"

    **1.** `0x60e87040`, `0x00280108`, `0x00300028`. The first byte is `0x60` for a rectangle, followed by blue, green and red. The second word is the corner, with y first. The third is the size, with the height first.

    **2.** Blue. Green and blue share bucket 1, and the last one inserted is drawn first. That is now green, so blue covers it. Red is alone in bucket 3 and stays behind both.

    **3.** One costs 50 + 240 × 8 + 76,800 × 0.78 = 61,874 cycles. A frame has 566,000, so 9 fit. A console took 62,200 for one, which gives the same answer.

    **4.** The glass is now drawn after every card, so it tints the near cards too, and seems to float in front of everything. Drawing all transparent shapes last is only right when nothing solid is in front of them.

The rectangles in this chapter have one flat color. In the next one, we cover them with pictures.
