// Times textured rectangles when their texels are in the GPU's texture
// cache and when they aren't. Chapter 6, "Texture pages and palettes".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/primitives/sprites.hh"
#include "psyqo/scene.hh"
#include "vram.hh"

namespace {

using Depth = psyqo::Prim::TPageAttr::ColorMode;
using psyqo::Prim::TPageAttr::Tex16Bits;
using psyqo::Prim::TPageAttr::Tex4Bits;
using psyqo::Prim::TPageAttr::Tex8Bits;

// --8<-- [start:shapes]
struct Shape {
    const char* name;
    Depth depth;
    int16_t w, h;
};

// Each depth has one shape that fits its cache block (64x64 at 4-bit, 64x32
// at 8-bit, 32x32 at 15-bit), and one that spills past it.
const Shape c_shapes[] = {
    {"4-bit  64x64", Tex4Bits, 64, 64},
    {"4-bit 128x32", Tex4Bits, 128, 32},
    {"8-bit  64x32", Tex8Bits, 64, 32},
    {"8-bit  32x64", Tex8Bits, 32, 64},
    {"15-bit 32x32", Tex16Bits, 32, 32},
    {"15-bit 64x32", Tex16Bits, 64, 32},
};
// --8<-- [end:shapes]

constexpr unsigned c_shapeCount = sizeof(c_shapes) / sizeof(c_shapes[0]);

// The noise the shapes are cut from, 64 by 64 VRAM pixels.
constexpr int16_t c_noiseSize = 64;
constexpr int16_t c_noiseX = 512;
constexpr int16_t c_clutX = 0;
constexpr int16_t c_clutY = 240;

// We draw the timed sprites here, off to the right where the television
// never looks (the picture is 320 pixels wide). A sprite drawn into the
// buffer that is on screen is skipped a row at a time, which would time as
// almost nothing.
constexpr int16_t c_scratchX = 640;
constexpr int16_t c_scratchY = 0;

alignas(4) uint16_t s_noise[c_noiseSize * c_noiseSize];
alignas(4) uint16_t s_clut[256];

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

// --8<-- [start:time]
// The GPU's two registers, reached through the uncached copy of the address
// space. psyqo's helpers go through the write queue, where a status read
// can overtake the command words we just wrote, so the GPU looks idle
// before it has started. Chapter 1 met the same rule for device registers.
volatile uint32_t& s_gpuData =
    *reinterpret_cast<volatile uint32_t*>(0xbf801810);
volatile uint32_t& s_gpuCtrl =
    *reinterpret_cast<volatile uint32_t*>(0xbf801814);

void waitIdle() {
    // Status bits 26 and 28: ready for a command, and the drawing is done.
    while ((s_gpuCtrl & uint32_t(0x14000000)) != 0x14000000);
}

uint32_t timeWords(const uint32_t* words, unsigned count) {
    waitIdle();
    uint16_t begin = s_timerCount;
    for (unsigned i = 0; i < count; i++) s_gpuData = words[i];
    waitIdle();  // The last word completed the command; wait for the
                 // pixels.
    uint16_t end = s_timerCount;
    return uint16_t(end - begin);
}

uint32_t timeSprite(const psyqo::Prim::Sprite& sprite) {
    return timeWords(reinterpret_cast<const uint32_t*>(&sprite), 4);
}
// --8<-- [end:time]

// Points the drawing area and offset at the scratch region, so a sprite
// with position {0, 0} lands there.
void useScratchArea() {
    waitIdle();
    s_gpuData = 0xe3000000 | c_scratchX | (c_scratchY << 10);
    s_gpuData =
        0xe4000000 | (c_scratchX + 255) | ((c_scratchY + 255) << 10);
    s_gpuData = 0xe5000000 | c_scratchX | (c_scratchY << 11);
}

psyqo::Prim::Sprite makeSprite(int16_t x, int16_t w, int16_t h, uint8_t u) {
    psyqo::Prim::Sprite sprite;
    sprite.position = {{.x = x, .y = 0}};
    sprite.size = {{.w = w, .h = h}};
    sprite.texInfo.u = u;
    sprite.texInfo.v = 0;
    sprite.texInfo.clut = psyqo::Vertex{{.x = c_clutX, .y = c_clutY}};
    return sprite;
}

struct Result {
    uint32_t first = 0xffff;
    uint32_t second = 0xffff;
};

void keepBest(uint32_t& best, uint32_t cycles) {
    if (cycles < best) best = cycles;
}

class TexCache final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class TexCacheScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void setDepth(Depth depth);
    void timeShape(const Shape& shape, Result& result);
    uint32_t timePair(uint8_t otherU);
    unsigned countWrong(const Shape& shape);

    Result m_results[c_shapeCount];
    uint32_t m_apart = 0xffff;
    uint32_t m_clash = 0xffff;
    unsigned m_frame = 0;
};

TexCache texCache;
TexCacheScene texCacheScene;

}  // namespace

void TexCache::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void TexCache::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&texCacheScene);
}

void TexCacheScene::start(StartReason) {
    s_timerMode = 0;  // Free run, one count per CPU cycle.
    uint32_t random = 1;
    for (auto& pixel : s_noise) {
        random = random * 1103515245 + 12345;
        pixel = (random >> 16 & 0x7fff) | 1;  // Never 0, which is a hole.
    }
    for (unsigned i = 0; i < 256; i++) s_clut[i] = 0x7fff - i * 97;
    gpu().uploadToVRAM(s_noise,
                       {.pos = {{.x = c_noiseX, .y = 0}},
                        .size = {{.w = c_noiseSize, .h = c_noiseSize}}});
    gpu().uploadToVRAM(s_clut, {.pos = {{.x = c_clutX, .y = c_clutY}},
                                .size = {{.w = 256, .h = 1}}});
}

// The texture-page word and the cache-flush word, sent through the same
// bypass register as the sprites so the GPU sees them in order.
void TexCacheScene::setDepth(Depth depth) {
    psyqo::Prim::TPage page;
    page.attr.setPageX(c_noiseX / 64)
        .setPageY(0)
        .set(depth)
        .enableDisplayArea();
    waitIdle();
    s_gpuData = *reinterpret_cast<const uint32_t*>(&page);
}

void flushCache() {
    waitIdle();
    s_gpuData = 0x01000000;
}

// --8<-- [start:shape]
void TexCacheScene::timeShape(const Shape& shape, Result& result) {
    setDepth(shape.depth);
    auto sprite = makeSprite(0, shape.w, shape.h, 0);
    flushCache();  // Empty the texture cache, so the first draw misses.
    keepBest(result.first, timeSprite(sprite));
    keepBest(result.second, timeSprite(sprite));
}
// --8<-- [end:shape]

// --8<-- [start:pair]
// Draws two 32x32 sprites in turn, eight times each.
uint32_t TexCacheScene::timePair(uint8_t otherU) {
    setDepth(Tex4Bits);
    auto one = makeSprite(0, 32, 32, 0);
    auto other = makeSprite(32, 32, 32, otherU);
    flushCache();
    uint32_t total = 0;
    for (unsigned i = 0; i < 8; i++) {
        total += timeSprite(one);
        total += timeSprite(other);
    }
    return total;
}
// --8<-- [end:pair]

void TexCacheScene::frame() {
    psyqo::Kernel::fastEnterCriticalSection();
    useScratchArea();
    for (unsigned i = 0; i < c_shapeCount; i++) {
        timeShape(c_shapes[i], m_results[i]);
    }
    keepBest(m_apart, timePair(32));
    keepBest(m_clash, timePair(64));
    psyqo::Kernel::fastLeaveCriticalSection();

#ifdef BOOK_CI
    if (++m_frame == 60) {
        unsigned wrong = 0;
        unsigned pixels = 0;
        for (unsigned i = 0; i < c_shapeCount; i++) {
            const Shape& shape = c_shapes[i];
            wrong += countWrong(shape);
            pixels += shape.w * shape.h;
            ramsyscall_printf("%s: first %u, again %u\n", shape.name,
                              m_results[i].first, m_results[i].second);
        }
        ramsyscall_printf("pair: apart %u, clash %u\n", m_apart, m_clash);
        ramsyscall_printf("%u pixels, %u wrong\n", pixels, wrong);
        if (wrong == 0) BOOK_CI_PASS("texcache pixels=%u", pixels);
    }
#endif

    // The timing moved the drawing area off to the scratch region; put it
    // back before drawing the page the reader sees.
    gpu().enableScissor();

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = texCache.m_font;
    gpu().clear({{.r = 0x10, .g = 0x18, .b = 0x30}});
    font.print(gpu(), "Cycles to draw a sprite", {{.x = 16, .y = 24}},
               white);
    font.print(gpu(), "first   again", {{.x = 168, .y = 44}}, white);
    for (unsigned i = 0; i < c_shapeCount; i++) {
        int16_t y = 64 + i * 18;
        font.print(gpu(), c_shapes[i].name, {{.x = 16, .y = y}}, white);
        font.printf(gpu(), {{.x = 168, .y = y}}, white, "%5u   %5u",
                    m_results[i].first, m_results[i].second);
    }
    font.print(gpu(), "Two sprites in turn, 16 draws",
               {{.x = 16, .y = 180}}, white);
    font.printf(gpu(), {{.x = 16, .y = 198}}, white,
                "apart %5u   clash %5u", m_apart, m_clash);
}

#ifdef BOOK_CI
// Works out every pixel of a shape from the noise in main RAM, and compares
// it with what the GPU drew.
unsigned TexCacheScene::countWrong(const Shape& shape) {
    static uint32_t s_drawn[64 * 64 / 2];
    setDepth(shape.depth);
    useScratchArea();
    gpu().sendPrimitive(makeSprite(0, shape.w, shape.h, 0));
    readVRAM(gpu(),
             {.pos = {{.x = c_scratchX, .y = c_scratchY}},
              .size = {{.w = shape.w, .h = shape.h}}},
             s_drawn);
    auto drawn = reinterpret_cast<const uint16_t*>(s_drawn);
    unsigned wrong = 0;
    for (int v = 0; v < shape.h; v++) {
        const uint16_t* row = s_noise + v * c_noiseSize;
        for (int u = 0; u < shape.w; u++) {
            uint16_t expected;
            if (shape.depth == Tex4Bits) {
                expected = s_clut[row[u / 4] >> (u % 4 * 4) & 15];
            } else if (shape.depth == Tex8Bits) {
                expected = s_clut[row[u / 2] >> (u % 2 * 8) & 255];
            } else {
                expected = row[u];
            }
            if (*drawn++ != expected) wrong++;
        }
    }
    return wrong;
}
#endif

int main() { return texCache.run(); }
