// Measures what the drive costs: one bulk read against the same sectors read
// one at a time, at both speeds, and how seek time grows with distance. Run
// it against a disc and read the numbers over the serial port. Chapter 9.

#include <stdint.h>

#include "ci.hh"
#include "common/syscalls/syscalls.h"
#include "psyqo/adler32.hh"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/scene.hh"

namespace {

constexpr unsigned c_count = 128;        // 256 KB, a small level.
constexpr uint32_t c_start = 17;         // Just past the volume descriptors.

uint8_t s_bulk[c_count * 2048];
uint8_t s_one[c_count * 2048];

class SeekTime final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::CDRomDevice m_cdrom;
};

class SeekTimeScene final : public psyqo::Scene {
    void start(StartReason) override;
    void frame() override;

    uint32_t read(uint32_t lba, unsigned count, uint8_t* buffer);

  public:
    bool m_done = false;
    bool m_passed = false;
    uint32_t m_bulk = 0, m_scatter = 0, m_single = 0;
};

SeekTime seekTime;
SeekTimeScene seekTimeScene;

}  // namespace

void SeekTime::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_cdrom.prepare();
}

void SeekTime::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&seekTimeScene);
}

uint32_t SeekTimeScene::read(uint32_t lba, unsigned count, uint8_t* buffer) {
    gpu().pumpCallbacks();
    uint32_t begin = gpu().now();
    m_done = seekTime.m_cdrom.readSectorsBlocking(lba, count, buffer, gpu());
    return gpu().now() - begin;
}

void SeekTimeScene::start(StartReason) {
    auto& cdrom = seekTime.m_cdrom;
    if (!cdrom.resetBlocking(gpu())) {
        syscall_puts("reset failed, no disc?\n");
        return;
    }

    // A first read to get the motor up to speed and the head near the data,
    // so the timings below are the steady-state cost, not a cold start.
    read(c_start, 1, s_bulk);

    // --8<-- [start:measure]
    // One request for the whole block, then the same sectors one at a time.
    m_bulk = read(c_start, c_count, s_bulk);
    uint32_t total = 0;
    for (unsigned i = 0; i < c_count; i++) {
        total += read(c_start + i, 1, s_one + i * 2048);
    }
    m_scatter = total;
    // --8<-- [end:measure]

    // The same bulk read at single speed.
    cdrom.setDoubleSpeed(false);
    m_single = read(c_start, c_count, s_bulk);
    cdrom.setDoubleSpeed(true);
    read(c_start, c_count, s_bulk);  // Restore s_bulk for the checksum.

    uint32_t sumBulk = psyqo::adler32(s_bulk, sizeof(s_bulk));
    uint32_t sumOne = psyqo::adler32(s_one, sizeof(s_one));
    m_passed = m_done && sumBulk == sumOne && sumBulk != 1;

    ramsyscall_printf("bulk %u us, scattered %u us, single-speed %u us\n", m_bulk, m_scatter, m_single);
    ramsyscall_printf("per sector: bulk %u us, scattered %u us\n", m_bulk / c_count, m_scatter / c_count);
    ramsyscall_printf("checksums %08x %08x\n", sumBulk, sumOne);

    // How seek time grows with distance. Only on a disc long enough to hold
    // the far targets: the volume size sits in the primary volume descriptor.
    read(16, 1, s_one);
    uint32_t volumeSize = s_one[80] | s_one[81] << 8 | s_one[82] << 16 | s_one[83] << 24;
    static const uint32_t dist[] = {1, 10, 150, 750, 4500, 22500, 45000, 90000, 130000};
    for (uint32_t d : dist) {
        if (16 + d + 1 >= volumeSize) break;
        read(16, 1, s_one);  // Put the head at a known place first.
        uint32_t us = read(16 + d, 1, s_one);
        ramsyscall_printf("seek +%u sectors: %u us\n", d, us);
    }

#ifdef BOOK_CI
    if (m_passed) BOOK_CI_PASS("seektime bulk=%u scattered=%u", m_bulk, m_scatter);
#endif
}

void SeekTimeScene::frame() {
    auto& gpu = seekTime.gpu();
    gpu.clear({{.r = 0x10, .g = 0x12, .b = 0x28}});
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = seekTime.m_font;
    font.printf(gpu, {{.x = 16, .y = 24}}, white, "128 sectors (256 KB)");
    if (m_done) {
        font.printf(gpu, {{.x = 16, .y = 56}}, white, "one request:  %u ms", m_bulk / 1000);
        font.printf(gpu, {{.x = 16, .y = 74}}, white, "one at a time: %u ms", m_scatter / 1000);
        font.printf(gpu, {{.x = 16, .y = 92}}, white, "single speed:  %u ms", m_single / 1000);
        font.printf(gpu, {{.x = 16, .y = 120}}, white, m_passed ? "data matches" : "data MISMATCH");
    } else {
        font.printf(gpu, {{.x = 16, .y = 56}}, white, "no disc in the drive");
    }
}

int main() { return seekTime.run(); }
