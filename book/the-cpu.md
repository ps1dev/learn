---
title: The CPU
description: How to read what your C++ compiles to on the PlayStation, count its cycles by hand, and avoid the habits that hurt.
---

<p class="book-chapter">Chapter 2</p>

# The CPU

Here is a loop you have written many times:

```cpp
--8<-- "examples/loops/loops.cpp:sum"
```

On a PlayStation it takes 13 cycles per element. A small change brings it to 10, another to 4. By the end of this chapter you will be able to work out all three numbers on paper, before running anything.

That is possible because this CPU is simple. It starts one instruction at a time, in the order they are written. On a modern processor, caches and out-of-order execution make this kind of counting impractical.

## A processor in one page

The CPU is a [MIPS](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/), a design from the 1980s known for having few and simple instructions. What you need to know about it fits in a short list:

- It has 32 registers of its own. These are 32-bit variables inside the CPU, with names in place of addresses, and have nothing to do with the device registers of chapter 1. One of them, called `zero`, always holds 0.
- Arithmetic works on these registers only. To add a number from memory, you first load it into one.
- Every instruction is 4 bytes long.
- An instruction takes one cycle, when it is already in the instruction cache and has nothing to wait for.

The rest of the chapter is about that last sentence: what an instruction may have to wait for.

These are the instructions we will meet:

| Instruction | What it does |
|---|---|
| `lw v1,0(a0)` | Loads the word at address `a0 + 0` into `v1` |
| `move v0,zero` | Copies: `v0 = 0` |
| `addu v0,v0,v1` | Adds: `v0 = v0 + v1` |
| `addiu a0,a0,4` | Adds a constant: `a0 = a0 + 4` |
| `sll a2,v1,0x2` | Shifts left: `a2 = v1 << 2` |
| `bne a0,a1,loop` | Jumps to `loop` if `a0` and `a1` differ |
| `b loop` | Always jumps to `loop` |
| `jr ra` | Jumps to the address in `ra` |
| `nop` | Does nothing for one cycle |

By convention, a function finds its arguments in `a0` to `a3`, returns its result in `v0`, and jumps back to the address in `ra`.

## Reading your own code

The compiler for this machine is GCC or Clang, the same ones you use elsewhere, set to produce MIPS code. The toolchain also brings `objdump`, which prints the instructions of a compiled program:

```
mipsel-none-elf-objdump -d -C loops.elf
```

Here is `sum`. We replaced the addresses with labels and added the comments.

```
sum:
    move   v1,zero          # i = 0
    move   v0,zero          # total = 0
test:
    bne    v1,a1,body       # i != count? go on
    sll    a2,v1,0x2        # a2 = i * 4
    jr     ra               # return
    nop
body:
    addu   a2,a0,a2         # a2 = data + i * 4
    lw     a2,0(a2)         # a2 = data[i]
    addiu  v1,v1,1          # i++
    b      test
    addu   v0,v0,a2         # total += a2
```

Two things look wrong. The `sll` is needed by the loop body, but it sits after the `bne` that jumps there. And the last `addu`, the one that does the work of the whole function, comes after the jump back.

Both are correct. On this CPU, [the instruction after a jump always runs](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#jumps-and-branches), whether or not the jump is taken. By the time the CPU works out that it has to jump, the next instruction has already started, and it runs. That place after a jump is called the **branch delay slot**. The compiler fills it with something useful when it can, and with a `nop` when it can't.

Loads have [a delay slot of their own](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#caution-load-delay). This one is separate from the time RAM takes to answer. Even when the CPU has waited for RAM, the value reaches the register one instruction late, and the instruction right after the `lw` would still see the old content. In `sum`, the `i++` sits in that place, so nothing is lost.

You never have to manage these slots in C++. You do have to recognize them, or the listing makes no sense.

## Counting

Now count the instructions that run for each element, from `test` around to `test` again: `bne`, `sll`, `addu`, `lw`, `addiu`, `b`, `addu`. Seven instructions, seven cycles.

One of them is a load from main RAM. Chapter 1 measured that: 7 cycles where another instruction takes 1, so 6 more. Seven and six make 13, the number at the top of this page.

Can it be better? The compiler was asked for small code: psyqo's build uses the option `-Os` by default, because 2 MB fill up quickly. For the few functions where time matters more, ask for speed instead:

```cpp
--8<-- "examples/loops/loops.cpp:sumFast"
```

The C++ is the same. The loop is now this:

```
loop:
    lw     v1,0(a0)         # v1 = *data
    addiu  a0,a0,4          # data++
    bne    a0,a1,loop       # data != end? again
    addu   v0,v0,v1         # total += v1
```

The compiler dropped `i` and moves the pointer itself. The test went to the bottom, so there is one jump per turn. Every delay slot does useful work. Four instructions and 6 cycles of waiting: 10.

More than half of that time is spent waiting for RAM. If the data is in the scratchpad, there is no wait at all:

<figure markdown="0">
--8<-- "one-turn.svg"
<figcaption>One turn of the loop. Each tick is a cycle.</figcaption>
</figure>

A table in the scratchpad runs this loop two and a half times faster, in 1 KB of room. Put things there that you read many times: lookup tables, the matrix you are applying, the state of the inner loop. Data that you read once has to be copied in first, and the copy costs as much as the read you wanted to avoid.

## What the console says

The program for this chapter runs these loops over 128 elements and prints the cycles for each element. We ran it on four consoles, which agreed to within two cycles over the 128 elements. Here are the predictions beside the measurements:

| Loop | Instructions | Waiting | Predicted | Measured |
|---|---|---|---|---|
| `sum` | 7 | 6 | 13 | 13.3 |
| `sumFast` | 4 | 6 | 10 | 10.4 |
| `sumFast`, scratchpad | 4 | 0 | 4 | 4.2 |
| `sumByFour` | 2.5 | 6 | 8.5 | 8.0 |
| `sumByFour`, scratchpad | 2.5 | 0 | 2.5 | 2.7 |
| `sumUnaligned` | 6 | 12 | 18 | 18.4 |
| `sumSquares` | 6 | 6 + 6 | 18 | 18.4 |
| `sumInverses` | 7 | 6 + 36 | 49 | 49.3 |

The measurements sit a little higher. They include the call and the few instructions around the loop, and RAM sometimes makes a read wait while it refreshes itself. The rest of the chapter goes through the loops we haven't seen yet.

### Four at a time

Two of the four instructions in `sumFast` only manage the loop. We can share them between several elements:

```cpp
--8<-- "examples/loops/loops.cpp:sumByFour"
```

This is called **unrolling**. One turn is now ten instructions for four elements. In the scratchpad that helps, from 4.2 cycles to 2.7. From main RAM it helps less, because the four loads still have to wait.

It is also the one row where the prediction is too high. Our rule says that a load costs six extra cycles, always. The real cost is a little lower, for a reason worth seeing.

### Hiding the wait

While RAM prepares its answer, the CPU [can go on with other instructions](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#load-shadow), as long as they touch neither memory nor the loaded register. How much does that hide? A second program, `hiding`, puts N such instructions after a load and times the whole group. In one column nothing uses the loaded value. In the other, one more instruction uses it at the end.

| Instructions after the load | Value not used | Value used at the end |
|---|---|---|
| 0 | 7 | |
| 1 | 8 | 9 |
| 2 to 6 | 9 | 10 |
| 7 | 10 | 11 |
| 8 | 11 | 12 |

These are cycles for the whole group, rounded, measured on an SCPH-5501.

With nothing after it, a load takes its 7 cycles. The first two instructions after it cost a cycle each, as usual. The next four are free: the total stays the same whether there are two of them or six.

The loops in this chapter are too short to profit. In `sumFast`, the value is needed three instructions after the load, before the free places begin. That is why the simple rule works so well for them. In longer code, the gain is real. If you load a value early, do some arithmetic on other registers, and only then use it, part of the arithmetic costs nothing. The compiler tries to order your code this way at `-O2`.

So treat the simple rule as an upper limit. Code that mixes loads and arithmetic can do better than it says.

### Multiplying and dividing

```cpp
--8<-- "examples/loops/loops.cpp:math"
```

Multiplications and divisions run in a separate unit. The CPU starts one with `mult` or `div`, and collects the result later with `mflo`. If it comes too early, it waits. The waits are [well known](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#multiplydivide):

| Operation | Cycles |
|---|---|
| Multiply, one factor under 2048 | 6 |
| Multiply, one factor under about a million | 9 |
| Multiply, anything larger | 13 |
| Divide | 36 |

Only one of the two factors decides, the one the compiler puts first in the `mult`. Which one that is, `objdump` will tell you.

Our squares are of small numbers, so each costs 6. A division costs 36, always. Dividing an unsigned number by a constant power of two is only a shift, one cycle, and a signed one takes about four. So choose powers of two for the sizes you divide by.

The unit works on its own, so a good compiler starts a division early and does other work before asking for the result. In these loops there is no other work to do.

The instruction counts in the table hide two small surprises. `sumInverses` has a seventh instruction because the compiler adds a test for division by zero. `sumUnaligned`, which we will come to, has a `nop`.

## The instruction cache

So far every instruction took one cycle, because it was already in the **instruction cache**. What if it isn't? The program has one more row, where `sumFast` runs through the uncached copy of main RAM, at `0xa0000000`. The same four instructions, on the same data, take 28.9 cycles per element, up from 10.4. Each instruction now has to come from RAM too, and that adds between 4 and 5 cycles to each.

The cache holds [4 KB of code](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#i-cache), in 256 lines of 16 bytes. It is **direct-mapped**, which means that each address has one possible place in it, given by the address modulo 4096. The first time through a piece of code, the CPU fills the cache. After that the code runs at full speed, until something else takes its place.

Two consequences are worth keeping in mind:

- A loop that sits in one stretch of 4 KB, with every function it calls, pays for RAM once. In a larger one, the parts that share a place in the cache are fetched again on each turn.
- Two functions that are 4096 bytes apart in memory push each other out. If a loop calls both, it may slow down for no visible reason, and speed up again when you add a line of code somewhere else.

This is the other reason for compiling with `-Os`. Small code stays in the cache.

## Two ways to crash

Some valid-looking C++ stops this CPU completely. You will meet both of these.

### A pointer that isn't aligned

A `lw` needs an address that is [a multiple of 4](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#loadstore-alignment), and a `lh`, the 16-bit load, needs an even one. Your compiler takes care of its own variables. The trouble starts when you turn a byte pointer into something wider:

```cpp
uint32_t readWord(const uint8_t* bytes) {
    return *reinterpret_cast<const uint32_t*>(bytes);
}
```

On a PC this usually works with any pointer. Here, if `bytes` is not a multiple of 4, the `lw` raises an **exception**: the CPU abandons the program and jumps to an error handler. PCSX-Redux can report it like this:

```
Unaligned address 0x800101c1 in LW from 0x8001009c
```

The second address is the instruction that failed, and `objdump` tells you which function it belongs to. A real console says nothing. The picture freezes.

To get this report, turn off the *Dynarec CPU* in the emulation settings. With it on, which is the default, the emulator lets the bad load through, and your program works until the day you try it on a console.

This happens most often with data files, where a 32-bit field follows a string of any length. The best fix is to lay out your files so that every field is aligned. When you can't, tell the compiler that the value may be unaligned:

```cpp
--8<-- "examples/loops/loops.cpp:unaligned"
```

That is what `packed` does here. The compiler then uses [a pair of instructions](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#unaligned-loadstore), `lwl` and `lwr`, that each load the part of the word on one side of a boundary. That makes two reads in place of one, so 18 cycles per element in place of 10. It is safe for a file header. Don't use it in a hot loop.

### A float

```cpp
float half(float x) { return x * 0.5f; }
```

This compiles without a warning, to floating-point instructions such as `lwc1` and `mul.s`. The PlayStation's CPU has [no floating-point unit](https://psx-spx.consoledev.net/dev/ps1/cpu/cpuspecifications/#cop0r12-sr-system-status-register-rw), so there is nothing to run them. The result is another exception, and another frozen picture.

Floats are fine in `constexpr` code, where the compiler does the math on your PC and only the result reaches the console. Everything else is done with integers that stand for fractions. That is called fixed point, and chapter 8 is about it.

## Habits to change

You now have enough to correct a few reflexes from modern machines:

- **Reading memory is not nearly free.** Load a value once, keep it in a local variable, and use it many times. Local variables usually live in registers.
- **Recomputing often beats looking up.** A read from main RAM costs as much as seven additions. A table is only worth it when the computation is longer than that, or when the table is in the scratchpad.
- **Division is expensive.** One division costs as much as five reads.
- **Compile for size**, so that code stays in the cache, and for speed only in the few functions that run hot.
- **Measure, then read the listing.** The timer tells you which loop is slow, and `objdump` shows why.

## Running it

<figure class="book-screen" markdown="0">
<img src="../img/loops.png" width="720" height="540" alt="The loops program on a television: a list of nine loops with their cost in cycles per element.">
<figcaption>The program on a real console (SCPH-7001).</figcaption>
</figure>

<p class="book-run"><a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/loops.ps-exe">Run loops in your browser</a></p>

<p class="book-run"><a class="md-button" target="_blank" href="https://tools.psx.dev/redux/?exe=https://learn.consoledev.net/play/hiding.ps-exe">Run hiding in your browser</a></p>

Download [loops](/play/loops.ps-exe) and [hiding](/play/hiding.ps-exe), or build them from [their](https://github.com/ps1dev/learn/tree/main/examples/loops) [sources](https://github.com/ps1dev/learn/tree/main/examples/hiding). As in chapter 1, the numbers in an emulator will differ.

## Try it

1. Predict the cost per element of a loop that copies words from one array in main RAM to another. A store, `sw`, normally takes one cycle, because the CPU [hands it to a queue](https://psx-spx.consoledev.net/dev/ps1/system/memorymap/#write-queue) and goes on. A real console is slower than this prediction. Why might that be?
2. `sumSquares` multiplies numbers from 1 to 128. What would it cost per element if they were all around 100,000?
3. Run `objdump` on a small function of your own. Find the delay slots, and count how many hold a `nop`.
4. Here is a structure from a file: a `uint8_t` followed by a `uint32_t`, packed. How would you change the file format so that nothing has to be read with `lwl` and `lwr`?

??? question "Answers to 1, 2 and 4"

    **1.** The loop needs a load, a store, an increment for each of the two pointers, and the jump: `lw`, `addiu`, `sw`, `bne`, `addiu`. Five instructions and 6 cycles of waiting make 11. A console shows 14.4. The queued store has to reach RAM too, over the same bus, and a load can't start while a store is using it.

    **2.** 100,000 is over 2048 and under a million, so each multiplication takes 9 cycles instead of 6. That makes 21.

    **4.** Add three unused bytes, so that the structure is 8 bytes long and the `uint32_t` starts at a multiple of 4. Then remove `packed`, because the compiler only trusts the layout without it. The data also has to be loaded at a multiple of 4 in memory.

Next, we follow the console from power-on to the first line of your program, and then through its first frame.
