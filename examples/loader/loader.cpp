// Loads a file from the disc while the picture keeps moving, shows how far
// the read has got and how long it took, then loops a CD audio track.
// Chapter 9, "CD-ROM".

#include <stdint.h>

#include "EASTL/fixed_string.h"
#include "ci.hh"
#include "common/hardware/spu.h"
#include "common/syscalls/syscalls.h"
#include "level-sum.hh"
#include "psyqo/adler32.hh"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/coroutine.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/iso9660-parser.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"
#include "psyqo/trigonometry.hh"

using namespace psyqo::trig_literals;

namespace {

// The panorama is 640 by 240 pixels, 16 bits each: 300 KB, 150 sectors of
// 2048 bytes exactly. Its left and right edges match, so it scrolls forever.
constexpr unsigned c_width = 640;
constexpr unsigned c_height = 240;
constexpr unsigned c_levelSectors = c_width * c_height * 2 / 2048;

// The disc holds one data track and one audio track. We play track 2.
constexpr unsigned c_audioTrack = 2;

uint16_t s_level[c_width * c_height];
uint16_t s_window[320 * c_height];

class Loader final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::CDRomDevice m_cdrom;
    psyqo::ISO9660Parser m_iso = psyqo::ISO9660Parser(&m_cdrom);
    psyqo::Trig<> m_trig;
};

class LoaderScene final : public psyqo::Scene {
    void start(StartReason) override;
    void frame() override;

    psyqo::Coroutine<> m_load;
    psyqo::Coroutine<> load();
    void startAudio();
    void loopAudio();
    bool m_audioStarted = false;
    bool m_cddaPlaying = false;
    void drawSpinner(unsigned frame);
    void drawPanorama();

  public:
    // How far the read has got, and how long the whole file took.
    unsigned m_sectorsRead = 0;
    uint32_t m_loadMicros = 0;
    bool m_done = false;
    bool m_ok = false;
    uint32_t m_sum = 0;
    eastl::fixed_string<char, 64> m_status = "Resetting the drive";
};

Loader loader;
LoaderScene loaderScene;

}  // namespace

void Loader::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_cdrom.prepare();
}

void Loader::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&loaderScene);
}

// --8<-- [start:load]
// The whole load, written as one straight-line coroutine. Every `co_await`
// hands control back to the frame loop until the drive answers, so the
// animation never stops. On any failure it waits a moment and starts over.
psyqo::Coroutine<> LoaderScene::load() {
    auto& cdrom = loader.m_cdrom;
    auto& iso = loader.m_iso;
    using namespace psyqo::timer_literals;

    while (true) {
        m_status = "Resetting the drive";
        if (!co_await cdrom.reset()) {
            co_await gpu().delay(1_s);
            continue;
        }
        m_status = "Reading the filesystem";
        if (!co_await iso.initialize()) {
            co_await gpu().delay(1_s);
            continue;
        }
        psyqo::ISO9660Parser::DirEntry entry;
        if (!co_await iso.getDirentry("LEVEL.DAT;1", &entry) ||
            entry.type != psyqo::ISO9660Parser::DirEntry::FILE) {
            m_status = "LEVEL.DAT not found";
            co_await gpu().delay(1_s);
            continue;
        }

        // The expensive part: the file's sectors, in one request. We time it
        // and count the sectors as they land, for the progress bar.
        m_status = "Loading LEVEL.DAT";
        unsigned count = (entry.size + 2047) / 2048;
        uint32_t begin = gpu().now();
        bool ok = co_await cdrom.readSectorsForCoroutine(entry.LBA, count, s_level);
        m_loadMicros = gpu().now() - begin;
        if (!ok) {
            m_status = "Read failed";
            co_await gpu().delay(1_s);
            continue;
        }
        m_sectorsRead = count;
        break;
    }

    // Check the bytes we got against the checksum baked in at build time.
    m_sum = psyqo::adler32(reinterpret_cast<uint8_t*>(s_level), sizeof(s_level));
    m_ok = m_sum == c_levelSum;
    m_status = m_ok ? "Loaded" : "Checksum mismatch";
    m_done = true;
    co_return;
}
// --8<-- [end:load]

void LoaderScene::start(StartReason) {
    m_load = load();
    m_load.resume();
}

// One drive, one head: the audio track can only play once the data read has
// finished and freed the drive. We route CD audio through the SPU, then loop
// track 2. The callback fires twice, once when play starts and once when the
// track ends, which is where we start it again.
// --8<-- [start:audio]
void LoaderScene::startAudio() {
    SPU_VOL_MAIN_LEFT = 0x3fff;
    SPU_VOL_MAIN_RIGHT = 0x3fff;
    SPU_VOL_CD_LEFT = 0x7fff;
    SPU_VOL_CD_RIGHT = 0x7fff;
    SPU_CTRL = SPU_CTRL | 1;  // Bit 0 lets CD audio into the SPU mixer.
    loader.m_cdrom.setVolume(0x80, 0x00, 0x00, 0x80);
    m_status = "Looping CD track 2";
    loopAudio();
}

// The callback is called once when the track starts and once when it ends.
// The second call starts it over, so the track repeats forever.
void LoaderScene::loopAudio() {
    loader.m_cdrom.playCDDATrack(c_audioTrack, [this](bool success) {
        if (!success) return;
        m_cddaPlaying = !m_cddaPlaying;
        if (!m_cddaPlaying) loopAudio();
    });
}
// --8<-- [end:audio]

// While the read is in flight we still get a frame every vblank. We draw a
// turning marker and a bar that grows as the sectors arrive, so a stall in
// the drive would be visible as a frozen marker.
// --8<-- [start:spinner]
void LoaderScene::drawSpinner(unsigned frame) {
    auto& gpu = loader.gpu();
    psyqo::Angle a = (2.0_pi / 48) * int(frame % 48);
    for (unsigned i = 0; i < 8; i++) {
        psyqo::Angle at = a + (2.0_pi / 8) * int(i);
        int16_t x = 160 + (loader.m_trig.cos(at) * 24).integer<int16_t>();
        int16_t y = 70 + (loader.m_trig.sin(at) * 24).integer<int16_t>();
        uint8_t v = 255 - i * 28;
        psyqo::Prim::Rectangle dot(psyqo::Color{{.r = v, .g = v, .b = v}});
        dot.position = {{.x = int16_t(x - 2), .y = int16_t(y - 2)}};
        dot.size = {{.x = 4, .y = 4}};
        gpu.sendPrimitive(dot);
    }
}
// --8<-- [end:spinner]

void LoaderScene::drawPanorama() {
    // Build the on-screen 320-wide window from the loaded 640-wide panorama,
    // wrapping around the right edge, then push it straight into the back
    // framebuffer. This is the payoff: the pixels came from the disc.
    auto& gpu = loader.gpu();
    unsigned scroll = (gpu.getFrameCount() / 2) % c_width;
    for (unsigned y = 0; y < c_height; y++) {
        const uint16_t* src = s_level + y * c_width;
        uint16_t* dst = s_window + y * 320;
        for (unsigned x = 0; x < 320; x++) dst[x] = src[(scroll + x) % c_width];
    }
    int16_t top = gpu.getParity() ? 0 : 256;
    gpu.uploadToVRAM(s_window, {{0, top}, {320, int16_t(c_height)}});
}

void LoaderScene::frame() {
    auto& gpu = loader.gpu();
    m_load.done();  // Lets a finished coroutine free itself.

    if (m_done && m_ok) {
        drawPanorama();
    } else {
        gpu.clear({{.r = 0x10, .g = 0x12, .b = 0x28}});
        drawSpinner(gpu.getFrameCount());
    }

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    loader.m_font.print(gpu, m_status, {{.x = 16, .y = 120}}, white);

    // The progress bar: its outline, then the part that has arrived.
    psyqo::Prim::Rectangle bar(psyqo::Color{{.r = 0x40, .g = 0x44, .b = 0x58}});
    bar.position = {{.x = 16, .y = 140}};
    bar.size = {{.x = 288, .y = 10}};
    gpu.sendPrimitive(bar);
    unsigned filled = 288 * m_sectorsRead / c_levelSectors;
    if (filled > 0) {
        psyqo::Prim::Rectangle fill(psyqo::Color{{.r = 0x6f, .g = 0xdc, .b = 0x9c}});
        fill.position = {{.x = 16, .y = 140}};
        fill.size = {{.x = int16_t(filled), .y = 10}};
        gpu.sendPrimitive(fill);
    }

    loader.m_font.printf(gpu, {{.x = 16, .y = 160}}, white, "frame %u",
                         gpu.getFrameCount());
    if (m_done) {
        unsigned ms = m_loadMicros / 1000;
        unsigned perSectorUs = m_sectorsRead ? m_loadMicros / m_sectorsRead : 0;
        loader.m_font.printf(gpu, {{.x = 16, .y = 180}}, white,
                             "%u sectors in %u ms", m_sectorsRead, ms);
        loader.m_font.printf(gpu, {{.x = 16, .y = 196}}, white,
                             "%u.%03u ms per sector", perSectorUs / 1000,
                             perSectorUs % 1000);
        loader.m_font.printf(gpu, {{.x = 16, .y = 212}}, white,
                             m_ok ? "checksum OK" : "checksum BAD");
    }

#ifdef BOOK_CI
    static bool s_reported = false;
    if (m_done && !s_reported) {
        s_reported = true;
        ramsyscall_printf("sectors=%u micros=%u sum=%08x want=%08x\n",
                          m_sectorsRead, m_loadMicros, m_sum, c_levelSum);
        if (m_ok) BOOK_CI_PASS("loader sectors=%u", m_sectorsRead);
    }
#endif

    // The checksum passed, the drive is free: start the music, once.
    if (m_done && m_ok && !m_audioStarted) {
        m_audioStarted = true;
        startAudio();
    }
}

int main() { return loader.run(); }
