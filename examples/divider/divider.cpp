// Asks the GTE for quotients and plots how far each one is from the right
// answer. Chapter 8, "Fixed point".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/gte-kernels.hh"
#include "psyqo/gte-registers.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"

namespace {

using psyqo::GTE::Register;
using psyqo::GTE::Safe;
using psyqo::GTE::Unsafe;

// --8<-- [start:divide]
// RTPS ends with MAC0 = H / SZ3 * DQA + DQB. With DQA = 1 and DQB = 0,
// what is left in MAC0 is the quotient, with 16 bits after the point.
void prepareDivider() {
    psyqo::GTE::clear<Register::VXY0, Unsafe>();
    psyqo::GTE::clear<Register::VZ0, Unsafe>();
    psyqo::GTE::clear<Register::TRX, Unsafe>();
    psyqo::GTE::clear<Register::TRY, Unsafe>();
    psyqo::GTE::write<Register::DQA, Unsafe>(1);
    psyqo::GTE::clear<Register::DQB, Safe>();
}

int32_t divideByGTE(uint32_t h, uint32_t z) {
    psyqo::GTE::write<Register::H, Unsafe>(h);
    psyqo::GTE::write<Register::TRZ, Safe>(z);
    psyqo::GTE::Kernels::rtps();
    return psyqo::GTE::readRaw<Register::MAC0>();
}

// The same quotient, rounded to the nearest.
int32_t divideByCPU(uint32_t h, uint32_t z) {
    return ((h << 16) + z / 2) / z;
}
// --8<-- [end:divide]

struct Strip {
    uint32_t h;
    uint32_t first, step;
};

constexpr unsigned c_width = 288;
constexpr Strip c_strips[] = {
    {240, 121, 1},
    {2000, 1001, 8},
    {60000, 30001, 120},
};

class Divider final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class DividerScene final : public psyqo::Scene {
    void frame() override;
};

Divider divider;
DividerScene dividerScene;

}  // namespace

void Divider::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Divider::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&dividerScene);
}

void DividerScene::frame() {
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    constexpr psyqo::Color line = {{.r = 0x50, .g = 0x48, .b = 0x68}};
    constexpr psyqo::Color dot = {{.r = 0xff, .g = 0xd0, .b = 0x50}};
    auto& font = divider.m_font;
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    prepareDivider();
    int16_t top = 16;
    for (const auto& strip : c_strips) {
        uint32_t last = strip.first + (c_width - 1) * strip.step;
        font.printf(gpu(), {{.x = 16, .y = top}}, white,
                    "H = %u, Z = %u to %u", strip.h, strip.first, last);
        int16_t middle = top + 40;
        psyqo::Prim::Rectangle axis(line);
        axis.position = {{.x = 16, .y = middle}};
        axis.size = {{.x = c_width, .y = 1}};
        gpu().sendPrimitive(axis);
        for (unsigned i = 0; i < c_width; i++) {
            uint32_t z = strip.first + i * strip.step;
            int32_t off = divideByGTE(strip.h, z) - divideByCPU(strip.h, z);
            // Six pixels for each unit in the last place.
            psyqo::Prim::Rectangle mark(dot);
            mark.position = {
                {.x = int16_t(16 + i), .y = int16_t(middle - off * 6 - 1)}};
            mark.size = {{.x = 1, .y = 3}};
            gpu().sendPrimitive(mark);
        }
        top += 72;
    }

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || gpu().getFrameCount() < 60) return;
    s_reported = true;
    bool right = true;
    struct Expected {
        uint32_t h;
        unsigned under, over, further;
    };
    // Counted with the algorithm of the psx-spx page, on a PC.
    constexpr Expected c_expected[] = {
        {120, 101, 99, 0}, {240, 184, 205, 0}, {60000, 8619, 5484, 470}};
    for (const auto& expected : c_expected) {
        unsigned under = 0, over = 0, further = 0;
        for (uint32_t z = expected.h / 2 + 1; z < 65536; z++) {
            int32_t off =
                divideByGTE(expected.h, z) - divideByCPU(expected.h, z);
            if (off == -1) under++;
            if (off == 1) over++;
            if (off < -1 || off > 1) further++;
        }
        ramsyscall_printf("H=%u: %u one under, %u one over, %u further\n",
                          expected.h, under, over, further);
        if (under != expected.under || over != expected.over) right = false;
        if (further != expected.further) right = false;
    }
    int32_t low = divideByGTE(59228, 29669);
    int32_t lowRight = divideByCPU(59228, 29669);
    int32_t clamped = divideByGTE(120, 60);
    ramsyscall_printf("59228/29669: %d, rounded %d. 120/60: %d\n", low,
                      lowRight, clamped);
    if (clamped != 0x1ffff) right = false;
    if (right) BOOK_CI_PASS("divider sweeps=3");
#endif
}

int main() { return divider.run(); }
