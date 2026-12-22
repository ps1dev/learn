---
title: Fixed point
description: How to hold fractions in integers on a console with no floating-point unit, how to pick a format, and what each operation costs.
---

<p class="book-chapter">Chapter 8</p>

# Fixed point

The last chapter leaned on one fact without explaining it: inside the GTE, the number 4096 means one. A rotation matrix full of 4096s is the identity. That is fixed point, and the whole console runs on it.

It has to. The CPU has no floating-point unit, as chapter 2 showed: a `float` compiles to instructions that nothing can run, and the picture freezes. So every fraction in a PlayStation game is an integer that you have agreed to read as a fraction. This chapter is about that agreement: how to write it down, how to choose it, where it breaks, and what each operation costs on a real console.

## A number by hand

Pick a scale. We will use 4096, the one the GTE uses. To store the value `1.5`, multiply by the scale and keep the integer: `1.5 * 4096 = 6144`. To read it back, divide: `6144 / 4096 = 1.5`. The stored integer is called the **raw** value. The scale here is a power of two, `2^12`, so the division is a shift, and the twelve low bits are the fraction.

<figure markdown="0">
--8<-- "fixed-bits.svg"
<figcaption>The raw integer 6144, read as a 20.12 number. The binary point is fixed between bit 12 and bit 11. Bit 12 is worth one, bit 11 is worth one half.</figcaption>
</figure>

This format has a name, written as the count of bits on each side of the point: **20.12**, because a 32-bit integer split at bit 12 leaves 20 bits for the integer part (one of them the sign) and 12 for the fraction. "4096 means one" is the same statement: `2^12 = 4096`.

Nothing in the number says where the point is. The integer `6144` is just `6144`. The point lives in your head, and in the type. Add two numbers that disagree about the scale and you get nonsense, with no warning. The type is there to stop you.

## Range and precision are one budget

A 20.12 number uses 32 bits. Twelve go to the fraction, so the smallest step it can represent is `1/4096`, about `0.00024`. The other twenty hold the integer part, so the largest value is about `2^19`, or `±524288`. Those two numbers, the step and the span, come out of the same 32 bits. Spend a bit on one and you take it from the other.

You see this most sharply in 16 bits, which the GTE uses for vectors and matrices. Sixteen bits is not many. Here are three ways to split them:

<figure markdown="0">
--8<-- "fixed-budget.svg"
<figcaption>The same 16 bits, split three ways. Moving the point right buys precision and sells range.</figcaption>
</figure>

A 12.4 number steps by `1/16` and reaches `±2048`. A 4.12 number steps by `1/4096` and reaches only `±8`. Same sixteen bits. The example at the end of this chapter draws the same curve in each of these formats, and you can watch one of them run out of range while another stutters for want of precision.

## Adding

Addition is the easy one. Two numbers at the same scale add as integers: `6144 + 2048` is `1.5 + 0.5 = 2.0`, and `8192 / 4096` is indeed `2`. psyqo's `operator+` does exactly that, one `addu`. We measured it at **1 cycle** on an SCPH-1001 and an SCPH-7001, the two agreeing to the cycle.

The catch is that `addu` wraps and does not trap. We will come back to that.

## Multiplying

Multiplying is where the scale bites. Multiply two raw values and you multiply the scales too: `1.5 * 2.0` as raw is `6144 * 8192 = 50331648`, but `50331648 / 4096 = 12288`, which reads as `3.0 * 4096`. The product came out scaled by `4096 * 4096`, so to get back to one scale you divide by 4096 once:

```cpp
// psyqo::FixedPoint<>::operator*, in essence
int64_t product = int64_t(a.value) * b.value;
result.value = product >> 12;
```

The product has to be 64 bits. Two 20.12 numbers near `±1000` have raw values near two million, and their product is near `2^42`, far past what 32 bits hold. The R3000A's `mult` produces a 64-bit result in two registers, `hi` and `lo`, and you read them with `mfhi` and `mflo`. Chapter 2 measured the hardware `mult`: 6 cycles when the first factor is under 2048, 9 up to a million, 13 beyond. On top of that come the two moves and the shift across the 64-bit boundary.

That shows in the numbers. Measured per call, with everything else subtracted, on the same two consoles:

| Multiply | Cycles |
|---|---|
| `0.25 * 2.25` (small first factor) | 17 |
| `2.25 * 0.25` | 20 |
| `3.0 * 2.25` | 20 |
| `300.0 * 300.0` (both large) | 24 |
| by a plain integer (no rescale) | 8 |
| as 4.12, 16-bit | 18 |

The small-factor case is cheaper because, as in chapter 2, only the first factor of a `mult` decides its cost. Multiplying by a plain integer is the cheapest of all, because there is no second scale to divide away: `operator*` with an `int` just does the `mult` and keeps `lo`.

## Dividing

Division is where a fixed-point habit from other machines will cost you badly. To divide `a` by `b` and keep the scale, you first scale `a` up, then divide: `(a << 12) / b`. One hardware `div`, which chapter 2 measured at a flat 36 cycles. We measured that open-coded form at **40 cycles**, and dividing a 20.12 number by a plain integer at **39**.

But psyqo's `FixedPoint<> / FixedPoint<>` does not do that. It cannot: `a << 12` would overflow 32 bits for any `a` past `±524288/4096`, which is `±128`. So for the signed 32-bit type it calls a software routine, `dDiv`, that does a long division wide enough to keep all the bits. That routine is not 36 cycles. It is a loop, and its length depends on the size of the answer:

| Divide | Cycles |
|---|---|
| `3.0 / 2.25` | 555 |
| `300.0 / 2.25` | 744 |
| `1.0 / 300.0` | 212 |
| `a / integer` (hardware `div`) | 39 |
| `(a << 12) / b` by hand | 40 |

A full 20.12 divide costs between five and twenty times a hardware one. If you are dividing by something that fits, divide by an integer. If you are dividing by a power of two, shift. Save the full divide for when you truly need a fraction over a fraction, and never put one in an inner loop without knowing it is there.

## Rounding, and why `-1 >> 12` is not `0`

When you throw away the low bits of a fixed-point number, which way does it round? Two operations that look equivalent disagree.

A shift rounds toward minus infinity. The bits below the point fall off, and what is left is the floor. For a positive number that is truncation, but for a negative one it is not: `-1` in raw form is all ones, and `-1 >> 12` keeps the sign and gives `-1`, not `0`. We measured it: `-1 >> 12` is `-1`.

Integer division rounds toward zero. `-1 / 4096` is `0`. We measured that too.

So a raw `-1`, which is `-1/4096` of a unit, the smallest negative value there is, becomes `-1` under a shift and `0` under a division. The gap is a whole unit. psyqo's `operator*` shifts, so multiplying that tiny negative by `0.5` gives `0` after the shift of its already-tiny product, while the same bits in a 16-bit format, where the multiply divides rather than shifts, round the other way. If you need to round to the nearest instead of toward one side, add half a unit first. `integer()` does this for you: it adds `scale/2` before dividing, with the sign handled, so `(-1.0).integer()` is `-1` and not `-2`. Its siblings `floor()` and `ceil()` round the way their names say.

## Overflow is silent

The CPU's `addu`, `subu` and the shifts never trap. (There are trapping forms, `add` and `sub`, but the compiler does not emit them for ordinary arithmetic.) When a fixed-point value grows past what its bits hold, it wraps around to the far end of the range and your program keeps running on a number that is now wildly wrong.

A 20.12 world coordinate has room to spare: `±524288` units is a huge playfield. The trap is not the coordinate. It is the **square** of one. Distances are compared by their squares, to avoid a square root, and a square in 20.12 overflows early. Take a point 800 units away. Its squared distance is `640000`, and `640000 * 4096` is `2621440000`, past the `2147483647` that a signed 32-bit integer holds. The raw value wraps to `-1673527296`: a positive distance squared comes out negative. We measured exactly that, and the square root of the wrapped value is `0`.

Where is the edge? The largest value a 20.12 raw can hold is just under `2^31`, so the largest number whose square fits is `sqrt(2^31 / 4096)`, about `724`. We measured `724.0 * 724.0` at `2147024896`, just inside the limit. So a squared distance in 20.12 is trustworthy out to about 724 units and false, with no warning, beyond it. For larger worlds, square your distances in a wider intermediate, or scale the coordinates down first, or keep the distance itself rather than its square.

## The formats the GTE expects

The GTE does not take 20.12 everywhere. Each register has its own split, fixed in hardware, and writing the wrong scale produces a plausible wrong answer rather than an error. These are the formats, as `sign . integer . fraction` bit counts, from the [GTE register summary](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-registers):

| Register | Bits (s.i.f) | Reads as |
|---|---|---|
| Rotation matrix RT, light matrices | 1.3.12 | 4.12, `±8` |
| Vectors V0-V2, IR1-3 | signed 16-bit | 4.12 by convention |
| Translation TR | 1.31.0 | whole units |
| Screen XY out (SXY) | 1.15.0 | whole pixels |
| Screen Z out (SZ) | 0.16.0 | unsigned whole |
| Projection distance H | 0.16.0 | unsigned whole |
| Screen offset OFX, OFY | 1.15.16 | 16.16 |
| Depth cue DQA | 1.7.8 | 8 fraction bits |
| Depth cue DQB | 1.7.24 | 24 fraction bits |
| Average-Z scale ZSF3, ZSF4 | 1.3.12 | 4.12 |

The matrix elements are 4.12, range `±8`, which is why a rotation matrix holds values like `4096` for one and never anything large: its entries are cosines and sines, always between `-1` and `1`. psyqo names this 16-bit type `Short`, a `FixedPoint<12, int16_t>`, and packs vertices into `PackedVec3` with it. The offsets `OFX`/`OFY` keep 16 fraction bits because a screen position wants sub-pixel accuracy for the perspective divide. Match these when you write the registers by hand, as the cube in chapter 7 does with `FixedPoint<16>` for the offset.

## psyqo's FixedPoint

You rarely write the scale yourself. psyqo's [`FixedPoint`](https://github.com/pcsx-redux/nugget/blob/main/psyqo/fixed-point.hh) is a class template that carries it in the type:

```cpp
template <unsigned precisionBits = 12, std::integral T = int32_t,
          unsigned Scale = 1 << precisionBits>
class FixedPoint;
```

The default, `FixedPoint<>`, is 20.12 in an `int32_t`, and `psyqo::GTE::Short` is 4.12 in an `int16_t`. It is the same size as its integer, holds the raw value in a public `value`, and overloads the arithmetic so the scale is handled for you. The literal `_fp` makes one at compile time:

```cpp
using namespace psyqo::fixed_point_literals;
constexpr auto half = 0.5_fp;       // raw 2048
constexpr auto speed = 0.72_fp;     // raw 2949
```

The conversion from a floating-point literal is `consteval`: it runs on your PC, at compile time, and no float ever reaches the console. There is no runtime path from a `float`, by design, because there is no hardware to run one. You can still do the math in `constexpr` and ship only the result.

One sharp edge, which the example avoids: the `consteval` constructor mishandles a **negative** literal for the 16-bit types. Constructing a `Short` from a negative value whose magnitude is about 4 or more fails to compile, and a positive literal past the range wraps with no warning (`Short(8.0)` becomes `-8.0`). Build 16-bit values by converting from a `FixedPoint<>` or from a raw integer instead. This is reported to the editor.

## Angles as fractions of a turn

An angle has a natural scale: the turn. psyqo's `Angle` is a `FixedPoint<10>` measured in half-turns, so `1.0` is `180` degrees and `2.0` is a full circle. The literal is `_pi`:

```cpp
using namespace psyqo::trig_literals;
constexpr psyqo::Angle step = 0.01_pi;   // 1.8 degrees
```

With ten fraction bits a full turn is `2048` steps, so an angle wraps cleanly: let it grow and it folds back through the low bits on its own, with no comparison needed. The value `8` is one `2048`th of a turn.

`psyqo::Trig<>` turns an angle into a sine or cosine. Its constructor builds a table of 513 entries, one `int32_t` per step from `cos(0)` to `cos(pi/2)`, using a [recurrence](https://github.com/pcsx-redux/nugget/blob/main/psyqo/src/trigonometry.cpp) rather than a library call. A lookup then folds the angle into one quadrant and reads the table. We measured a `sin` at **53 cycles**, most of which is the fold and the fixed-point result, not the read. Computing a sine from a power series would be several multiplies each costing what the whole lookup does, and would need the table's accuracy to match anyway. The table wins, if you can spare the 2 KB. A spinning object that changes its angle by a constant each frame can do even better and keep its sine and cosine in variables, stepping them with the angle-addition rule.

## Square roots

There is no square-root instruction either. `psyqo::SoftMath::squareRoot` computes one for a `FixedPoint<>` in software, with a seed and Newton steps and no divide. We measured `sqrt(2.0)` returning `5793` (the true value is `5792.6`) in **301 cycles**. The inverse, `inverseSquareRoot`, used for normalizing a vector without a divide, cost **403 cycles** and gave `1/sqrt(2) = 2896` against a true `2896.3`.

For a whole number there is a much faster path. `squareRoot` of an unsigned integer calls `integerSquareRoot`, which uses the GTE's leading-zero counter (the `LZCS`/`LZCR` registers) to normalize and a small table. We measured `squareRoot(2000000u)` at **49 cycles**, giving `1414` for a true `1414.2`: six times faster than the fixed-point root. If you only need the integer part of a root, ask for it in integers.

## The GTE's divider

The perspective divide inside `RTPS` is its own piece of hardware, and it rounds its own way. It computes `H / SZ3`, the projection distance over the depth, and it does not use a long division. It uses a [fast reciprocal](https://psx-spx.consoledev.net/dev/ps1/cpu/gte/geometrytransformationenginegte/#gte-division-inaccuracy) with a 257-entry table and a Newton step, the Unsigned Newton-Raphson method, which is close but not exact.

You can measure it without any 3D. The divider's quotient appears in `MAC0` with 16 fraction bits, so with the depth-cue coefficients set to pass it through, `RTPS` becomes a divide you can call directly:

```cpp
--8<-- "examples/divider/divider.cpp:divide"
```

Comparing its answer to a rounded long division, across every depth, we found almost all quotients exact to the last of the 16 fraction bits, with a scattering off by one and, in the worst ratios across the whole range, off by about three. For `H = 120` over 65476 depths, 101 were one under, 99 one over, and none further. It also saturates: when the depth is less than half the projection distance, the vertex is at or behind the near plane, and the quotient pins to its maximum `0x1ffff` with an overflow flag. We measured `120 / 60` returning exactly that. This is the GTE telling you a vertex has come too close, not a bug. The example plots the error across three ranges of depth, and you can see the ones and the exact results as ticks above and on the center line.

## Error in a rotation matrix

A rotation matrix should keep its length: each row is a unit vector, and rotating should not change a shape's size. But every entry is 4.12, and every frame you multiply the matrix by a small rotation and round the result back into 4.12. The roundings accumulate.

The example for this turns three squares by `0.01_pi` every frame. The first just keeps multiplying:

```cpp
--8<-- "examples/drift/drift.cpp:accumulate"
```

After 1800 turns we measured its rows down to `2969` of `4096`: the square has shrunk to 72% of its size and is still shrinking. The drift is one-directional because the rounding has a slight bias, and it compounds.

Two repairs work. The first re-makes the matrix orthonormal, rebuilding each row from cross products and normalizing it:

```cpp
--8<-- "examples/drift/drift.cpp:straighten"
```

After the same 1800 turns the straightened matrix held at `4095`, one unit short of perfect and not drifting. The second repair keeps the angle as a number and rebuilds the matrix from it each frame, so nothing accumulates at all. On an SCPH-5501 we measured the three: the plain multiply **1187 cycles**, the straighten **3519**, the rebuild from the angle **730**. The rebuild is both the cheapest and the most stable. When you can describe an orientation by a few angles, store those and rebuild. Accumulate a matrix only when you must, and then straighten it from time to time.

(These use `psyqo::SoftMath`, which does the matrix math on the CPU. The GTE can do the same multiply far faster, as chapter 7 showed; the lesson about drift is the same whichever does the arithmetic.)

## Choosing a format, in three questions

1. **How big does it get?** The largest magnitude you must hold sets the integer bits. A world coordinate needs many; a cosine needs four. Leave a margin, and remember that squaring a value needs twice the integer bits.
2. **What is the smallest step you must see?** The finest difference that matters sets the fraction bits. A sub-pixel position wants many; a loop counter wants none.
3. **Does it pass through the GTE?** If it does, the register's format is already chosen for you. Match it, and keep your own working copy in whatever is convenient.

Range and precision come from the same bits, so these three pull against each other. When they will not fit in 16 bits, the price of 32 is one more `mult` for a multiply and a much slower divide. Pick on purpose.

## The example

The `precision` program draws one slow spiral four times, each in a different format, with a velocity computed once in 20.12 and handed to all four. They differ only in how they store the running position.

```cpp
--8<-- "examples/precision/precision.cpp:walker"
```

<figure class="book-screen" markdown="0">
<img src="../img/precision.png" width="720" height="540" alt="Four panels on a television, each drawing a spiral. Three are clean spirals; the fourth, bottom right, is a small tangle of lines where the format has overflowed.">
<figcaption>The four formats on a real console (SCPH-1001), drawing the same path. 20.12 is top left, 12.4 top right, 8.8 bottom left, 4.12 bottom right. 4.12 has overflowed its range of eight units into a tangle.</figcaption>
</figure>

The 20.12 reference is smooth. The 8.8 spiral, with eight fraction bits and a range of `±128`, matches it. The 4.12 spiral runs past its `±8` range and wraps, drawing a tangle instead of a curve: range too small. And the 12.4 spiral, which starts slowest, sits frozen for the first 40 frames because the early steps are smaller than its `1/16` resolution and round to zero, then catches up in visible jumps: precision too coarse. Run it and watch the 12.4 dot sit still while the others move. One budget, split four ways, with two of the splits visibly wrong for this job.

## Try it

1. A character stands at world position `(3000, 5000)` in 20.12, and an enemy at `(3100, 5100)`. You want the squared distance to compare against a range. Does it fit in a 20.12 raw? What is the largest separation whose square still fits?
2. You store a velocity as `Short`, a 4.12 number. What is the slowest non-zero speed it can represent, in units per frame, and the fastest?
3. Predict the cost of `a / b` for two 20.12 numbers, then of `a / n` where `n` is a plain integer. Which should you prefer, and by how much? Check against the table.
4. `(-1).integer()` is `-1`, but the raw value `-1` shifted right by 12 is also `-1`, while `-1 / 4096` is `0`. Explain each of the three.
5. Add a fifth panel to the `precision` example in 6.10 format (`FixedPoint<10, int16_t>`). Predict whether it overflows, stutters, both or neither, then build it and look.

??? question "Answers"

    **1.** The separation is `(100, 100)`, so the squared distance is `100*100 + 100*100 = 20000`. Its raw form is `20000 * 4096 = 81920000`, well inside `2^31`. It fits easily. The square overflows only once a single component of the separation passes about 512 (since `2 * 512^2 * 4096` approaches `2^31`), or a pure-axis separation passes about 724. Nearby objects are safe; a distance across the whole world is not.

    **2.** A 4.12 number steps by `1/4096`, so the slowest non-zero speed is `1/4096 ≈ 0.00024` units per frame. Its range is `±8`, so the fastest is just under `8` units per frame. Anything slower than one step rounds to standing still; anything faster than eight wraps.

    **3.** The full 20.12 divide is a software loop, 212 to 744 cycles depending on the size of the answer. Dividing by an integer is one hardware `div`, 39 cycles. Prefer the integer divide: it is five to twenty times faster. When you can arrange to divide by a power of two, a shift is one cycle.

    **4.** `integer()` rounds to the nearest, adding half a unit before dividing, so `-1.0` gives `-1`. A right shift rounds toward minus infinity and keeps the sign, so the raw `-1` (all ones) stays `-1`. Integer division rounds toward zero, so `-1 / 4096` is `0`. Three roundings, three rules.

    **5.** A 6.10 number has range `±32` and steps by `1/1024`. The spiral reaches about 29 units, so it does not overflow. Its step is fine enough that it will not freeze at the start the way 12.4 does. It should track the reference closely, between 8.8 and 4.12 in behaviour. Build it and confirm.

The next chapter leaves arithmetic for the disc: how the CD-ROM drive loads your levels and music while the frames keep running.
