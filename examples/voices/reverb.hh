// Reverb, with the "Room" preset from psx-spx, "SPU Reverb Examples".

#pragma once

#include <stdint.h>

#include "common/hardware/spu.h"
#include "psyqo/spu.hh"

// --8<-- [start:reverb]
constexpr uint32_t c_roomSize = 0x26c0;
constexpr uint32_t c_roomStart = 0x80000 - c_roomSize;
constexpr uint16_t c_room[32] = {
    0x007d, 0x005b, 0x6d80, 0x54b8, 0xbed0, 0x0000, 0x0000, 0xba80,
    0x5800, 0x5300, 0x04d6, 0x0333, 0x03f0, 0x0227, 0x0374, 0x01ef,
    0x0334, 0x01b5, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
    0x0000, 0x0000, 0x01b4, 0x0136, 0x00b8, 0x005c, 0x8000, 0x8000,
};

inline void setUpReverb() {
    // The unit is off, so nothing else writes here while we clear it. This
    // preset also reads the same amount of memory below its area.
    static uint32_t s_zeros[c_roomSize / 4];
    psyqo::SPU::dmaWrite(c_roomStart, s_zeros, c_roomSize);
    psyqo::SPU::dmaWrite(c_roomStart - c_roomSize, s_zeros, c_roomSize);

    auto registers = reinterpret_cast<volatile uint16_t*>(SPU_REVERB);
    for (unsigned i = 0; i < 32; i++) registers[i] = c_room[i];
    SPU_REVERB_ADDR = c_roomStart / 8;
    SPU_REVERB_LEFT = 0x3000;  // How loud the reflections are.
    SPU_REVERB_RIGHT = 0x3000;
    SPU_CTRL = SPU_CTRL | 1 << 7;  // Master enable.
}

// One bit per voice: does it feed the reverb as well as the mixer?
inline void feedReverb(uint32_t voices) {
    SPU_REVERB_EN_LOW = voices & 0xffff;
    SPU_REVERB_EN_HIGH = voices >> 16;
}
// --8<-- [end:reverb]
