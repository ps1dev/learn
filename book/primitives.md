---
title: Primitives, ordering tables and DMA
description: What a drawing command looks like word by word, how to send thousands of them without waiting, and how to decide what ends up in front.
image: img/painter.png
---

<p class="book-chapter">Chapter 5</p>

# Primitives, ordering tables and DMA

Draw a red rectangle, then a green one that overlaps it. Which one is in front?

The green one, because it was drawn last. The GPU stores the color of each pixel, [but not its distance](https://psx-spx.consoledev.net/dev/ps1/gpu/depth-ordering/#absent-depth-buffer). It can't tell that a shape was meant to be far away. Putting things in the right order is the job of your program, in every frame, for every shape on the screen.

First we need to know what those shapes are to the GPU, so we start with one triangle.

## One triangle, four words

Everything you draw goes through GP0, the GPU's first register. GP1, the second one, takes the display commands of chapter 4. When you read it, it tells you what the GPU is doing.

```cpp
--8<-- "examples/packets/packets.cpp:registers"
```

Here is an orange triangle, written to GP0 by hand:

```cpp
--8<-- "examples/packets/packets.cpp:by-hand"
```

The `while` reads bit 26 of GP1, which is 1 when the GPU is free. Then come four words, and the triangle is on the screen. A shape that the GPU can draw is called a **primitive**, and the words that describe it are a **packet**. This is what is in ours:

<figure markdown="0">
--8<-- "triangle-packet.svg"
<figcaption>The four words, decoded. The orange part tells the GPU what kind of shape to draw.</figcaption>
</figure>

The top byte of the first word is the command. Its first three bits [choose the kind of primitive](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gpu-command-summary): 1 for a polygon, 2 for a line, 3 for a rectangle. The other five are [options of the polygon](https://psx-spx.consoledev.net/dev/ps1/gpu/render-polygon-commands/), and here they are all off. The ones about textures belong to the next chapter, and we'll get to transparency further down. The rest of the word is the color, with 8 bits each for blue, green and red.

Then there is one word for each corner, with y in the upper half and x in the lower half. Both can be negative. They count from the drawing offset of chapter 4, so the same packet works in either of the two buffers.

You won't want to write a game in hexadecimal. This is the same triangle with psyqo:

```cpp
--8<-- "examples/packets/packets.cpp:with-psyqo"
```

A `psyqo::Prim::Triangle` is a structure of exactly four words, with the same content. `gpu().sendPrimitive(triangle)` waits for the GPU and copies the words to GP0, as we did by hand. The program for this section, `packets`, draws the triangle by hand on even frames and with psyqo on odd ones, and it doesn't flicker.

## The other shapes

The options in the command byte give you other kinds of polygon. One of them is **Gouraud shading**, named after Henri Gouraud. Each corner has its own color, and the GPU blends them across the triangle:

```cpp
--8<-- "examples/packets/packets.cpp:gouraud"
```

The packet is now six words, because the second and third corners each bring a color. These are the shapes you'll use most, without a texture:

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

The last word of a chain is `0x50005000`, which tells the GPU that no more corners follow.

Some rules for drawing with them:

- A **quad** is [drawn as two triangles](https://psx-spx.consoledev.net/dev/ps1/gpu/render-polygon-commands/#notes), corners 1, 2, 3 and then 2, 3, 4. Give the corners in the order of a Z: top left, top right, bottom left, bottom right. If you give them in the order you'd walk around the edge, you get a bow tie.
- A **polygon** leaves out the pixels on its right and bottom edges. Two triangles that share an edge therefore don't draw it twice. A **line** [includes its last pixel](https://psx-spx.consoledev.net/dev/ps1/gpu/render-line-commands/#note).
- A **rectangle** is [always upright](https://psx-spx.consoledev.net/dev/ps1/gpu/render-rectangle-commands/) and has one color. Its second word is the top left corner. Its third is the size, with the height in the upper half and the width in the lower half.
- No edge of a polygon can be [longer than 1023 pixels across or 511 down](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#vertex-parameter-for-polygon-line-rectangle-commands). The GPU skips a triangle that breaks this, and nothing tells you.

Textures add more words to polygons and rectangles, as you'll see in the next chapter.

## The GPU is a queue

The GPU works on its own. Once it has a packet it draws, and the CPU can go on. What happens if you send a second triangle right after the first?

We tried it with a big one, 192 pixels on each of its two short sides. Sending the first took the CPU 69 cycles. Sending the second took about 9,730. The code was the same both times, and so were the four words. The second time, the `while` loop at the top had to wait for the GPU to finish the first triangle.

Can we predict that number? Chapter 4 took the price of a rectangle from [a table of measured prices](https://psx-spx.consoledev.net/dev/ps1/gpu/drawing-timings/#v2-gpu-scph-1001-scph-7001) in psx-spx. For a flat triangle, the table says 50 cycles to set up, 2 for each row of pixels, and 0.52 for each pixel.[^v0] Ours has 192 rows and 18,528 pixels:

    50 + 192 × 2 + 18,528 × 0.52 = 10,069 cycles

We also timed the triangle alone, from sending it to the last pixel. That took 9,752 cycles, 3% less than the table says.

[^v0]: The SCPH-1000, the first model sold in Japan, has an older GPU with [prices of its own](https://psx-spx.consoledev.net/dev/ps1/gpu/drawing-timings/#v0-gpu-scph-1000).

The CPU doesn't have to wait until the GPU is completely free. Words written to GP0 go into a **FIFO**, a queue where the first in is the first out, with [room for 16 words](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gp0-write-fifo). When the GPU is done with one packet, it takes the next from there.

You have to watch that queue yourself. If you write to it when it's full, the GPU doesn't make you wait. The new words overwrite old ones, and the drawing is ruined. Bit 25 of GP1 can tell you if there is room, once you've asked for that by writing `0x04000001` to GP1:

```cpp
--8<-- "examples/sending/sending.cpp:by-queue"
```

Each `Packet` here is a triangle with one extra word in front, called `head`. The next section uses it, and here we skip it.

The GPU always has something to do now. The CPU doesn't gain much, though. Bit 25 is careful and says no [once nine words are waiting](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gp0-write-fifo), so after two or three triangles the CPU is back in the inner `while`. From then on it hands over a few words each time the GPU finishes a triangle. No game logic runs in the meantime.

## Letting the DMA carry the words

Chapter 1 introduced the DMA controller, which copies data without the CPU. For drawing it has [a special mode](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#linked-list-dma), made for lists of packets that are scattered all over memory.

Put one extra word in front of each packet. Its low 24 bits are the address of the next packet, and its high 8 bits say how many words this one has. The address `0xffffff` marks the end. That's a **linked list**, and the DMA can follow it. For each packet it reads the extra word, sends the words behind it to GP0, and moves on to the next address. Before each packet, it waits until the GPU is ready for more.

In psyqo, one or more packets behind such a word are called a **fragment**. `SimpleFragment<Prim::Triangle>` is a `head` followed by the four words of the triangle, and that's what `Packet` is. Here is a function that links an array of them, and one that starts the DMA on the first. `dmaAddress` keeps the low 24 bits of a pointer:

```cpp
--8<-- "examples/sending/sending.cpp:by-dma"
```

The DMA controller has seven channels, one for each device or job. Each has three registers:

```cpp
--8<-- "examples/packets/packets.cpp:dma-registers"
```

Channel 2 is the one for the GPU. It takes an address, a count, which this mode doesn't use, and a control word that says "linked list, from memory to the device, go". Before that, `startDma` waits for bit 28 of GP1, which says that the GPU can take a transfer, and writes `0x04000002` to GP1, so that the GPU asks the DMA for its words.

The `dmaReleaseBarrier` is a message to the compiler: whatever you still have to write to memory, write it now, because someone else is about to read it.

We now have three ways of sending. We timed them on 200 triangles with short sides of 16 pixels, on four consoles. These are the cycles on the three NTSC ones, which agreed with each other. The fourth, a PAL console, was up to 5% faster. We ran each test several times and kept the fastest run.

| 200 small triangles | CPU busy | All drawn after |
|---|---|---|
| Waiting until the GPU is free | 40,300 | 40,400 |
| Waiting for room in the queue | 22,100 | 22,300 |
| Linked list and DMA | 1,320 | 23,600 |

The first way, which is also how `sendPrimitive` works, is the slowest in both columns. It loses about 90 cycles on each triangle. About half of that is the time the CPU needs to notice that the GPU is free, and to send the next packet. The rest seems to be setup that the GPU can do early when the next packet is already in the queue. We'll see the same effect again below.

The other two finish drawing at about the same time. The DMA is a little later, because the CPU links all the packets before the first one leaves. But the CPU is done after 1,320 cycles. The remaining 22,000 are yours.

Are they really free? DMA and CPU share main RAM, after all. We let the CPU do some work while a list of 200 triangles was being sent, this time with sides of 32 pixels. A loop that only used the CPU's own registers took exactly as long as before. A loop that read main RAM all the time became 2% slower. A packet of four words crosses the bus in a few cycles, and then the DMA waits for the GPU to draw. Smaller triangles use the bus more often, so they would slow that loop down a bit more.

There is a limit on the size of a packet. The DMA asks the GPU if it's ready [only between list entries](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gp0-write-fifo), never in the middle of one. An entry of more than 17 words can overflow the queue while the GPU is still drawing, and you lose part of the picture. An emulator may not show this. Every shape in our table fits, except a chain of more than 14 lines. Cut longer chains in two, and don't pack many shapes into one entry.

### Large or small?

The same program draws one large triangle, then cuts it into 4, 16 and up to 1024 smaller ones. They cover the same 18,528 pixels each time. From the price list we can predict what happens. The pixels cost the same, and every extra triangle adds its setup and its rows:

| Triangles | Short side | Predicted | Measured |
|---|---|---|---|
| 1 | 192 | 10,100 | 9,800 |
| 4 | 96 | 10,600 | 10,200 |
| 16 | 48 | 12,000 | 11,200 |
| 64 | 24 | 15,900 | 13,400 |
| 256 | 12 | 28,300 | 18,600 |
| 1024 | 6 | 72,100 | 44,600 |

Cutting costs time, as predicted, but less of it. From 16 triangles up, each one is roughly 25 to 50 cycles cheaper than the prediction. The prices are for a triangle sent alone to an idle GPU, and the setup price is only [accurate to about 30 cycles](https://psx-spx.consoledev.net/dev/ps1/gpu/drawing-timings/#notes). In a list, the next packet is already in the queue, so it seems that part of its setup overlaps with the drawing before it. We can't look inside the GPU to be sure.

For your own scenes, remember that large shapes cost pixels. A flat rectangle over the whole screen takes 50 + 240 × 2 + 76,800 × 0.53 cycles, about 41,000. The 566,000 cycles of an NTSC frame have room for 13 of those. Small shapes cost setup. In the table, at 12 pixels on a side, half of the time goes to the pixels and the other half to the number of triangles. Below that, the number of triangles is most of what you pay.

## What goes in front

Now we can send a lot of shapes. In what order?

A painter has the same problem as our GPU, because paint covers what was there before. So a painter starts with the sky, then adds the mountains, then the trees, and does the person in front last. Drawing from far to near is called the **painter's algorithm**, and it's how 3D scenes are drawn on this console.

It means sorting the shapes by distance in every frame. A good sort of a thousand shapes makes about 9,000 comparisons. If each of them reads one word from main RAM, at 7 cycles, that is 63,000 cycles, a ninth of the frame, before anything has moved.

We can do better, because the packets are already in a linked list. The DMA goes wherever the links lead, so the packets can stay where they are in memory. We only have to decide where in the list each one goes.

### A list of lists

Divide the distance into a few ranges, called **buckets**. Bucket 0 is the nearest. For each bucket, keep a small list of the packets that belong there. An array holds the start of each list. This array is the **ordering table**, or OT.

```cpp
--8<-- "examples/packets/packets.cpp:table"
```

In an empty table, each bucket is itself a list entry with zero words, which points to the bucket below it. Bucket 3 leads to bucket 2, then 1, then 0, and then comes the end. Give this to the DMA and it walks through the whole table and draws nothing.

To insert a packet, we put it between its bucket and whatever the bucket pointed to:

```cpp
--8<-- "examples/packets/packets.cpp:insert"
```

That is two assignments, whether the table holds ten shapes or a thousand. Now put a red rectangle in bucket 3, a green one in bucket 1, and a blue one in bucket 1 as well:

<figure markdown="0">
--8<-- "ordering-table.svg"
<figcaption>The table, before and after. The DMA follows the arrows and sends what it finds.</figcaption>
</figure>

In the table on the right, red is drawn first, then blue, then green. The empty buckets cost [nearly nothing](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#gp0-write-fifo), because there is nothing to send for them.

Blue and green share a bucket, and there the last one inserted is [the first one drawn](https://psx-spx.consoledev.net/dev/ps1/gpu/depth-ordering/#inserting-entries-passing-gte-data-to-the-ot-by-software). Green was in the list when blue came in, so blue went before it, and green ends up in front. If two shapes in the same bucket overlap, the order in which your code inserts them decides, and their distance has no say. More buckets make this rarer, at 4 bytes each.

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

Start at the bottom row, where the DMA starts, and follow the list with your finger. The `03` at the front of the three rectangles is their size in words. The buckets have `00`.

### Clearing and sending

The table has to be emptied for every frame. A loop could do it, but the DMA controller has a whole channel, number 6, that [does nothing else](https://psx-spx.consoledev.net/dev/ps1/gpu/depth-ordering/#initializing-an-empty-ot-via-dma6). It starts at the last entry and works its way down. In each entry it writes the address of the one below, and in the lowest one it writes the end marker. That takes [about one cycle for each entry](https://psx-spx.consoledev.net/dev/ps1/system/dmachannels/#dma-transfer-rates).

```cpp
--8<-- "examples/packets/packets.cpp:clear"
```

`dmaAcquireBarrier` is the other message to the compiler: whatever you remember from memory, read it again, because someone else has changed it.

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

The painter's algorithm sorts whole shapes, so it can't get everything right. Take two triangles that pass through each other. Part of each should be in front, but one of them is drawn last and covers the other everywhere. Three long shapes can also overlap in a circle, like the flaps of a closed cardboard box, and then no order is correct. The usual cure is to cut large shapes into smaller ones, at the price we measured. When two polygons flicker through each other in a PlayStation game, a likely cause is a sort that goes one way in one frame and the other way in the next.

## The same thing with psyqo

In your own programs, psyqo writes to the DMA registers for you. The second program, `painter`, has 17 cards that turn in two rings, and a pane of glass in the middle. A card is one structure made of two quads, a dark one for the edge and a smaller one on top. Both travel in one list entry of 10 words. The glass is a setting followed by a rectangle, and we'll come to that setting soon:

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

`chain` adds something to the list for the next transfer. The program chains the fill that clears the screen first, so it's drawn first. A fill ignores the drawing offset, and this one will run after the buffers have been swapped, so `getNextClear` aims it at the buffer we'll be drawing into then.

`placeOf` works out where a card is at this moment, how large it looks, and its bucket, and `setDiamond` puts the four corners around that place. `insert` does the two assignments you know. It also moves a bucket that is out of range to the nearest valid one.

After the loop, the program chains the table:

```cpp
--8<-- "examples/painter/painter.cpp:chain"
```

Nothing has been sent yet. That happens in `flip()`, which chapter 3 described. After your `frame` returns, it waits for a vertical blank, if none has passed since the last flip, swaps the buffers and starts the DMA on the list. When the list has been sent, it clears the table with channel 6, so you never call `clear` yourself.

An `OrderingTable<64>` has 65 entries. The extra one, below bucket 0, is where psyqo attaches whatever you chain after the table. The program's text goes there.

### Glass comes later

A **semi-transparent** shape mixes its color with [the pixel that is already there](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#semi-transparency). For our glass to look right, everything behind it must have been drawn already, and nothing in front of it. So it goes into the table like everything else, at its own distance:

```cpp
--8<-- "examples/painter/painter.cpp:glass"
```

`setSemiTrans` turns on one of the options in the command byte. There are four ways of mixing, and the choice between them isn't in the rectangle's packet. It is a setting of the GPU that stays until something changes it. That is why `Glass` has a `TPage` word before the rectangle. In a sorted list you can't know which shape came before yours, so a fragment that needs a setting should bring it along.

Mixing means reading VRAM as well as writing it, so it costs more. The full-screen rectangle that takes 41,000 cycles takes about 62,000 when it's semi-transparent.

The program sorts for four seconds, then puts everything into bucket 0 for four seconds, and starts over. The shapes are the same in both halves:

<figure class="book-screen" markdown="0">
<img src="../img/painter.png" width="720" height="540" alt="The painter program on a television: two rings of colored cards seen from above at an angle. Near cards cover far ones, and a pane of glass tints the cards behind it.">
<figcaption>Sorted. The glass tints the cards behind it, and the near cards cover the glass.</figcaption>
</figure>

<figure class="book-screen" markdown="0">
<img src="../img/painter-unsorted.png" width="720" height="540" alt="The same program with everything in bucket 0: some far cards cover near ones, and no card is tinted by the glass, which was drawn before all of them.">
<figcaption>Everything in one bucket. Some far cards cover near ones, and the glass, inserted last, is behind them all.</figcaption>
</figure>

## Two of everything

Now for that `[2]`. After the swap, psyqo starts the DMA and calls your `frame` method without waiting for the drawing to finish. That way the CPU works while the GPU draws. It also means that the DMA is still reading the last list while you build the next one.

With only one set, you would be rewriting packets while the DMA reads them. You could move a corner of a card that is about to be drawn, or change a link that the DMA is about to follow. So there are two sets of everything the DMA reads. You fill one while the GPU draws from the other:

<figure markdown="0">
--8<-- "two-sets.svg"
<figcaption>Each set is filled in one frame, drawn in the next, and visible in the one after that.</figcaption>
</figure>

`getParity`, from chapter 4, changes at every swap. Use it to pick the set, for the table and for every fragment you put in it.

The price is twice the memory for packets, and one more frame of delay between your code and the screen, on top of the one from double buffering.

### With one set

What if you forget? We changed one line of `painter`, so that every frame used set 0, and ran it on an SCPH-7001. The television showed a single card that didn't move.[^onecard]

The program was still running. It was inside `flip()`, waiting for the DMA to finish. We gave it a timer that prints the list over the serial cable when nothing has moved for a second. Eight of the 17 cards had their own address as their link. The other nine were linked in pairs, each to its partner and back, one of them with the glass. No card led to the end of the list any more. The address register of channel 2 showed where the DMA was: in a ring of two cards and a bucket. An SCPH-5501 printed the same links and the same ring.

Look at `insert` again to see how that happens. Say a card is alone in bucket 63. In the next frame the CPU inserts it again. The DMA hasn't finished with the list, so the table hasn't been cleared, and bucket 63 still points to this same card. `insert` gives the card the old content of the bucket as its link, and that is the card's own address. When two cards share a bucket, they end up pointing at each other in the same way.

Then the DMA reaches one of these cards and goes around in a circle. It draws the same shapes again and again, and `flip()` waits for the end of a list that has no end.

In PCSX-Redux, the same broken program looks perfect. There the whole transfer happens at the moment you start it, so the CPU never gets the chance to change a link halfway. Test on a console when you can, and if a program freezes there and nowhere else, check first that everything you chain has two copies.

[^onecard]: That card is from the very first list. In the version of psyqo we used, the constructor of an ordering table puts an end marker in every bucket, so the first list ends after the first bucket with something in it. Channel 6 links the buckets properly after each transfer, so later lists are complete.

## Running it

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/packets.ps-exe">Run packets</a>
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/painter.ps-exe">Run painter</a>
</p>

Download [packets](/play/packets.ps-exe), [painter](/play/painter.ps-exe) and [sending](/play/sending.ps-exe), or build them from [their](https://github.com/ps1dev/learn/tree/main/examples/packets) [three](https://github.com/ps1dev/learn/tree/main/examples/painter) [sources](https://github.com/ps1dev/learn/tree/main/examples/sending). `sending` does the measurements, and its numbers only mean something on a real console. To see the same hardware driven without any library, ps1-bare-metal has programs for [the linked list](https://github.com/spicyjpeg/ps1-bare-metal/tree/main/src/03_dmaChain) and [the ordering table](https://github.com/spicyjpeg/ps1-bare-metal/tree/main/src/07_orderingTable).

## Try it

1. Write down the three words of a blue rectangle, 40 wide and 48 high, with its corner at x = 264, y = 40. The color is red `0x40`, green `0x70`, blue `0xe8`.
2. In `packets`, the shapes are inserted in the order red, green, blue. Turn the loop around, so that blue comes first. An `unsigned` counter is never below zero, so write the loop as `for (unsigned i = c_shapes; i-- > 0;)`. Which rectangle is in front in the first of the three arrangements?
3. How many full-screen semi-transparent rectangles could you draw in one NTSC frame, if you drew nothing else? Take 0.78 cycles for each pixel, 8 for each row and 50 for the setup.
4. In `painter`, don't insert the glass into the table. Write `gpu().chain(glass)` after `gpu().chain(table)`. What changes on the screen, in the sorted half and in the other?

??? question "Answers"

    **1.** `0x60e87040`, `0x00280108`, `0x00300028`. The first byte is `0x60` for a rectangle, followed by blue, green and red. The second word is the corner, with y in the upper half. The third is the size, with the height in the upper half: 48 is `0x30` and 40 is `0x28`.

    **2.** Blue. Green and blue share bucket 1, and the last one inserted is drawn first. That is now green, so blue covers it. Red is alone in bucket 3 and stays behind both.

    **3.** One costs 50 + 240 × 8 + 76,800 × 0.78 = 61,874 cycles. A frame has 566,000, so 9 fit. A console took about 62,200 for one, and that also gives 9.

    **4.** The glass is now drawn after every card, so it tints the near cards too, and seems to float in front of everything. It does so in the unsorted half as well, where it used to be behind them all. Drawing the transparent shapes last is only right when nothing solid is in front of them.

The rectangles in this chapter have one flat color. In the next one, we cover them with pictures.
