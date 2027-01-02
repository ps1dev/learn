// Times the drive: the same 150 sectors read in one, ten and 150 requests,
// what a read takes from the CPU and which part of it takes how much, and
// one sector at growing distances.
// Chapter 9, "CD-ROM".

#include <stdint.h>

#include "ci.hh"
#include "common/hardware/dma.h"
#include "common/kernel/events.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/adler32.hh"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/sbus.hh"
#include "psyqo/kernel.hh"
#include "psyqo/msf.hh"
#include "psyqo/scene.hh"

namespace {

constexpr unsigned c_count = 150;  // One second of disc at double speed.
constexpr uint32_t c_home = 16;    // The first sector every disc has.
constexpr uint32_t c_start = c_home + 1;

uint8_t s_buffer[c_count * 2048];

struct Way {
    const char* name;
    unsigned requests;
    bool doubleSpeed;
};

constexpr Way c_ways[] = {
    {"1 request", 1, true},
    {"10 requests", 10, true},
    {"150 requests", 150, true},
    {"1, single speed", 1, false},
};
constexpr unsigned c_wayCount = sizeof(c_ways) / sizeof(c_ways[0]);

constexpr uint32_t c_distances[] = {1,     10,    75,    750,   4500,
                                    22500, 45000, 90000, 130000};
constexpr unsigned c_distanceCount =
    sizeof(c_distances) / sizeof(c_distances[0]);

// Timer 2, counting CPU cycles, as in chapter 1.
volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

// Filled in at each interrupt of the drive, by the two events that
// SeekTime::prepare puts around psyqo's own.
uint16_t s_handlerBegin;
volatile uint32_t s_handlerCycles;
volatile unsigned s_interrupts;

class SeekTime final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::CDRomDevice m_cdrom;
};

class SeekTimeScene final : public psyqo::Scene {
    void frame() override;

    uint32_t read(uint32_t sector, unsigned count, uint8_t* buffer);
    uint32_t timeWay(const Way& way);
    uint32_t timeSeek(uint32_t distance);
    void startReading(bool* done);
    unsigned work(bool reading);
    void timeInterrupts();
    void measure();

    enum { WAITING, MEASURED, FAILED } m_state = WAITING;
    bool m_ok = true;
    uint32_t m_micros[c_wayCount];
    unsigned m_cpuLeft = 0;
    uint32_t m_seeks[c_distanceCount];
    unsigned m_seekCount = 0;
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

    // The BIOS calls the handlers of an interrupt in the order in which
    // they were opened, so these two run right before and right after
    // psyqo's.
    using psyqo::Kernel::openEvent;
    s_timerMode = 0;
    syscall_enableEvent(openEvent(EVENT_CDROM, 0x1000, EVENT_MODE_CALLBACK,
                                  []() { s_handlerBegin = s_timerCount; }));
    m_cdrom.prepare();
    syscall_enableEvent(
        openEvent(EVENT_CDROM, 0x1000, EVENT_MODE_CALLBACK, []() {
            s_handlerCycles += uint16_t(s_timerCount - s_handlerBegin);
            s_interrupts = s_interrupts + 1;
        }));
}

void SeekTime::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&seekTimeScene);
}

uint32_t SeekTimeScene::read(uint32_t sector, unsigned count,
                             uint8_t* buffer) {
    gpu().pumpCallbacks();  // Brings now() up to date.
    uint32_t begin = gpu().now();
    m_ok &=
        seekTime.m_cdrom.readSectorsBlocking(sector, count, buffer, gpu());
    return gpu().now() - begin;
}

// --8<-- [start:way]
uint32_t SeekTimeScene::timeWay(const Way& way) {
    seekTime.m_cdrom.setDoubleSpeed(way.doubleSpeed);
    // The motor has to turn at the right speed and the head has to be near.
    read(c_home, 1, s_buffer);

    unsigned each = c_count / way.requests;
    uint32_t total = 0;
    for (unsigned at = 0; at < c_count; at += each) {
        total += read(c_start + at, each, s_buffer + at * 2048);
    }
    seekTime.m_cdrom.setDoubleSpeed(true);
    return total;
}
// --8<-- [end:way]

// The middle one of three tries, because the drive is not a clock.
uint32_t SeekTimeScene::timeSeek(uint32_t distance) {
    uint32_t t[3];
    for (auto& micros : t) {
        read(c_home, 1, s_buffer);
        micros = read(c_home + distance, 1, s_buffer);
        ramsyscall_printf("  +%u: %u us\n", distance, micros);
    }
    uint32_t low = eastl::min(t[0], t[1]), high = eastl::max(t[0], t[1]);
    return eastl::max(low, eastl::min(high, t[2]));
}

// Starts the long read, and returns when the sectors are coming in.
void SeekTimeScene::startReading(bool* done) {
    read(c_home, 1, s_buffer);
    seekTime.m_cdrom.readSectors(c_start, c_count, s_buffer,
                                 [this, done](bool success) {
                                     m_ok &= success;
                                     *done = true;
                                 });
    uint32_t begin = gpu().now();
    while (gpu().now() - begin < 200000) gpu().pumpCallbacks();
}

// How often a fixed piece of work fits into half a second.
unsigned SeekTimeScene::work(bool reading) {
    static uint32_t s_data[128];
    bool done = false;
    if (reading) startReading(&done);
    unsigned rounds = 0;
    gpu().pumpCallbacks();
    uint32_t begin = gpu().now();
    while (gpu().now() - begin < 500000) {
        s_data[0] = psyqo::adler32_words(s_data, 128);
        rounds++;
        gpu().pumpCallbacks();
    }
    while (reading && !done) gpu().pumpCallbacks();
    return rounds;
}

// Cycles for one transfer of a sector's 512 words, with the given settings
// for the drive's bus. The drive has nothing to send at this point, but
// each word takes its time on the bus all the same.
uint16_t timeTransfer(uint32_t dev5, uint32_t com) {
    using namespace psyqo::Hardware;
    uint32_t oldDev5 = SBus::Dev5Ctrl, oldCom = SBus::ComCtrl;
    psyqo::Kernel::fastEnterCriticalSection();
    SBus::Dev5Ctrl = dev5;
    SBus::ComCtrl = com;
    DMA_CTRL[DMA_CDROM].MADR = reinterpret_cast<uintptr_t>(s_buffer);
    DMA_CTRL[DMA_CDROM].BCR = 512 | 0x10000;
    uint16_t begin = s_timerCount;
    DMA_CTRL[DMA_CDROM].CHCR = 0x11000000;
    while (DMA_CTRL[DMA_CDROM].CHCR & 0x01000000) {
        if (uint16_t(s_timerCount - begin) > 60000) break;
    }
    uint16_t cycles = s_timerCount - begin;
    SBus::Dev5Ctrl = oldDev5;
    SBus::ComCtrl = oldCom;
    psyqo::Kernel::fastLeaveCriticalSection();
    return cycles;
}

// Watches the timer during a read. While nothing happens, two looks at it
// are a few cycles apart. When a sector arrives, they are thousands apart.
// --8<-- [start:interrupts]
void SeekTimeScene::timeInterrupts() {
    bool done = false;
    startReading(&done);

    uint32_t away = 0;
    unsigned gaps = 0;
    s_interrupts = 0;
    s_handlerCycles = 0;
    uint16_t last = s_timerCount;
    for (bool more = true; more;) {
        more = s_interrupts < 100;
        uint16_t now = s_timerCount;
        uint16_t step = now - last;
        last = now;
        if (step < 4000) continue;
        away += step;
        gaps++;
    }
    uint32_t handler = s_handlerCycles / 100;
    // --8<-- [end:interrupts]
    while (!done) gpu().pumpCallbacks();
    ramsyscall_printf(
        "%u sectors kept us away for %u cycles, %u each in the handler\n",
        gaps, away, handler);
}

void SeekTimeScene::measure() {
    auto& cdrom = seekTime.m_cdrom;
    m_state = FAILED;
    syscall_puts("reset\n");
    if (!cdrom.resetBlocking(gpu())) {
        syscall_puts("the reset failed\n");
        return;
    }
    syscall_puts("first read\n");
    read(c_home, 1, s_buffer);
    if (!m_ok) {
        syscall_puts("the first read failed\n");
        return;
    }

    uint32_t sums[c_wayCount];
    for (unsigned i = 0; i < c_wayCount; i++) {
        m_micros[i] = timeWay(c_ways[i]);
        sums[i] = psyqo::adler32(s_buffer, sizeof(s_buffer));
        ramsyscall_printf("%s: %u us, sum %08x\n", c_ways[i].name,
                          m_micros[i], sums[i]);
        if (!m_ok || sums[i] != sums[0]) {
            syscall_puts("a read failed, or gave other bytes\n");
            return;
        }
    }

    unsigned idle = work(false);
    unsigned busy = work(true);
    m_cpuLeft = busy * 1000 / idle;
    ramsyscall_printf("work: %u idle, %u while reading\n", idle, busy);

    timeInterrupts();
    // The settings of psyqo, and those of the BIOS, after it has read a disc
    // and before.
    ramsyscall_printf("transfer: %u cycles, as the BIOS leaves it %u, %u\n",
                      timeTransfer(0x20943, 0x1323),
                      timeTransfer(0x20943, 0x132c),
                      timeTransfer(0x20843, 0x31125));

    // Stay on the data track: it ends where track 2 begins, less the two
    // seconds before each of the two tracks. Track 2 is the only
    // entry we use, so we look at that and not at the result of the call.
    psyqo::MSF toc[100];
    cdrom.readTOCBlocking(toc, 100, gpu());
    uint32_t end = toc[2].toLBA();
    if (end == 0) {
        syscall_puts("no track 2 on this disc\n");
        return;
    }
    for (uint32_t distance : c_distances) {
        if (c_home + distance + 300 >= end) break;
        m_seeks[m_seekCount] = timeSeek(distance);
        ramsyscall_printf("+%u sectors: %u us\n", distance,
                          m_seeks[m_seekCount]);
        m_seekCount++;
    }
    if (!m_ok) return;
    m_state = MEASURED;

    // Every way gave the same bytes, and asking 150 times was slower.
    if (m_micros[2] > 2 * m_micros[0] && m_seekCount > 0) {
        BOOK_CI_PASS("seektime sectors=%u seeks=%u", c_count, m_seekCount);
    }
}

void SeekTimeScene::frame() {
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = seekTime.m_font;
    gpu().clear({{.r = 0x10, .g = 0x12, .b = 0x28}});

    if (m_state == WAITING) {
        font.print(gpu(), "Measuring, up to a minute", {{.x = 16, .y = 24}},
                   white);
        // Two frames, so that both framebuffers show the message.
        static unsigned s_shown = 0;
        if (s_shown++ == 2) measure();
        return;
    }
    if (m_state == FAILED) {
        font.print(gpu(), "The drive gave an error", {{.x = 16, .y = 24}},
                   white);
        return;
    }

    font.printf(gpu(), {{.x = 16, .y = 12}}, white, "%u sectors", c_count);
    int16_t y = 28;
    for (unsigned i = 0; i < c_wayCount; i++, y += 16) {
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%s",
                    c_ways[i].name);
        font.printf(gpu(), {{.x = 200, .y = y}}, white, "%5u ms",
                    m_micros[i] / 1000);
    }
    font.printf(gpu(), {{.x = 16, .y = y}}, white, "CPU left");
    font.printf(gpu(), {{.x = 200, .y = y}}, white, "%3u.%u %%",
                m_cpuLeft / 10, m_cpuLeft % 10);
    y += 18;
    // A full disc has room for all nine distances, and they have to fit.
    int16_t step = m_seekCount > 7 ? 14 : 16;
    for (unsigned i = 0; i < m_seekCount; i++, y += step) {
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%u sectors away",
                    c_distances[i]);
        font.printf(gpu(), {{.x = 200, .y = y}}, white, "%5u ms",
                    m_seeks[i] / 1000);
    }
}

int main() { return seekTime.run(); }
