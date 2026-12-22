// Runs a few small loops and shows what each costs per element, in CPU
// cycles. Chapter 2, "The CPU".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"

namespace {

constexpr unsigned c_count = 128;

uint32_t s_ram[c_count];
uint32_t* const c_scratchpad = reinterpret_cast<uint32_t*>(0x1f800000);

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

using Loop = uint32_t (*)(const uint32_t*, unsigned);

}  // namespace

// --8<-- [start:sum]
[[gnu::noinline]] uint32_t sum(const uint32_t* data, unsigned count) {
    uint32_t total = 0;
    for (unsigned i = 0; i < count; i++) total += data[i];
    return total;
}
// --8<-- [end:sum]

// --8<-- [start:sumFast]
#define HOT [[gnu::noinline, gnu::optimize("O2")]]

HOT uint32_t sumFast(const uint32_t* data, unsigned count) {
    uint32_t total = 0;
    for (unsigned i = 0; i < count; i++) total += data[i];
    return total;
}
// --8<-- [end:sumFast]

// --8<-- [start:sumByFour]
HOT uint32_t sumByFour(const uint32_t* data, unsigned count) {
    uint32_t total = 0;
    for (unsigned i = 0; i < count; i += 4) {
        total += data[i] + data[i + 1] + data[i + 2] + data[i + 3];
    }
    return total;
}
// --8<-- [end:sumByFour]

// --8<-- [start:math]
HOT uint32_t sumSquares(const uint32_t* data, unsigned count) {
    uint32_t total = 0;
    for (unsigned i = 0; i < count; i++) total += data[i] * data[i];
    return total;
}

HOT uint32_t sumInverses(const uint32_t* data, unsigned count) {
    uint32_t total = 0;
    for (unsigned i = 0; i < count; i++) total += 1000000 / data[i];
    return total;
}
// --8<-- [end:math]

// --8<-- [start:unaligned]
struct [[gnu::packed]] Unaligned {
    uint32_t value;
};

HOT uint32_t sumUnaligned(const uint32_t* data, unsigned count) {
    auto words = reinterpret_cast<const Unaligned*>(data);
    uint32_t total = 0;
    for (unsigned i = 0; i < count; i++) total += words[i].value;
    return total;
}
// --8<-- [end:unaligned]

namespace {

// The same function, reached through the uncached copy of main RAM.
Loop uncached(Loop loop) {
    return reinterpret_cast<Loop>(reinterpret_cast<uint32_t>(loop) +
                                  0x20000000);
}

struct Run {
    const char* name;
    Loop loop;
    const uint32_t* data;
};

const Run c_runs[] = {
    {"sum", sum, s_ram},
    {"sumFast", sumFast, s_ram},
    {"  uncached code", uncached(sumFast), s_ram},
    {"  scratchpad", sumFast, c_scratchpad},
    {"sumByFour", sumByFour, s_ram},
    {"  scratchpad", sumByFour, c_scratchpad},
    {"sumUnaligned", sumUnaligned, s_ram},
    {"sumSquares", sumSquares, s_ram},
    {"sumInverses", sumInverses, s_ram},
};

constexpr unsigned c_runCount = sizeof(c_runs) / sizeof(c_runs[0]);

uint32_t timeLoop(Loop loop, const uint32_t* data) {
    uint16_t begin = s_timerCount;
    loop(data, c_count);
    uint16_t end = s_timerCount;
    return uint16_t(end - begin);
}

class Loops final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class LoopsScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    uint32_t m_best[c_runCount];
};

Loops loops;
LoopsScene loopsScene;

}  // namespace

void Loops::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Loops::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&loopsScene);
}

void LoopsScene::start(StartReason) {
    s_timerMode = 0;  // Free run, one count per CPU cycle.
    for (unsigned i = 0; i < c_count; i++) {
        s_ram[i] = i + 1;
        c_scratchpad[i] = i + 1;
    }
    for (auto& best : m_best) best = 0xffff;
}

void LoopsScene::frame() {
    for (unsigned i = 0; i < c_runCount; i++) {
        const Run& run = c_runs[i];
        psyqo::Kernel::fastEnterCriticalSection();
        timeLoop(run.loop, run.data);  // Brings the code into the cache.
        uint32_t cycles = timeLoop(run.loop, run.data);
        psyqo::Kernel::fastLeaveCriticalSection();
        if (cycles < m_best[i]) m_best[i] = cycles;
    }

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = loops.m_font;
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    font.printf(gpu(), {{.x = 16, .y = 24}}, white,
                "CPU cycles per element");
    for (unsigned i = 0; i < c_runCount; i++) {
        uint32_t tenths = m_best[i] * 10 / c_count;
        int16_t y = 48 + i * 18;
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%s",
                    c_runs[i].name);
        font.printf(gpu(), {{.x = 200, .y = y}}, white, "%2u.%u",
                    tenths / 10, tenths % 10);
    }

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || gpu().getFrameCount() < 60) return;
    s_reported = true;
    uint32_t expected = c_count * (c_count + 1) / 2;
    unsigned right = 0;
    for (unsigned i = 0; i < c_runCount; i++) {
        uint32_t result = c_runs[i].loop(c_runs[i].data, c_count);
        if (result == expected) right++;
        ramsyscall_printf("%s: %u cycles for %u elements, result %u\n",
                          c_runs[i].name, m_best[i], c_count, result);
    }
    // All but the last two loops compute the same sum.
    if (right == c_runCount - 2) {
        BOOK_CI_PASS("loops runs=%u", c_runCount);
    }
#endif
}

int main() { return loops.run(); }
