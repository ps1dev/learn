// Draws one of each kind of shape, then sorts three rectangles with an
// ordering table built by hand. Chapter 5, "Primitives, ordering tables and
// DMA".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitives/lines.hh"
#include "psyqo/primitives/quads.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/primitives/triangles.hh"
#include "psyqo/scene.hh"

namespace {

// --8<-- [start:registers]
using Register = volatile uint32_t;

Register& s_gp0 = *reinterpret_cast<Register*>(0xbf801810);
Register& s_gp1 = *reinterpret_cast<Register*>(0xbf801814);
// --8<-- [end:registers]

// --8<-- [start:dma-registers]
struct DmaChannel {
    Register address, count, control;
};

DmaChannel& s_dma2 = *reinterpret_cast<DmaChannel*>(0xbf8010a0);
DmaChannel& s_dma6 = *reinterpret_cast<DmaChannel*>(0xbf8010e0);
// --8<-- [end:dma-registers]

Register& s_dmaInterrupts = *reinterpret_cast<Register*>(0xbf8010f4);

// --8<-- [start:by-hand]
void triangleByHand() {
    while ((s_gp1 & 0x04000000) == 0);  // Busy? Wait.
    s_gp0 = 0x202090ff;                 // Flat triangle, orange.
    s_gp0 = 0x00280026;                 // x = 38, y = 40
    s_gp0 = 0x0058000c;                 // x = 12, y = 88
    s_gp0 = 0x00580040;                 // x = 64, y = 88
}
// --8<-- [end:by-hand]

// --8<-- [start:with-psyqo]
constexpr psyqo::Color c_orange = {{.r = 0xff, .g = 0x90, .b = 0x20}};

psyqo::Prim::Triangle makeTriangle() {
    psyqo::Prim::Triangle triangle(c_orange);
    triangle.pointA = {{.x = 38, .y = 40}};
    triangle.pointB = {{.x = 12, .y = 88}};
    triangle.pointC = {{.x = 64, .y = 88}};
    return triangle;
}
// --8<-- [end:with-psyqo]

// --8<-- [start:table]
constexpr unsigned c_buckets = 4;
constexpr uint32_t c_end = 0x00ffffff;

uint32_t s_table[c_buckets];

struct Packet {
    uint32_t link;
    psyqo::Prim::Rectangle shape;
};
// --8<-- [end:table]

// --8<-- [start:clear]
// The DMA wants addresses without the 0x80 at the front.
uint32_t dmaAddress(const void* pointer) {
    return reinterpret_cast<uint32_t>(pointer) & 0x00ffffff;
}

void clearTable() {
    s_dma6.address = dmaAddress(&s_table[c_buckets - 1]);
    s_dma6.count = c_buckets;
    s_dma6.control = 0x11000002;
    while (s_dma6.control & 0x01000000);
    psyqo::Kernel::dmaAcquireBarrier();
}
// --8<-- [end:clear]

// --8<-- [start:insert]
void insert(Packet& packet, unsigned bucket) {
    constexpr uint32_t words = sizeof(packet.shape) / 4;
    packet.link = (words << 24) | s_table[bucket];
    s_table[bucket] = dmaAddress(&packet);
}
// --8<-- [end:insert]

// --8<-- [start:send]
void sendTable() {
    psyqo::Kernel::dmaReleaseBarrier();
    while ((s_gp1 & 0x10000000) == 0);
    s_gp1 = 0x04000002;  // Let the GPU ask the DMA for words.
    s_dma2.address = dmaAddress(&s_table[c_buckets - 1]);
    s_dma2.count = 0;
    s_dma2.control = 0x01000401;
    while (s_dma2.control & 0x01000000);
}
// --8<-- [end:send]

constexpr unsigned c_shapes = 3;

struct Shape {
    const char* name;
    psyqo::Color color;
    psyqo::Vertex position;
};

const Shape c_shape[c_shapes] = {
    {"red", {{.r = 0xe0, .g = 0x40, .b = 0x38}}, {{.x = 16, .y = 128}}},
    {"green", {{.r = 0x48, .g = 0xb8, .b = 0x58}}, {{.x = 40, .y = 146}}},
    {"blue", {{.r = 0x40, .g = 0x70, .b = 0xe8}}, {{.x = 64, .y = 164}}},
};

// The bucket of each shape, and the shape that ends up in front.
struct Turn {
    unsigned bucket[c_shapes];
    unsigned front;
};

const Turn c_turns[] = {
    {{3, 1, 1}, 1},
    {{2, 3, 0}, 2},
    {{0, 2, 3}, 0},
};
constexpr unsigned c_turnCount = sizeof(c_turns) / sizeof(c_turns[0]);

Packet s_packets[c_shapes];

class Packets final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class PacketsScene final : public psyqo::Scene {
    void frame() override;
    void drawShapes();
    void drawTable(const Turn& turn);
    void printTable();
};

Packets packets;
PacketsScene packetsScene;

constexpr psyqo::Color c_white = {{.r = 0xff, .g = 0xff, .b = 0xff}};

}  // namespace

void Packets::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Packets::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&packetsScene);
}

void PacketsScene::drawShapes() {
    // By hand on even frames, with psyqo on odd ones. If the two were not
    // the same, the triangle would flicker.
    if (gpu().getFrameCount() & 1) {
        gpu().sendPrimitive(makeTriangle());
    } else {
        triangleByHand();
    }

    constexpr psyqo::Color red = {{.r = 0xff, .g = 0x20, .b = 0x20}};
    constexpr psyqo::Color green = {{.r = 0x20, .g = 0xff, .b = 0x20}};
    constexpr psyqo::Color blue = {{.r = 0x20, .g = 0x40, .b = 0xff}};

    // --8<-- [start:gouraud]
    psyqo::Prim::GouraudTriangle shaded;
    shaded.setColorA(red).setColorB(green).setColorC(blue);
    shaded.pointA = {{.x = 100, .y = 40}};
    shaded.pointB = {{.x = 74, .y = 88}};
    shaded.pointC = {{.x = 126, .y = 88}};
    gpu().sendPrimitive(shaded);
    // --8<-- [end:gouraud]

    psyqo::Prim::Quad quad(c_shape[1].color);
    quad.pointA = {{.x = 146, .y = 40}};
    quad.pointB = {{.x = 188, .y = 48}};
    quad.pointC = {{.x = 136, .y = 80}};
    quad.pointD = {{.x = 180, .y = 88}};
    gpu().sendPrimitive(quad);

    psyqo::Prim::PolyLine<4> line(c_white);
    line.points[0] = {{.x = 200, .y = 88}};
    line.points[1] = {{.x = 212, .y = 40}};
    line.points[2] = {{.x = 224, .y = 88}};
    line.points[3] = {{.x = 236, .y = 40}};
    line.points[4] = {{.x = 248, .y = 88}};
    gpu().sendPrimitive(line);

    psyqo::Prim::Rectangle rectangle(c_shape[2].color);
    rectangle.position = {{.x = 264, .y = 40}};
    rectangle.size = {{.w = 40, .h = 48}};
    gpu().sendPrimitive(rectangle);
}

void PacketsScene::drawTable(const Turn& turn) {
    // psyqo listens to the interrupts of these two channels. Turn them off
    // while we use the channels ourselves.
    psyqo::Kernel::fastEnterCriticalSection();
    uint32_t interrupts = s_dmaInterrupts & 0x00ff7fff;
    s_dmaInterrupts = interrupts & ~0x00440000;

    // --8<-- [start:build]
    clearTable();
    for (unsigned i = 0; i < c_shapes; i++) {
        auto& packet = s_packets[i];
        packet.shape.setColor(c_shape[i].color);
        packet.shape.position = c_shape[i].position;
        packet.shape.size = {{.w = 80, .h = 56}};
        insert(packet, turn.bucket[i]);
    }
    sendTable();
    // --8<-- [end:build]

    s_dmaInterrupts = interrupts;
    s_gp1 = 0x04000001;  // What psyqo expects between transfers.
    psyqo::Kernel::fastLeaveCriticalSection();
}

// Follows the links the way the DMA does.
void PacketsScene::printTable() {
    auto& font = packets.m_font;
    int16_t y = 112;
    uint32_t address = dmaAddress(&s_table[c_buckets - 1]);
    while (address != c_end) {
        auto node = reinterpret_cast<const uint32_t*>(0x80000000 | address);
        const char* name = "";
        for (unsigned i = 0; i < c_shapes; i++) {
            if (node == &s_packets[i].link) name = c_shape[i].name;
        }
        if (node >= s_table && node < s_table + c_buckets) {
            font.printf(gpu(), {{.x = 168, .y = y}}, c_white, "bucket %u",
                        unsigned(node - s_table));
        } else {
            font.printf(gpu(), {{.x = 184, .y = y}}, c_white, "%s", name);
        }
        font.printf(gpu(), {{.x = 240, .y = y}}, c_white, "%08x", *node);
        address = *node & 0x00ffffff;
        y += 16;
    }
}

void PacketsScene::frame() {
    unsigned seconds = gpu().getFrameCount() / gpu().getRefreshRate();
    const Turn& turn = c_turns[seconds / 3 % c_turnCount];
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    drawShapes();
    drawTable(turn);
    printTable();

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || gpu().getFrameCount() < 30) return;
    s_reported = true;

    auto readPixel = [this](int x, int y) {
        while ((s_gp1 & 0x14000000) != 0x14000000);
        if (gpu().getParity() == 1) y += 256;
        s_gp0 = 0xc0000000;
        s_gp0 = y << 16 | x;
        s_gp0 = 0x00010001;
        while ((s_gp1 & 0x08000000) == 0);
        return s_gp0 & 0x7fff;
    };
    auto pixelOf = [](psyqo::Color c) {
        return uint32_t(c.r >> 3 | c.g >> 3 << 5 | c.b >> 3 << 10);
    };

    // The same four words, and an orange pixel, both ways.
    unsigned same = 0;
    psyqo::Prim::Triangle made = makeTriangle();
    auto words = reinterpret_cast<const uint32_t*>(&made);
    const uint32_t byHand[4] = {0x202090ff, 0x00280026, 0x0058000c,
                                0x00580040};
    for (unsigned i = 0; i < 4; i++) {
        if (words[i] == byHand[i]) same++;
    }
    gpu().clear();
    triangleByHand();
    if (readPixel(38, 70) == pixelOf(c_orange)) same++;
    gpu().clear();
    gpu().sendPrimitive(made);
    if (readPixel(38, 70) == pixelOf(c_orange)) same++;

    // An empty table: every bucket holds the address of the one below.
    psyqo::Kernel::fastEnterCriticalSection();
    uint32_t interrupts = s_dmaInterrupts & 0x00ff7fff;
    s_dmaInterrupts = interrupts & ~0x00440000;
    for (auto& bucket : s_table) bucket = 0;
    clearTable();
    s_dmaInterrupts = interrupts;
    psyqo::Kernel::fastLeaveCriticalSection();
    unsigned linked = 0;
    for (unsigned i = 0; i < c_buckets; i++) {
        uint32_t below = i == 0 ? c_end : dmaAddress(&s_table[i - 1]);
        if (s_table[i] == below) linked++;
        ramsyscall_printf("empty table[%u] %08x: %08x\n", i,
                          dmaAddress(&s_table[i]), s_table[i]);
    }

    // All three rectangles cover (80, 175). The front one has to win.
    unsigned sorted = 0;
    for (const auto& test : c_turns) {
        gpu().clear();
        drawTable(test);
        uint32_t pixel = readPixel(80, 175);
        if (pixel == pixelOf(c_shape[test.front].color)) sorted++;
        for (unsigned i = 0; i < c_buckets; i++) {
            ramsyscall_printf("table[%u] %08x: %08x\n", i,
                              dmaAddress(&s_table[i]), s_table[i]);
        }
        for (unsigned i = 0; i < c_shapes; i++) {
            ramsyscall_printf("%s %08x: %08x\n", c_shape[i].name,
                              dmaAddress(&s_packets[i]), s_packets[i].link);
        }
        ramsyscall_printf("pixel %04x, in front: %s\n", pixel,
                          c_shape[test.front].name);
    }
    if (same == 6 && linked == c_buckets && sorted == c_turnCount) {
        BOOK_CI_PASS("packets same=%u linked=%u sorted=%u", same, linked,
                     sorted);
    }
#endif
}

int main() { return packets.run(); }
