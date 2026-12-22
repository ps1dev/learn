---
title: Texture pages and palettes
description: How the GPU reads a picture out of VRAM, how a few colors share one image, why textures bend on this console, and what makes the texture cache miss.
---

<p class="book-chapter">Chapter 6</p>

# Texture pages and palettes

The rectangles in chapter 5 had one flat color. Here is one with a picture on it:

```cpp
--8<-- "examples/palettes/palettes.cpp:sprite"
```

That draws a 32 by 32 enemy. The picture it reads is 1024 bytes. The program for this chapter draws five of these enemies in five colors, a drifting ghost, and a band of water, and every one of them reads the same 1024 bytes. To see how, we start with the picture itself.

## Texels and pixels

A **texel** is one dot of a texture, the thing a texture is made of. A pixel is one cell of VRAM, the 16-bit cell from chapter 4. The two are not the same size.

The GPU stores a texture in VRAM, so it has to pack texels into those 16-bit cells. It can do that in [three ways](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-bitmaps):

- **15-bit**, one texel per cell. The texel is a color, five bits each for red, green and blue, exactly like a framebuffer pixel.
- **8-bit**, two texels per cell. Each texel is a number from 0 to 255, an index into a table of colors.
- **4-bit**, four texels per cell. Each texel is a number from 0 to 15, an index into a table of 16 colors.

The indexed modes do not hold colors. They hold numbers that name a color in a separate table, which we come to in a moment. That is where the savings come from. The enemy is 4-bit, so its 64 by 32 texels take 64 × 32 / 4 = 512 cells, 1024 bytes.

The same picture costs four times as much in 15-bit as in 4-bit. A texture that is 256 texels on a side shows this at its clearest:

| Mode | Texels per cell | 256 x 256 texels | Cells across |
|---|---|---|---|
| 4-bit | 4 | 32 KB | 64 |
| 8-bit | 2 | 64 KB | 128 |
| 15-bit | 1 | 128 KB | 256 |

The last column is the one to keep in mind. A 256-texel-wide image is 64 cells wide at 4-bit, 128 at 8-bit, 256 at 15-bit. The height is 256 cells in every mode. So a 4-bit texture is a tall, thin block in VRAM, and you read it as if it were four times wider than it is stored.

## The texture page

The GPU does not let a textured primitive point anywhere in VRAM. It reads texels out of a window called a **texture page**: a region [256 texels wide and 256 texels tall](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-bitmaps). Every texel a primitive uses comes from inside its page.

Why 256? Because a textured primitive gives each corner a texture coordinate, a **U** across and a **V** down, and each of these is [one byte](https://psx-spx.consoledev.net/dev/ps1/gpu/render-rectangle-commands/). A byte counts from 0 to 255. There is no room to name a 257th texel, so the page is as large as the coordinates can reach.

A page cannot start at any cell. Its left edge is [a multiple of 64 cells](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#gp0e1h-draw-mode-setting-aka-tpage), and its top edge is 0 or 256. That divides the 1024 by 512 sheet into a grid of pages, sixteen across and two down. This is the grid chapter 4 promised to explain: a texture block starts at row 0 or row 256 because a texture page does, and the free space was measured in those blocks so that whole pages would fit.

A page is 256 cells wide whatever the color mode, so what fills it depends on the mode. At 4-bit, 256 cells hold 1024 texels across, so one page can hold a 1024 by 256 texel sheet, or sixteen 64-wide enemies side by side. At 15-bit, 256 cells hold 256 texels, and the page is full at one 256 by 256 image.

<figure markdown="0">
--8<-- "texture-page.svg"
<figcaption>Two framebuffers on the left, one texture page on the right. The shaded strip is a 4-bit image, 256 texels across but only 64 cells wide. Its palette sits in a free strip, one row high.</figcaption>
</figure>

## The palette

An indexed texel is a number, and the number means nothing until a table turns it into a color. That table is the **CLUT**, the color lookup table, and most people call it a palette.

The GPU keeps the palette in VRAM too, as [a row of cells](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-palettes-clut-color-lookup-table). A 4-bit texture reads a palette of 16 cells, one for each value a texel can take. An 8-bit texture reads 256. Each cell is a 15-bit color, the same layout as a framebuffer pixel. So a 4-bit palette is 32 bytes, and an 8-bit one is 512.

A palette also has to be aligned. Its left edge is [a multiple of 16 cells](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#clut-attribute-color-lookup-table-aka-palette), and its row can be anywhere from 0 to 511. A row is one cell high, which is why chapter 4 put palettes in the 16-cell strips left over under the framebuffers. Sixteen 4-bit palettes fit in one row of such a strip.

Nothing in VRAM says which cells are a texture and which are a palette. The same bytes could be read either way. What a region is depends only on the command that reads it.

## Naming the page and the palette

A textured primitive carries two extra pieces of information: which page its texels are in, and which palette turns them into colors. Each is packed into one 16-bit word.

The **page word** names the page and the color mode. psyqo builds it through `TPageAttr`:

- bits 0 to 3, the page's left edge in units of 64 cells, so 0 to 15;
- bit 4, the page's top edge, 0 or 256;
- bits 5 and 6, the semi-transparency mode, which we meet below;
- bits 7 and 8, the color mode: 0 for 4-bit, 1 for 8-bit, 2 for 15-bit.

The **palette word** names the palette's position: its left edge in units of 16 cells in the low 6 bits, and its row in the next 9. psyqo's `ClutIndex` takes an ordinary vertex and does the division for you, rounding the x down to a multiple of 16.

A sprite is the simplest textured primitive. It is the rectangle from chapter 5 with a texture coordinate and a palette added. The `drawEnemy` at the top of the chapter fills one in: `texInfo.clut` is the palette word, built by `ClutIndex` from a plain vertex, and `texInfo.u` and `texInfo.v` are the top-left corner of the picture inside the page.

A sprite has no page word of its own. A [sprite takes its page](https://psx-spx.consoledev.net/dev/ps1/gpu/render-rectangle-commands/) from the last page word the GPU was given, which the program sends once per frame:

```cpp
--8<-- "examples/palettes/palettes.cpp:page"
```

A textured polygon is different: it carries its page word inside itself, in the second texture coordinate, because a sorted list can send its triangles in any order and each one has to stand alone. We use that in the affine example later.

## One texture, many palettes

Now the trick from the start of the chapter. The enemy's texels are fixed, but the palette they point into is not. Draw the enemy with one palette and it is green. Point the same sprite at a different palette and the same texels become a different set of colors. The picture is 1024 bytes; a palette is 32.

The art is a 4-bit PNG, drawn by hand and converted by a small script in the repository, `tools/png2tex.py`, which packs the texels four to a cell and writes the 16 colors in the GPU's format. Four of those colors are the body of the enemy. To recolor it, the program copies the artist's palette and overwrites those four:

```cpp
--8<-- "examples/palettes/palettes.cpp:palettes"
```

It uploads the texture once and each palette once, with `uploadToVRAM`, the same DMA transfer chapter 4 used for pixels. A palette is a one-row rectangle:

```cpp
--8<-- "examples/palettes/palettes.cpp:upload"
```

Five enemies then draw from five palettes with the one texture. A sixth palette makes the flash when an enemy is hit, by filling all 16 colors with white. The test build reads each enemy back from VRAM and checks every pixel against the palette entry its texel names. On an SCPH-7001 and an SCPH-1001, all 6144 checked pixels matched.

### Palette animation

If changing the palette changes the colors, then changing it every frame animates them, without touching a single texel. The water at the bottom of the screen is a 4-bit texture whose values run from 1 to 8. Each frame the program writes a palette that rotates eight shades of blue through those eight values:

```cpp
--8<-- "examples/palettes/palettes.cpp:cycle"
```

The texels never move. The wave travels because the color under each value shifts by one place per frame. This is how PlayStation games made waterfalls flow and lights pulse for almost no cost: one 32-byte upload, and the GPU redraws nothing it did not already draw.

## Transparent black and semi-transparency

Look again at the enemy. It is round, but a sprite is a rectangle. The corners are not drawn, and they are not drawn because of a rule about the color zero.

In a texture, [color 0 is transparent](https://psx-spx.consoledev.net/dev/ps1/gpu/video-memory-vram/#texture-color-black-limitations). For an indexed texture it is palette entry 0; for a 15-bit texture it is the cell value `0x0000`. Where a texel is 0, the GPU draws nothing and the pixel behind it shows through. The enemy's background is palette entry 0, so the corners of its rectangle vanish.

The cost of this rule is that a texture cannot hold ordinary black, because black is `0x0000` and `0x0000` is the hole. To draw a solid black texel you use `0x8000`: black with bit 15 set. That bit 15 is the **semi-transparency flag**, and what it does depends on the primitive.

Bit 15 of a texel, or of a palette entry for an indexed texture, marks that texel as semi-transparent. If the primitive is opaque, the flag is ignored and `0x8000` is solid black. If the primitive is drawn with its own semi-transparency bit set, then every texel whose flag is on is [mixed with the pixel behind it](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#semi-transparency) instead of replacing it. There are four blend modes; the default adds half the new color to half the old.

The ghost uses this. Its palette is built from the enemy's, with bit 15 set on every color except the eyes:

```cpp
--8<-- "examples/palettes/palettes.cpp:ghost"
```

Drawn with `setSemiTrans()`, its body is half-transparent and lets the scene behind it through, while the eyes, whose flag is off, stay solid. The test build reads the ghost back where it overlaps an enemy and confirms each blended pixel is the half-and-half of the two colors.

Semi-transparency costs time, because the GPU has to read each pixel before it writes it. We measure that cost in chapter 5's terms below.

## The texture window

The water is one row of enemies wide but has to cover the whole screen. The program stores a small texture and repeats it across the sprite with the **texture window**.

The window command, [GP0(E2h)](https://psx-spx.consoledev.net/dev/ps1/gpu/rendering-attributes/#gp0e2h-texture-window-setting), gives a mask and an offset, both in units of 8 texels. The GPU replaces the high bits of every U and V with the offset and keeps only the low bits named by the mask. The effect is that the texture coordinate wraps inside a small box, so a 32-texel tile repeats across a 320-pixel sprite:

```cpp
--8<-- "examples/palettes/palettes.cpp:window"
```

psyqo has no type for this command, so the program sends the raw word. The window stays set until it is changed, so the code turns it off again afterward with a zero mask, which means the full 256 by 256 page.

## Why textures bend

Set a textured quad at an angle, so that one edge is near and the other is far, and the texture on it will not look right. Straight lines in the picture curve. The affine example shows this with a brick corridor: two walls running away from you, one drawn as a single quad, the other cut into pieces.

<figure class="book-screen" markdown="0">
<img src="../img/affine.png" width="720" height="540" alt="A brick corridor on a television. The left wall is one quad: its courses of bricks bow and the mortar lines curve toward the vanishing point. The right wall is cut into sixteen pieces: its courses run straight, with faint seams between the pieces. Text reads 16 pieces, off by 0, 32225 cycles.">
<figcaption>The corridor on a real console (SCPH-7001). The left wall is one quad and bows; the right wall is sixteen pieces and runs straight.</figcaption>
</figure>

The cause is that the GPU has [no depth information](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#perspective-in-correct-rendering) when it fills a triangle. It knows each corner's screen position and each corner's texture coordinate, and it walks from one to the other in equal steps. On the screen that is correct: the far end of the wall is smaller, and the GPU draws it smaller. But the texture coordinate also moves in equal steps across the screen, and across a wall that recedes it should not. A band of wall near you covers fewer texels than an equally wide band far away. The GPU gives them the same number, so the bricks stretch where they should shrink, and the mortar lines bow.

The cure is to cut the wall into pieces. Each piece is small enough that the error inside it is small, and the corners, where the texture coordinate is set exactly, are more frequent. The wall is drawn as a row of textured quads, each given equal steps in depth and in the texture:

```cpp
--8<-- "examples/affine/affine.cpp:wall"
```

The example draws the same wall with 1, 2, 4, 8 and 16 pieces, and measures how far the edge of a brick column sits from where perspective says it should:

| Pieces | Edge off by | Cycles to draw |
|---|---|---|
| 1 | 40 px | 19,925 |
| 2 | 22 px | 20,433 |
| 4 | 10 px | 22,353 |
| 8 | 3 px | 25,781 |
| 16 | 0 px | 32,228 |

Measured on an SCPH-7001; an SCPH-1001 agreed to within 1 pixel and 1%. Each doubling of the pieces roughly halves the error, and the single quad is 40 pixels wrong at its worst. The price is drawing time: 16 pieces cost 1.6 times the one quad, because each piece pays its own setup. You buy straightness with cycles, and you stop when the bend is smaller than the player will notice.

One warning from psx-spx, which the chapter does not need to lean on but you will meet: dividing a polygon can [leave a one-pixel gap](https://psx-spx.consoledev.net/dev/ps1/gpu/misc/#gaps-between-subdivided-polygons) along the seam, because the new corner is rounded to a whole pixel on its own. The example avoids this by giving both halves of the corridor the same seams.

## The texture cache

A textured primitive reads VRAM for every pixel, and VRAM is slow. To soften that, the GPU has a [2 KB texture cache](https://psx-spx.consoledev.net/dev/ps1/gpu/texture-caching/). When it needs a texel that is already in the cache, it uses that copy and the primitive draws faster. When the texel is not there, it has to read it from VRAM, and that is a **miss**.

The texcache example measures the difference. It draws a sprite, empties the cache with the [clear-cache command](https://psx-spx.consoledev.net/dev/ps1/gpu/i-o-ports-dma-channels-commands-vram/#clear-cache) so the first draw must miss everything, times that draw, then times a second draw of the same sprite, which finds its texels already cached:

```cpp
--8<-- "examples/texcache/texcache.cpp:shape"
```

The timing reads the cycle counter around the four command words, through the uncached segment so a status read cannot overtake them, the same rule chapter 1 met for device registers:

```cpp
--8<-- "examples/texcache/texcache.cpp:time"
```

To predict the first draw, use the price list from chapter 5. A 4-bit sprite with every texel fetched once costs about 1.21 cycles per pixel. A 64 by 64 sprite is 4096 pixels, so 50 setup plus 64 rows plus 4096 × 1.21 is about 5070 cycles. A cached redraw costs 0.53 per pixel, about 2349. The console drew the first in 4815 and the second in 2271.

Whether the second draw is cheaper depends on whether the sprite's texels still fit the cache. The cache is divided into **blocks** whose size follows the color mode: [64 by 64 texels at 4-bit, 64 by 32 at 8-bit, 32 by 32 at 15-bit](https://psx-spx.consoledev.net/dev/ps1/gpu/texture-caching/). Each is 2 KB. A sprite that fits inside one block is held whole, and its redraw is a hit. A sprite wider or taller than a block spills across block boundaries, and here is the catch: a block is split into [numbered entries](https://psx-spx.consoledev.net/dev/ps1/gpu/texture-caching/#cache-entries), and the cache holds only one entry of each number at a time. Two texels in different blocks but with the same entry number cannot both be cached. A spilling sprite keeps evicting its own texels, and its redraw misses as badly as the first.

So the example draws six sprites: for each color mode, one that fits a block and one that spills past it.

```cpp
--8<-- "examples/texcache/texcache.cpp:shapes"
```

On an SCPH-7001:

| Sprite | Fits a block | First draw | Redraw |
|---|---|---|---|
| 4-bit 64 x 64 | yes | 4815 | 2271 |
| 4-bit 128 x 32 | no | 4764 | 4746 |
| 8-bit 64 x 32 | yes | 3972 | 1182 |
| 8-bit 32 x 64 | no | 4017 | 3756 |
| 15-bit 32 x 32 | yes | 3072 | 669 |
| 15-bit 64 x 32 | no | 5970 | 5979 |

An SCPH-1001 gave the same figures to within a few cycles. The three sprites that fit a block are two to five times cheaper the second time. The three that spill are no cheaper at all, and the 15-bit pair is a hair slower the second time, inside the noise of the measurement. This is psx-spx's own rule, measured: an 8-bit 64 by 32 sprite drawn twice is cached the second time, a 32 by 64 one is not cached at all.

The same collision happens between two different sprites. The example draws a pair of 32 by 32 sprites in turn, sixteen draws in all. When the two read different columns of one block, they share the cache and the sixteen draws cost 12,218 cycles. When the second sprite reads the next block along, at the same entry numbers, each draw evicts the other and the same sixteen cost 21,694. Lay your textures out so that the ones you draw together sit in different cache entries, and the sixteen draws cost 12,218 cycles, not 21,694.

The test build also reads every drawn sprite back from VRAM and checks it against the texels and palette it should hold: 15,360 pixels, none wrong, on both consoles.

## Running it

<figure class="book-screen" markdown="0">
<img src="../img/palettes.png" width="720" height="540" alt="The palettes program on a television: five round enemies in green, red, blue, gold and purple standing on a band of blue water, with a grey semi-transparent ghost drifting over them, and two lines of text giving the byte costs.">
<figcaption>The palettes program on a real console (SCPH-7001). Five colors and the ghost, all from one 1024-byte texture.</figcaption>
</figure>

Download [palettes](/play/palettes.ps-exe), [affine](/play/affine.ps-exe) and [texcache](/play/texcache.ps-exe), or build them from [their](https://github.com/ps1dev/learn/tree/main/examples/palettes) [three](https://github.com/ps1dev/learn/tree/main/examples/affine) [sources](https://github.com/ps1dev/learn/tree/main/examples/texcache). `affine` and `texcache` do the measurements, so their numbers only mean something on a real console. If you would like to see textures driven without an SDK, ps1-bare-metal has programs for [textures](https://github.com/spicyjpeg/ps1-bare-metal/tree/main/src/04_textures) and [palettes](https://github.com/spicyjpeg/ps1-bare-metal/tree/main/src/05_palettes).

## Try it

1. You want a 128 by 128 texel texture at 8-bit, with its 256-color palette. How many VRAM cells does the texture take, and how wide is it on the sheet? Where may the palette's left edge sit?
2. In `palettes`, every enemy shares one texture and differs only by its palette. How many bytes would five separate 4-bit textures cost instead, and how many does the five palettes cost?
3. A sprite is 48 texels wide in 4-bit. Which cache block size is it, and will a second draw of it be a hit? What if it were 48 texels tall as well?
4. Predict the first-draw cost of a 15-bit 32 by 32 sprite from the price list, then check it against the table. Why is the redraw so much cheaper?

??? question "Answers"

    **1.** At 8-bit the texture is 128 texels wide across 64 cells, and 128 rows, so 64 × 128 = 8192 cells, 16 KB. The palette is 256 cells in one row, and its left edge is a multiple of 16.

    **2.** One 4-bit enemy is 64 × 32 / 4 = 512 cells, 1024 bytes. Five of them would be 5120 bytes. The five palettes are 16 cells each, 32 bytes, so 160 bytes in all. Sharing the texture turns 5120 bytes into 1024 plus 160.

    **3.** 48 texels wide in 4-bit fits inside the 64 by 64 block, so its redraw is a hit. At 48 tall it still fits the 64-tall block, so still a hit. It would spill only past 64 in either direction.

    **4.** 50 setup, plus 32 rows, plus 1024 pixels at about 3.03 cycles each for an uncached 15-bit texture, is about 3249. The console drew it in 3072. The redraw is 669 because a 32 by 32 texture is exactly one 15-bit cache block, so every texel is a hit the second time, and the per-pixel cost falls to 0.53.

The next chapter leaves the GPU for the GTE, the coprocessor that turns 3D points into the screen coordinates we have been handing to these primitives.
