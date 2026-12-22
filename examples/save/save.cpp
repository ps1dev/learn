// Saves and loads a small game state on a memory card, with an icon the
// BIOS shell shows. It keeps two copies with a counter, and refuses an
// unformatted card unless you confirm. Chapter 12, "Memory cards".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/advancedpad.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/memory-card-filesystem.hh"
#include "psyqo/memory-card.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"

namespace {

using MC = psyqo::MemoryCard;
using FS = psyqo::MemoryCardFileSystem;

// --8<-- [start:state]
// What one save holds. The first and last words let us tell a good save
// from a half-written or foreign one, without trusting the card's own
// checksum.
struct State {
    uint32_t magic;    // 'L','E','A','R' : this is one of ours.
    uint32_t counter;  // Higher means newer. The load picks the higher.
    int32_t x, y;      // Where the dot was.
    uint32_t steps;    // How far it has traveled.
    uint32_t check;    // Sum of the words above. Zero if never saved.
};

constexpr uint32_t c_magic = 0x5241454c;  // "LEAR", little-endian.

uint32_t checksumOf(const State& s) {
    const uint32_t* w = reinterpret_cast<const uint32_t*>(&s);
    uint32_t sum = 0;
    for (unsigned i = 0; i < sizeof(State) / 4 - 1; i++) sum += w[i];
    return sum;
}

bool isValid(const State& s) {
    return s.magic == c_magic && s.check == checksumOf(s);
}
// --8<-- [end:state]

// Two files, same game, telling the region (America) and a made-up product
// code. The last character is the copy number.
const char* const c_names[2] = {"BASLUS-99999LEARN0", "BASLUS-99999LEARN1"};
const char* const c_title = "LEARN THE PLAYSTATION";

// --8<-- [start:icon]
// A 16x16 icon: a yellow dot on blue. The palette is 16 BGR555 colors. The
// bitmap is 4 bits per pixel, two pixels per byte, low nibble first.
void buildIcon(FS::Icon& icon) {
    __builtin_memset(&icon, 0, sizeof(icon));
    icon.frameCount = 1;
    icon.clut[0] = 0x4000;  // dark blue
    icon.clut[1] = 0x03ff;  // yellow
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x += 2) {
            auto on = [](int px, int py) {
                int dx = px - 8, dy = py - 8;
                return dx * dx + dy * dy < 20;
            };
            uint8_t lo = on(x, y) ? 1 : 0;
            uint8_t hi = on(x + 1, y) ? 1 : 0;
            icon.pixels[0][y * 8 + (x >> 1)] = lo | (hi << 4);
        }
    }
}
// --8<-- [end:icon]

// --8<-- [start:load]
// Reads both copies, keeps the valid one with the higher counter. Returns
// false if neither is a good save of ours.
bool load(FS& fs, psyqo::GPU& gpu, MC::Port port, State& out) {
    bool found = false;
    uint32_t best = 0;
    for (unsigned copy = 0; copy < 2; copy++) {
        State s;
        uint32_t len = 0;
        auto error = fs.readFileBlocking(gpu, port, c_names[copy], &s,
                                         sizeof(s), &len);
        if (error != MC::Error::OK || len < sizeof(s)) continue;
        if (!isValid(s)) continue;
        if (!found || s.counter > best) {
            out = s;
            best = s.counter;
            found = true;
        }
    }
    return found;
}
// --8<-- [end:load]

// --8<-- [start:save]
// The counter of one copy, or 0 if it holds no good save. A read that fails
// for another reason, such as a pulled card, is an error: the copy we could
// not read may be the newest one.
MC::Error readCounter(FS& fs, psyqo::GPU& gpu, MC::Port port, unsigned copy,
                      uint32_t& counter) {
    State s;
    uint32_t len = 0;
    counter = 0;
    auto error =
        fs.readFileBlocking(gpu, port, c_names[copy], &s, sizeof(s), &len);
    if (error == MC::Error::FileNotFound || error == MC::Error::BadData) {
        return MC::Error::OK;
    }
    if (error == MC::Error::OK && len >= sizeof(s) && isValid(s)) {
        counter = s.counter;
    }
    return error;
}

// Writes the new state over the older copy, with the higher counter.
MC::Error save(FS& fs, psyqo::GPU& gpu, MC::Port port, State state) {
    uint32_t counters[2];
    for (unsigned copy = 0; copy < 2; copy++) {
        auto error = readCounter(fs, gpu, port, copy, counters[copy]);
        if (error != MC::Error::OK) return error;
    }

    unsigned newest = counters[0] >= counters[1] ? 0 : 1;
    state.magic = c_magic;
    state.counter = counters[newest] + 1;
    state.check = checksumOf(state);

    FS::Icon icon;
    buildIcon(icon);
    return fs.writeFileBlocking(gpu, port, c_names[1 - newest], c_title,
                                icon, &state, sizeof(state));
}
// --8<-- [end:save]

class Save final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::AdvancedPad m_pad;
    MC m_card;
    FS m_fs{m_card};
};

class SaveScene final : public psyqo::Scene {
    void frame() override;
    void useCard(bool confirmed);

  public:
    State m_state = {};
    unsigned m_saveIn = 0;       // Frames until the card is used.
    bool m_askedFormat = false;  // The player has seen the question.
    const char* m_message = "Arrows move. X saves, Triangle loads.";
};

Save app;
SaveScene scene;

}  // namespace

void Save::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_card.prepare();
}

void Save::createScene() {
    m_font.uploadSystemFont(gpu());
    m_pad.initialize();
    pushScene(&scene);
}

void SaveScene::useCard(bool confirmed) {
    auto port = MC::Port::Port0;
    bool asked = m_askedFormat;
    m_askedFormat = false;

    auto error = app.m_card.probeBlocking(port);
    if (error == MC::Error::OK) {
        error = app.m_fs.getCardStateBlocking(app.gpu(), port);
    }
    if (error == MC::Error::NotFormatted) {
        if (!asked || !confirmed) {
            m_message = "Not formatted. Start + X to format.";
            m_askedFormat = true;
            return;
        }
        error = app.m_fs.formatBlocking(app.gpu(), port);
        m_message = "Formatted. Press X again to save.";
    } else if (error == MC::Error::OK) {
        error = save(app.m_fs, app.gpu(), port, m_state);
        m_message = "Saved.";
    }
    if (error != MC::Error::OK) m_message = MC::errorMessage(error);
}

void SaveScene::frame() {
    auto port = MC::Port::Port0;
    auto& pad = app.m_pad;
    using Button = psyqo::AdvancedPad::Button;
    auto held = [&](Button b) {
        return pad.isButtonPressed(psyqo::AdvancedPad::Pad::Pad1a, b);
    };

    if (held(Button::Up)) m_state.y -= 1, m_state.steps++;
    if (held(Button::Down)) m_state.y += 1, m_state.steps++;
    if (held(Button::Left)) m_state.x -= 1, m_state.steps++;
    if (held(Button::Right)) m_state.x += 1, m_state.steps++;

    static bool s_prevCross = false, s_prevTri = false;
    bool cross = held(Button::Cross), tri = held(Button::Triangle);
    // Saving stops this loop for seconds, so the warning goes on screen
    // first, and the card is used two frames later.
    if (m_saveIn && --m_saveIn == 0) {
        useCard(held(Button::Start));
    } else if (cross && !s_prevCross && !m_saveIn) {
        m_message = "Using the card. Do not remove it.";
        m_saveIn = 2;
    }
    if (tri && !s_prevTri) {
        if (load(app.m_fs, app.gpu(), port, m_state)) {
            m_message = "Loaded.";
        } else {
            m_message = "No save found.";
        }
    }
    s_prevCross = cross;
    s_prevTri = tri;

    auto& gpu = app.gpu();
    gpu.clear({{.r = 0x08, .g = 0x10, .b = 0x30}});
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = app.m_font;
    font.print(gpu, "Memory card save", {{.x = 16, .y = 16}}, white);
    font.printf(gpu, {{.x = 16, .y = 40}}, white, "x=%d y=%d steps=%u",
                m_state.x, m_state.y, m_state.steps);
    font.print(gpu, m_message, {{.x = 16, .y = 210}}, white);

    psyqo::Prim::Rectangle dot(psyqo::Color{{.r = 0xff, .g = 0xe0}});
    dot.position = {
        {.x = int16_t(160 + m_state.x), .y = int16_t(120 + m_state.y)}};
    dot.size = {{.x = 6, .y = 6}};
    gpu.sendPrimitive(dot);

#ifdef BOOK_CI
    static int s_phase = 0;
    static uint32_t s_at = 0;
    if (gpu.getFrameCount() < s_at) return;
    s_at = gpu.getFrameCount() + 2;
    switch (s_phase++) {
        case 0:
            if (app.m_card.probeBlocking(port) != MC::Error::OK) {
                ramsyscall_printf("no card\n");
                pcsx_exit(1);
            }
            // The test owns this card, so it may format it.
            app.m_fs.formatBlocking(app.gpu(), port);
            ramsyscall_printf("formatted\n");
            break;
        case 1: {
            // Save twice, each in its own copy, with rising counters.
            m_state = State{0, 0, 10, -5, 42, 0};
            save(app.m_fs, app.gpu(), port, m_state);
            m_state = State{0, 0, 11, -6, 43, 0};
            save(app.m_fs, app.gpu(), port, m_state);
            State got;
            bool ok = load(app.m_fs, app.gpu(), port, got);
            ramsyscall_printf("after two saves: ok=%u counter=%u x=%d\n",
                              ok, got.counter, got.x);
            if (!ok || got.counter != 2 || got.x != 11) pcsx_exit(1);
            break;
        }
        case 2: {
            // Corrupt the newest copy (c_names[0], counter 2): write a save
            // of ours straight over it with a wrong checksum, and even a
            // higher counter. The loader must still reject it and fall back
            // to the older good copy (counter 1, x = 10).
            State bad = State{c_magic, 99, 777, 0, 0, 0};
            bad.check = checksumOf(bad) ^ 0xdeadbeef;
            app.m_fs.writeFileBlocking(app.gpu(), port, c_names[0], c_title,
                                       FS::Icon{}, &bad, sizeof(bad));
            State got;
            bool ok = load(app.m_fs, app.gpu(), port, got);
            ramsyscall_printf(
                "after corrupting a copy: ok=%u counter=%u x=%d\n", ok,
                got.counter, got.x);
            if (ok && got.counter == 1 && got.x == 10) {
                BOOK_CI_PASS("save fallback counter=%u x=%d", got.counter,
                             got.x);
            } else {
                pcsx_exit(1);
            }
            break;
        }
    }
#endif
}

int main() { return app.run(); }
