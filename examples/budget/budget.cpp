// Spends an adjustable amount of time on each frame, and shows what
// happens when the work is longer than the time from one vblank to the
// next. Up and Down change the work, Cross changes how the frame ends.
// Chapter 3, "Boot and the frame".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"
#include "psyqo/simplepad.hh"

namespace {

constexpr unsigned c_maxWork = 700;  // In lines.

// Timer 1 counts lines. psyqo sets it up in gpu().initialize().
volatile uint16_t& s_lines =
    *reinterpret_cast<volatile uint16_t*>(0xbf801110);

uint16_t readLines() {
    uint16_t value;
    do {
        value = s_lines;
    } while (value != s_lines);
    return value;
}

class Budget final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::SimplePad m_pad;
};

class BudgetScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void move(uint32_t passed);
    void readPad(uint32_t passed);
    void countPictures(uint32_t passed);
    void draw();
    void waitForVblank();
    void box(int16_t x, int16_t y, int16_t w, int16_t h, psyqo::Color);
#ifdef BOOK_CI
    void check();
#endif

    unsigned m_work = 100;  // In lines.
    unsigned m_used = 0;
    bool m_wait = false;

    uint32_t m_lastCount = 0;
    uint32_t m_byCall = 0;
    uint32_t m_byTime = 0;

    unsigned m_pictures = 0;
    unsigned m_vblanks = 0;
    unsigned m_perSecond = 0;  // In tenths.
};

Budget budget;
BudgetScene budgetScene;

}  // namespace

void Budget::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Budget::createScene() {
    m_font.uploadSystemFont(gpu());
    m_pad.initialize();
    pushScene(&budgetScene);
}

void BudgetScene::start(StartReason) {
    m_lastCount = gpu().getFrameCount();
    budget.m_pad.setOnEvent([this](const psyqo::SimplePad::Event& event) {
        if (event.type != psyqo::SimplePad::Event::ButtonPressed) return;
        if (event.button == psyqo::SimplePad::Cross) m_wait = !m_wait;
    });
}

// --8<-- [start:work]
void pretendToWork(unsigned lines) {
    uint16_t begin = readLines();
    while (uint16_t(readLines() - begin) < lines) continue;
}
// --8<-- [end:work]

// --8<-- [start:move]
constexpr unsigned c_pixelsPerSecond = 120;

void BudgetScene::move(uint32_t passed) {
    m_byCall += 2;
    m_byTime += passed * c_pixelsPerSecond;
}
// --8<-- [end:move]

// --8<-- [start:wait]
void BudgetScene::waitForVblank() {
    uint32_t now = gpu().getLiveFrameCount();
    if (now == gpu().getFrameCount()) return;  // flip() will wait.
    while (gpu().getLiveFrameCount() == now) continue;
}
// --8<-- [end:wait]

// --8<-- [start:frame]
void BudgetScene::frame() {
    uint16_t begin = readLines();
    uint32_t count = gpu().getFrameCount();
    uint32_t passed = count - m_lastCount;  // Vblanks since last time.
    m_lastCount = count;

    readPad(passed);
    countPictures(passed);
    move(passed);
    pretendToWork(m_work);
    draw();
    m_used = uint16_t(readLines() - begin);
    if (m_wait) waitForVblank();
}
// --8<-- [end:frame]

void BudgetScene::readPad(uint32_t passed) {
    auto pressed = [](psyqo::SimplePad::Button button) {
        return budget.m_pad.isButtonPressed(psyqo::SimplePad::Pad1, button);
    };
    if (pressed(psyqo::SimplePad::Up)) m_work += passed;
    if (m_work > c_maxWork) m_work = c_maxWork;
    if (pressed(psyqo::SimplePad::Down)) {
        m_work = m_work > passed ? m_work - passed : 0;
    }
}

void BudgetScene::countPictures(uint32_t passed) {
    if (passed == 0) return;  // The first call after start().
    unsigned rate = gpu().getRefreshRate();
    m_pictures++;
    m_vblanks += passed;
    if (m_vblanks < rate) return;
    m_perSecond = m_pictures * rate * 10 / m_vblanks;
    m_pictures = 0;
    m_vblanks = 0;
}

void BudgetScene::box(int16_t x, int16_t y, int16_t w, int16_t h,
                      psyqo::Color color) {
    psyqo::Prim::Rectangle rectangle(color);
    rectangle.position = {{.x = x, .y = y}};
    rectangle.size = {{.w = w, .h = h}};
    gpu().sendPrimitive(rectangle);
}

void BudgetScene::draw() {
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    constexpr psyqo::Color grey = {{.r = 0x68, .g = 0x68, .b = 0x80}};
    constexpr psyqo::Color green = {{.r = 0x40, .g = 0xd0, .b = 0x80}};
    constexpr psyqo::Color orange = {{.r = 0xff, .g = 0x90, .b = 0x20}};
    auto& font = budget.m_font;
    unsigned rate = gpu().getRefreshRate();
    unsigned linesPerFrame = rate == 60 ? 263 : 314;

    gpu().clear({{.r = 0x10, .g = 0x10, .b = 0x20}});

    // --8<-- [start:distance]
    uint32_t distance = m_byTime / rate;
    // --8<-- [end:distance]

    // A tall bar that moves fast, to make a torn picture easy to see.
    box((distance * 4) % 320, 0, 16, 240, grey);

    font.printf(gpu(), {{.x = 16, .y = 16}}, white, "work %u lines",
                m_work);
    font.printf(gpu(), {{.x = 16, .y = 32}}, white,
                "whole frame %u, budget %u", m_used, linesPerFrame);
    font.printf(gpu(), {{.x = 16, .y = 48}}, white,
                "%u.%u pictures per second", m_perSecond / 10,
                m_perSecond % 10);
    font.printf(gpu(), {{.x = 16, .y = 64}}, white, "at the end: %s",
                m_wait ? "wait for vblank" : "flip() alone");

    // The gauge: a third of its width is one budget.
    unsigned length = m_used * 96 / linesPerFrame;
    if (length > 288) length = 288;
    box(16, 88, 288, 12, grey);
    box(16, 88, length, 12, length > 96 ? orange : green);
    box(16 + 96, 84, 1, 20, white);
    box(16 + 192, 84, 1, 20, white);

    font.printf(gpu(), {{.x = 16, .y = 116}}, white, "2 pixels per call");
    box(m_byCall % 320, 136, 16, 16, orange);
    font.printf(gpu(), {{.x = 16, .y = 160}}, white, "%u pixels per second",
                c_pixelsPerSecond);
    box(distance % 320, 180, 16, 16, green);

    font.printf(gpu(), {{.x = 16, .y = 208}}, white,
                "Up, Down: work   Cross: ending");
#ifdef BOOK_CI
    check();
#endif
}

#ifdef BOOK_CI
namespace {

// While the beam draws the picture, GPUSTAT bit 31 is the lowest bit of the
// row in VRAM being shown, so it alternates line by line. Moving the start
// of the display area down by one row flips it, from the line where the GPU
// takes the new start into account.
void probeDisplayStart(psyqo::GPU& gpu) {
    volatile uint32_t& control =
        *reinterpret_cast<volatile uint32_t*>(0xbf801814);
    uint32_t start = 0x05000000 | (gpu.getParity() ? 0 : 256 << 10);
    uint32_t count = gpu.getLiveFrameCount();
    while (gpu.getLiveFrameCount() == count) continue;
    pretendToWork(120);
    unsigned bits[12];
    for (unsigned i = 0; i < 12; i++) {
        uint16_t line = readLines();
        while (readLines() == line) continue;
        if (i == 6) control = start | (1 << 10);
        bits[i] = control >> 31;
    }
    control = start;
    ramsyscall_printf("rows shown, write before the 7th:");
    for (unsigned bit : bits) ramsyscall_printf(" %u", bit);
    ramsyscall_printf("\n");
}

constexpr unsigned c_works[] = {0, 200, 250, 300, 400, 500, 650};
constexpr unsigned c_workCount = sizeof(c_works) / sizeof(c_works[0]);
constexpr unsigned c_calls = 12;

}  // namespace

// Runs through all the amounts of work, with both endings, and times a
// dozen frames of each.
void BudgetScene::check() {
    static unsigned s_step = 0, s_call = 0, s_right = 0, s_used = 0;
    static uint16_t s_beginLine;
    static uint32_t s_beginCount, s_beginByCall, s_beginByTime;
    if (s_step >= 2 * c_workCount) return;

    unsigned rate = gpu().getRefreshRate();
    unsigned linesPerFrame = rate == 60 ? 263 : 314;
    if (s_call > 4) s_used += m_used;
    if (s_call == 4) {
        s_beginLine = readLines();
        s_beginCount = m_lastCount;
        s_beginByCall = m_byCall;
        s_beginByTime = m_byTime;
    }
    if (s_call++ < 4 + c_calls) {
        m_work = c_works[s_step % c_workCount];
        m_wait = s_step >= c_workCount;
        return;
    }

    uint32_t lines = uint16_t(readLines() - s_beginLine);
    uint32_t vblanks = m_lastCount - s_beginCount;
    s_used /= c_calls;
    ramsyscall_printf(
        "%s work %u frame %u: %u lines per picture, %u vblanks, "
        "moved %u and %u\n",
        m_wait ? "wait" : "flip", m_work, s_used, lines / c_calls, vblanks,
        m_byCall - s_beginByCall, (m_byTime - s_beginByTime) / rate);

    // The time between two pictures. With the wait, a whole number of
    // vblanks. With flip() alone, the time the work takes, if that is more
    // than one. Drawing takes a few lines more or less from frame to frame,
    // so leave some room, and skip the ones near the edge.
    unsigned whole = (s_used + linesPerFrame - 1) / linesPerFrame;
    unsigned expected = whole * linesPerFrame;
    if (!m_wait && whole > 1) expected = s_used;
    unsigned got = lines / c_calls;
    unsigned past = s_used % linesPerFrame;
    if (past < 15 || past > linesPerFrame - 15) {
        s_right++;
    } else if (got + 8 > expected && got < expected + 8) {
        s_right++;
    } else {
        ramsyscall_printf("expected %u\n", expected);
    }

    s_call = 0;
    s_used = 0;
    if (++s_step < 2 * c_workCount) return;
    probeDisplayStart(gpu());
    if (s_right == 2 * c_workCount) {
        BOOK_CI_PASS("budget steps=%u", s_right);
    }
}
#endif

int main() { return budget.run(); }
