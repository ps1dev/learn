// Loads a file from the disc while the picture keeps moving, shows how far
// the read has got and how long it took, then loops a CD audio track.
// Chapter 9, "CD-ROM".

#include <stdint.h>

#include "EASTL/fixed_string.h"
#include "ci.hh"
#include "common/hardware/dma.h"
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
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/primitives/sprites.hh"
#include "psyqo/scene.hh"
#include "psyqo/trigonometry.hh"

using namespace psyqo::trig_literals;

namespace {

// The panorama is 640 by 240 pixels, 16 bits each: 300 KB, 150 sectors of
// 2048 bytes exactly. Its left and right edges fit together, so it can
// scroll forever.
constexpr int16_t c_width = 640;
constexpr int16_t c_height = 240;
constexpr unsigned c_levelSectors = c_width * c_height * 2 / 2048;

// The disc holds one data track, then one audio track.
constexpr unsigned c_audioTrack = 2;

// Where the picture goes in VRAM: right of the two framebuffers.
constexpr int16_t c_levelX = 320;

uint16_t s_level[c_width * c_height];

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
    unsigned sectorsSoFar() const;
    void startAudio();
    void loopAudio();
    void drawSpinner(unsigned frame);
    void drawPicture(unsigned scroll);

    eastl::fixed_string<char, 64> m_status;
    bool m_reading = false;
    unsigned m_sectorsRead = 0;
    uint32_t m_loadMicros = 0;
    uint32_t m_sum = 0;
    bool m_loaded = false;
    bool m_uploaded = false;
    bool m_playing = false;
    unsigned m_plays = 0;
    uint32_t m_lastFrame = 0;
    unsigned m_missed = 0;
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
psyqo::Coroutine<> LoaderScene::load() {
    using namespace psyqo::timer_literals;
    auto& cdrom = loader.m_cdrom;
    auto& iso = loader.m_iso;

    for (bool first = true; true; first = false) {
        if (!first) co_await gpu().delay(1_s);

        m_status = "Resetting the drive";
        if (!co_await cdrom.reset()) continue;

        m_status = "Reading the directory";
        psyqo::ISO9660Parser::DirEntry entry;
        if (!co_await iso.initialize()) continue;
        if (!co_await iso.getDirentry("LEVEL.DAT;1", &entry)) continue;
        if (entry.type != psyqo::ISO9660Parser::DirEntry::FILE) {
            m_status = "No LEVEL.DAT on this disc";
            co_return;
        }
        if (entry.size != sizeof(s_level)) {
            m_status = "LEVEL.DAT has the wrong size";
            co_return;
        }

        m_status = "Loading LEVEL.DAT";
        uint32_t begin = gpu().now();
        m_reading = true;
        bool ok = co_await cdrom.readSectorsForCoroutine(
            entry.LBA, c_levelSectors, s_level);
        m_reading = false;
        if (!ok) continue;
        m_loadMicros = gpu().now() - begin;
        m_sectorsRead = c_levelSectors;

        // Eight sectors at a time, so that no frame is late.
        m_status = "Checking";
        auto bytes = reinterpret_cast<uint8_t*>(s_level);
        m_sum = 1;
        for (unsigned at = 0; at < sizeof(s_level); at += 8 * 2048) {
            unsigned size =
                eastl::min<unsigned>(8 * 2048, sizeof(s_level) - at);
            m_sum = psyqo::adler32(bytes + at, size, m_sum);
            co_await gpu().delay(20_ms);
        }
        if (m_sum == c_levelSum) break;
    }

    m_loaded = true;
    startAudio();
}
// --8<-- [end:load]

void LoaderScene::start(StartReason) {
    m_load = load();
    m_load.resume();
}

// psyqo says nothing until the whole read is done, but the DMA controller
// knows where it put the last sector.
// --8<-- [start:progress]
unsigned LoaderScene::sectorsSoFar() const {
    if (!m_reading) return m_sectorsRead;
    uintptr_t start = reinterpret_cast<uintptr_t>(s_level) & 0xffffff;
    uintptr_t last = DMA_CTRL[DMA_CDROM].MADR;
    // Before the first sector, this is the address of an older transfer.
    if (last < start || last >= start + sizeof(s_level)) return 0;
    return (last - start) / 2048;
}
// --8<-- [end:progress]

// --8<-- [start:audio]
void LoaderScene::startAudio() {
    SPU_VOL_MAIN_LEFT = 0x3fff;
    SPU_VOL_MAIN_RIGHT = 0x3fff;
    SPU_VOL_CD_LEFT = 0x7fff;
    SPU_VOL_CD_RIGHT = 0x7fff;
    SPU_CTRL = 0xc001;  // SPU on, not muted, CD audio on.
    loopAudio();
}

void LoaderScene::loopAudio() {
    m_playing = false;
    loader.m_cdrom.playCDDATrack(c_audioTrack, [this](bool success) {
        if (!success) {
            m_status = "No music";
        } else if (!m_playing) {
            m_playing = true;  // First call: the track has started.
            m_plays++;
            m_status = "Playing track 2";
        } else {
            loopAudio();  // Second call: the track has ended.
        }
    });
}
// --8<-- [end:audio]

void LoaderScene::drawSpinner(unsigned frame) {
    psyqo::Angle turn = (2.0_pi / 48) * int(frame % 48);
    for (unsigned i = 0; i < 8; i++) {
        psyqo::Angle at = turn + (2.0_pi / 8) * int(i);
        int16_t x = 160 + (loader.m_trig.cos(at) * 24).integer<int16_t>();
        int16_t y = 70 + (loader.m_trig.sin(at) * 24).integer<int16_t>();
        uint8_t v = 59 + i * 28;
        psyqo::Prim::Rectangle dot(psyqo::Color{{.r = v, .g = v, .b = v}});
        dot.position = {{.x = int16_t(x - 2), .y = int16_t(y - 2)}};
        dot.size = {{.x = 4, .y = 4}};
        gpu().sendPrimitive(dot);
    }
}

void LoaderScene::drawPicture(unsigned scroll) {
    // The picture covers three texture pages of up to 256 pixels. Each is
    // drawn once, one picture width further right if it has scrolled out.
    for (int page = 0; page < c_width; page += 256) {
        int width = eastl::min<int>(256, c_width - page);
        int x = page - int(scroll);
        if (x + width <= 0) x += c_width;
        psyqo::Prim::TPage tpage;
        tpage.attr.setPageX((c_levelX + page) / 64)
            .set(psyqo::Prim::TPageAttr::Tex16Bits);
        gpu().sendPrimitive(tpage);
        psyqo::Prim::Sprite sprite;
        sprite.position = {{.x = int16_t(x), .y = 0}};
        sprite.size = {{.x = int16_t(width), .y = c_height}};
        sprite.texInfo.u = 0;
        sprite.texInfo.v = 0;
        gpu().sendPrimitive(sprite);
    }
}

void LoaderScene::frame() {
    // --8<-- [start:missed]
    uint32_t now = gpu().getFrameCount();
    if (m_lastFrame && now > m_lastFrame + 1)
        m_missed += now - m_lastFrame - 1;
    m_lastFrame = now;
    // --8<-- [end:missed]

    // --8<-- [start:upload]
    if (m_loaded && !m_uploaded) {
        gpu().uploadToVRAM(s_level, {{c_levelX, 0}, {c_width, c_height}});
        m_uploaded = true;
    }
    // --8<-- [end:upload]

    if (m_uploaded) {
        drawPicture(now % c_width);
    } else {
        gpu().clear({{.r = 0x10, .g = 0x12, .b = 0x28}});
        drawSpinner(now);
    }

    psyqo::Prim::Rectangle bar(
        psyqo::Color{{.r = 0x40, .g = 0x44, .b = 0x58}});
    bar.position = {{.x = 16, .y = 140}};
    bar.size = {{.x = 288, .y = 10}};
    gpu().sendPrimitive(bar);
    bar.setColor({{.r = 0x6f, .g = 0xdc, .b = 0x9c}});
    bar.size.x = 288 * sectorsSoFar() / c_levelSectors;
    gpu().sendPrimitive(bar);

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = loader.m_font;
    font.print(gpu(), m_status, {{.x = 16, .y = 120}}, white);
    font.printf(gpu(), {{.x = 16, .y = 160}}, white, "frame %u, missed %u",
                now, m_missed);
    if (m_loadMicros) {
        unsigned each = m_loadMicros / c_levelSectors;
        font.printf(gpu(), {{.x = 16, .y = 180}}, white,
                    "%u sectors in %u ms", c_levelSectors,
                    m_loadMicros / 1000);
        font.printf(gpu(), {{.x = 16, .y = 196}}, white,
                    "%u.%03u ms per sector", each / 1000, each % 1000);
    }

#ifdef BOOK_CI
    // The file is right, no frame came late, and the track came round
    // again.
    static bool s_reported = false;
    if (m_plays == 2 && !s_reported) {
        s_reported = true;
        ramsyscall_printf("sectors=%u micros=%u sum=%08x missed=%u\n",
                          m_sectorsRead, m_loadMicros, m_sum, m_missed);
        if (m_sum == c_levelSum && m_missed == 0) {
            BOOK_CI_PASS("loader sectors=%u missed=0 plays=2",
                         m_sectorsRead);
        }
    }
#endif
}

int main() { return loader.run(); }
