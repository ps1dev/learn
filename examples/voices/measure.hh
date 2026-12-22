// The measurements quoted in chapter 10. Built only with BOOK_CI=true, and
// included in the middle of voices.cpp, whose samples it plays. Everything
// happens on voice 23, with interrupts off, and prints over the serial
// port.

constexpr unsigned c_cyclesPerSample = 768;  // 33868800 / 44100

// Counts CPU cycles past the 16 bits of the hardware counter. It has to be
// read at least once every 65536 cycles.
class Stopwatch {
    static uint16_t count() {
        return *reinterpret_cast<volatile uint16_t*>(0xbf801120);
    }
    uint16_t m_last;
    uint32_t m_cycles = 0;

  public:
    Stopwatch() {
        *reinterpret_cast<volatile uint16_t*>(0xbf801124) = 0;
        m_last = count();
    }
    uint32_t cycles() {
        uint16_t now = count();
        m_cycles += uint16_t(now - m_last);
        m_last = now;
        return m_cycles;
    }
    void waitSamples(unsigned samples) {
        uint32_t end = cycles() + samples * c_cyclesPerSample;
        while (cycles() < end);
    }
};

// Divides before multiplying: cycles * 1000 no longer fits in 32 bits once
// cycles passes 4.29 million, which is 127 ms.
unsigned toMicroseconds(uint32_t cycles) {
    return cycles / 33869 * 1000 + cycles % 33869 * 1000 / 33869;
}

constexpr unsigned c_testVoice = 23;
constexpr uint16_t c_testBit = 1 << (c_testVoice - 16);
constexpr uint32_t c_testAddr = 0x3000;
// Instant attack, sustain at the top and never moving, instant release.
constexpr uint32_t c_holdAdsr = 0x1fc0'00ff;

void keyTestVoice(uint32_t address, uint16_t pitch, uint32_t adsr) {
    psyqo::SPU::ChannelPlaybackConfig config = {};
    config.sampleRate.value = pitch;
    config.volumeLeft = config.volumeRight = 0x1000;
    config.adsr = adsr;
    psyqo::SPU::playADPCM(c_testVoice, address, config, true);
}

void silenceTestVoice() {
    SPU_VOICES[c_testVoice].adsrHi = 0x1fc0;
    SPU_KEY_OFF_HIGH = c_testBit;
    Stopwatch().waitSamples(400);
}

unsigned countDifferences(const void* a, const void* b, unsigned size) {
    auto left = reinterpret_cast<const uint8_t*>(a);
    auto right = reinterpret_cast<const uint8_t*>(b);
    unsigned wrong = 0;
    for (unsigned i = 0; i < size; i++) wrong += left[i] != right[i];
    return wrong;
}

bool measureUpload() {
    Stopwatch watch;
    psyqo::SPU::dmaWrite(c_padAddr, &c_pad, sizeof(c_pad));
    uint32_t cycles = watch.cycles();
    static adpcm::Sample<c_padBlocks> s_readback;
    readSoundRam(c_padAddr, &s_readback, sizeof(s_readback));
    unsigned wrong = countDifferences(&c_pad, &s_readback, sizeof(c_pad));
    ramsyscall_printf("upload %u bytes: %u cycles, %u us, %u differ\n",
                      unsigned(sizeof(c_pad)), cycles,
                      toMicroseconds(cycles), wrong);
    return wrong == 0;
}

// A linear attack with step 0 adds 7 at a time. Up to shift 11 it does so
// every sample, 7 << (11 - shift) at once. Past 11 it waits 1 << (shift -
// 11) samples between steps.
bool measureAttack(unsigned shift) {
    unsigned size = shift < 11 ? 7 << (11 - shift) : 7;
    unsigned period = shift < 11 ? 1 : 1 << (shift - 11);
    unsigned predicted = (0x7fff + size - 1) / size * period;

    silenceTestVoice();
    keyTestVoice(c_padAddr, 0x1000, c_holdAdsr | shift << 10);
    Stopwatch watch;
    while (envelopeOf(c_testVoice) < 0x7fff) {
        if (watch.cycles() > 200'000'000) return false;
    }
    uint32_t cycles = watch.cycles();
    unsigned samples = cycles / c_cyclesPerSample;
    ramsyscall_printf(
        "attack shift %u: predicted %u samples, %u us; measured %u, %u "
        "us\n",
        shift, predicted, toMicroseconds(predicted * c_cyclesPerSample),
        samples, toMicroseconds(cycles));
    // Key on takes a few samples to be served.
    return samples >= predicted - 2 && samples <= predicted + 12;
}

// The time from key on to the loop-end bit of the pad sample.
void measureLength(uint16_t pitch) {
    silenceTestVoice();
    keyTestVoice(c_padAddr, pitch, c_holdAdsr);
    Stopwatch watch;
    watch.waitSamples(10);  // Key on clears the bit.
    auto endx = reinterpret_cast<volatile uint16_t*>(0xbf801d9e);
    while (!(*endx & c_testBit) && watch.cycles() < 200'000'000);
    ramsyscall_printf("pitch %04x: loop end after %u us\n", pitch,
                      toMicroseconds(watch.cycles()));
}

// Plays one block with the given flags and reports the envelope 5 ms and
// 100 ms later. A block of 28 samples lasts 0.6 ms.
void measureFlags(uint8_t flags) {
    static adpcm::Sample<1> s_block;
    s_block = adpcm::encode<1>(c_sine, 0);
    s_block.blocks[0].flags = flags;
    silenceTestVoice();
    psyqo::SPU::dmaWrite(c_testAddr, &s_block, sizeof(s_block));
    // So that a jump that is not to this block lands somewhere known.
    SPU_VOICES[c_testVoice].sampleRepeatAddr = 0x1000 / 8;
    keyTestVoice(c_testAddr, 0x1000, c_holdAdsr);
    Stopwatch watch;
    watch.waitSamples(220);
    unsigned early = envelopeOf(c_testVoice);
    watch.waitSamples(4190);
    ramsyscall_printf(
        "one block, flags %u: ENVX %04x, then %04x, "
        "repeat at %05x\n",
        flags, early, envelopeOf(c_testVoice),
        SPU_VOICES[c_testVoice].sampleRepeatAddr * 8);
}

// A voice with no end flag of its own reads on until it meets one. Finds
// the first in what was left in sound RAM after the block of measureFlags.
void findNextEnd() {
    static adpcm::Sample<256> s_after;
    readSoundRam(c_testAddr, &s_after, sizeof(s_after));
    for (unsigned i = 1; i < 256; i++) {
        if (!(s_after.blocks[i].flags & adpcm::EndMute)) continue;
        ramsyscall_printf("next end flag: %u blocks later, flags %02x\n", i,
                          s_after.blocks[i].flags);
        return;
    }
    ramsyscall_printf("next end flag: none in 255 blocks\n");
}

// Sustain level 0 stops the decay above zero.
void measureSustain(unsigned level) {
    silenceTestVoice();
    keyTestVoice(c_padAddr, 0x1000, (c_keyAdsr & ~15) | level);
    Stopwatch().waitSamples(22050);
    ramsyscall_printf("sustain level %u: ENVX %04x after 500 ms\n", level,
                      envelopeOf(c_testVoice));
}

// Writes key on and key off for one voice back to back, 32 times, and
// counts how often the voice is audible, and restarted, 40 samples later.
// The attack is slow, so a restarted voice is near the bottom.
void measureBothKeys(const char* name, bool held, int first, int second) {
    unsigned restarted = 0, untouched = 0, silent = 0;
    for (unsigned i = 0; i < 32; i++) {
        silenceTestVoice();
        Stopwatch watch;
        if (held) {
            keyTestVoice(c_padAddr, 0x1000, c_holdAdsr);
            watch.waitSamples(400);
        }
        SPU_VOICES[c_testVoice].adsrLo = 11 << 10 | 0xff;
        watch.waitSamples(2 + i % 2);
        for (unsigned j = 0; j < i * 48; j++) asm volatile("");
        for (int key : {first, second}) {
            if (key > 0) SPU_KEY_ON_HIGH = c_testBit;
            if (key < 0) SPU_KEY_OFF_HIGH = c_testBit;
        }
        watch.waitSamples(40);
        unsigned level = envelopeOf(c_testVoice);
        if (level == 0) {
            silent++;
        } else if (level < 0x1000) {
            restarted++;
        } else {
            untouched++;
        }
    }
    ramsyscall_printf("%s: %u silent, %u restarted, %u untouched\n", name,
                      silent, restarted, untouched);
}

// Keys a voice on, waits, and keys it off, 32 times for each wait. How many
// of the key offs are heard?
void measureKeyOffGap() {
    ramsyscall_printf("key off heard, of 32, 0 to 8 samples after key on:");
    for (unsigned gap = 0; gap <= 8; gap++) {
        unsigned heard = 0;
        for (unsigned i = 0; i < 32; i++) {
            silenceTestVoice();
            SPU_VOICES[c_testVoice].adsrLo = 11 << 10 | 0xff;
            Stopwatch watch;
            while (watch.cycles() < i * 48);
            SPU_KEY_ON_HIGH = c_testBit;
            uint32_t end = watch.cycles() + gap * c_cyclesPerSample;
            while (watch.cycles() < end);
            SPU_KEY_OFF_HIGH = c_testBit;
            watch.waitSamples(60);
            heard += envelopeOf(c_testVoice) == 0;
        }
        ramsyscall_printf(" %u", heard);
    }
    ramsyscall_printf("\n");
}

// The work area is zero until a voice feeds it.
bool measureReverb() {
    static uint8_t s_area[c_roomSize];
    auto count = [&]() {
        readSoundRam(c_roomStart, s_area, sizeof(s_area));
        unsigned used = 0;
        for (uint8_t byte : s_area) used += byte != 0;
        return used;
    };
    silenceTestVoice();
    unsigned before = count();
    feedReverb(uint32_t(c_testBit) << 16);
    keyTestVoice(c_padAddr, 0x1000, c_holdAdsr);
    Stopwatch().waitSamples(8820);
    unsigned after = count();
    feedReverb(0);
    silenceTestVoice();
    ramsyscall_printf("reverb area: %u bytes used, then %u of %u\n", before,
                      after, unsigned(sizeof(s_area)));
    return before == 0 && after > sizeof(s_area) / 4;
}

void measureEverything() {
    psyqo::Kernel::fastEnterCriticalSection();
    bool good = measureUpload();
    for (unsigned shift = 9; shift < 15; shift++) {
        good = measureAttack(shift) && good;
    }
    good = measureReverb() && good;
    for (unsigned pitch :
         {0x0053, 0x0800, 0x1000, 0x2000, 0x3fff, 0x8000}) {
        measureLength(pitch);
    }
    for (unsigned flags : {7, 5, 3, 1, 0}) measureFlags(flags);
    findNextEnd();
    measureSustain(0);
    measureSustain(10);
    measureBothKeys("silent voice, on then off", false, 1, -1);
    measureBothKeys("silent voice, off then on", false, -1, 1);
    measureBothKeys("held voice, on then off", true, 1, -1);
    measureBothKeys("held voice, off then on", true, -1, 1);
    measureBothKeys("held voice, on", true, 1, 0);
    measureKeyOffGap();
    psyqo::Kernel::fastLeaveCriticalSection();
    if (good) {
        BOOK_CI_PASS("voices upload=%u attacks=6", unsigned(sizeof(c_pad)));
    }
}
