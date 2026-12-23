---
title: Fixed point
description: How to hold fractions in integers on a console with no floating-point unit, how to pick a format, and what each operation costs.
image: img/precision.png
---

<p class="book-chapter">Chapter 8</p>

# Fixed point

In the last chapter, 4096 meant one. The matrix entry 0.5 was stored as 2048, and the GTE divided by 4096 after each multiplication. This way of writing fractions is called **fixed point**.

You need it everywhere on this console, because the CPU has no floating-point unit. Chapter 2 showed what happens to a `float`: it compiles to instructions that nothing on the board can run, and the program stops. So every fraction in a PlayStation game is an integer that you have agreed to read as a fraction. By the end of this chapter you will be able to choose such a format, say when it runs out of room, and say what each operation costs.

## A number by hand

Pick a scale. We will use 4096, the one the GTE uses. To store `1.5`, multiply by the scale and keep the integer: `1.5 * 4096 = 6144`. To read it back, divide: `6144 / 4096 = 1.5`. The stored integer is called the **raw** value. The scale here is `2^12`, a power of two, so the division is a shift and the twelve low bits are the fraction.

<figure markdown="0">
--8<-- "fixed-bits.svg"
<figcaption>The raw integer 6144, read as a 20.12 number. Only the low 16 of its 32 bits are drawn. The binary point is fixed between bit 12 and bit 11. Bit 12 is worth one, bit 11 is worth one half.</figcaption>
</figure>

This format has a name, written as the count of bits on each side of the point: **20.12**, because a 32-bit integer split at bit 12 leaves 20 bits for the integer part, one of them the sign, and 12 for the fraction. "4096 means one" is the same statement, since `2^12 = 4096`.

Nothing in the number says where the point is. If you add two integers with different scales, you get nonsense, and nothing warns you. A C++ type that knows its scale can refuse to do that, and psyqo has one. We'll come to it after the next section.

## Range and precision come from the same bits

A 20.12 number uses 32 bits. Twelve go to the fraction, so the smallest step it can hold is `1/4096`, about `0.00024`. The other twenty hold the integer part, so the largest value is about `2^19`, near `±524288`. Every bit you add to one side of the point is taken from the other.

There is less room in 16 bits, which the GTE uses for vectors and matrices. Here are three ways to split them.

<figure markdown="0">
--8<-- "fixed-budget.svg"
<figcaption>The same 16 bits, split three ways. Each split moves the step and the range together.</figcaption>
</figure>

A 12.4 number steps by `1/16` and reaches `±2048`. A 4.12 number steps by `1/4096` and reaches only `±8`. The example at the end of this chapter draws one curve in each of these formats. One of them runs out of range. Another can't hold the small steps of the curve.

## psyqo's FixedPoint

You rarely write the scale yourself. psyqo's [`FixedPoint`](https://github.com/pcsx-redux/nugget/blob/main/psyqo/fixed-point.hh) carries it in the type:

```cpp
template <unsigned precisionBits = 12, std::integral T = int32_t,
          unsigned Scale = 1u << precisionBits>
class FixedPoint;  // with a few checks on the three, left out here
```

`FixedPoint<>` is 20.12 in an `int32_t`, and `psyqo::GTE::Short` is 4.12 in an `int16_t`. A `FixedPoint` is as large as its integer. The raw value is in its member `value`, and `raw()` returns it. The operators take care of the scale. If you try to add numbers of two different formats, it doesn't compile. You have to convert one of them first. The literal `_fp` makes one at compile time:

```cpp
using namespace psyqo::fixed_point_literals;
constexpr auto half = 0.5_fp;       // raw 2048
constexpr auto speed = 0.72_fp;     // raw 2949
```

The conversion from a floating-point literal is `consteval`: it runs on your PC, at compile time, and no float reaches the console. You can do the math in `constexpr` and ship only the result.

## Adding

Two numbers at the same scale add as integers: `6144 + 2048` is `1.5 + 0.5`, and `8192 / 4096` is `2.0`. psyqo's `operator+` does that in one `addu`. We measured it at **1 cycle** on an SCPH-1001, an SCPH-5501 and an SCPH-7001, which agreed to the cycle.

If the sum doesn't fit in 32 bits, the top bits are lost, and nothing tells you. This is called **overflow**. It gets its own section below.

## Multiplying

Multiply two raw values and you multiply the scales too. As raw, `1.5 * 2.0` is `6144 * 8192 = 50331648`. The raw value of `3.0` is `12288`, so this is 4096 times too big: the product has the scale `4096 * 4096`. Divide by 4096 once, and you get `12288`.

```cpp
// psyqo::FixedPoint<>::operator*, in essence
int64_t product = int64_t(a.value) * b.value;
result.value = product / 4096;
```

The product has to be 64 bits. Two numbers near 100 have raw values near 410,000, and their product is near `2^37`, past what a 32-bit integer holds. The CPU's `mult` leaves its 64-bit result in two registers, `hi` and `lo`. Chapter 2 gave its cost: 6 cycles when the first factor is under 2048, 9 up to a million, 13 beyond. Then the CPU has to fetch both halves of the result, and divide a 64-bit number by the scale. That costs more cycles.

These are the cycles per call, on the same three consoles, which again agreed:

| Multiply | Cycles |
|---|---|
| `0.25 * 2.25` (small first factor) | 17 |
| `2.25 * 0.25` | 20 |
| `3.0 * 2.25` | 20 |
| `300.0 * 300.0` | 24 |
| as 4.12, 16-bit | 21 |
| by a plain integer | 8 |

The first row is cheaper because, as in chapter 2, only the first factor of a `mult` sets its cost. Multiplying by a plain integer is the cheapest, because there is no second scale to divide away: `operator*` with an `int` does the `mult` and keeps `lo`.

Products need more room than the numbers you multiply. A 20.12 coordinate has plenty, since `±524288` units is a large world. But games often compare the squares of distances, to save a square root. Take a point 800 units away. Its squared distance is `640000`, and `640000 * 4096` is `2621440000`, past the `2147483647` a signed 32-bit integer holds. The raw value wraps to `-1673527296`: a positive distance squared reads as negative. We measured exactly that, and the square root of the wrapped value is `0`.

The largest value a 20.12 raw holds is just under `2^31`, so the largest number whose square still fits is `sqrt(2^31 / 4096)`, about `724`. We measured `724.0 * 724.0` at `2147024896`, just inside the limit. So a squared distance in 20.12 is right up to about 724 units, and wrong beyond. For a larger world, square the whole-unit integers rather than the raw values, scale the coordinates down first, or keep the distance instead of its square.

## Dividing

To divide `a` by `b` and keep the scale, you first scale `a` up, then divide: `(a << 12) / b`. That is one hardware `div`, which always takes 36 cycles (chapter 2). Written by hand like this, we measured it at **40 cycles**, and a 20.12 number divided by a plain integer at **39**.

The shift limits it. `a << 12` overflows 32 bits once `a` reaches `128.0`, because `128 * 4096 * 4096` is `2^31`. We measured `127.0 / 2.0` correct at `260096` raw and `128.0 / 2.0` wrong, wrapped to `-262144`. So you can use the fast form when `|a|` stays under 128.

psyqo's `FixedPoint<> / FixedPoint<>` cannot assume that, so for the signed 32-bit type it calls a function, `dDiv`. That is a loop of shifts and subtractions, and it keeps every bit. A larger quotient takes more turns of the loop, so the cost depends on the numbers:

| Divide | Quotient (raw) | Cycles |
|---|---|---|
| `1.0 / 5000.0` | 0 | 51 |
| `1.0 / 300.0` | 13 | 212 |
| `3.0 / 2.25` | 5461 | 555 |
| `300.0 / 2.25` | 546133 | 744 |
| `300000.0 / 0.75` | 1638400000 | 1013 |
| `a / integer` (hardware `div`) | | 39 |

If the divisor is a whole number, divide by an integer and spend 39. If `|a|` is under 128, write `(a.raw() << 12) / b.raw()` yourself and spend 40. Keep the full divide out of your inner loops. The 16-bit types don't have this problem. Their numerator, scaled up, still fits in 32 bits, so their divide is always one hardware `div`.

## Rounding

When you drop the low bits of a fixed-point number, which way does it round? That depends on the operation.

A right shift rounds toward minus infinity. The bits below the point fall off and the floor is left. For `-1` in raw form, all ones, `-1 >> 12` keeps the sign and gives `-1`, not `0`. We measured it.

Integer division rounds toward zero. `-1 / 4096` is `0`, which we also measured. For a number that is `-1/4096` of a unit, the negative number closest to zero, a shift gives `-1` and a divide gives `0`, a whole unit apart.

psyqo's `operator*` divides the 64-bit product by the scale, so it rounds toward zero. This holds for both widths: a 20.12 product and a 4.12 product round the same way. You can see it in a value that shrinks toward zero. Start a speed at `-1.0` and lose a tenth of it each frame. After 120 frames, `operator*` has reached exactly `0`, while the same steps done with a hand shift stick at raw `-9` and stay there, because nine tenths of `-9` is `-8.1`, and rounding down makes that `-9` again. We measured both.

To round to the nearest instead, add half a unit before dropping the bits. `integer()` does this: it adds `scale/2` with the sign handled, so `(-1.25).integer()` is `-1` while `(-1.25).floor()` is `-2`. `floor()` and `ceil()` round the way their names say.

## Overflow

When a value grows past its bits, it wraps to the other end of the range. The CPU has versions of add and subtract that stop the program when this happens, `add` and `sub`, but compilers use `addu` and `subu`, which don't. In C++, overflow of a signed integer is undefined as well, so the compiler may assume that it never happens. You have to know that your values fit. Check every value you square, and every sum of squares.

## The formats the GTE expects

The GTE does not take 20.12 everywhere. Each register has its own split, and you can't change it. If you write a number in the wrong scale, you get a wrong answer, and it may look right. These are the formats, as `sign . integer . fraction` bit counts, from the [GTE register summary](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-registers):

| Register | Bits (s.i.f) | Reads as |
|---|---|---|
| Rotation matrix RT, light matrices | 1.3.12 | 4.12, `±8` |
| Vectors V0-V2 | signed 16-bit | the unit of TR |
| Translation TR | 1.31.0 | whole units |
| Screen XY out (SXY) | 1.15.0 | whole pixels |
| Screen Z out (SZ) | 0.16.0 | unsigned whole |
| Projection distance H | 0.16.0 | unsigned whole |
| Screen offset OFX, OFY | 1.15.16 | 16 fraction bits |
| Fog factor DQA | 1.7.8 | 8 fraction bits |
| Fog factor DQB | 1.7.24 | 24 fraction bits (psx-spx marks this uncertain) |
| Average-Z scale ZSF3, ZSF4 | 1.3.12 | 4.12 |

The matrix elements are 4.12, range `±8`. A rotation matrix holds only values between `-1` and `1`, since its entries are sines and cosines. The vectors are signed 16-bit numbers. Their scale depends on what you use them for. In `RTPS` the transform computes `TR * 4096 + RT * V`, so a vertex in `V` shares TR's whole units, which is why chapter 7's cube used corners at 60. A surface normal fed to `NCCS` goes through the 4.12 light matrix and must be a unit vector, so it is 4.12. The offsets `OFX`/`OFY` carry 16 fraction bits to match the 16-bit fraction of the perspective quotient from chapter 7. psyqo's `PackedVec3` holds three `Short`s. For a vertex in whole units, put the integer into the raw value.

## Angles as fractions of a turn

An angle has a natural scale, the turn. psyqo's `Angle` is a `FixedPoint<10>` measured in half-turns, so `1.0` is 180 degrees and `2.0` is a full circle. The literal is `_pi`:

```cpp
using namespace psyqo::trig_literals;
constexpr psyqo::Angle step = 0.01_pi;   // raw 10
```

With ten fraction bits a full turn is 2048 steps, so raw `1` is one 2048th of a turn. You can let an angle grow. The lookup uses only its low bits, so after a full circle it starts again, and you don't need a comparison. `0.01_pi` should be 1.8 degrees, which is raw `10.24`. It is stored as `10`, and that is about 1.76 degrees.

`psyqo::Trig<>` turns an angle into a sine or cosine. Its constructor builds a table of 513 entries, one per step from `cos(0)` to `cos(pi/2)`, with a [recurrence](https://github.com/pcsx-redux/nugget/blob/main/psyqo/src/trigonometry.cpp) rather than a library call. A lookup folds the angle into one quadrant and reads the table. We measured a `sin` at **53 cycles**. A power series would need several multiplies at about 20 cycles each, plus the additions, and would still have to reach the table's accuracy. The table is faster, if you can spare its 2 KB. You could also compute each new sine and cosine from the last ones, with the angle-addition rule. But then small errors add up. We'll see that below, with a rotation matrix.

## Square roots

There is no square-root instruction either. `psyqo::SoftMath::squareRoot` computes one for a `FixedPoint<>` without a divide. It starts from a guess and improves it a few times, with Newton's method. We measured `sqrt(2.0)` returning `5793` against a true `5792.6`, in **301 cycles**. `inverseSquareRoot`, used to normalize a vector without a divide, cost **403 cycles** and gave `1/sqrt(2) = 2896` against a true `2896.3`.

For a whole number there is a faster path. `squareRoot` of an unsigned integer calls `integerSquareRoot`, which uses the GTE's leading-zero counter to normalize and a small table. Write a number to `LZCS` and `LZCR` returns how many leading zeros it has (for a negative number, how many leading ones). We measured `squareRoot(2000000u)` at **49 cycles**, giving `1414` for a true `1414.2`, six times faster than the fixed-point root. If you only need the integer part of a root, ask for it in integers.

## The GTE's divider

The perspective divide inside `RTPS` is its own piece of hardware. It computes `H / SZ3`, the projection distance over the depth, and it does not use a long division. It looks up a first guess for one over the depth, in a [table of 257 entries](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-division-inaccuracy), and improves the guess with Newton's method. psx-spx calls this the Unsigned Newton-Raphson division. The result is close to the exact quotient.

You can measure it without any 3D. `RTPS` ends with `MAC0 = H / SZ3 * DQA + DQB`, and the quotient carries 16 fraction bits. Set `DQA` to 1 and `DQB` to 0, and `RTPS` becomes a divide you can call directly:

```cpp
--8<-- "examples/divider/divider.cpp:divide"
```

We reproduced the published algorithm on a PC and ran it over every `H` from 1 to 65535 and every valid depth, about 3.2 billion divisions. Three quarters of the results, 75.3%, matched a rounded long division exactly. Another 24.2% were off by one in the last of the 16 fraction bits, and the worst case was off by three. The accuracy depends on `H`. For `H = 120` over its 65475 valid depths, the console's divider ran 101 quotients one under and 99 one over, none further, and the PC model gave the same counts.

Chapter 7 showed that the division overflows when the depth is half of `H` or less. The result is then the largest value there is, `0x1ffff`, and a flag is set. We measured `120 / 60`, exactly half, and got that. The example plots the error across three ranges of depth, as ticks above, below and on the center line.

## Error in a rotation matrix

A rotation matrix should keep its length, since each row is a unit vector and rotating should not change a shape's size. But every entry has 12 fraction bits, and each frame you multiply the matrix by a small rotation and the products are truncated back. The errors accumulate.

The example turns three squares by `0.01_pi` every frame. The first keeps multiplying:

```cpp
--8<-- "examples/drift/drift.cpp:accumulate"
```

After 1800 frames we measured its rows down to `2969` of `4096`. The square has shrunk to 72% of its size and is still shrinking. Each product is truncated toward zero, so the entries lose a little in most frames, and nothing gives it back. The row has also fallen 9 degrees behind where it should point.

Two repairs help. The first makes the rows perpendicular again, and gives each of them length one. It rebuilds two rows with cross products, then normalizes all three:

```cpp
--8<-- "examples/drift/drift.cpp:straighten"
```

After the same 1800 frames the straightened matrix still had a length of `4096`, which is exactly one. But it keeps the drifted direction of its first row, so it is 5 degrees behind. The second repair keeps the angle as a number and rebuilds the matrix from it each frame, so nothing accumulates. Its length was `4095`. Its angle can't drift, so we measured the other two against it.

We measured the cost per frame on an SCPH-1001, an SCPH-5501 and an SCPH-7001. The plain multiply takes **about 1195 cycles**, the straightening **about 2175** on top of a multiply, and the rebuild from the angle **about 790**. The consoles agree with each other, but these numbers move by a few percent when we change something else in the program, because the functions then share the instruction cache in another way. The rebuild is the cheapest of the three, and the only one that doesn't drift. When you can describe an orientation by a few angles, store those and rebuild. Accumulate a matrix only when you must, and straighten it from time to time.

These use `psyqo::SoftMath`, which does the matrix math on the CPU. The GTE can do the same multiply, and its matrices drift too, in another way. It adds the three products of an entry first, and then [shifts the sum](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#cop2-0400012h-8-cycles-mvmvasfmxvcvlm), which rounds down. After 1800 frames on the same consoles the row still had 97% of its length, and it was 9 degrees ahead.

## Choosing a format, in three questions

1. **How big does it get?** The largest magnitude you must hold sets the integer bits. A world coordinate needs many, a cosine needs two counting the sign. Leave a margin, and remember that squaring a value needs twice the integer bits.
2. **What is the smallest step you must see?** The finest difference that matters sets the fraction bits. A position that moves by less than a pixel needs many. A loop counter needs none.
3. **Does it pass through the GTE?** If it does, the register's format is chosen for you. Match it, and keep your own working copy in whatever is convenient.

If the answers to 1 and 2 don't fit in 16 bits together, use 32. That costs twice the memory and a much slower divide.

## The example

The `precision` program draws one slow spiral four times, each in a different format, with a velocity computed once in 20.12 and handed to all four. The spiral reaches about 29 units from its center.

```cpp
--8<-- "examples/precision/precision.cpp:walker"
```

`nearest` rounds a 20.12 number to the nearest value of the smaller format, and `integer<2>()` is twice the number as an integer, because we draw two pixels per unit.

<figure class="book-screen" markdown="0">
<img src="../img/precision.png" width="720" height="540" alt="Four panels on a television, each with the name of a format. 20.12, 12.4 and 8.8 show the same spiral of three turns. In the 4.12 panel there is a small square full of tangled lines instead.">
<figcaption>The four formats on a real console (SCPH-7001), drawing the same path. 20.12 is top left, 12.4 top right, 8.8 bottom left, 4.12 bottom right.</figcaption>
</figure>

The 20.12 reference is smooth. The 8.8 spiral, with eight fraction bits and a range of `±128`, tracks it within a tenth of a unit. The 4.12 spiral, bottom right, has only `±8` of range: it runs past that and wraps, drawing a tangle instead of a curve. The 12.4 spiral, top right, starts frozen. Each step is rounded to the nearest `1/16`, so a step of less than `1/32` becomes zero, and the dot doesn't move until frame 41. In the end it is about one unit from the reference. Run it and watch the 12.4 dot sit still while the others move.

<p class="book-run">
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/precision.ps-exe">Run precision</a>
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/drift.ps-exe">Run drift</a>
<a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/divider.ps-exe">Run divider</a>
</p>

Download [precision](/play/precision.ps-exe), [drift](/play/drift.ps-exe), [divider](/play/divider.ps-exe) and [costs](/play/costs.ps-exe), or build them from [their sources](https://github.com/ps1dev/learn/tree/main/examples). `drift` turns the matrix that shrinks, `divider` plots the errors of the GTE's divider, and `costs` measures the operations of this chapter. The cycle counts of `costs` only mean something on a real console.

## Try it

1. A character stands at world position `(3000, 5000)` in 20.12, and an enemy at `(3100, 5100)`. You want the squared distance to compare against a range. Does it fit in a 20.12 raw? What is the largest separation whose square still fits?
2. You store a velocity as `Short`, a 4.12 number. What is the slowest non-zero speed it can represent, in units per frame, and the fastest?
3. Predict the cost of `a / b` for two 20.12 numbers, then of `a / n` where `n` is a plain integer. Which should you prefer? When could you write the divide by hand instead, and what would it cost?
4. The raw value `-5120` is `-1.25`. Give `(-1.25).floor()`, `(-1.25).ceil()`, `(-1.25).integer()`, `-5120 >> 12`, and `-5120 / 4096`, and say which rule each follows.
5. Add a fifth panel to the `precision` example in 6.10 format, `FixedPoint<10, int16_t>`. Predict whether it overflows, stutters, both or neither, then build it and look.

??? question "Answers"

    **1.** The separation is `(100, 100)`, so the squared distance is `100*100 + 100*100 = 20000`. Its raw form is `20000 * 4096 = 81920000`, well inside `2^31`. It fits easily. If the enemy is as far away in `x` as in `y`, the last separation that fits is 511 on each, because `2 * 512 * 512 * 4096` is exactly `2^31`, one too many. Along a single axis it is 724. Nearby objects are safe; a distance across the whole world is not.

    **2.** A 4.12 number steps by `1/4096`, so the slowest non-zero speed is `1/4096`, about `0.00024` units per frame. Its range is `±8`, so the fastest is just under `8`. Anything under half a step rounds to zero, and anything past eight wraps.

    **3.** The full 20.12 divide is a software loop whose cost follows the size of the quotient, from about 50 cycles for a tiny one to over 1000 for a large one, 555 in our `3.0 / 2.25` sample. Dividing by an integer is one hardware `div`, 39 cycles, and is the one to prefer. When the numerator's magnitude is under 128, you can write `(a.raw() << 12) / b.raw()` yourself, which is one hardware `div` at 40 cycles. If `n` is a power of two and you can live with rounding down, a shift does it in one cycle.

    **4.** `floor()` is `-2`: it rounds toward minus infinity. `ceil()` is `-1`: toward plus infinity. `integer()` is `-1`: it adds half a unit and rounds to the nearest. `-5120 >> 12` is `-2`: a shift rounds toward minus infinity, like `floor`. `-5120 / 4096` is `-1`: integer division rounds toward zero.

    **5.** Neither. A 6.10 number has range `±32`, and the spiral reaches about 29 units, so it fits. Its step is `1/1024`, so even the first small moves are kept, and it doesn't freeze as 12.4 does. On the screen you can't tell it from the reference. It isn't more exact than 8.8 here, though, even with two more fraction bits: at worst it is 0.14 units off, and 8.8 is 0.09. `nearest` rounds an exact half up every time, and those small pushes in one direction add up.

The next chapter leaves arithmetic for the disc: how the CD-ROM drive loads your levels while the frames keep running.
