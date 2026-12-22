// Turns three squares by the same small angle on every frame. One matrix
// collects rounding errors, one is repaired, one is rebuilt. Chapter 8,
// "Fixed point".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/fixed-point.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/gte-math.hh"
#include "psyqo/kernel.hh"
#include "psyqo/matrix.hh"
#include "psyqo/primitives/quads.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"
#include "psyqo/soft-math.hh"
#include "psyqo/trigonometry.hh"
#include "psyqo/vector.hh"

using namespace psyqo::fixed_point_literals;
using namespace psyqo::trig_literals;

namespace {

using psyqo::Matrix33;
using psyqo::Vec3;
namespace SoftMath = psyqo::SoftMath;

constexpr psyqo::Angle c_step = 0.01_pi;

psyqo::Trig<> s_trig;

constexpr Matrix33 c_identity = {{
    {.x = 1.0, .y = 0.0, .z = 0.0},
    {.x = 0.0, .y = 1.0, .z = 0.0},
    {.x = 0.0, .y = 0.0, .z = 1.0},
}};

// --8<-- [start:accumulate]
Matrix33 turnedBy(psyqo::Angle angle) {
    return SoftMath::generateRotationMatrix33(angle, SoftMath::Axis::Z,
                                              s_trig);
}

void accumulate(Matrix33& matrix, const Matrix33& step) {
    SoftMath::multiplyMatrix33(matrix, step, &matrix);
}
// --8<-- [end:accumulate]

// --8<-- [start:straighten]
// Makes the three rows perpendicular and one unit long again.
void straighten(Matrix33& matrix) {
    Vec3& x = matrix.vs[0];
    Vec3& y = matrix.vs[1];
    Vec3& z = matrix.vs[2];
    SoftMath::crossProductVec3(x, y, &z);
    SoftMath::crossProductVec3(z, x, &y);
    SoftMath::normalizeVec3(&x);
    SoftMath::normalizeVec3(&y);
    SoftMath::normalizeVec3(&z);
}
// --8<-- [end:straighten]

// How many degrees a row is behind the direction it should have, from their
// dot and cross products. Halves the interval until the angle is found.
int32_t degreesBehind(const Vec3& row, const Vec3& right) {
    auto along = row.x * right.x + row.y * right.y;
    auto across = row.x * right.y - row.y * right.x;
    int32_t sign = across < 0.0_fp ? -1 : 1;
    across = across.abs();
    psyqo::Angle found = 0.0_pi;
    for (psyqo::Angle half = 0.5_pi; half.raw() != 0; half >>= 1) {
        psyqo::Angle next = found + half;
        if (across * s_trig.cos(next) >= along * s_trig.sin(next)) {
            found = next;
        }
    }
    return sign * (found * 180).integer();
}

class Drift final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class DriftScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void advance();
    void draw(const Matrix33& matrix, const char* name, int16_t x,
              psyqo::Color color);

    Matrix33 m_step;
    Matrix33 m_accumulated, m_straightened, m_rebuilt;
    psyqo::Angle m_angle;
    unsigned m_turns;
};

Drift drift;
DriftScene driftScene;

}  // namespace

void Drift::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Drift::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&driftScene);
}

void DriftScene::start(StartReason) {
    m_step = turnedBy(c_step);
    m_accumulated = m_straightened = m_rebuilt = c_identity;
    m_angle = 0.0_pi;
    m_turns = 0;
}

// --8<-- [start:advance]
void DriftScene::advance() {
    accumulate(m_accumulated, m_step);

    accumulate(m_straightened, m_step);
    straighten(m_straightened);

    m_angle += c_step;
    m_rebuilt = turnedBy(m_angle);
}
// --8<-- [end:advance]

void DriftScene::draw(const Matrix33& matrix, const char* name, int16_t x,
                      psyqo::Color color) {
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    constexpr int16_t half = 34;
    constexpr int16_t middle = 116;
    const Vec3& row = matrix.vs[0];
    const Vec3& other = matrix.vs[1];
    // Two corners. The other two are opposite.
    int16_t ax = ((row.x + row.y) * half).integer();
    int16_t ay = ((other.x + other.y) * half).integer();
    int16_t bx = ((row.x - row.y) * half).integer();
    int16_t by = ((other.x - other.y) * half).integer();
    psyqo::Prim::Quad square(color);
    square.pointA = {{.x = int16_t(x + ax), .y = int16_t(middle + ay)}};
    square.pointB = {{.x = int16_t(x + bx), .y = int16_t(middle + by)}};
    square.pointC = {{.x = int16_t(x - bx), .y = int16_t(middle - by)}};
    square.pointD = {{.x = int16_t(x - ax), .y = int16_t(middle - ay)}};
    gpu().sendPrimitive(square);
    // Marks one corner, so that the angles can be compared.
    psyqo::Prim::Rectangle mark(white);
    mark.position = {
        {.x = int16_t(x + ax - 2), .y = int16_t(middle + ay - 2)}};
    mark.size = {{.x = 5, .y = 5}};
    gpu().sendPrimitive(mark);

    int32_t percent = (SoftMath::normOfVec3(row) * 100).integer();
    auto& font = drift.m_font;
    int16_t left = x - 46;
    font.print(gpu(), name, {{.x = left, .y = 44}}, white);
    font.printf(gpu(), {{.x = left, .y = 184}}, white, "size %d%%",
                percent);
    font.printf(gpu(), {{.x = left, .y = 200}}, white, "%d deg behind",
                degreesBehind(row, m_rebuilt.vs[0]));
}

void DriftScene::frame() {
    advance();
    m_turns++;

    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    drift.m_font.printf(gpu(), {{.x = 16, .y = 16}}, white,
                        "%u turns of 0.01 pi", m_turns);
    draw(m_accumulated, "accumulated", 58,
         {{.r = 0xff, .g = 0x90, .b = 0x50}});
    draw(m_straightened, "straightened", 162,
         {{.r = 0xff, .g = 0xd0, .b = 0x50}});
    draw(m_rebuilt, "rebuilt", 266, {{.r = 0x70, .g = 0xe8, .b = 0xa0}});

#ifdef BOOK_CI
    if (gpu().getFrameCount() < 60) return;
    start(StartReason::Create);
    auto report = [this](const char* name, const Matrix33& m) {
        const Vec3& row = m.vs[0];
        int32_t size = SoftMath::normOfVec3(row).raw();
        int32_t behind = degreesBehind(row, m_rebuilt.vs[0]);
        ramsyscall_printf("  %s: %d %d, length %d, %d degrees behind\n",
                          name, row.x.raw(), row.y.raw(), size, behind);
        return size * 1000 + behind;
    };
    // The same multiplications on the GTE.
    Matrix33 onGTE = c_identity;
    int32_t accumulated = 0, straightened = 0, rebuilt = 0;
    for (unsigned turns = 1; turns <= 1800; turns++) {
        advance();
        psyqo::GteMath::multiplyMatrix33(onGTE, m_step, &onGTE);
        if (turns % 600 != 0) continue;
        ramsyscall_printf("after %u turns\n", turns);
        accumulated = report("accumulated", m_accumulated);
        straightened = report("straightened", m_straightened);
        rebuilt = report("rebuilt", m_rebuilt);
        report("on the GTE", onGTE);
    }

    volatile uint16_t& count =
        *reinterpret_cast<volatile uint16_t*>(0xbf801120);
    volatile uint16_t& mode =
        *reinterpret_cast<volatile uint16_t*>(0xbf801124);
    mode = 0;
    uint16_t best[3] = {0xffff, 0xffff, 0xffff};
    for (unsigned i = 0; i < 16; i++) {
        psyqo::Kernel::fastEnterCriticalSection();
        uint16_t times[4];
        times[0] = count;
        accumulate(m_accumulated, m_step);
        times[1] = count;
        straighten(m_straightened);
        times[2] = count;
        m_rebuilt = turnedBy(m_angle);
        times[3] = count;
        psyqo::Kernel::fastLeaveCriticalSection();
        for (unsigned j = 0; j < 3; j++) {
            uint16_t cycles = times[j + 1] - times[j];
            if (cycles < best[j]) best[j] = cycles;
        }
    }
    ramsyscall_printf("cycles: multiply %u, straighten %u, rebuild %u\n",
                      best[0], best[1], best[2]);
    // Length and degrees, worked out separately on a PC. The straightened
    // matrix depends on how the library rounds, so it gets a range.
    int32_t length = straightened / 1000, behind = straightened % 1000;
    bool right = accumulated == 2969009 && rebuilt == 4095000 &&
                 length >= 4094 && length <= 4098 && behind >= 3 &&
                 behind <= 8;
    if (right) BOOK_CI_PASS("drift turns=1800");
#endif
}

int main() { return drift.run(); }
