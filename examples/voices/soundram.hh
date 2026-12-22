// Reads sound RAM back into main RAM. psyqo only writes it. The sequence is
// the one in psx-spx, "SPU RAM DMA-Read".

#pragma once

#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/spu.h"
#include "psyqo/kernel.hh"

// `size` is in bytes, and a multiple of 64.
inline void readSoundRam(uint32_t address, void* data, unsigned size) {
    auto setMode = [](unsigned mode) {
        SPU_CTRL = (SPU_CTRL & ~0x30) | mode << 4;
        for (unsigned i = 0; i < 5000; i++) {
            if ((SPU_STATUS & 0x30) == mode << 4) return;
        }
    };
    setMode(0);
    SPU_RAM_DTA = address / 8;
    setMode(3);

    // Reads need slower DMA timings than writes.
    uint32_t timings = SBUS_DEV4_CTRL;
    SBUS_DEV4_CTRL = 0x220931e1;
    DPCR |= 1 << 19;
    DMA_CTRL[DMA_SPU].MADR = reinterpret_cast<uint32_t>(data);
    DMA_CTRL[DMA_SPU].BCR = 16 | (size / 64) << 16;
    psyqo::Kernel::dmaReleaseBarrier();
    DMA_CTRL[DMA_SPU].CHCR = 0x01000200;
    while (DMA_CTRL[DMA_SPU].CHCR & 0x01000000);
    psyqo::Kernel::dmaAcquireBarrier();
    SBUS_DEV4_CTRL = timings;
    setMode(0);
}
