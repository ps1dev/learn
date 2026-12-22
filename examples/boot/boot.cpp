// Shows the order in which psyqo calls your code, from the first
// constructor to the second frame, and the time between the calls.
// Chapter 3, "Boot and the frame".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/scene.hh"

extern "C" void _start();
int main();

namespace {

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

// --8<-- [start:stations]
struct Station {
    const char* name;
    uint32_t cycles;  // Since the station before.
};

class Journey {
  public:
    // A global object, so this runs before main.
    Journey() {
        s_timerMode = 0x200;          // One count for every 8 CPU cycles.
        (void)uint16_t(s_timerMode);  // Reading it clears the old flags.
        arrive("constructor");
    }

    void arrive(const char* name) {
        uint32_t now = s_timerCount;
        uint32_t passed = now - m_last;
        // Bit 12: the counter went through its end since the last read.
        if (s_timerMode & 0x1000) passed += 0x10000;
        m_last = now;
        if (m_count < c_max) m_stations[m_count++] = {name, passed * 8};
    }

    static constexpr unsigned c_max = 8;
    Station m_stations[c_max];
    unsigned m_count = 0;

  private:
    uint32_t m_last = 0;
};

Journey journey;
// --8<-- [end:stations]

class Boot final : public psyqo::Application {
    void prepare() override;
    void start() override { journey.arrive("start"); }
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class BootScene final : public psyqo::Scene {
    void start(StartReason) override { journey.arrive("Scene::start"); }
    void frame() override;
};

Boot boot;
BootScene bootScene;

}  // namespace

void Boot::prepare() {
    journey.arrive("prepare");
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Boot::createScene() {
    journey.arrive("createScene");
    m_font.uploadSystemFont(gpu());
    pushScene(&bootScene);
}

void BootScene::frame() {
    journey.arrive("frame");

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = boot.m_font;
    gpu().clear({{.r = 0x10, .g = 0x20, .b = 0x18}});
    font.printf(gpu(), {{.x = 16, .y = 16}}, white, "_start at %p",
                reinterpret_cast<void*>(&_start));
    font.printf(gpu(), {{.x = 16, .y = 32}}, white, "main   at %p",
                reinterpret_cast<void*>(&main));
    font.printf(gpu(), {{.x = 16, .y = 56}}, white, "call");
    font.printf(gpu(), {{.x = 176, .y = 56}}, white, "cycles since");
    for (unsigned i = 0; i < journey.m_count; i++) {
        const Station& station = journey.m_stations[i];
        int16_t y = 76 + i * 18;
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%s", station.name);
        if (i == 0) continue;
        font.printf(gpu(), {{.x = 176, .y = y}}, white, "%7u",
                    station.cycles);
    }

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || journey.m_count < Journey::c_max) return;
    s_reported = true;
    ramsyscall_printf("_start %p, main %p, stack near %p\n", &_start, &main,
                      __builtin_frame_address(0));
    for (const Station& station : journey.m_stations) {
        ramsyscall_printf("%s: %u\n", station.name, station.cycles);
    }
    // What psyqo's greeting costs between main and prepare depends on where
    // the text goes, so time a line of the same length.
    uint16_t begin = s_timerCount;
    ramsyscall_printf(
        "This line is as long as the three that psyqo prints before it "
        "calls prepare, give or take a few char\n");
    uint16_t end = s_timerCount;
    ramsyscall_printf("printing it: %u\n", uint16_t(end - begin) * 8);
    // The calls in the order the chapter gives.
    constexpr const char* c_order = "cmpscSff";
    bool right = reinterpret_cast<uint32_t>(&_start) == 0x80010000;
    for (unsigned i = 0; i < Journey::c_max; i++) {
        right = right && journey.m_stations[i].name[0] == c_order[i];
    }
    if (right) BOOK_CI_PASS("boot stations=%u", journey.m_count);
#endif
}

int main() {
    journey.arrive("main");
    return boot.run();
}
