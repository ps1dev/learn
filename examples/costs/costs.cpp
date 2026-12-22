// Shows what fixed-point arithmetic costs, in CPU cycles, and checks a few
// results that surprise people. Chapter 8, "Fixed point".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/fixed-point.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"
#include "psyqo/soft-math.hh"
#include "psyqo/trigonometry.hh"

using namespace psyqo::fixed_point_literals;
using namespace psyqo::trig_literals;

namespace {

using Fixed = psyqo::FixedPoint<>;
using Short = psyqo::FixedPoint<12, int16_t>;

constexpr unsigned c_times = 16;

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

psyqo::Trig<> s_trig;

constexpr Fixed raw(int32_t value) { return Fixed(value, Fixed::RAW); }

// --8<-- [start:ops]
int32_t nothing(int32_t a, int32_t) { return a; }
int32_t add(int32_t a, int32_t b) { return (raw(a) + raw(b)).raw(); }
int32_t multiply(int32_t a, int32_t b) { return (raw(a) * raw(b)).raw(); }
int32_t multiplyShort(int32_t a, int32_t b) {
    return (Short(a, Short::RAW) * Short(b, Short::RAW)).raw();
}
int32_t multiplyByInteger(int32_t a, int32_t b) {
    return (raw(a) * b).raw();
}
int32_t divide(int32_t a, int32_t b) { return (raw(a) / raw(b)).raw(); }
int32_t divideByInteger(int32_t a, int32_t b) { return (raw(a) / b).raw(); }
int32_t divideSmall(int32_t a, int32_t b) { return (a << 12) / b; }
int32_t sine(int32_t a, int32_t) {
    return s_trig.sin(psyqo::Angle(a, psyqo::Angle::RAW)).raw();
}
int32_t root(int32_t a, int32_t) {
    return psyqo::SoftMath::squareRoot(raw(a)).raw();
}
int32_t integerRoot(int32_t a, int32_t) {
    return psyqo::SoftMath::squareRoot(uint32_t(a));
}
int32_t inverseRoot(int32_t a, int32_t) {
    return psyqo::SoftMath::inverseSquareRoot(raw(a)).raw();
}
// --8<-- [end:ops]

// A product rounded to the nearest: half a step is added before the shift.
int32_t multiplyNearest(int32_t a, int32_t b) {
    return (int64_t(a) * b + 2048) >> 12;
}

// --8<-- [start:time]
// Runs one operation 16 times. The empty asm statements hide the values
// from the compiler, so that it can't do the work in advance.
template <int32_t (*operation)(int32_t, int32_t)>
[[gnu::noinline]] uint32_t time(int32_t a, int32_t b) {
    uint16_t begin = s_timerCount;
    for (unsigned i = 0; i < c_times; i++) {
        int32_t x = a, y = b;
        asm volatile("" : "+r"(x), "+r"(y));
        int32_t result = operation(x, y);
        asm volatile("" : : "r"(result));
    }
    uint16_t end = s_timerCount;
    return uint16_t(end - begin);
}
// --8<-- [end:time]

struct Row {
    const char* name;
    uint32_t (*time)(int32_t, int32_t);
    int32_t (*operation)(int32_t, int32_t);
    int32_t a, b;
    int32_t expected;
};

#define ROW(name, op, a, b, expected) {name, time<op>, op, a, b, expected}

const Row c_rows[] = {
    ROW("nothing", nothing, 0, 0, 0),
    ROW("a + b", add, 12288, 9216, 21504),
    ROW("a * b, 0.25 * 2.25", multiply, 1024, 9216, 2304),
    ROW("a * b, 2.25 * 0.25", multiply, 9216, 1024, 2304),
    ROW("a * b, 3.0 * 2.25", multiply, 12288, 9216, 27648),
    ROW("a * b, 300.0 * 300.0", multiply, 1228800, 1228800, 368640000),
    ROW("a * b, 4.12", multiplyShort, 12288, 4608, 13824),
    ROW("a * integer", multiplyByInteger, 1024, 9, 9216),
    ROW("a * b, to the nearest", multiplyNearest, 12288, 9216, 27648),
    ROW("a / b, 1.0 / 5000.0", divide, 4096, 20480000, 0),
    ROW("a / b, 1.0 / 300.0", divide, 4096, 1228800, 13),
    ROW("a / b, 3.0 / 2.25", divide, 12288, 9216, 5461),
    ROW("a / b, 300.0 / 2.25", divide, 1228800, 9216, 546133),
    ROW("a / b, 300000 / 0.75", divide, 1228800000, 3072, 1638400000),
    ROW("a / integer", divideByInteger, 12288, 9, 1365),
    ROW("(a << 12) / b", divideSmall, 12288, 9216, 5461),
    ROW("sin(0.25 pi)", sine, 256, 0, 2896),
    ROW("squareRoot(2.0)", root, 8192, 0, 5793),
    ROW("squareRoot(2000000u)", integerRoot, 2000000, 0, 1414),
    ROW("inverseSquareRoot(2.0)", inverseRoot, 8192, 0, 2896),
};
constexpr unsigned c_rowCount = sizeof(c_rows) / sizeof(c_rows[0]);

class Costs final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class CostsScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    uint32_t m_best[c_rowCount];
};

Costs costs;
CostsScene costsScene;

#ifdef BOOK_CI
unsigned s_wrong = 0;

void check(const char* what, int32_t value, int32_t expected) {
    // Keeps the compiler from comparing in advance.
    asm volatile("" : "+r"(value));
    bool right = value == expected;
    if (!right) s_wrong++;
    ramsyscall_printf("%s: %d, expected %d%s\n", what, value, expected,
                      right ? "" : " WRONG");
}

int32_t hide(int32_t value) {
    asm volatile("" : "+r"(value));
    return value;
}

// The claims of the chapter that are about values.
void checkValues() {
    // The smallest negative number.
    check("-1 >> 12", hide(-1) >> 12, -1);
    check("-1 / 4096", hide(-1) / 4096, 0);

    // Three ways to drop the fraction, on three numbers.
    for (int32_t value : {-5120, -7168, 7168}) {
        Fixed x = raw(hide(value));
        int32_t down = value < 0 ? -2 : 1;
        int32_t towardZero = value < 0 ? -1 : 1;
        ramsyscall_printf("raw %d\n", value);
        check("  >> 12", x.raw() >> 12, down);
        check("  / 4096", x.raw() / 4096, towardZero);
        check("  floor()", x.floor(), down);
        check("  ceil()", x.ceil(), value < 0 ? -1 : 2);
        check("  integer()", x.integer(),
              value / 4096 + (value == 7168) - (value == -7168));
    }

    // Friction: a speed of -1.0 loses a tenth on every frame. If the
    // product is shifted, the speed gets stuck before 0.
    Fixed slowing = raw(hide(-4096));
    int32_t shifted = hide(-4096);
    for (unsigned i = 0; i < 120; i++) {
        slowing *= 0.9_fp;
        shifted = (int64_t(shifted) * (0.9_fp).raw()) >> 12;
    }
    check("friction, operator*", slowing.raw(), 0);
    check("friction, shift", shifted, -9);

    // Both widths of operator* round toward zero.
    check("20.12 -1 raw * 0.5", (raw(hide(-1)) * 0.5_fp).raw(), 0);
    check("4.12 -1 raw * 0.5",
          (Short(hide(-1), Short::RAW) * Short(0.5)).raw(), 0);

    Fixed far = raw(hide((800.0_fp).raw()));
    check("800.0 squared", (far * far).raw(), -1673527296);
    check("  its root", psyqo::SoftMath::squareRoot(far * far).raw(), 0);
    check("  in whole units", far.integer() * far.integer(), 640000);
    check("  its root", psyqo::SoftMath::squareRoot(uint32_t(hide(640000))),
          800);
    check("724 squared",
          (raw(hide(724 << 12)) * raw(hide(724 << 12))).raw(),
          724 * 724 * 4096);
    check("10.0 as 4.12", Short(raw(hide(40960))).raw(), -24576);

    // The short divide: right under 128.0, wrong from there on.
    check("127.0 / 2.0", divideSmall(hide(127 << 12), hide(8192)), 260096);
    check("128.0 / 2.0", divideSmall(hide(128 << 12), hide(8192)), -262144);

    check("0.1 raw", hide((0.1_fp).raw()), 410);
    check("10 * 0.1", (raw(hide(410)) * 10).raw(), 4100);
    check("sin(-0.5 pi)",
          s_trig.sin(psyqo::Angle(hide(-512), psyqo::Angle::RAW)).raw(),
          -4096);
}
#endif

}  // namespace

void Costs::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Costs::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&costsScene);
}

void CostsScene::start(StartReason) {
    s_timerMode = 0;  // Free run, one count per CPU cycle.
    for (auto& best : m_best) best = 0xffff;
}

void CostsScene::frame() {
    for (unsigned i = 0; i < c_rowCount; i++) {
        const Row& row = c_rows[i];
        psyqo::Kernel::fastEnterCriticalSection();
        row.time(row.a, row.b);  // Brings the code into the cache.
        uint32_t cycles = row.time(row.a, row.b);
        psyqo::Kernel::fastLeaveCriticalSection();
        if (cycles < m_best[i]) m_best[i] = cycles;
    }

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = costs.m_font;
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    // The first row is the loop itself, and isn't shown.
    for (unsigned i = 1; i < c_rowCount; i++) {
        uint32_t tenths = (m_best[i] - m_best[0]) * 10 / c_times;
        int16_t y = 12 + (i - 1) * 12;
        font.print(gpu(), c_rows[i].name, {{.x = 16, .y = y}}, white);
        font.printf(gpu(), {{.x = 240, .y = y}}, white, "%3u.%u",
                    tenths / 10, tenths % 10);
    }

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || gpu().getFrameCount() < 60) return;
    s_reported = true;
    for (unsigned i = 0; i < c_rowCount; i++) {
        const Row& row = c_rows[i];
        ramsyscall_printf("%u cycles for %u: ", m_best[i], c_times);
        check(row.name, row.operation(row.a, row.b), row.expected);
    }
    checkValues();
    if (s_wrong == 0) BOOK_CI_PASS("costs rows=%u", c_rowCount);
#endif
}

int main() { return costs.run(); }
