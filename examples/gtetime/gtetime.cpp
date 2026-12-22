// Times GTE commands, and a transform done by the GTE against the same math
// in C++. Chapter 7, "The GTE".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/gte-kernels.hh"
#include "psyqo/gte-registers.hh"
#include "psyqo/kernel.hh"
#include "psyqo/scene.hh"

#define HOT [[gnu::noinline, gnu::optimize("O2")]]

namespace {

namespace GTE = psyqo::GTE;
namespace Kernels = psyqo::GTE::Kernels;
using GTE::Register;
using GTE::Safe;
using GTE::Unsafe;

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

struct Point {
    int16_t x, y, z, unused;
    const uint32_t* xy() const {
        return reinterpret_cast<const uint32_t*>(&x);
    }
    const uint32_t* zz() const { return xy() + 1; }
};

struct Camera {
    int16_t rotation[3][3];
    int32_t translation[3];
    int32_t offsetX, offsetY;
    uint32_t h;
};

constexpr unsigned c_count = 32;  // Triangles.

struct Work {
    Camera camera;
    Point points[c_count * 3];
};

Work s_ram;
uint32_t s_out[4][c_count * 3];

// Fewer fit in the scratchpad, with their results.
constexpr unsigned c_scratchTriangles = 24;
struct Scratch {
    Camera camera;
    Point points[c_scratchTriangles * 3];
    uint32_t out[c_scratchTriangles * 3];
};
static_assert(sizeof(Scratch) <= 1024);
Scratch& s_scratch = *reinterpret_cast<Scratch*>(0x1f800000);

}  // namespace

// --8<-- [start:cpp]
HOT void transformCpp(const Camera& camera, const Point* in, uint32_t* out,
                      unsigned triangles) {
    auto& r = camera.rotation;
    auto& t = camera.translation;
    for (const Point* end = in + triangles * 3; in != end; in++) {
        int32_t vx = in->x, vy = in->y, vz = in->z;
        int32_t x = r[0][0] * vx + r[0][1] * vy + r[0][2] * vz;
        int32_t y = r[1][0] * vx + r[1][1] * vy + r[1][2] * vz;
        int32_t z = r[2][0] * vx + r[2][1] * vy + r[2][2] * vz;
        x = (x >> 12) + t[0];
        y = (y >> 12) + t[1];
        z = (z >> 12) + t[2];
        uint32_t depth = z;
        uint32_t scale = ((camera.h << 16) + depth / 2) / depth;
        int32_t sx = (x * int32_t(scale) + camera.offsetX) >> 16;
        int32_t sy = (y * int32_t(scale) + camera.offsetY) >> 16;
        *out++ = (sx & 0xffff) | (sy << 16);
    }
}
// --8<-- [end:cpp]

// --8<-- [start:gte]
inline void load(const Point* in) {
    GTE::write<Register::VXY0, Unsafe>(in[0].xy());
    GTE::write<Register::VZ0, Unsafe>(in[0].zz());
    GTE::write<Register::VXY1, Unsafe>(in[1].xy());
    GTE::write<Register::VZ1, Unsafe>(in[1].zz());
    GTE::write<Register::VXY2, Unsafe>(in[2].xy());
    GTE::write<Register::VZ2, Unsafe>(in[2].zz());
}

inline void store(uint32_t* out) {
    GTE::read<Register::SXY0>(&out[0]);
    GTE::read<Register::SXY1>(&out[1]);
    GTE::read<Register::SXY2>(&out[2]);
}

HOT void transformGte(const Camera&, const Point* in, uint32_t* out,
                      unsigned triangles) {
    for (const Point* end = in + triangles * 3; in != end; in += 3) {
        load(in);
        Kernels::rtpt();
        store(out);
        out += 3;
    }
}
// --8<-- [end:gte]

// --8<-- [start:overlap]
HOT void transformOverlap(const Camera&, const Point* in, uint32_t* out,
                          unsigned triangles) {
    const Point* last = in + (triangles - 1) * 3;
    load(in);
    while (in != last) {
        in += 3;
        Kernels::rtpt();
        load(in);  // The next triangle, while this one is computed.
        store(out);
        out += 3;
    }
    Kernels::rtpt();
    store(out);
}
// --8<-- [end:overlap]

namespace {

constexpr uint32_t c_nothing = 0;
constexpr uint32_t c_rtps = 0x4a180001;
constexpr uint32_t c_rtpt = 0x4a280030;
constexpr uint32_t c_nclip = 0x4b400006;
constexpr uint32_t c_avsz3 = 0x4b58002d;
constexpr uint32_t c_nccs = 0x4b08041b;
constexpr uint32_t c_ncct = 0x4b18043f;

// --8<-- [start:busy]
// 16 times: a GTE command, `others` instructions that have nothing to do
// with it, and a read of one of its results.
template <uint32_t command, int others>
uint32_t timeCommand() {
    uint32_t value;
    uint16_t begin = s_timerCount;
    asm volatile(
        ".set push\n"
        ".set noreorder\n"
        ".rept 16\n"
        "    .word %1\n"
        "    .rept %2\n"
        "        nop\n"
        "    .endr\n"
        "    mfc2 %0, $24\n"
        ".endr\n"
        "nop\n"
        ".set pop"
        : "=r"(value)
        : "i"(command), "i"(others));
    uint16_t end = s_timerCount;
    return uint16_t(end - begin);
}
// --8<-- [end:busy]

struct Command {
    const char* name;
    uint32_t (*run)();
};

const Command c_commands[] = {
    {"RTPS", timeCommand<c_rtps, 0>},   {"RTPT", timeCommand<c_rtpt, 0>},
    {"NCLIP", timeCommand<c_nclip, 0>}, {"AVSZ3", timeCommand<c_avsz3, 0>},
    {"NCCS", timeCommand<c_nccs, 0>},   {"NCCT", timeCommand<c_ncct, 0>},
    {"+ 10", timeCommand<c_rtpt, 10>},  {"+ 20", timeCommand<c_rtpt, 20>},
    {"+ 22", timeCommand<c_rtpt, 22>},  {"+ 23", timeCommand<c_rtpt, 23>},
    {"+ 24", timeCommand<c_rtpt, 24>},  {"+ 30", timeCommand<c_rtpt, 30>},
    {"+ 21", timeCommand<c_rtpt, 21>},  {"+ 19", timeCommand<c_rtpt, 19>},
};
constexpr unsigned c_commandCount = sizeof(c_commands) / sizeof(Command);
constexpr unsigned c_shownCommands = 12;  // The rest only go to the log.

// --8<-- [start:soon]
// Moves a point from depth 400 to 800, waits for `nops` instructions, and
// transforms it. Which depth does the GTE use?
template <int nops>
uint32_t depthAfter() {
    GTE::write<Register::VXY0, Unsafe>(uint32_t(0));
    GTE::write<Register::VZ0, Unsafe>(uint32_t(0));
    GTE::write<Register::TRZ, Safe>(400);
    uint32_t depth = 800;
    asm volatile(
        ".set push\n"
        ".set noreorder\n"
        "ctc2 %0, $7\n"  // TRZ
        ".rept %1\n"
        "    nop\n"
        ".endr\n"
        "cop2 0x0180001\n"  // RTPS
        ".set pop"
        :
        : "r"(depth), "i"(nops));
    depth = GTE::readRaw<Register::SZ3>();
    GTE::write<Register::TRZ, Safe>(400);
    return depth;
}
// --8<-- [end:soon]

uint32_t timeEmpty() {
    uint16_t begin = s_timerCount;
    asm volatile("nop");
    uint16_t end = s_timerCount;
    return uint16_t(end - begin);
}

using Transform = void (*)(const Camera&, const Point*, uint32_t*,
                           unsigned);

struct Race {
    const char* name;
    Transform run;
    bool scratchpad;
};

const Race c_races[] = {
    {"C++", transformCpp, false},
    {"  scratchpad", transformCpp, true},
    {"GTE", transformGte, false},
    {"  overlapped", transformOverlap, false},
};
constexpr unsigned c_raceCount = sizeof(c_races) / sizeof(Race);

uint32_t timeRace(const Race& race, uint32_t* out) {
    const Work& work = s_ram;
    unsigned triangles = race.scratchpad ? c_scratchTriangles : c_count;
    auto& camera = race.scratchpad ? s_scratch.camera : work.camera;
    auto* points = race.scratchpad ? s_scratch.points : work.points;
    if (race.scratchpad) out = s_scratch.out;
    uint16_t begin = s_timerCount;
    race.run(camera, points, out, triangles);
    uint16_t end = s_timerCount;
    return uint16_t(end - begin);
}

class GteTime final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class GteTimeScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    uint32_t m_empty = 0xffff;
    uint32_t m_commands[c_commandCount];
    uint32_t m_races[c_raceCount];
    uint32_t m_depths[3];
};

GteTime gteTime;
GteTimeScene gteTimeScene;

template <typename F>
void measure(uint32_t& best, F&& test) {
    psyqo::Kernel::fastEnterCriticalSection();
    test();  // Brings the code into the cache.
    uint32_t cycles = test();
    psyqo::Kernel::fastLeaveCriticalSection();
    if (cycles < best) best = cycles;
}

}  // namespace

void GteTime::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void GteTime::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&gteTimeScene);
}

void GteTimeScene::start(StartReason) {
    s_timerMode = 0;  // Free run, one count per CPU cycle.
    for (auto& best : m_commands) best = 0xffff;
    for (auto& best : m_races) best = 0xffff;

    // Two turns of 30 degrees, one after the other: 4096 means one.
    Camera camera = {
        {{3547, 1024, -1774}, {0, 3547, 2048}, {2048, -1774, 3072}},
        {0, 0, 400},
        160 << 16,
        120 << 16,
        256,
    };
    s_ram.camera = camera;
    uint32_t random = 1;
    for (auto& point : s_ram.points) {
        auto next = [&random]() {
            random = random * 1103515245 + 12345;
            return int16_t(int32_t(random >> 16) % 121 - 60);
        };
        point = {next(), next(), next(), 0};
    }
    s_scratch.camera = camera;
    for (unsigned i = 0; i < c_scratchTriangles * 3; i++) {
        s_scratch.points[i] = s_ram.points[i];
    }

    auto& r = camera.rotation;
    auto pair = [](int16_t low, int16_t high) {
        return uint32_t(uint16_t(low)) | uint32_t(high) << 16;
    };
    GTE::write<Register::R11R12, Unsafe>(pair(r[0][0], r[0][1]));
    GTE::write<Register::R13R21, Unsafe>(pair(r[0][2], r[1][0]));
    GTE::write<Register::R22R23, Unsafe>(pair(r[1][1], r[1][2]));
    GTE::write<Register::R31R32, Unsafe>(pair(r[2][0], r[2][1]));
    GTE::write<Register::R33, Unsafe>(r[2][2]);
    GTE::write<Register::TRX, Unsafe>(camera.translation[0]);
    GTE::write<Register::TRY, Unsafe>(camera.translation[1]);
    GTE::write<Register::TRZ, Unsafe>(camera.translation[2]);
    GTE::write<Register::OFX, Unsafe>(camera.offsetX);
    GTE::write<Register::OFY, Unsafe>(camera.offsetY);
    GTE::write<Register::H, Safe>(camera.h);
}

void GteTimeScene::frame() {
    measure(m_empty, timeEmpty);
    for (unsigned i = 0; i < c_commandCount; i++) {
        measure(m_commands[i], c_commands[i].run);
    }
    for (unsigned i = 0; i < c_raceCount; i++) {
        measure(m_races[i],
                [i]() { return timeRace(c_races[i], s_out[i]); });
    }

    for (unsigned twice = 0; twice < 2; twice++) {  // For the cache.
        m_depths[0] = depthAfter<0>();
        m_depths[1] = depthAfter<1>();
        m_depths[2] = depthAfter<2>();
    }

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = gteTime.m_font;
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    font.printf(gpu(), {{.x = 16, .y = 16}}, white, "CPU cycles");
    uint32_t tenths[c_commandCount];
    for (unsigned i = 0; i < c_commandCount; i++) {
        tenths[i] = ((m_commands[i] - m_empty) * 10 + 8) / 16;
        if (i >= c_shownCommands) continue;
        bool right = i >= 6;
        int16_t x = right ? 176 : 16;
        int16_t y = 34 + (right ? i - 6 : i) * 16;
        font.printf(gpu(), {{.x = x, .y = y}}, white, "%s%s",
                    right ? "RTPT " : "", c_commands[i].name);
        font.printf(gpu(), {{.x = int16_t(x + 88), .y = y}}, white,
                    "%2u.%u", tenths[i] / 10, tenths[i] % 10);
    }
    uint32_t each[c_raceCount];
    for (unsigned i = 0; i < c_raceCount; i++) {
        unsigned count =
            c_races[i].scratchpad ? c_scratchTriangles : c_count;
        each[i] = m_races[i] / count;
        int16_t y = 140 + i * 16;
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%s",
                    c_races[i].name);
        font.printf(gpu(), {{.x = 144, .y = y}}, white, "%4u a triangle",
                    each[i]);
    }
    font.printf(gpu(), {{.x = 16, .y = 212}}, white,
                "800, 0-2 nops: %u %u %u", m_depths[0], m_depths[1],
                m_depths[2]);

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || gpu().getFrameCount() < 60) return;
    s_reported = true;
    for (unsigned i = 0; i < c_commandCount; i++) {
        ramsyscall_printf("%s: %u.%u\n", c_commands[i].name, tenths[i] / 10,
                          tenths[i] % 10);
    }
    for (unsigned i = 0; i < c_raceCount; i++) {
        ramsyscall_printf("%s: %u\n", c_races[i].name, each[i]);
    }
    ramsyscall_printf("depth after 0, 1, 2 nops: %u %u %u\n", m_depths[0],
                      m_depths[1], m_depths[2]);
    // The C++ and the GTE have to agree on every corner.
    unsigned same = 0;
    for (unsigned i = 0; i < c_count * 3; i++) {
        bool scratch =
            i >= c_scratchTriangles * 3 || s_scratch.out[i] == s_out[0][i];
        if (s_out[0][i] == s_out[2][i] && s_out[0][i] == s_out[3][i] &&
            scratch) {
            same++;
        } else {
            ramsyscall_printf("%u: %08x %08x %08x\n", i, s_out[0][i],
                              s_out[2][i], s_out[3][i]);
        }
    }
    ramsyscall_printf("%u corners of %u agree\n", same, c_count * 3);
    if (same == c_count * 3) BOOK_CI_PASS("gtetime corners=%u", same);
#endif
}

int main() { return gteTime.run(); }
