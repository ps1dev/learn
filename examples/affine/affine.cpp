// A corridor with two brick walls. The left one is a single quad, the right
// one is cut into more and more pieces. Chapter 6, "Texture pages and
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
constexpr int16_t c_bricksY = 240;  // Two palettes for the same texels.
constexpr int16_t c_rulerY = 241;
constexpr int16_t c_scratchX = 320;  // Where the measured wall is drawn.

constexpr unsigned c_pieces[] = {1, 2, 4, 8, 16};
constexpr unsigned c_stepCount = sizeof(c_pieces) / sizeof(c_pieces[0]);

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

// Repeats the 64x64 brick tile over the whole texture page.
struct TextureWindow {
    TextureWindow(unsigned mask) : command(0xe2000000 | mask | mask << 5) {}
    uint32_t command;
};

class Affine final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class AffineScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void drawWall(int16_t left, bool mirror, unsigned pieces,
                  int16_t clutY);
    void measure(unsigned step);

    unsigned m_worst[c_stepCount];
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
    s_timerMode = 0;  // Free run, one count per CPU cycle.

    // Each texel says which column of 16 it is in, 0 to 3, and whether it
    // is light brick, dark brick or mortar.
    static uint16_t s_texels[16 * 64];
    for (unsigned v = 0; v < 64; v++) {
        for (unsigned u = 0; u < 64; u++) {
            unsigned course = v / 16;
            unsigned along = u + (course & 1) * 16;
            unsigned kind = (along / 32 + course / 2) & 1;
            if (v % 16 < 2 || along % 32 < 2) kind = 2;
            unsigned texel = u / 16 * 4 + kind;
            s_texels[v * 16 + u / 4] |= texel << (u % 4 * 4);
        }
    }
    gpu().uploadToVRAM(s_texels, {.pos = {{.x = c_pageX, .y = 0}},
                                  .size = {{.w = 16, .h = 64}}});

    // One palette shows the bricks. The other one shows the columns, and
    // hides everything else.
    alignas(4) uint16_t bricks[16];
    alignas(4) uint16_t ruler[16];
    constexpr uint16_t kinds[4] = {0x25d7, 0x1951, 0x5ef7, 0x5ef7};
    for (unsigned i = 0; i < 16; i++) {
        bricks[i] = kinds[i % 4];
        ruler[i] = i / 4 + 1;
    }
    gpu().uploadToVRAM(bricks, {.pos = {{.x = 0, .y = c_bricksY}},
                                .size = {{.w = 16, .h = 1}}});
    gpu().uploadToVRAM(ruler, {.pos = {{.x = 0, .y = c_rulerY}},
                               .size = {{.w = 16, .h = 1}}});

    for (unsigned i = 0; i < c_stepCount; i++) measure(i);
}

// --8<-- [start:wall]
void AffineScene::drawWall(int16_t left, bool mirror, unsigned pieces,
                           int16_t clutY) {
    auto place = [&](int16_t x) -> int16_t {
        return left + (mirror ? 320 - x : x);
    };
    psyqo::Prim::TexturedQuad quad;
    quad.clutIndex = psyqo::Vertex{{.x = 0, .y = clutY}};
    quad.tpage.setPageX(c_pageX / 64)
        .setPageY(0)
        .set(psyqo::Prim::TPageAttr::Tex4Bits);
    for (unsigned i = 0; i < pieces; i++) {
        // Equal steps along the wall, in depth and in the texture.
        int nearZ = 16 + 48 * i / pieces;
        int farZ = 16 + 48 * (i + 1) / pieces;
        unsigned nearU = 256 * i / pieces;
        unsigned farU = 256 * (i + 1) / pieces;
        if (farU == 256) farU = 255;  // 256 doesn't fit in 8 bits.
        int16_t nearX = place(projectX(nearZ));
        int16_t farX = place(projectX(farZ));
        int16_t nearH = halfHeight(nearZ);
        int16_t farH = halfHeight(farZ);
        quad.pointA = {{.x = nearX, .y = int16_t(120 - nearH)}};
        quad.pointB = {{.x = farX, .y = int16_t(120 - farH)}};
        quad.pointC = {{.x = nearX, .y = int16_t(120 + nearH)}};
        quad.pointD = {{.x = farX, .y = int16_t(120 + farH)}};
        quad.uvA = {.u = uint8_t(nearU), .v = 0};
        quad.uvB = {.u = uint8_t(farU), .v = 0};
        quad.uvC = {.u = uint8_t(nearU), .v = 255};
        quad.uvD = {.u = uint8_t(farU), .v = 255};
        gpu().sendPrimitive(quad);
    }
}
// --8<-- [end:wall]

// --8<-- [start:measure]
void AffineScene::measure(unsigned step) {
    // Draw the wall beside the screen, with the ruler for a palette.
    psyqo::Prim::Scissor everywhere;
    gpu().sendPrimitive(everywhere);
    gpu().sendPrimitive(TextureWindow(0x18));
    gpu().waitReady();
    uint32_t cycles = 0xffff;
    for (unsigned run = 0; run < 4; run++) {
        psyqo::Kernel::fastEnterCriticalSection();
        uint16_t begin = s_timerCount;
        drawWall(c_scratchX, false, c_pieces[step], c_rulerY);
        while ((psyqo::Hardware::GPU::Ctrl & uint32_t(0x14000000)) !=
               0x14000000);
        uint16_t end = s_timerCount;
        psyqo::Kernel::fastLeaveCriticalSection();
        uint32_t taken = uint16_t(end - begin);
        if (taken < cycles) cycles = taken;
    }
    m_cycles[step] = cycles;

    // Walk along the middle row. Every change of color is the edge of a
    // column, and we know where the edge should be.
    uint32_t words[60];
    readVRAM(gpu(),
             {.pos = {{.x = c_scratchX, .y = 120}},
              .size = {{.w = 120, .h = 1}}},
             words);
    auto row = reinterpret_cast<const uint16_t*>(words);
    unsigned column = 0;
    unsigned worst = 0;
    for (int x = 1; x < 120; x++) {
        unsigned change = (row[x] - row[x - 1]) & 3;
        if (change == 0) continue;
        column += change;
        int error = projectX(16 + 3 * column) - x;
        if (error < 0) error = -error;
        if (unsigned(error) > worst) worst = error;
    }
    m_worst[step] = worst;
    gpu().enableScissor();
}
// --8<-- [end:measure]

void AffineScene::frame() {
    unsigned step = m_time++ / 90 % c_stepCount;

    gpu().clear({{.r = 0x20, .g = 0x20, .b = 0x28}});
    gpu().sendPrimitive(TextureWindow(0x18));
    drawWall(0, false, 1, c_bricksY);
    drawWall(0, true, c_pieces[step], c_bricksY);
    gpu().sendPrimitive(TextureWindow(0));

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = affine.m_font;
    font.printf(gpu(), {{.x = 128, .y = 24}}, white, "%2u pieces",
                c_pieces[step]);
    font.printf(gpu(), {{.x = 128, .y = 44}}, white, "off by %u",
                m_worst[step]);
    font.printf(gpu(), {{.x = 128, .y = 200}}, white, "%5u",
                m_cycles[step]);
    font.print(gpu(), "cycles", {{.x = 128, .y = 216}}, white);

#ifdef BOOK_CI
    if (m_time != 60) return;
    for (unsigned i = 0; i < c_stepCount; i++) {
        ramsyscall_printf("%u pieces: off by %u pixels, %u cycles\n",
                          c_pieces[i], m_worst[i], m_cycles[i]);
    }
    if (m_worst[0] >= 38 && m_worst[0] <= 42 && m_worst[4] <= 2) {
        BOOK_CI_PASS("affine one=%u sixteen=%u", m_worst[0], m_worst[4]);
    }
#endif
}

int main() { return affine.run(); }
