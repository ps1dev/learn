// Reads a rectangle of VRAM back into main RAM. The examples use it to
// check what they have drawn.

#pragma once

#include <stdint.h>

#include "psyqo/gpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/primitives/common.hh"

inline void readVRAM(psyqo::GPU &gpu, psyqo::Rect region, uint32_t *out) {
  gpu.waitReady(); // Everything sent so far is now drawn.
  gpu.sendRaw(0xc0000000);
  gpu.sendRaw(region.pos.packed);
  gpu.sendRaw(region.size.packed);
  unsigned words = (region.size.w * region.size.h + 1) / 2;
  for (unsigned i = 0; i < words; i++) {
    // Status bit 27: the GPU has a word for us.
    while (!(psyqo::Hardware::GPU::Ctrl & uint32_t(0x08000000)))
      ;
    out[i] = psyqo::Hardware::GPU::Data;
  }
}
