// Places instructions that need no memory after a load, and shows how much
// of its wait they hide. Chapter 2, "The CPU".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"

namespace {

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

uint32_t s_ramWord = 1;
constexpr unsigned c_times = 32;
constexpr unsigned c_most = 8;

// --8<-- [start:hide]
// 32 times: one load, `others` instructions that don't need its result,
// and then, if `use` is 1, one that does.
template <int others, int use>
uint32_t timeLoad() {
    uint32_t address = reinterpret_cast<uint32_t>(&s_ramWord);
    uint32_t value, total = 0;
    asm volatile("" : "+r"(address));
    uint16_t begin = s_timerCount;
    asm volatile(
        ".set push\n"
        ".set noreorder\n"
        ".rept 32\n"
        "    lw %0, 0(%2)\n"
        "    .rept %3\n"
        "        nop\n"
        "    .endr\n"
        "    .rept %4\n"
        "        addu %1, %1, %0\n"
        "    .endr\n"
        ".endr\n"
        "nop\n"
        ".set pop"
        : "=&r"(value), "+r"(total)
        : "r"(address), "i"(others), "i"(use));
    uint16_t end = s_timerCount;
    return uint16_t(end - begin);
}
// --8<-- [end:hide]

using Test = uint32_t (*)();

const Test c_alone[] = {
    timeLoad<0, 0>, timeLoad<1, 0>, timeLoad<2, 0>,
    timeLoad<3, 0>, timeLoad<4, 0>, timeLoad<5, 0>,
    timeLoad<6, 0>, timeLoad<7, 0>, timeLoad<8, 0>,
};
// The result can't be used by the very next instruction.
const Test c_used[] = {
    timeLoad<1, 1>, timeLoad<2, 1>, timeLoad<3, 1>, timeLoad<4, 1>,
    timeLoad<5, 1>, timeLoad<6, 1>, timeLoad<7, 1>, timeLoad<8, 1>,
};

class Hiding final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class HidingScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    uint32_t m_alone[c_most + 1];
    uint32_t m_used[c_most + 1];
};

Hiding hiding;
HidingScene hidingScene;

void measure(Test test, uint32_t& best) {
    psyqo::Kernel::fastEnterCriticalSection();
    test();  // Brings the code into the cache.
    uint32_t cycles = test();
    psyqo::Kernel::fastLeaveCriticalSection();
    if (cycles < best) best = cycles;
}

}  // namespace

void Hiding::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Hiding::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&hidingScene);
}

void HidingScene::start(StartReason) {
    s_timerMode = 0;  // Free run, one count per CPU cycle.
    for (auto& best : m_alone) best = 0xffff;
    for (auto& best : m_used) best = 0xffff;
}

void HidingScene::frame() {
    for (unsigned i = 0; i <= c_most; i++) {
        measure(c_alone[i], m_alone[i]);
        if (i > 0) measure(c_used[i - 1], m_used[i]);
    }

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = hiding.m_font;
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    font.printf(gpu(), {{.x = 16, .y = 16}}, white,
                "Load, then N others:  alone   used");
    for (unsigned i = 0; i <= c_most; i++) {
        int16_t y = 40 + i * 18;
        uint32_t alone = m_alone[i] * 10 / c_times;
        uint32_t used = m_used[i] * 10 / c_times;
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "N = %u", i);
        font.printf(gpu(), {{.x = 192, .y = y}}, white, "%2u.%u",
                    alone / 10, alone % 10);
        if (i == 0) continue;
        font.printf(gpu(), {{.x = 256, .y = y}}, white, "%2u.%u", used / 10,
                    used % 10);
    }

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || gpu().getFrameCount() < 60) return;
    s_reported = true;
    for (unsigned i = 0; i <= c_most; i++) {
        ramsyscall_printf("N=%u alone %u used %u per %u\n", i, m_alone[i],
                          i ? m_used[i] : 0, c_times);
    }
    BOOK_CI_PASS("hiding rows=%u", c_most + 1);
#endif
}

int main() { return hiding.run(); }
