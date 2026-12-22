// Two rings of cards turn around a pane of glass. An ordering table sorts
// them by depth, and every few seconds the program stops using it, to show
// the difference. Chapter 5, "Primitives, ordering tables and DMA".

#include <EASTL/array.h>
#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/fragments.hh"
#include "psyqo/gpu.hh"
#include "psyqo/ordering-table.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/quads.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"

namespace {

// A full turn is 1024 steps, and 256 stands for 1. The compiler computes
// the table, so the console never sees a float.
constexpr unsigned c_turn = 1024;

consteval eastl::array<int16_t, c_turn> makeSines() {
    eastl::array<int16_t, c_turn> sines{};
    for (unsigned i = 0; i < c_turn; i++) {
        double x = (i < c_turn / 2 ? double(i) : double(i) - c_turn) *
                   6.283185307179586 / c_turn;
        double term = x, sum = x;
        for (int n = 1; n < 12; n++) {
            term *= -x * x / ((2 * n) * (2 * n + 1));
            sum += term;
        }
        sines[i] = int16_t(sum * 256 + (sum < 0 ? -0.5 : 0.5));
    }
    return sines;
}

constexpr auto c_sines = makeSines();

int sine(unsigned angle) { return c_sines[angle % c_turn]; }
int cosine(unsigned angle) { return sine(angle + c_turn / 4); }

constexpr unsigned c_outer = 12;
constexpr unsigned c_inner = 5;
constexpr unsigned c_cards = c_outer + c_inner;
constexpr unsigned c_buckets = 64;
constexpr unsigned c_glassBucket = c_buckets / 2;

constexpr psyqo::Color c_background = {{.r = 0x18, .g = 0x10, .b = 0x28}};
constexpr psyqo::Color c_edge = {{.r = 0x08, .g = 0x08, .b = 0x10}};
constexpr psyqo::Color c_white = {{.r = 0xff, .g = 0xff, .b = 0xff}};

constexpr psyqo::Color c_faces[] = {
    {{.r = 0xe0, .g = 0x40, .b = 0x38}},
    {{.r = 0xf0, .g = 0x98, .b = 0x28}},
    {{.r = 0xe8, .g = 0xd8, .b = 0x50}},
    {{.r = 0x48, .g = 0xb8, .b = 0x58}},
    {{.r = 0x40, .g = 0x70, .b = 0xe8}},
    {{.r = 0xa8, .g = 0x58, .b = 0xd0}},
};
constexpr unsigned c_faceCount = sizeof(c_faces) / sizeof(c_faces[0]);

// --8<-- [start:primitives]
// A card is two diamonds, a dark one and a smaller one on top of it.
struct Card {
    psyqo::Prim::Quad edge, face;
};

// The glass needs to say which of the four ways of mixing it wants.
struct Glass {
    psyqo::Prim::TPage mixing;
    psyqo::Prim::Rectangle pane;
};
// --8<-- [end:primitives]

struct Place {
    int x, y, size;
    unsigned bucket;
};

// Where a card is at a given time. Bucket 0 is the nearest.
Place placeOf(unsigned card, unsigned tick) {
    bool outer = card < c_outer;
    unsigned angle = outer ? card * c_turn / c_outer + tick * 2
                           : (card - c_outer) * c_turn / c_inner - tick * 3;
    int radius = outer ? 116 : 56;
    int height = outer ? 44 : 20;
    int depth = cosine(angle) * radius / 116;  // -256 near, 256 far
    return {
        .x = 160 + sine(angle) * radius / 256,
        .y = 128 - cosine(angle) * height / 256,
        .size = 32 - depth * 10 / 256,
        .bucket = unsigned(depth + 256) / 8,
    };
}

void setDiamond(psyqo::Prim::Quad& quad, const Place& at, int size) {
    quad.pointA = {{.x = int16_t(at.x), .y = int16_t(at.y - size)}};
    quad.pointB = {{.x = int16_t(at.x + size), .y = int16_t(at.y)}};
    quad.pointC = {{.x = int16_t(at.x - size), .y = int16_t(at.y)}};
    quad.pointD = {{.x = int16_t(at.x), .y = int16_t(at.y + size)}};
}

class Painter final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class PainterScene final : public psyqo::Scene {
    void frame() override;
    void check();

    // --8<-- [start:members]
    template <typename Prim>
    using Fragment = psyqo::Fragments::SimpleFragment<Prim>;

    // Two of everything: one set to fill while the GPU reads the other.
    psyqo::OrderingTable<c_buckets> m_tables[2];
    Fragment<psyqo::Prim::FastFill> m_clear[2];
    eastl::array<Fragment<Card>, c_cards> m_cards[2];
    Fragment<Glass> m_glass[2];
    // --8<-- [end:members]

    unsigned m_tick = 0;
    bool m_sorted = true;
};

Painter painter;
PainterScene painterScene;

}  // namespace

void Painter::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Painter::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&painterScene);
}

// --8<-- [start:frame]
void PainterScene::frame() {
    check();
    unsigned parity = gpu().getParity();
    auto& table = m_tables[parity];

    auto& clear = m_clear[parity];
    gpu().getNextClear(clear.primitive, c_background);
    gpu().chain(clear);

    for (unsigned i = 0; i < c_cards; i++) {
        Place place = placeOf(i, m_tick);
        auto& card = m_cards[parity][i];
        card.primitive.edge.setColor(c_edge);
        card.primitive.face.setColor(c_faces[i % c_faceCount]);
        setDiamond(card.primitive.edge, place, place.size);
        setDiamond(card.primitive.face, place, place.size - 4);
        table.insert(card, m_sorted ? place.bucket : 0);
    }
    // --8<-- [end:frame]

    // --8<-- [start:glass]
    auto& glass = m_glass[parity];
    glass.primitive.mixing.attr.set(
        psyqo::Prim::TPageAttr::HalfBackAndHalfFront);
    glass.primitive.pane.setColor({{.r = 0xa0, .g = 0xe0, .b = 0xf0}});
    glass.primitive.pane.setSemiTrans();
    glass.primitive.pane.position = {{.x = 112, .y = 60}};
    glass.primitive.pane.size = {{.w = 96, .h = 120}};
    table.insert(glass, m_sorted ? c_glassBucket : 0);
    // --8<-- [end:glass]

    // --8<-- [start:chain]
    gpu().chain(table);
    // --8<-- [end:chain]

    painter.m_font.chainprint(
        gpu(), m_sorted ? "Sorted by depth" : "All in bucket 0",
        {{.x = 16, .y = 24}}, c_white);

    m_tick++;
#ifndef BOOK_CI
    m_sorted = m_tick / (4 * gpu().getRefreshRate()) % 2 == 0;
#endif
}

#ifdef BOOK_CI

namespace {

volatile uint32_t& s_gp0 =
    *reinterpret_cast<volatile uint32_t*>(0xbf801810);
volatile uint32_t& s_gp1 =
    *reinterpret_cast<volatile uint32_t*>(0xbf801814);

uint32_t readPixel(int x, int y) {
    s_gp0 = 0xc0000000;
    s_gp0 = y << 16 | x;
    s_gp0 = 0x00010001;
    while ((s_gp1 & 0x08000000) == 0);
    return s_gp0 & 0x7fff;
}

uint32_t pixelOf(psyqo::Color c) {
    return c.r >> 3 | c.g >> 3 << 5 | c.b >> 3 << 10;
}

int distance(int a, int b) { return a < b ? b - a : a - b; }

}  // namespace

// Reads back the picture of the previous tick. At every point where cards
// overlap, works out which one is nearest and looks at which one won.
void PainterScene::check() {
    static bool s_reported = false;
    if (s_reported || m_tick < 40) return;
    unsigned tick = m_tick - 1;

    // The chain of the previous frame is drawing. Wait until it's done.
    gpu().waitChainIdle();
    while ((s_gp1 & 0x14000000) != 0x14000000);
    int top = gpu().getParity() == 1 ? 256 : 0;

    unsigned overlaps = 0, nearestWins = 0, behindGlass = 0, tinted = 0;
    for (int y = 44; y < 220; y += 5) {
        for (int x = 8; x < 312; x += 5) {
            unsigned covering = 0, nearest = c_buckets, color = 0;
            bool clean = true;
            for (unsigned i = 0; i < c_cards; i++) {
                Place place = placeOf(i, tick);
                int away = distance(x, place.x) + distance(y, place.y);
                if (away > place.size + 1) continue;
                // Skip points on an edge, and cards that share a bucket.
                if (away > place.size - 6) clean = false;
                if (place.bucket == nearest) clean = false;
                covering++;
                if (place.bucket < nearest) {
                    nearest = place.bucket;
                    color = pixelOf(c_faces[i % c_faceCount]);
                }
            }
            if (!clean || covering == 0) continue;
            bool inGlass = x >= 112 && x < 208 && y >= 60 && y < 180;
            bool plain = readPixel(x, top + y) == color;
            if (inGlass && nearest >= c_glassBucket) {
                behindGlass++;
                if (!plain) tinted++;
            } else if (covering > 1) {
                overlaps++;
                if (plain) nearestWins++;
            }
        }
    }
    ramsyscall_printf(
        "%s: nearest wins %u of %u overlaps, glass tints %u of %u\n",
        m_sorted ? "sorted" : "unsorted", nearestWins, overlaps, tinted,
        behindGlass);

    static bool s_sortedRight = false;
    if (m_sorted) {
        s_sortedRight = overlaps > 10 && nearestWins == overlaps &&
                        behindGlass > 10 && tinted == behindGlass;
        m_sorted = false;
        m_tick = 0;
        return;
    }
    s_reported = true;
    // Without sorting, the same picture has to come out wrong.
    if (s_sortedRight && nearestWins < overlaps && tinted < behindGlass) {
        BOOK_CI_PASS("painter sorted=right unsorted=wrong");
    }
}

#else

void PainterScene::check() {}

#endif

int main() { return painter.run(); }
