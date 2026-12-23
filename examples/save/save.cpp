// Saves and loads a small game state on a memory card, with an icon the
// BIOS shell shows. It keeps two copies with a counter, and refuses an
// unformatted card unless you confirm. Chapter 12, "Memory cards".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/advancedpad.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/memory-card-filesystem.hh"
#include "psyqo/memory-card.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"
#include "psyqo/sio0-bus.hh"

namespace {

using MC = psyqo::MemoryCard;
using FS = psyqo::MemoryCardFileSystem;

// --8<-- [start:state]
struct Spot {
    int16_t x, y;
};

// What one save holds. It is 280 bytes long, so it takes three frames.
struct State {
    uint32_t magic;    // 'L','E','A','R' : this is one of ours.
    uint32_t counter;  // Higher means newer.
    int32_t x, y;      // Where the dot is.
    uint32_t steps;    // How far it has traveled.
    Spot trail[64];    // Where it has been, one spot every 4 steps.
    uint32_t check;    // Computed from all the words above.
};
// --8<-- [end:state]

// --8<-- [start:valid]
constexpr uint32_t c_magic = 0x5241454c;  // "LEAR", little-endian.

uint32_t checksumOf(const State& s) {
    const uint32_t* w = reinterpret_cast<const uint32_t*>(&s);
    uint32_t sum = 0;
    for (unsigned i = 0; i < sizeof(State) / 4 - 1; i++) {
        sum = sum * 31 + w[i];
    }
    return sum;
}

bool isValid(const State& s) {
    return s.magic == c_magic && s.check == checksumOf(s);
}
// --8<-- [end:valid]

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

// --8<-- [start:read]
// Reads one copy, and tells whether it holds a good save of ours. A file
// that isn't there is a normal answer. A read that fails is an error.
MC::Error readCopy(FS& fs, psyqo::GPU& gpu, MC::Port port, unsigned copy,
                   State& state, bool& good) {
    uint32_t len = 0;
    good = false;
    auto error = fs.readFileBlocking(gpu, port, c_names[copy], &state,
                                     sizeof(state), &len);
    if (error == MC::Error::FileNotFound) return MC::Error::OK;
    if (error == MC::Error::BadData) return MC::Error::OK;  // Broken links.
    if (error != MC::Error::OK) return error;
    good = len >= sizeof(state) && isValid(state);
    return MC::Error::OK;
}
// --8<-- [end:read]

// --8<-- [start:load]
// Finds the newest good save, and which of the two copies it is. When it
// returns an error, it leaves both arguments alone.
MC::Error load(FS& fs, psyqo::GPU& gpu, MC::Port port, State& newest,
               unsigned& copy) {
    State states[2];
    bool good[2];
    for (unsigned i = 0; i < 2; i++) {
        auto error = readCopy(fs, gpu, port, i, states[i], good[i]);
        if (error != MC::Error::OK) return error;
    }
    if (!good[0] && !good[1]) return MC::Error::FileNotFound;

    bool second =
        good[1] && (!good[0] || states[1].counter > states[0].counter);
    copy = second ? 1 : 0;
    newest = states[copy];
    return MC::Error::OK;
}
// --8<-- [end:load]

// --8<-- [start:save]
// Writes the state over the older copy, with a counter one higher.
MC::Error save(FS& fs, psyqo::GPU& gpu, MC::Port port, State state) {
    State newest;
    newest.counter = 0;
    unsigned copy = 1;  // With no save yet, start with the other one, 0.
    auto error = load(fs, gpu, port, newest, copy);
    if (error != MC::Error::OK && error != MC::Error::FileNotFound) {
        return error;
    }

    state.magic = c_magic;
    state.counter = newest.counter + 1;
    state.check = checksumOf(state);

    FS::Icon icon;
    buildIcon(icon);
    return fs.writeFileBlocking(gpu, port, c_names[1 - copy], c_title, icon,
                                &state, sizeof(state));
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
    void move(int dx, int dy);
    void saveToCard();
    void loadFromCard();
    void draw();
    void test();

    enum class Job { None, Save, Load };

    State m_state = {};
    Job m_job = Job::None;       // What to do with the card...
    unsigned m_jobIn = 0;        // ...and in how many frames.
    bool m_confirmed = false;    // Start was held with Cross.
    bool m_askedFormat = false;  // The player has seen the question.
    bool m_prevCross = false, m_prevTriangle = false;
    const char* m_message = "Arrows move. X saves, Triangle loads.";
    const char* m_more = "";
};

constexpr auto c_port = MC::Port::Port0;
constexpr unsigned c_spots = sizeof(State::trail) / sizeof(Spot);

Save app;
SaveScene scene;

int clamp(int value, int low, int high) {
    return value < low ? low : value > high ? high : value;
}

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

void SaveScene::move(int dx, int dy) {
    if (!dx && !dy) return;
    if (m_state.steps % 4 == 0) {
        m_state.trail[(m_state.steps / 4) % c_spots] = {
            .x = int16_t(m_state.x), .y = int16_t(m_state.y)};
    }
    m_state.x = clamp(m_state.x + dx, -150, 150);
    m_state.y = clamp(m_state.y + dy, -50, 70);
    m_state.steps++;
}

// --8<-- [start:ask]
void SaveScene::saveToCard() {
    bool mayFormat = m_askedFormat && m_confirmed;
    m_askedFormat = false;

    auto error = app.m_card.probeBlocking(c_port);
    if (error == MC::Error::OK) {
        error = app.m_fs.getCardStateBlocking(app.gpu(), c_port);
    }
    if (error == MC::Error::OK) {
        error = save(app.m_fs, app.gpu(), c_port, m_state);
        m_message = "Saved.";
    } else if (error == MC::Error::NotFormatted && mayFormat) {
        error = app.m_fs.formatBlocking(app.gpu(), c_port);
        m_message = "Formatted. Press X again to save.";
    } else if (error == MC::Error::NotFormatted) {
        m_message = "This card is not formatted.";
        m_more = "Start + X erases it and formats it.";
        m_askedFormat = true;
        return;
    }
    if (error != MC::Error::OK) m_message = MC::errorMessage(error);
}
// --8<-- [end:ask]

void SaveScene::loadFromCard() {
    unsigned copy;
    auto error = load(app.m_fs, app.gpu(), c_port, m_state, copy);
    if (error == MC::Error::OK) {
        m_message = "Loaded.";
    } else if (error == MC::Error::FileNotFound) {
        m_message = "No save found.";
    } else {
        m_message = MC::errorMessage(error);
    }
}

void SaveScene::frame() {
    using Button = psyqo::AdvancedPad::Button;
    auto held = [](Button b) {
        return app.m_pad.isButtonPressed(psyqo::AdvancedPad::Pad::Pad1a, b);
    };
    bool cross = held(Button::Cross), triangle = held(Button::Triangle);
    bool crossNow = cross && !m_prevCross;
    bool triangleNow = triangle && !m_prevTriangle;
    m_prevCross = cross;
    m_prevTriangle = triangle;

    // Using the card stops this loop for seconds, so the warning goes on
    // screen first, and the work starts two frames later.
    if (m_job != Job::None) {
        if (--m_jobIn == 0) {
            m_more = "";
            m_job == Job::Save ? saveToCard() : loadFromCard();
            m_job = Job::None;
        }
    } else if (crossNow || triangleNow) {
        m_job = crossNow ? Job::Save : Job::Load;
        m_jobIn = 2;
        m_confirmed = held(Button::Start);
        m_message = "Using the card in slot 1.";
        m_more = "Do not remove it.";
    } else {
        move(held(Button::Right) - held(Button::Left),
             held(Button::Down) - held(Button::Up));
    }
    draw();
    test();
}

void SaveScene::draw() {
    auto& gpu = app.gpu();
    gpu.clear({{.r = 0x08, .g = 0x10, .b = 0x30}});
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = app.m_font;
    font.print(gpu, "Memory card save", {{.x = 16, .y = 16}}, white);
    font.printf(gpu, {{.x = 16, .y = 32}}, white, "x=%d y=%d steps=%u",
                m_state.x, m_state.y, m_state.steps);
    font.print(gpu, m_message, {{.x = 16, .y = 204}}, white);
    font.print(gpu, m_more, {{.x = 16, .y = 220}}, white);

    auto square = [&](int x, int y, int16_t size, psyqo::Color color) {
        psyqo::Prim::Rectangle r(color);
        r.position = {{.x = int16_t(160 + x - size / 2),
                       .y = int16_t(120 + y - size / 2)}};
        r.size = {{.x = size, .y = size}};
        gpu.sendPrimitive(r);
    };
    unsigned spots = (m_state.steps + 3) / 4;
    if (spots > c_spots) spots = c_spots;
    for (unsigned i = 0; i < spots; i++) {
        auto& spot = m_state.trail[i];
        square(spot.x, spot.y, 2, {{.r = 0x90, .g = 0x80, .b = 0x40}});
    }
    square(m_state.x, m_state.y, 6, {{.r = 0xff, .g = 0xe0}});
}

#ifdef BOOK_CI
namespace {

// These call the Lua functions of the same number in ci.lua, which hold
// buttons down on the emulated pad, and pull the emulated card.
enum Lua : uint8_t {
    RELEASE = 1,
    CROSS,
    START_CROSS,
    TRIANGLE,
    RIGHT,
    DOWN,
    LEFT,
    PULL,
    INSERT,
};

void check(bool ok, const char* what) {
    ramsyscall_printf("%s: %s\n", ok ? "ok" : "WRONG", what);
    if (ok) return;
    pcsx_exit(1);
    while (true) {
    }
}

bool same(const char* a, const char* b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

// Pulls the card out, either between two frames or in the middle of one.
void pull(bool midFrame) {
    if (psyqo::SIO0Bus::canPoll() != midFrame) {
        pcsx_execSlot(PULL);
    } else {
        psyqo::Kernel::queueCallback([midFrame]() { pull(midFrame); });
    }
}

void pullIn(uint32_t microseconds, bool midFrame) {
    app.gpu().armTimer(app.gpu().now() + microseconds,
                       [midFrame](uint32_t) { pull(midFrame); });
}

// The card's first frame, all zeros: no longer a formatted card.
bool isBlank() {
    uint8_t frame[MC::c_sectorSize];
    app.m_card.readSectorBlocking(c_port, 0, frame);
    return frame[0] == 0 && frame[1] == 0;
}

// The frame number of the middle one of the three frames of a copy.
uint16_t middleFrameOf(unsigned copy) {
    FS::FileEntry files[15];
    uint32_t count = 0;
    app.m_fs.listFilesBlocking(app.gpu(), c_port, files, 15, &count);
    for (unsigned i = 0; i < count; i++) {
        if (!same(files[i].name, c_names[copy])) continue;
        // Title, icon, first data frame, and then the one we want.
        return files[i].firstBlock * MC::c_sectorsPerBlock + 3;
    }
    check(false, "the copy is on the card");
    return 0;
}

}  // namespace

// Plays the program through the pad. The card belongs to the test.
void SaveScene::test() {
    static unsigned s_step = 0, s_wait = 0;
    static State s_saved;
    if (s_wait) {
        s_wait--;
        return;
    }
    auto hold = [](Lua what, unsigned frames) {
        pcsx_execSlot(what);
        s_wait = frames;
    };
    auto expect = [this](const char* message) {
        check(same(m_message, message), message);
    };
    auto isSaved = [this]() {
        return !__builtin_memcmp(
            &m_state.x, &s_saved.x,
            sizeof(State) - 2 * sizeof(uint32_t) - sizeof(uint32_t));
    };
    // Each button is held for a few frames, then released for a few.
    if (s_step & 1) {
        s_step++;
        hold(RELEASE, 8);
        return;
    }
    switch (s_step++ / 2) {
        case 0: {
            uint8_t zeros[MC::c_sectorSize] = {};
            auto error = app.m_card.writeSectorBlocking(c_port, 0, zeros);
            check(error == MC::Error::OK && isBlank(), "card made blank");
            hold(CROSS, 8);
            break;
        }
        case 1:
            expect("This card is not formatted.");
            hold(CROSS, 8);
            break;
        case 2:
            expect("This card is not formatted.");
            check(isBlank(), "nothing written without a yes");
            hold(START_CROSS, 8);
            break;
        case 3:
            expect("Formatted. Press X again to save.");
            hold(TRIANGLE, 8);
            break;
        case 4:
            expect("No save found.");
            hold(RIGHT, 130);
            break;
        case 5:
            hold(CROSS, 8);  // Copy 0, counter 1.
            break;
        case 6:
            expect("Saved.");
            hold(DOWN, 130);
            break;
        case 7:
            s_saved = m_state;
            hold(CROSS, 8);  // Copy 1, counter 2.
            break;
        case 8:
            expect("Saved.");
            hold(LEFT, 130);
            break;
        case 9:
            check(!isSaved(), "the dot has moved");
            pullIn(750000, false);  // Between the reads of the two copies.
            hold(TRIANGLE, 8);
            break;
        case 10:
            // Copy 0 was read, copy 1 was not, and copy 1 is the newest.
            expect(MC::errorMessage(MC::Error::NoCard));
            check(!isSaved(), "a failed load changes nothing");
            pcsx_execSlot(INSERT);
            pullIn(1500000, true);  // Among the data frames.
            hold(CROSS, 8);
            break;
        case 11:
            expect(MC::errorMessage(MC::Error::NoCard));
            pcsx_execSlot(INSERT);
            hold(TRIANGLE, 8);
            break;
        case 12:
            expect("Loaded.");
            check(isSaved() && m_state.counter == 2,
                  "the save before the pulled one");
            hold(LEFT, 130);
            break;
        case 13:
            hold(CROSS, 8);  // Copy 0, counter 3.
            break;
        case 14: {
            expect("Saved.");
            State newest;
            unsigned copy;
            load(app.m_fs, app.gpu(), c_port, newest, copy);
            check(copy == 0 && newest.counter == 3, "copy 0 is the newest");
            // Leave it as a save that stopped halfway might: its middle
            // frame still holds an older save. The card's own checksum is
            // right for every one of its frames.
            uint8_t frame[MC::c_sectorSize];
            uint16_t from = middleFrameOf(1), to = middleFrameOf(0);
            app.m_card.readSectorBlocking(c_port, from, frame);
            app.m_card.writeSectorBlocking(c_port, to, frame);
            State mixed;
            uint32_t len;
            auto error = app.m_fs.readFileBlocking(
                app.gpu(), c_port, c_names[0], &mixed, sizeof(mixed), &len);
            check(error == MC::Error::OK && mixed.counter == 3 &&
                      mixed.magic == c_magic && mixed.check == newest.check,
                  "the mixed save still reads without an error");
            hold(TRIANGLE, 8);
            break;
        }
        case 15:
            expect("Loaded.");
            check(isSaved() && m_state.counter == 2, "the older save");
            BOOK_CI_PASS("save fallback counter=%u x=%d y=%d",
                         m_state.counter, m_state.x, m_state.y);
            break;
    }
}
#else
void SaveScene::test() {}
#endif

int main() { return app.run(); }
