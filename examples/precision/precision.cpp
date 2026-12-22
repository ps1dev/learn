// Draws the same slow spiral four times, each with a different fixed-point
// format, so that one stutters and one overflows. Chapter 8, "Fixed point".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/fixed-point.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"
#include "psyqo/trigonometry.hh"

using namespace psyqo::fixed_point_literals;
using namespace psyqo::trig_literals;

namespace {

using psyqo::FixedPoint;

constexpr unsigned c_steps = 768;
constexpr unsigned c_pause = 180;
constexpr FixedPoint<> c_topSpeed = 0.72_fp;   // units per step at the end
constexpr psyqo::Angle c_turn = 0.0078125_pi;  // 8 of 2048 parts of a turn

// --8<-- [start:round]
// Rounds a 20.12 number to the nearest value of a format with fewer
// fractional bits. The plain conversion would round toward minus infinity.
template <unsigned bits, typename T>
FixedPoint<bits, T> nearest(FixedPoint<> x) {
    if constexpr (bits < 12) x.value += 1 << (11 - bits);
    return FixedPoint<bits, T>(x);
}
// --8<-- [end:round]

// --8<-- [start:walker]
// A point that moves by a fixed-point step each frame. The format is the
// template's: Fixed is the running position, so each walker keeps only as
// much range and precision as its format allows.
template <unsigned bits, typename T>
struct Walker {
    using Fixed = FixedPoint<bits, T>;
    Fixed x, y;

    void step(FixedPoint<> dx, FixedPoint<> dy) {
        x += nearest<bits, T>(dx);
        y += nearest<bits, T>(dy);
    }
    // Two pixels per unit.
    psyqo::Vertex pixel() const {
        return {{.x = int16_t(x.template integer<2>()),
                 .y = int16_t(y.template integer<2>())}};
    }
};
// --8<-- [end:walker]

struct Panel {
    const char* name;
    int16_t x, y;
    psyqo::Color color;
};

constexpr int16_t c_width = 160;
constexpr int16_t c_height = 116;

constexpr Panel c_panels[] = {
    {"20.12", 0, 4, {{.r = 0x80, .g = 0xc0, .b = 0xff}}},
    {"12.4", 160, 4, {{.r = 0xff, .g = 0x90, .b = 0x50}}},
    {"8.8", 0, 120, {{.r = 0x70, .g = 0xe8, .b = 0xa0}}},
    {"4.12", 160, 120, {{.r = 0xff, .g = 0x70, .b = 0x90}}},
};
constexpr unsigned c_panelCount = 4;

class Precision final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::Trig<> m_trig;
};

class PrecisionScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void restart();
    void advance();
    void drawBackground();
    void drawDots(const psyqo::Vertex (&dots)[c_panelCount]);

    unsigned m_step;
    Walker<12, int32_t> m_ref;
    Walker<4, int16_t> m_coarse;
    Walker<8, int16_t> m_even;
    Walker<12, int16_t> m_fine;
    psyqo::Vertex m_now[c_panelCount], m_before[c_panelCount];
};

Precision precision;
PrecisionScene precisionScene;

}  // namespace

void Precision::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Precision::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&precisionScene);
}

void PrecisionScene::start(StartReason) { restart(); }

void PrecisionScene::restart() {
    m_step = 0;
    m_ref = {};
    m_coarse = {};
    m_even = {};
    m_fine = {};
    for (unsigned i = 0; i < c_panelCount; i++) {
        m_now[i] = m_before[i] = {{.x = 0, .y = 0}};
    }
}

// --8<-- [start:advance]
void PrecisionScene::advance() {
    // One velocity for everybody, in 20.12. It turns and grows slowly.
    psyqo::Angle angle = c_turn * m_step;
    FixedPoint<> speed = c_topSpeed * m_step / c_steps;
    FixedPoint<> dx = precision.m_trig.cos(angle) * speed;
    FixedPoint<> dy = precision.m_trig.sin(angle) * speed;

    m_ref.step(dx, dy);
    m_coarse.step(dx, dy);
    m_even.step(dx, dy);
    m_fine.step(dx, dy);
}
// --8<-- [end:advance]

void PrecisionScene::drawBackground() {
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    constexpr psyqo::Color line = {{.r = 0x50, .g = 0x48, .b = 0x68}};
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    psyqo::Prim::Rectangle bar(line);
    bar.position = {{.x = 159, .y = 4}};
    bar.size = {{.x = 1, .y = 232}};
    gpu().sendPrimitive(bar);
    bar.position = {{.x = 0, .y = 120}};
    bar.size = {{.x = 320, .y = 1}};
    gpu().sendPrimitive(bar);
    for (const auto& panel : c_panels) {
        psyqo::Vertex where = {
            {.x = int16_t(panel.x + 16), .y = int16_t(panel.y + 6)}};
        precision.m_font.print(gpu(), panel.name, where, white);
    }
}

void PrecisionScene::drawDots(const psyqo::Vertex (&dots)[c_panelCount]) {
    for (unsigned i = 0; i < c_panelCount; i++) {
        const Panel& panel = c_panels[i];
        int16_t x = dots[i].x + c_width / 2;
        int16_t y = dots[i].y + c_height / 2 + 4;
        // A dot that has left its panel isn't drawn.
        if (x < 0 || x > c_width - 2) continue;
        if (y < 0 || y > c_height - 2) continue;
        psyqo::Prim::Rectangle dot(panel.color);
        dot.position = {
            {.x = int16_t(panel.x + x), .y = int16_t(panel.y + y)}};
        dot.size = {{.x = 2, .y = 2}};
        gpu().sendPrimitive(dot);
    }
}

void PrecisionScene::frame() {
    // There are two framebuffers. Nothing is cleared after the start, so
    // the trail stays, and each dot has to be drawn once in each buffer.
    if (m_step < 2) drawBackground();
    if (m_step < c_steps) {
        advance();
        for (unsigned i = 0; i < c_panelCount; i++) m_before[i] = m_now[i];
        m_now[0] = m_ref.pixel();
        m_now[1] = m_coarse.pixel();
        m_now[2] = m_even.pixel();
        m_now[3] = m_fine.pixel();
    } else {
        for (unsigned i = 0; i < c_panelCount; i++) m_before[i] = m_now[i];
    }
    drawDots(m_before);
    drawDots(m_now);
    m_step++;

#ifdef BOOK_CI
    if (m_step == c_steps) {
        ramsyscall_printf("ref %d,%d coarse %d,%d even %d,%d fine %d,%d\n",
                          m_ref.x.raw(), m_ref.y.raw(), m_coarse.x.raw(),
                          m_coarse.y.raw(), m_even.x.raw(), m_even.y.raw(),
                          m_fine.x.raw(), m_fine.y.raw());
        // Worked out separately, with whole numbers on a PC.
        bool right = m_ref.x.raw() == -1474 && m_ref.y.raw() == -120158 &&
                     m_coarse.x.raw() == -21 && m_coarse.y.raw() == -475 &&
                     m_even.x.raw() == -74 && m_even.y.raw() == -7496 &&
                     m_fine.x.raw() == -1474 && m_fine.y.raw() == 10914;
        if (right) BOOK_CI_PASS("precision steps=%u", c_steps);
    }
#endif
    if (m_step == c_steps + c_pause) restart();
}

int main() { return precision.run(); }
