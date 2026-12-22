// Times a read from each part of the machine and shows the cost in CPU
// cycles. Chapter 1, "The machine".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"

namespace {

// --8<-- [start:stops]
enum class Width { None, Byte, Half, Word };

struct Stop {
    const char* name;
    uint32_t address;
    Width width;
};

uint32_t s_ramWord;

const Stop c_stops[] = {
    {"Scratchpad", 0x1f800000, Width::Word},
    {"Interrupt status", 0xbf801070, Width::Word},
    {"Main RAM", reinterpret_cast<uint32_t>(&s_ramWord), Width::Word},
    {"GPU status", 0xbf801814, Width::Word},
    {"SPU status", 0xbf801dae, Width::Half},
    {"CD-ROM status", 0xbf801800, Width::Byte},
    {"BIOS ROM", 0xbfc00000, Width::Word},
};
// --8<-- [end:stops]

constexpr unsigned c_stopCount = sizeof(c_stops) / sizeof(c_stops[0]);

// --8<-- [start:timer]
volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);
// --8<-- [end:timer]

// --8<-- [start:measure]
constexpr unsigned c_loads = 32;

// The assembler repeats the load 32 times, with nothing in between.
#define TIME_LOADS(load)                                   \
    do {                                                   \
        begin = s_timerCount;                              \
        asm volatile(".rept 32\n" load " %0, 0(%1)\n.endr" \
                     : "=&r"(value)                        \
                     : "r"(address));                      \
        end = s_timerCount;                                \
    } while (0)

uint32_t timeLoads(uint32_t address, Width width) {
    uint32_t value;
    uint16_t begin, end;
    switch (width) {
        case Width::None:
            begin = s_timerCount;
            end = s_timerCount;
            break;
        case Width::Byte:
            TIME_LOADS("lbu");
            break;
        case Width::Half:
            TIME_LOADS("lhu");
            break;
        case Width::Word:
            TIME_LOADS("lw");
            break;
    }
    return uint16_t(end - begin);
}
// --8<-- [end:measure]

class Tour final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class TourScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    uint32_t m_best[c_stopCount];
    uint32_t m_overhead = 0xffff;
};

Tour tour;
TourScene tourScene;

}  // namespace

void Tour::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Tour::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&tourScene);
}

void TourScene::start(StartReason) {
    s_timerMode = 0;  // Free run, one count per CPU cycle.
    for (auto& best : m_best) best = 0xffff;
}

// --8<-- [start:frame]
void TourScene::frame() {
    // Every frame times every stop again and keeps the fastest run.
    for (unsigned i = 0; i < c_stopCount; i++) {
        const Stop& stop = c_stops[i];
        psyqo::Kernel::fastEnterCriticalSection();
        // The first call of each pair brings the code into the cache.
        timeLoads(0, Width::None);
        uint32_t overhead = timeLoads(0, Width::None);
        timeLoads(stop.address, stop.width);
        uint32_t cycles = timeLoads(stop.address, stop.width);
        psyqo::Kernel::fastLeaveCriticalSection();
        if (overhead < m_overhead) m_overhead = overhead;
        if (cycles < m_best[i]) m_best[i] = cycles;
    }

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = tour.m_font;
    gpu().clear({{.r = 0, .g = 0x20, .b = 0x18}});
    font.printf(gpu(), {{.x = 16, .y = 24}}, white,
                "CPU cycles for one read");
    for (unsigned i = 0; i < c_stopCount; i++) {
        uint32_t tenths = (m_best[i] - m_overhead) * 10 / c_loads;
        int16_t y = 56 + i * 20;
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%s",
                    c_stops[i].name);
        font.printf(gpu(), {{.x = 200, .y = y}}, white, "%2u.%u",
                    tenths / 10, tenths % 10);
    }
    // --8<-- [end:frame]

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || gpu().getFrameCount() < 60) return;
    s_reported = true;
    for (unsigned i = 0; i < c_stopCount; i++) {
        ramsyscall_printf("%s: %u cycles for %u reads\n", c_stops[i].name,
                          m_best[i] - m_overhead, c_loads);
    }
    BOOK_CI_PASS("tour stops=%u", c_stopCount);
#endif
}

int main() { return tour.run(); }
