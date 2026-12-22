// Draws a crowd of enemies from one 4-bit texture and several palettes.
// Chapter 6, "Texture pages and palettes".

#include <stdint.h>

#include "ci.hh"
#include "enemy.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/sprites.hh"
#include "psyqo/scene.hh"
#include "vram.hh"

namespace {

// --8<-- [start:layout]
// Where things live in VRAM. Units are VRAM pixels, 16 bits each.
constexpr int16_t c_pageX = 320;  // Texture page 5, right of the screen.
constexpr int16_t c_pageY = 0;
constexpr int16_t c_clutY = 240;  // The free rows under the first buffer.

// Where things live inside the page, in texels.
constexpr unsigned c_waterU = 64;
constexpr unsigned c_waterSize = 32;
// --8<-- [end:layout]

// --8<-- [start:palettes]
struct Palette {
    alignas(4) uint16_t colors[16];
};

constexpr uint16_t rgb(unsigned r, unsigned g, unsigned b) {
    return r | g << 5 | b << 10;
}

// The artist's palette, with new colors for the four shades of the body.
constexpr Palette recolor(uint16_t darkest, uint16_t dark, uint16_t light,
                          uint16_t lightest) {
    Palette palette;
    for (unsigned i = 0; i < 16; i++) {
        palette.colors[i] = c_enemyPalette[i];
    }
    palette.colors[2] = darkest;
    palette.colors[3] = dark;
    palette.colors[4] = light;
    palette.colors[5] = lightest;
    return palette;
}
// --8<-- [end:palettes]

// --8<-- [start:ghost]
// Bit 15 marks a color as see-through. The ghost keeps solid eyes.
constexpr Palette makeGhost() {
    Palette palette = recolor(rgb(10, 12, 18), rgb(15, 17, 23),
                              rgb(21, 23, 28), rgb(27, 28, 31));
    for (unsigned i = 1; i < 16; i++) {
        bool eyes = i == 7 || i == 8;
        if (!eyes) palette.colors[i] |= 0x8000;
    }
    return palette;
}
// --8<-- [end:ghost]

constexpr Palette makeFlash() {
    Palette palette;
    palette.colors[0] = 0;
    for (unsigned i = 1; i < 16; i++) palette.colors[i] = rgb(31, 31, 31);
    return palette;
}

enum { Green, Red, Blue, Gold, Purple, Ghost, Flash, Water, PaletteCount };

const Palette c_palettes[] = {
    recolor(c_enemyPalette[2], c_enemyPalette[3], c_enemyPalette[4],
            c_enemyPalette[5]),
    recolor(rgb(11, 2, 4), rgb(17, 4, 5), rgb(24, 7, 6), rgb(30, 13, 9)),
    recolor(rgb(3, 5, 14), rgb(4, 9, 20), rgb(6, 14, 27), rgb(12, 21, 31)),
    recolor(rgb(13, 7, 1), rgb(20, 12, 2), rgb(27, 19, 4), rgb(31, 27, 10)),
    recolor(rgb(8, 3, 12), rgb(13, 5, 18), rgb(19, 9, 25), rgb(26, 16, 30)),
    makeGhost(),
    makeFlash(),
};

// The eight colors of a wave, from trough to crest and back.
const uint16_t c_wave[8] = {
    rgb(2, 6, 14),   rgb(3, 8, 17),  rgb(4, 11, 20), rgb(6, 15, 24),
    rgb(14, 23, 29), rgb(6, 15, 24), rgb(4, 11, 20), rgb(3, 8, 17),
};

constexpr psyqo::Color c_sky = {{.r = 0x28, .g = 0x18, .b = 0x40}};

class Palettes final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class PalettesScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void uploadPalette(unsigned index, const Palette& palette);
    void uploadWater();
    void cycleWater(unsigned step);
    void drawEnemy(int16_t x, int16_t y, unsigned pose, unsigned palette);
    void drawWater(int16_t y, int16_t height);
    void check(int16_t x, int16_t y, unsigned pose, unsigned palette);

    unsigned m_time = 0;
    unsigned m_wrong = 0;
    unsigned m_checked = 0;
};

Palettes palettes;
PalettesScene palettesScene;

}  // namespace

void Palettes::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Palettes::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&palettesScene);
}

// --8<-- [start:upload]
void PalettesScene::uploadPalette(unsigned index, const Palette& palette) {
    int16_t x = index * 16;
    gpu().uploadToVRAM(palette.colors, {.pos = {{.x = x, .y = c_clutY}},
                                        .size = {{.w = 16, .h = 1}}});
}

void PalettesScene::start(StartReason) {
    // Four texels to a VRAM pixel, so the width is divided by four.
    gpu().uploadToVRAM(
        c_enemyTexels,
        {.pos = {{.x = c_pageX, .y = c_pageY}},
         .size = {{.w = c_enemyWidth / 4, .h = c_enemyHeight}}});
    for (unsigned i = Green; i <= Flash; i++) {
        uploadPalette(i, c_palettes[i]);
    }
    uploadWater();
}
// --8<-- [end:upload]

// A texture made in code: texel values 1 to 8 going down, bent into waves.
void PalettesScene::uploadWater() {
    static uint16_t s_texels[c_waterSize / 4 * c_waterSize];
    for (unsigned v = 0; v < c_waterSize; v++) {
        for (unsigned u = 0; u < c_waterSize; u++) {
            unsigned bend = u < 16 ? u : 31 - u;
            unsigned value = 1 + ((v / 2 + bend / 3) & 7);
            s_texels[v * 8 + u / 4] |= value << (u % 4 * 4);
        }
    }
    gpu().uploadToVRAM(
        s_texels, {.pos = {{.x = c_pageX + c_waterU / 4, .y = c_pageY}},
                   .size = {{.w = c_waterSize / 4, .h = c_waterSize}}});
}

// --8<-- [start:cycle]
void PalettesScene::cycleWater(unsigned step) {
    Palette palette = {};
    for (unsigned i = 0; i < 8; i++) {
        palette.colors[1 + i] = c_wave[(i - step) & 7];
    }
    uploadPalette(Water, palette);
}
// --8<-- [end:cycle]

// --8<-- [start:sprite]
void PalettesScene::drawEnemy(int16_t x, int16_t y, unsigned pose,
                              unsigned palette) {
    int16_t clutX = palette * 16;
    psyqo::Prim::Sprite sprite;
    sprite.position = {{.x = x, .y = y}};
    sprite.size = {{.w = 32, .h = 32}};
    sprite.texInfo.u = pose * 32;
    sprite.texInfo.v = 0;
    sprite.texInfo.clut = psyqo::Vertex{{.x = clutX, .y = c_clutY}};
    if (palette == Ghost) sprite.setSemiTrans();
    gpu().sendPrimitive(sprite);
}
// --8<-- [end:sprite]

// --8<-- [start:window]
// The GPU's texture window command. psyqo has no type for it.
struct TextureWindow {
    TextureWindow(unsigned maskX, unsigned maskY, unsigned offsetX,
                  unsigned offsetY)
        : command(0xe2000000 | maskX | maskY << 5 | offsetX << 10 |
                  offsetY << 15) {}
    uint32_t command;
};

void PalettesScene::drawWater(int16_t y, int16_t height) {
    // Keep the low 5 bits of u and v, and put the tile's u above them.
    gpu().sendPrimitive(TextureWindow(0x1c, 0x1c, c_waterU / 8, 0));
    psyqo::Prim::Sprite sprite;
    sprite.position = {{.x = 0, .y = y}};
    sprite.size = {{.w = 320, .h = height}};
    sprite.texInfo.u = 0;
    sprite.texInfo.v = 0;
    sprite.texInfo.clut = psyqo::Vertex{{.x = Water * 16, .y = c_clutY}};
    gpu().sendPrimitive(sprite);
    gpu().sendPrimitive(TextureWindow(0, 0, 0, 0));
}
// --8<-- [end:window]

void PalettesScene::frame() {
    unsigned time = m_time++;
    gpu().clear(c_sky);

    // --8<-- [start:page]
    psyqo::Prim::TPage page;
    page.attr.setPageX(c_pageX / 64)
        .setPageY(c_pageY / 256)
        .set(psyqo::Prim::TPageAttr::Tex4Bits)
        .set(psyqo::Prim::TPageAttr::HalfBackAndHalfFront);
    gpu().sendPrimitive(page);
    // --8<-- [end:page]

    cycleWater(time / 6);
    drawWater(188, 52);

    // Five enemies hop out of step. Each one in turn is hit and flashes.
    int16_t enemyX[5], enemyY[5];
    unsigned enemyPose[5], enemyPalette[5];
    for (unsigned i = 0; i < 5; i++) {
        unsigned beat = (time + i * 9) % 48;
        int16_t hop = beat < 24 ? beat * (24 - beat) / 9 : 0;
        bool hit = time / 32 % 5 == i && (time & 8) && (time & 16);
        enemyX[i] = 20 + i * 62;
        enemyY[i] = 156 - hop;
        enemyPose[i] = beat < 24 ? 0 : 1;
        enemyPalette[i] = hit ? unsigned(Flash) : i;
        drawEnemy(enemyX[i], enemyY[i], enemyPose[i], enemyPalette[i]);
    }

    int16_t ghostX = time % 352 - 32;
    int16_t ghostY =
        128 + ((time / 8 & 8) ? 7 - (time / 8 & 7) : (time / 8 & 7));
#ifdef BOOK_CI
    // Look at this frame before the ghost covers part of it, then at the
    // ghost itself, which mixes with what check() saw behind it.
    static bool s_reported = false;
    bool report = !s_reported && time == 90;
    if (report) {
        for (unsigned i = 0; i < 5; i++) {
            check(enemyX[i], enemyY[i], enemyPose[i], enemyPalette[i]);
        }
        check(ghostX, ghostY, 0, Ghost);
    }
#endif
    drawEnemy(ghostX, ghostY, 0, Ghost);

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = palettes.m_font;
    font.print(gpu(), "Creatures: 1024 bytes", {{.x = 24, .y = 24}}, white);
    font.print(gpu(), "Water: 512 bytes", {{.x = 24, .y = 44}}, white);
    font.print(gpu(), "Eight palettes: 256 bytes", {{.x = 24, .y = 64}},
               white);

#ifdef BOOK_CI
    if (!report) return;
    s_reported = true;
    ramsyscall_printf("%u pixels checked, %u wrong\n", m_checked, m_wrong);
    if (m_checked == 6 * 32 * 32 && m_wrong == 0) {
        BOOK_CI_PASS("palettes pixels=%u", m_checked);
    }
#endif
}

#ifdef BOOK_CI
// Reads an enemy back from the picture, and compares each pixel with the
// palette entry its texel names. The ghost is drawn here, over whatever is
// behind it.
void PalettesScene::check(int16_t x, int16_t y, unsigned pose,
                          unsigned palette) {
    static uint16_t s_before[32 * 32], s_after[32 * 32];
    int16_t top = gpu().getParity() ? 256 : 0;
    psyqo::Rect region = {.pos = {{.x = x, .y = int16_t(y + top)}},
                          .size = {{.w = 32, .h = 32}}};
    auto after = reinterpret_cast<uint32_t*>(s_after);
    if (palette == Ghost) {
        readVRAM(gpu(), region, reinterpret_cast<uint32_t*>(s_before));
        drawEnemy(x, y, pose, palette);
    }
    readVRAM(gpu(), region, after);

    uint16_t sky = rgb(c_sky.r >> 3, c_sky.g >> 3, c_sky.b >> 3);
    unsigned wrong = 0;
    for (unsigned v = 0; v < 32; v++) {
        for (unsigned u = 0; u < 32; u++) {
            unsigned texelU = u + pose * 32;
            uint16_t four = c_enemyTexels[v * 16 + texelU / 4];
            unsigned texel = four >> (texelU % 4 * 4) & 15;
            uint16_t color = c_palettes[palette].colors[texel];
            uint16_t behind = palette == Ghost ? s_before[v * 32 + u] : sky;
            uint16_t expected = color;
            if (color == 0) {
                expected = behind;
            } else if (palette == Ghost && (color & 0x8000)) {
                expected = 0x8000;
                for (unsigned shift = 0; shift < 15; shift += 5) {
                    unsigned sum =
                        (color >> shift & 31) + (behind >> shift & 31);
                    expected |= sum / 2 << shift;
                }
            }
            if (s_after[v * 32 + u] != expected) wrong++;
        }
    }
    ramsyscall_printf("palette %u at %d,%d: %u wrong\n", palette, x, y,
                      wrong);
    m_wrong += wrong;
    m_checked += 32 * 32;
}
#endif

int main() { return palettes.run(); }
