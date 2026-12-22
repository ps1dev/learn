// A corridor with two brick walls. The left one is a single quad, the right
// one is cut into a finer and finer grid. Chapter 6, "Texture pages and
// palettes".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/quads.hh"
#include "psyqo/scene.hh"
#include "vram.hh"

namespace {

constexpr int16_t c_pageX = 512;
constexpr int16_t c_bricksY = 240;  // The two palettes.
constexpr int16_t c_rulerY = 241;
constexpr int16_t c_scratchX = 320;  // Where the measured wall is drawn.

constexpr int16_t c_wallWidth = 120;
constexpr int16_t c_wallHeight = 240;

// The wall is cut this many times along and this many times down.
constexpr unsigned c_cuts[] = {1, 2, 4, 8, 16};
constexpr unsigned c_stepCount = sizeof(c_cuts) / sizeof(c_cuts[0]);

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

// --8<-- [start:project]
// The wall runs away from us, from depth 16 to depth 64. Dividing by the
// depth is what makes far things small.
int16_t projectX(int z) { return 160 - (2560 + z / 2) / z; }
int16_t halfHeight(int z) { return (1920 + z / 2) / z; }
// --8<-- [end:project]

// Repeats one 64x64 tile over the whole texture page.
struct TextureWindow {
    TextureWindow(unsigned mask, unsigned offsetX)
        : command(0xe2000000 | mask | mask << 5 | offsetX << 10) {}
    uint32_t command;
};
const TextureWindow c_brickTile(0x18, 0);
const TextureWindow c_rulerTile(0x18, 64 / 8);
const TextureWindow c_wholePage(0, 0);

class Affine final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class AffineScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void buildWall(int16_t left, bool mirror, unsigned cuts, int16_t clutY);
    void sendWall();
    void measure(unsigned step);

    psyqo::Prim::TexturedQuad m_quads[16 * 16];
    unsigned m_quadCount = 0;
    unsigned m_columns[c_stepCount];  // The worst error, in pixels.
    unsigned m_courses[c_stepCount];
    uint32_t m_cycles[c_stepCount];
    unsigned m_time = 0;
};

Affine affine;
AffineScene affineScene;

}  // namespace

void Affine::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Affine::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&affineScene);
}

void AffineScene::start(StartReason) {
    s_timerMode = 0x0200;  // Free run, one count every 8 CPU cycles.

    // Two tiles. The bricks are light, dark or mortar. In the ruler, each
    // texel says which of 4 columns and which of 4 courses it is in.
    static uint16_t s_bricks[16 * 64];
    static uint16_t s_ruler[16 * 64];
    for (unsigned v = 0; v < 64; v++) {
        for (unsigned u = 0; u < 64; u++) {
            unsigned course = v / 16;
            unsigned along = u + (course & 1) * 16;
            unsigned kind = (along / 32 + course / 2) & 1;
            if (v % 16 < 2 || along % 32 < 2) kind = 2;
            unsigned shift = u % 4 * 4;
            s_bricks[v * 16 + u / 4] |= kind << shift;
            s_ruler[v * 16 + u / 4] |= (u / 16 + course * 4) << shift;
        }
    }
    gpu().uploadToVRAM(s_bricks, {.pos = {{.x = c_pageX, .y = 0}},
                                  .size = {{.w = 16, .h = 64}}});
    gpu().uploadToVRAM(s_ruler, {.pos = {{.x = c_pageX + 16, .y = 0}},
                                 .size = {{.w = 16, .h = 64}}});

    alignas(4) uint16_t bricks[16] = {0x25d7, 0x1951, 0x5ef7};
    alignas(4) uint16_t ruler[16];
    for (unsigned i = 0; i < 16; i++) ruler[i] = i + 1;
    gpu().uploadToVRAM(bricks, {.pos = {{.x = 0, .y = c_bricksY}},
                                .size = {{.w = 16, .h = 1}}});
    gpu().uploadToVRAM(ruler, {.pos = {{.x = 0, .y = c_rulerY}},
                               .size = {{.w = 16, .h = 1}}});

    for (unsigned i = 0; i < c_stepCount; i++) measure(i);
}

// --8<-- [start:wall]
void AffineScene::buildWall(int16_t left, bool mirror, unsigned cuts,
                            int16_t clutY) {
    m_quadCount = 0;
    auto place = [&](int16_t x) -> int16_t {
        return left + (mirror ? 320 - x : x);
    };
    // A coordinate in the texture. 256 doesn't fit in 8 bits.
    auto texel = [&](unsigned i) -> uint8_t {
        return i == cuts ? 255 : 256 * i / cuts;
    };
    psyqo::Prim::TexturedQuad quad;
    quad.clutIndex = psyqo::Vertex{{.x = 0, .y = clutY}};
    quad.tpage.setPageX(c_pageX / 64)
        .setPageY(0)
        .set(psyqo::Prim::TPageAttr::Tex4Bits);
    for (unsigned i = 0; i < cuts; i++) {
        // Equal steps along the wall, in depth and in the texture.
        int nearZ = 16 + 48 * i / cuts;
        int farZ = 16 + 48 * (i + 1) / cuts;
        int16_t nearX = place(projectX(nearZ));
        int16_t farX = place(projectX(farZ));
        int nearH = halfHeight(nearZ);
        int farH = halfHeight(farZ);
        for (unsigned j = 0; j < cuts; j++) {
            // Equal steps down the wall, from -cuts to +cuts.
            int top = 2 * j - cuts;
            int bottom = top + 2;
            int c = cuts;
            quad.pointA = {
                {.x = nearX, .y = int16_t(120 + nearH * top / c)}};
            quad.pointB = {{.x = farX, .y = int16_t(120 + farH * top / c)}};
            quad.pointC = {
                {.x = nearX, .y = int16_t(120 + nearH * bottom / c)}};
            quad.pointD = {
                {.x = farX, .y = int16_t(120 + farH * bottom / c)}};
            quad.uvA = {.u = texel(i), .v = texel(j)};
            quad.uvB = {.u = texel(i + 1), .v = texel(j)};
            quad.uvC = {.u = texel(i), .v = texel(j + 1)};
            quad.uvD = {.u = texel(i + 1), .v = texel(j + 1)};
            m_quads[m_quadCount++] = quad;
        }
    }
}
// --8<-- [end:wall]

void AffineScene::sendWall() {
    for (unsigned i = 0; i < m_quadCount; i++) {
        gpu().sendPrimitive(m_quads[i]);
    }
}

// --8<-- [start:measure]
void AffineScene::measure(unsigned step) {
    // Draw the wall beside the screen, with the ruler for a texture.
    psyqo::Prim::Scissor everywhere;
    gpu().sendPrimitive(everywhere);
    psyqo::Prim::FastFill erase;
    erase.rect = {.pos = {{.x = c_scratchX, .y = 0}},
                  .size = {{.w = 128, .h = c_wallHeight}}};
    gpu().sendPrimitive(erase);
    gpu().sendPrimitive(c_rulerTile);
    buildWall(c_scratchX, false, c_cuts[step], c_rulerY);
    gpu().waitReady();
    uint32_t best = 0xffff;
    for (unsigned run = 0; run < 4; run++) {
        psyqo::Kernel::fastEnterCriticalSection();
        uint16_t begin = s_timerCount;
        sendWall();
        while ((psyqo::Hardware::GPU::Ctrl & uint32_t(0x14000000)) !=
               0x14000000);
        uint16_t end = s_timerCount;
        psyqo::Kernel::fastLeaveCriticalSection();
        uint32_t taken = uint16_t(end - begin);
        if (taken < best) best = taken;
    }
    m_cycles[step] = best * 8;

    static uint32_t s_words[c_wallWidth * c_wallHeight / 2];
    readVRAM(gpu(),
             {.pos = {{.x = c_scratchX, .y = 0}},
              .size = {{.w = c_wallWidth, .h = c_wallHeight}}},
             s_words);
    auto wall = reinterpret_cast<const uint16_t*>(s_words);
    auto keepWorst = [](unsigned& worst, int error) {
        if (error < 0) error = -error;
        if (unsigned(error) > worst) worst = error;
    };

    // Walk along the middle row. Every change of column is an edge, and we
    // know where it should be.
    m_columns[step] = 0;
    const uint16_t* row = wall + 120 * c_wallWidth;
    unsigned column = 0;
    for (int x = 1; x < c_wallWidth; x++) {
        unsigned change = (row[x] - row[x - 1]) & 3;
        if (change == 0) continue;
        column += change;
        keepWorst(m_columns[step], projectX(16 + 3 * column) - x);
    }

    // Walk down every column of pixels. The edges between courses should
    // divide the height of the wall there into 16 equal parts.
    m_courses[step] = 0;
    for (int x = 0; x < c_wallWidth; x++) {
        int course = 0;
        unsigned last = 0;
        for (int y = 0; y < c_wallHeight; y++) {
            unsigned pixel = wall[y * c_wallWidth + x];
            if (pixel == 0) continue;  // Above or below the wall.
            unsigned here = (pixel - 1) / 4;
            unsigned change = (here - last) & 3;
            last = here;
            if (change == 0) continue;
            course += change;
            int edge = 120 + (160 - x) * 3 * (course - 8) / 32;
            keepWorst(m_courses[step], edge - y);
        }
    }
    gpu().enableScissor();
}
// --8<-- [end:measure]

void AffineScene::frame() {
    unsigned step = m_time++ / 90 % c_stepCount;

    gpu().clear({{.r = 0x20, .g = 0x20, .b = 0x28}});
    gpu().sendPrimitive(c_brickTile);
    buildWall(0, false, 1, c_bricksY);
    sendWall();
    buildWall(0, true, c_cuts[step], c_bricksY);
    sendWall();
    gpu().sendPrimitive(c_wholePage);

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = affine.m_font;
    unsigned worst = m_columns[step];
    if (m_courses[step] > worst) worst = m_courses[step];
    font.printf(gpu(), {{.x = 128, .y = 24}}, white, "%u by %u",
                c_cuts[step], c_cuts[step]);
    font.printf(gpu(), {{.x = 128, .y = 44}}, white, "off by %u", worst);
    font.printf(gpu(), {{.x = 128, .y = 200}}, white, "%5u",
                m_cycles[step]);
    font.print(gpu(), "cycles", {{.x = 128, .y = 216}}, white);

#ifdef BOOK_CI
    if (m_time != 60) return;
    for (unsigned i = 0; i < c_stepCount; i++) {
        ramsyscall_printf(
            "%u by %u: columns off by %u, courses off by %u, %u cycles\n",
            c_cuts[i], c_cuts[i], m_columns[i], m_courses[i], m_cycles[i]);
    }
    if (m_columns[0] >= 38 && m_columns[0] <= 42 && m_courses[0] >= 38 &&
        m_columns[4] <= 2 && m_courses[4] <= 2) {
        BOOK_CI_PASS("affine columns=%u,%u courses=%u,%u", m_columns[0],
                     m_columns[4], m_courses[0], m_courses[4]);
    }
#endif
}

int main() { return affine.run(); }
