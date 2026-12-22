// Counts frames, and measures how long one lasts: in lines of the
// television picture, and in CPU cycles. Chapter 3, "Boot and the frame".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/scene.hh"

namespace {

constexpr uint32_t c_cyclesPerSecond = 33868800;

// --8<-- [start:timers]
// Timer 1 counts lines. psyqo sets it up in gpu().initialize().
volatile uint16_t& s_lines =
    *reinterpret_cast<volatile uint16_t*>(0xbf801110);
// Timer 2 counts CPU cycles, one by one or eight by eight.
volatile uint16_t& s_cycles =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_cyclesMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

// The line counter can change while we read it, so read until two reads
// agree.
uint16_t readLines() {
    uint16_t value;
    do {
        value = s_lines;
    } while (value != s_lines);
    return value;
}
// --8<-- [end:timers]

// --8<-- [start:application]
class Frames final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class FramesScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    unsigned m_linesPerFrame;
    unsigned m_cyclesPerLine;  // In tenths of a cycle.
};

Frames frames;
FramesScene framesScene;
// --8<-- [end:application]

}  // namespace

// --8<-- [start:prepare]
void Frames::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Frames::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&framesScene);
}
// --8<-- [end:prepare]

// --8<-- [start:measure]
void FramesScene::start(StartReason) {
    // Lines from one vblank to the next.
    uint32_t count = gpu().getLiveFrameCount();
    while (gpu().getLiveFrameCount() == count) continue;
    uint16_t begin = readLines();
    while (gpu().getLiveFrameCount() == count + 1) continue;
    m_linesPerFrame = uint16_t(readLines() - begin);

    // Cycles in 200 lines, counted by eights to fit in 16 bits.
    s_cyclesMode = 0x200;
    begin = readLines();
    while (readLines() == begin) continue;
    uint16_t cycles = s_cycles;
    while (uint16_t(readLines() - begin) < 201) continue;
    cycles = s_cycles - cycles;
    m_cyclesPerLine = cycles * 8 * 10 / 200;
}
// --8<-- [end:measure]

void FramesScene::frame() {
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = frames.m_font;
    uint32_t count = gpu().getFrameCount();
    unsigned rate = gpu().getRefreshRate();
    uint32_t cycles = m_linesPerFrame * m_cyclesPerLine / 10;
    uint32_t exact = c_cyclesPerSecond * 100u / cycles;

    gpu().clear({{.r = 0, .g = 0, .b = 0x30}});
    font.printf(gpu(), {{.x = 16, .y = 32}}, white, "frame %u", count);
    font.printf(gpu(), {{.x = 16, .y = 64}}, white, "%u Hz, really %u.%02u",
                rate, exact / 100, exact % 100);
    font.printf(gpu(), {{.x = 16, .y = 80}}, white, "%u lines per frame",
                m_linesPerFrame);
    font.printf(gpu(), {{.x = 16, .y = 96}}, white, "%u.%u cycles per line",
                m_cyclesPerLine / 10, m_cyclesPerLine % 10);
    font.printf(gpu(), {{.x = 16, .y = 112}}, white, "%u cycles per frame",
                cycles);

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || count < 2 * rate) return;
    s_reported = true;
    ramsyscall_printf("%u.%u cycles per line, %u per frame, %u.%02u Hz\n",
                      m_cyclesPerLine / 10, m_cyclesPerLine % 10, cycles,
                      exact / 100, exact % 100);
    if (m_linesPerFrame == (rate == 60 ? 263 : 314)) {
        BOOK_CI_PASS("frames rate=%u lines=%u", rate, m_linesPerFrame);
    } else {
        ramsyscall_printf("lines=%u\n", m_linesPerFrame);
    }
#endif
}

int main() { return frames.run(); }
