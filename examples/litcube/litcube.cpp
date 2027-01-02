// Two spinning cubes, transformed, culled, lit and sorted with the help of
// the GTE. Chapter 7, "The GTE".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/fixed-point.hh"
#include "psyqo/font.hh"
#include "psyqo/fragments.hh"
#include "psyqo/gpu.hh"
#include "psyqo/gte-kernels.hh"
#include "psyqo/gte-registers.hh"
#include "psyqo/matrix.hh"
#include "psyqo/ordering-table.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/primitives/triangles.hh"
#include "psyqo/scene.hh"
#include "psyqo/soft-math.hh"
#include "psyqo/trigonometry.hh"

using namespace psyqo::fixed_point_literals;
using namespace psyqo::trig_literals;

namespace {

namespace GTE = psyqo::GTE;
namespace Kernels = psyqo::GTE::Kernels;
using GTE::PseudoRegister;
using GTE::Register;
using GTE::Safe;
using GTE::Unsafe;

// --8<-- [start:model]
// Three 16-bit numbers and a spare one: two words, as the GTE wants them.
struct Point {
    int16_t x, y, z, unused = 0;
    const uint32_t* xy() const {
        return reinterpret_cast<const uint32_t*>(&x);
    }
    const uint32_t* zz() const { return xy() + 1; }
};
static_assert(sizeof(Point) == 8);

alignas(4) constexpr Point c_corners[8] = {
    {-60, -60, -60}, {60, -60, -60}, {-60, 60, -60}, {60, 60, -60},
    {-60, -60, 60},  {60, -60, 60},  {-60, 60, 60},  {60, 60, 60},
};

struct Side {
    Point normal;        // 4096 means one.
    uint8_t corners[4];  // Seen from outside: top row, then bottom row.
};

alignas(4) constexpr Side c_sides[6] = {
    {{0, 0, -4096}, {0, 1, 2, 3}}, {{0, 0, 4096}, {5, 4, 7, 6}},
    {{0, -4096, 0}, {4, 5, 0, 1}}, {{0, 4096, 0}, {2, 3, 6, 7}},
    {{-4096, 0, 0}, {4, 0, 6, 2}}, {{4096, 0, 0}, {1, 5, 3, 7}},
};
// --8<-- [end:model]

// --8<-- [start:lights]
// One light per row: the direction from the object towards the light.
constexpr psyqo::Matrix33 c_lightDirections = {{
    {-0.36_fp, -0.48_fp, -0.8_fp},  // Behind your left shoulder.
    {0.8_fp, 0.0_fp, -0.6_fp},      // From the right.
    {0.0_fp, 0.0_fp, 0.0_fp},       // Not used.
}};

// One light per column: how much red, green and blue it gives.
constexpr psyqo::Matrix33 c_lightColors = {{
    {0.75_fp, 0.0625_fp, 0.0_fp},    // Red
    {0.6875_fp, 0.125_fp, 0.0_fp},   // Green
    {0.5625_fp, 0.3125_fp, 0.0_fp},  // Blue
}};
// --8<-- [end:lights]

constexpr unsigned c_buckets = 256;
constexpr unsigned c_triangles = 2 * 6 * 2;  // Two cubes.

class LitCube final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<6> m_font;  // Two for each chainprintf of a frame.
    psyqo::Trig<> m_trig;
};

struct Buffer {
    psyqo::OrderingTable<c_buckets> ot;
    psyqo::Fragments::SimpleFragment<psyqo::Prim::FastFill> clear;
    psyqo::Fragments::SimpleFragment<psyqo::Prim::Triangle>
        triangles[c_triangles];
    psyqo::Fragments::SimpleFragment<psyqo::Prim::Rectangle> marker;
};

class LitCubeScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void drawCube(Buffer& buffer, const psyqo::Matrix33& rotation,
                  psyqo::Color color);
    void mark(Buffer& buffer, const Point& corner);

    Buffer m_buffers[2];
    unsigned m_drawn = 0;
    psyqo::Vertex m_screen;
    uint32_t m_depth = 0;
    psyqo::Angle m_spin = 2.5_pi;  // Shows three sides early on.
    psyqo::Angle m_orbit = 0.0_pi;
};

LitCube litCube;
LitCubeScene litCubeScene;

}  // namespace

void LitCube::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void LitCube::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&litCubeScene);
}

// --8<-- [start:setup]
void setUpCamera() {
    // The middle of the screen, in 65536ths of a pixel.
    GTE::write<Register::OFX, Unsafe>(160 << 16);
    GTE::write<Register::OFY, Unsafe>(120 << 16);
    GTE::write<Register::H, Unsafe>(256);
    GTE::write<Register::ZSF3, Safe>(4096 / 3 / 4);
}
// --8<-- [end:setup]

// --8<-- [start:lightSetup]
void setUpLights() {
    GTE::writeUnsafe<PseudoRegister::Color>(c_lightColors);
    GTE::write<Register::RBK, Unsafe>(512);  // The background color:
    GTE::write<Register::GBK, Unsafe>(512);  // 4096 means one.
    GTE::write<Register::BBK, Safe>(640);
}
// --8<-- [end:lightSetup]

void LitCubeScene::start(StartReason) {
    setUpCamera();
    setUpLights();
}

// --8<-- [start:load]
void loadTriangle(const Point& a, const Point& b, const Point& c) {
    GTE::write<Register::VXY0, Unsafe>(a.xy());
    GTE::write<Register::VZ0, Unsafe>(a.zz());
    GTE::write<Register::VXY1, Unsafe>(b.xy());
    GTE::write<Register::VZ1, Unsafe>(b.zz());
    GTE::write<Register::VXY2, Unsafe>(c.xy());
    GTE::write<Register::VZ2, Safe>(c.zz());
}

int32_t readSigned(uint32_t value) { return int32_t(value); }
// --8<-- [end:load]

// --8<-- [start:draw]
void LitCubeScene::drawCube(Buffer& buffer, const psyqo::Matrix33& rotation,
                            psyqo::Color color) {
    // The lights, as the cube sees them.
    psyqo::Matrix33 light;
    psyqo::SoftMath::multiplyMatrix33(rotation, c_lightDirections, &light);
    GTE::writeUnsafe<PseudoRegister::Light>(light);
    GTE::write<Register::RGB, Unsafe>(color.packed);

    for (auto& side : c_sides) {
        for (unsigned half = 0; half < 2; half++) {
            auto& a = c_corners[side.corners[half ? 1 : 0]];
            auto& b = c_corners[side.corners[half ? 3 : 1]];
            auto& c = c_corners[side.corners[2]];
            loadTriangle(a, b, c);
            Kernels::rtpt();
            if (readSigned(GTE::readRaw<Register::FLAG>()) < 0) continue;

            Kernels::nclip();
            if (readSigned(GTE::readRaw<Register::MAC0>()) <= 0) continue;

            Kernels::avsz3();
            uint32_t bucket = GTE::readRaw<Register::OTZ>();

            GTE::write<Register::VXY0, Unsafe>(side.normal.xy());
            GTE::write<Register::VZ0, Safe>(side.normal.zz());
            Kernels::nccs();

            auto& triangle = buffer.triangles[m_drawn++];
            GTE::read<Register::SXY0>(&triangle.primitive.pointA.packed);
            GTE::read<Register::SXY1>(&triangle.primitive.pointB.packed);
            GTE::read<Register::SXY2>(&triangle.primitive.pointC.packed);
            psyqo::Color lit;
            GTE::read<Register::RGB2>(&lit.packed);
            triangle.primitive.setColor(lit);
            buffer.ot.insert(triangle, bucket);
        }
    }
}
// --8<-- [end:draw]

// Transforms one corner again, to show it, and puts a small square on it.
void LitCubeScene::mark(Buffer& buffer, const Point& corner) {
    // --8<-- [start:rtps]
    GTE::write<Register::VXY0, Unsafe>(corner.xy());
    GTE::write<Register::VZ0, Safe>(corner.zz());
    Kernels::rtps();
    GTE::read<Register::SXY2>(&m_screen.packed);
    m_depth = GTE::readRaw<Register::SZ3>();
    // --8<-- [end:rtps]

    auto& marker = buffer.marker.primitive;
    marker.setColor({{.r = 0xff, .g = 0xff, .b = 0xff}});
    marker.position.x = m_screen.x - 2;
    marker.position.y = m_screen.y - 2;
    marker.size.x = 5;
    marker.size.y = 5;
    buffer.ot.insert(buffer.marker, 0);
}

#ifdef BOOK_CI
bool checkKnownValues();
#endif

void LitCubeScene::frame() {
    auto& font = litCube.m_font;
    auto& trig = litCube.m_trig;
    auto& buffer = m_buffers[gpu().getParity()];
    gpu().getNextClear(buffer.clear.primitive,
                       {{.r = 0x18, .g = 0x10, .b = 0x28}});
    gpu().chain(buffer.clear);
    m_drawn = 0;

    // --8<-- [start:place]
    using psyqo::SoftMath::Axis;
    using psyqo::SoftMath::generateRotationMatrix33;
    auto rotation = generateRotationMatrix33(m_spin, Axis::Y, trig);
    auto tilt = generateRotationMatrix33(m_spin / 2, Axis::X, trig);
    psyqo::SoftMath::multiplyMatrix33(rotation, tilt, &rotation);

    // The large cube.
    GTE::writeUnsafe<PseudoRegister::Rotation>(rotation);
    GTE::clear<Register::TRX, Unsafe>();
    GTE::clear<Register::TRY, Unsafe>();
    GTE::write<Register::TRZ, Safe>(400);
    drawCube(buffer, rotation, {{.r = 230, .g = 120, .b = 60}});
    mark(buffer, c_corners[1]);

    // The small one: the same corners, in a matrix that also shrinks them.
    auto small = rotation;
    psyqo::SoftMath::scaleMatrix33(&small, 0.3_fp);
    GTE::writeUnsafe<PseudoRegister::Rotation>(small);
    GTE::write<Register::TRX, Unsafe>((trig.cos(m_orbit) * 170).integer());
    GTE::write<Register::TRY, Unsafe>((trig.sin(m_orbit) * 40).integer());
    GTE::write<Register::TRZ, Safe>(400 +
                                    (trig.sin(m_orbit) * 170).integer());
    drawCube(buffer, rotation, {{.r = 120, .g = 220, .b = 230}});

    gpu().chain(buffer.ot);
    // --8<-- [end:place]

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    const Point& corner = c_corners[1];
    font.chainprintf(gpu(), {{.x = 16, .y = 16}}, white,
                     "before: %4i %4i %4i", corner.x, corner.y, corner.z);
    font.chainprintf(gpu(), {{.x = 16, .y = 32}}, white,
                     "after:  %4i %4i %4u", m_screen.x, m_screen.y,
                     m_depth);
    font.chainprintf(gpu(), {{.x = 16, .y = 208}}, white,
                     "%2u of %u triangles drawn", m_drawn, c_triangles);

    m_spin += 0.005_pi;
    m_orbit += 0.008_pi;

#ifdef BOOK_CI
    static bool s_checked = false;
    if (s_checked || gpu().getFrameCount() < 60) return;
    s_checked = true;
    if (checkKnownValues()) BOOK_CI_PASS("litcube values=13");
#endif
}

#ifdef BOOK_CI
bool same(const char* name, uint32_t got, uint32_t expected) {
    ramsyscall_printf("%s: %08x, by hand %08x\n", name, got, expected);
    return got == expected;
}

// --8<-- [start:check]
// The numbers on the right are worked out in the chapter.
bool checkKnownValues() {
    bool ok = true;
    auto xy = [](int16_t x, int16_t y) {
        return uint32_t(uint16_t(x)) | uint32_t(y) << 16;
    };
    setUpCamera();
    setUpLights();

    // A turn of 30 degrees: 3547 is 0.866, 2048 is one half.
    GTE::write<Register::R11R12, Unsafe>(xy(3547, 0));
    GTE::write<Register::R13R21, Unsafe>(xy(-2048, 0));
    GTE::write<Register::R22R23, Unsafe>(xy(4096, 0));
    GTE::write<Register::R31R32, Unsafe>(xy(2048, 0));
    GTE::write<Register::R33, Unsafe>(3547);
    GTE::clear<Register::TRX, Unsafe>();
    GTE::clear<Register::TRY, Unsafe>();
    GTE::write<Register::TRZ, Safe>(400);

    loadTriangle(c_corners[1], c_corners[0], c_corners[0]);
    Kernels::rtps();
    ok &= same("RTPS MAC1", GTE::readRaw<Register::MAC1>(), 81);
    ok &= same("RTPS SZ3", GTE::readRaw<Register::SZ3>(), 378);
    ok &= same("RTPS SXY2", GTE::readRaw<Register::SXY2>(), xy(214, 79));

    loadTriangle(c_corners[0], c_corners[1], c_corners[2]);
    Kernels::rtpt();
    ok &= same("RTPT SXY0", GTE::readRaw<Register::SXY0>(), xy(142, 71));
    ok &= same("RTPT SXY1", GTE::readRaw<Register::SXY1>(), xy(214, 79));
    ok &= same("RTPT SXY2", GTE::readRaw<Register::SXY2>(), xy(142, 168));
    ok &= same("RTPT FLAG", GTE::readRaw<Register::FLAG>(), 0);
    Kernels::nclip();
    ok &= same("NCLIP", GTE::readRaw<Register::MAC0>(), 6984);
    Kernels::avsz3();
    ok &= same("AVSZ3", GTE::readRaw<Register::OTZ>(), 84);

    GTE::writeUnsafe<PseudoRegister::Light>(c_lightDirections);
    GTE::write<Register::RGB, Unsafe>(0x3c78e6);  // 230, 120, 60
    GTE::write<Register::VXY0, Unsafe>(c_sides[0].normal.xy());
    GTE::write<Register::VZ0, Safe>(c_sides[0].normal.zz());
    Kernels::nccs();
    ok &= same("NCCS", GTE::readRaw<Register::RGB2>(), 0x2f5aaf);

    // A point behind the eye, seen without any turn.
    GTE::write<Register::R11R12, Unsafe>(xy(4096, 0));
    GTE::clear<Register::R13R21, Unsafe>();
    GTE::clear<Register::R31R32, Unsafe>();
    GTE::write<Register::R33, Unsafe>(4096);
    alignas(4) const Point behind = {100, 0, -600};
    loadTriangle(behind, c_corners[1], c_corners[2]);
    Kernels::rtpt();
    ok &= same("Behind SZ1", GTE::readRaw<Register::SZ1>(), 0);
    ok &= same("Behind SX0", GTE::readRaw<Register::SXY0>() & 0xffff, 359);
    ok &= same("Behind FLAG", GTE::readRaw<Register::FLAG>(), 0x80060000);
    return ok;
}
// --8<-- [end:check]
#endif

int main() { return litCube.run(); }
