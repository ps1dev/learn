// An encoder for the SPU's ADPCM format that runs in the compiler, so the
// samples of the sound examples are made here and end up as constants in
// the program. Chapter 10, "Sound". The format is described in psx-spx,
// under "SPU ADPCM Samples" and "XA-ADPCM Header Bytes".

#pragma once

#include <stdint.h>

namespace adpcm {

constexpr unsigned c_samplesPerBlock = 28;

// --8<-- [start:block]
struct Block {
    uint8_t header;    // Bits 0-3: shift. Bits 4-6: filter.
    uint8_t flags;     // What to do after this block.
    uint8_t data[14];  // 28 steps of 4 bits, the low half of a byte first.
};

enum Flags : uint8_t {
    EndMute = 1,    // Last block: jump to the loop start and go silent.
    EndRepeat = 3,  // Last block: jump to the loop start and go on.
    LoopStart = 4,  // Remember this block's address as the loop start.
};
// --8<-- [end:block]

constexpr int clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

// --8<-- [start:decode]
// The two samples that came before, as the decoder saw them.
struct Past {
    int old = 0, older = 0;
};

constexpr int c_oldWeight[5] = {0, 60, 115, 98, 122};
constexpr int c_olderWeight[5] = {0, 0, -52, -55, -60};

constexpr int predict(unsigned filter, Past past) {
    return (past.old * c_oldWeight[filter] +
            past.older * c_olderWeight[filter] + 32) >>
           6;
}

constexpr int decode(int step, unsigned shift, unsigned filter,
                     Past& past) {
    int sample = predict(filter, past) + step * (4096 >> shift);
    sample = clamp(sample, -32768, 32767);
    past = {sample, past.old};
    return sample;
}
// --8<-- [end:decode]

struct Encoded {
    Block block;
    Past past;  // Where the decoder is after this block.
    int64_t error;
};

// --8<-- [start:encode]
constexpr Encoded encodeWith(unsigned filter, unsigned shift,
                             const int16_t* samples, Past past) {
    Encoded result = {};
    result.block.header = shift | filter << 4;
    int size = 4096 >> shift;
    for (unsigned i = 0; i < c_samplesPerBlock; i++) {
        int missing = samples[i] - predict(filter, past);
        int half = missing < 0 ? -size / 2 : size / 2;
        int step = clamp((missing + half) / size, -8, 7);
        int64_t error = samples[i] - decode(step, shift, filter, past);
        result.error += error * error;
        result.block.data[i / 2] |= (step & 15) << (i % 2 * 4);
    }
    result.past = past;
    return result;
}

constexpr Encoded encodeBlock(const int16_t* samples, Past past,
                              unsigned filters = 5) {
    Encoded best = encodeWith(0, 0, samples, past);
    for (unsigned filter = 0; filter < filters; filter++) {
        for (unsigned shift = 0; shift <= 12; shift++) {
            Encoded trial = encodeWith(filter, shift, samples, past);
            if (trial.error < best.error) best = trial;
        }
    }
    return best;
}
// --8<-- [end:encode]

// A whole sample, ready to upload. DMA wants it aligned to 4 bytes.
template <unsigned N>
struct alignas(4) Sample {
    Block blocks[N];
};

// --8<-- [start:sample]
// Encodes N blocks. Playback goes back to block `loop` after the last one,
// or falls silent there if `loop` is N.
template <unsigned N>
constexpr Sample<N> encode(const int16_t* samples, unsigned loop) {
    Sample<N> result = {};
    Past past;
    for (unsigned i = 0; i < N; i++) {
        // The loop start is reached from two places, with two different
        // pasts. Filter 0 looks at neither.
        unsigned filters = i == loop ? 1 : 5;
        Encoded encoded =
            encodeBlock(samples + i * c_samplesPerBlock, past, filters);
        past = encoded.past;
        result.blocks[i] = encoded.block;
    }
    if (loop < N) result.blocks[loop].flags |= LoopStart;
    result.blocks[N - 1].flags |= loop < N ? EndRepeat : EndMute;
    return result;
}
// --8<-- [end:sample]

}  // namespace adpcm
