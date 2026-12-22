// Shows what is in VRAM: a scene drawn into the picture on the screen, the
// same scene with two buffers, a walk of the display area over all of VRAM,
// and a live map. Chapter 4, "VRAM and framebuffers".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/lines.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/quads.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"

namespace {

using psyqo::Color;
using psyqo::GPU;
namespace Prim = psyqo::Prim;

constexpr int16_t c_width = 320;
constexpr int16_t c_height = 240;
constexpr int16_t c_secondBuffer = 256;
constexpr unsigned c_cards = 24;

constexpr Color c_white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
constexpr Color c_night = {{.r = 0x18, .g = 0x10, .b = 0x28}};

// psyqo sets this timer up to count lines of the television picture.
volatile uint16_t& s_lineCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801110);

class VramMap final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class VramMapScene final : public psyqo::Scene {
    void frame() override;

    void single();
    void twoBuffers();
    void late();
    void walk(unsigned step);
    void map();
    void print(int16_t y, const char* text);

    unsigned m_lines = 0;
    uint32_t m_lastPicture = 0;
};

VramMap vramMap;
VramMapScene vramMapScene;

// --8<-- [start:show]
// Start the display area at this cell of VRAM: GP1(05h).
void show(uint32_t x, uint32_t y) {
    psyqo::Hardware::GPU::Ctrl = 0x05000000 | x | (y << 10);
}
// --8<-- [end:show]

// --8<-- [start:drawInto]
// Make a 320x240 piece of VRAM the drawing area, with (0, 0) at its top
// left corner: GP0(E3h), GP0(E4h) and GP0(E5h).
void drawInto(GPU& gpu, int16_t x, int16_t y) {
    psyqo::Vertex corner = {{.x = x, .y = y}};
    psyqo::Vertex end = {
        {.x = int16_t(x + c_width), .y = int16_t(y + c_height)}};
    Prim::Scissor area;
    area.start = Prim::DrawingAreaStart(corner);
    area.end = Prim::DrawingAreaEnd(end);
    area.offset = Prim::DrawingOffset(corner);
    gpu.sendPrimitive(area);
}
// --8<-- [end:drawInto]

// The timer runs on a different clock than the CPU, so a single read can
// catch it halfway through a change. Read until two reads agree.
uint16_t lineCount() {
    uint16_t count;
    do {
        count = s_lineCount;
    } while (count != s_lineCount);
    return count;
}

// Wait until the GPU has nothing left to draw.
void waitDrawn() {
    constexpr uint32_t idle = 0x14000000;
    while ((psyqo::Hardware::GPU::Ctrl & idle) != idle);
}

void rectangle(GPU& gpu, Color color, int16_t x, int16_t y, int16_t w,
               int16_t h) {
    Prim::Rectangle r(color);
    r.position = {{.x = x, .y = y}};
    r.size = {{.w = w, .h = h}};
    gpu.sendPrimitive(r);
}

// --8<-- [start:cards]
void drawCards(GPU& gpu, int16_t y, int16_t height) {
    unsigned t = gpu.getFrameCount() * 2 % 136;
    unsigned swing = t < 68 ? t : 136 - t;
    for (unsigned i = 0; i < c_cards; i++) {
        uint8_t warm = 0x30 + i * 0xc0 / c_cards;
        uint8_t cold = 0xf0 - i * 0xc0 / c_cards;
        uint8_t light = i & 1 ? 0xa0 : 0x60;
        Color color = {{.r = warm, .g = light, .b = cold}};
        int16_t x = swing + i * 168 / c_cards;
        rectangle(gpu, color, x, y, 90, height);
    }
}
// --8<-- [end:cards]

// --8<-- [start:paper]
// Cover the free part of VRAM with squares of 64 by 64 cells, each with its
// position written in it.
void drawPaper(GPU& gpu, psyqo::Font<>& font) {
    gpu.disableScissor();
    for (int16_t y = 0; y < 512; y += 64) {
        for (int16_t x = c_width; x < 1024; x += 64) {
            uint8_t light = ((x ^ y) & 64) ? 0x60 : 0x40;
            Color color = {{.r = 0x20, .g = light, .b = 0x50}};
            if (y >= 256) color = {{.r = light, .g = 0x38, .b = 0x20}};
            // The font is at (960, 464).
            int16_t h = x == 960 && y == 448 ? 16 : 64;
            rectangle(gpu, color, x, y, 64, h);
            font.printf(gpu, {{.x = x, .y = y}}, c_white, "%d,%d", x, y);
        }
    }
    constexpr Color spare = {{.r = 0x70, .g = 0x20, .b = 0x40}};
    rectangle(gpu, spare, 0, 240, c_width, 16);
    rectangle(gpu, spare, 0, 496, c_width, 16);
    gpu.enableScissor();
}
// --8<-- [end:paper]

// --8<-- [start:tiles]
// Draw all of VRAM at a quarter of its size. The GPU reads pictures in
// squares of at most 256 by 256, so this takes eight of them.
void drawVram(GPU& gpu, int16_t left, int16_t top) {
    gpu.sendPrimitive(Prim::FlushCache());
    for (unsigned i = 0; i < 8; i++) {
        unsigned column = i % 4, row = i / 4;
        int16_t x = left + column * 64, y = top + row * 64;
        int16_t right = x + 64, bottom = y + 64;
        Prim::TexturedQuad quad;
        quad.pointA = {{.x = x, .y = y}};
        quad.pointB = {{.x = right, .y = y}};
        quad.pointC = {{.x = x, .y = bottom}};
        quad.pointD = {{.x = right, .y = bottom}};
        quad.uvA = {.u = 0, .v = 0};
        quad.uvB = {.u = 255, .v = 0};
        quad.uvC = {.u = 0, .v = 255};
        quad.uvD = {.u = 255, .v = 255};
        quad.tpage.setPageX(column * 4)
            .setPageY(row)
            .set(Prim::TPageAttr::Tex16Bits);
        gpu.sendPrimitive(quad);
    }
}
// --8<-- [end:tiles]

void outline(GPU& gpu, Color color, int16_t x, int16_t y, int16_t w,
             int16_t h) {
    int16_t right = x + w - 1, bottom = y + h - 1;
    rectangle(gpu, color, x, y, w, 1);
    rectangle(gpu, color, x, bottom, w, 1);
    rectangle(gpu, color, x, y, 1, h);
    rectangle(gpu, color, right, y, 1, h);
}

#ifdef BOOK_CI
// --8<-- [start:readCell]
uint16_t readCell(GPU& gpu, uint32_t x, uint32_t y) {
    gpu.waitReady();
    GPU::sendRaw(0xc0000000);
    GPU::sendRaw(x | (y << 16));
    GPU::sendRaw(1 | (1 << 16));  // One cell wide, one high.
    while (!(psyqo::Hardware::GPU::Ctrl & uint32_t(0x08000000)));
    return psyqo::Hardware::GPU::Data;
}
// --8<-- [end:readCell]

unsigned s_right = 0;

void expect(const char* what, uint16_t cell, uint16_t wanted) {
    ramsyscall_printf("%s: %04x, expected %04x\n", what, cell, wanted);
    if (cell == wanted) s_right++;
}

// Draws with the drawing area psyqo has set, then reads VRAM back.
void check(GPU& gpu) {
    constexpr Color red = {{.r = 0xff, .g = 0, .b = 0}};
    constexpr Color green = {{.r = 0, .g = 0xff, .b = 0}};
    constexpr Color blue = {{.r = 0, .g = 0, .b = 0xff}};
    unsigned here = gpu.getParity() ? c_secondBuffer : 0;
    unsigned there = c_secondBuffer - here;
    ramsyscall_printf("buffer at y=%u\n", here);

    uint16_t old = readCell(gpu, 100, there + 100);
    rectangle(gpu, red, 100, 100, 8, 8);
    expect("this buffer", readCell(gpu, 100, here + 100), 0x001f);
    expect("other buffer", readCell(gpu, 100, there + 100), old);

    old = readCell(gpu, 320, here + 120);
    rectangle(gpu, green, 300, 120, 100, 8);
    expect("column 319", readCell(gpu, 319, here + 120), 0x03e0);
    expect("column 320", readCell(gpu, 320, here + 120), old);

    old = readCell(gpu, 100, here + 240);
    rectangle(gpu, blue, 100, 230, 8, 100);
    expect("row 239", readCell(gpu, 100, here + 239), 0x7c00);
    expect("row 240", readCell(gpu, 100, here + 240), old);

    gpu.sendPrimitive(Prim::MaskControl(Prim::MaskControl::ForceSet));
    rectangle(gpu, red, 100, 100, 8, 8);
    expect("mask set", readCell(gpu, 100, here + 100), 0x801f);
    gpu.sendPrimitive(Prim::MaskControl(Prim::MaskControl::Test::Yes));
    rectangle(gpu, blue, 100, 100, 8, 8);
    expect("mask tested", readCell(gpu, 100, here + 100), 0x801f);
    gpu.sendPrimitive(Prim::MaskControl());
    rectangle(gpu, blue, 100, 100, 8, 8);
    expect("mask ignored", readCell(gpu, 100, here + 100), 0x7c00);
}
#endif

}  // namespace

// --8<-- [start:prepare]
void VramMap::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}
// --8<-- [end:prepare]

void VramMap::createScene() {
    m_font.uploadSystemFont(gpu());
    drawPaper(gpu(), m_font);
    pushScene(&vramMapScene);
}

void VramMapScene::print(int16_t y, const char* text) {
    vramMap.m_font.print(gpu(), text, {{.x = 16, .y = y}}, c_white);
}

// --8<-- [start:single]
void VramMapScene::single() {
    show(0, 0);
    drawInto(gpu(), 0, 0);

    uint16_t begin = lineCount();
    rectangle(gpu(), c_night, 0, 0, c_width, c_height);
    drawCards(gpu(), 0, 200);
    waitDrawn();
    uint16_t end = lineCount();
    m_lines = uint16_t(end - begin);
    print(204, "One buffer");
    vramMap.m_font.printf(gpu(), {{.x = 16, .y = 220}}, c_white,
                          "drawn in the time of %u lines", m_lines);
}
// --8<-- [end:single]

// --8<-- [start:twoBuffers]
void VramMapScene::twoBuffers() {
    gpu().clear(c_night);
    drawCards(gpu(), 0, 200);
    print(204, "Two buffers");
}
// --8<-- [end:twoBuffers]

// --8<-- [start:late]
void VramMapScene::late() {
    gpu().clear(c_night);
    drawCards(gpu(), 0, 200);
    print(204, "Two buffers, exchanged too late");
    waitDrawn();
    // Pretend the frame took longer than one television picture.
    uint32_t picture = gpu().getLiveFrameCount();
    while (gpu().getLiveFrameCount() == picture);
    uint16_t begin = lineCount();
    while (uint16_t(lineCount() - begin) < 120);
}
// --8<-- [end:late]

// --8<-- [start:walk]
void VramMapScene::walk(unsigned step) {
    unsigned d = step * 4;
    if (d < 704) {
        show(d, 0);  // To the right, along the top,
    } else if (d < 976) {
        show(704, d - 704);  // down,
    } else if (d < 1680) {
        show(1680 - d, 272);  // back to the left,
    } else {
        show(0, 1952 - d);  // and up again.
    }
    twoBuffers();
}
// --8<-- [end:walk]

// --8<-- [start:map]
void VramMapScene::map() {
    gpu().clear(c_night);
    drawCards(gpu(), 144, 56);
    drawVram(gpu(), 32, 8);
    int16_t y = gpu().getParity() ? 8 + c_secondBuffer / 4 : 8;
    outline(gpu(), c_white, 32, y, c_width / 4, c_height / 4);
    print(204, "All of VRAM. The white frame is");
    print(220, "around the buffer you see.");
    // --8<-- [start:slow]
    // Slow motion: 15 television pictures for each of ours.
    while (gpu().getLiveFrameCount() - m_lastPicture < 15);
    m_lastPicture = gpu().getLiveFrameCount();
    // --8<-- [end:slow]
}
// --8<-- [end:map]

void VramMapScene::frame() {
#ifdef BOOK_CI
    static unsigned s_checked = 0;
    if (gpu().getFrameCount() >= 60 && s_checked < 2) {
        twoBuffers();
        check(gpu());
        if (++s_checked == 2) {
            ramsyscall_printf("cards drawn in %u lines\n", m_lines);
            if (s_right == 18) BOOK_CI_PASS("vrammap checks=%u", s_right);
        }
        return;
    }
#endif
    unsigned t = gpu().getFrameCount() % 1800;
    if (t < 300) {
        single();
    } else if (t < 600) {
        twoBuffers();
    } else if (t < 900) {
        late();
    } else if (t < 1388) {
        walk(t - 900);
    } else {
        map();
    }
    waitDrawn();
}

int main() { return vramMap.run(); }
