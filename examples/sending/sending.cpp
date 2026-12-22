// Times three ways of sending triangles, and what it costs to fill the same
// area with one large triangle or many small ones. Chapter 5, "Primitives,
// ordering tables and DMA".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/fragments.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitives/triangles.hh"
#include "psyqo/scene.hh"

namespace {

using Register = volatile uint32_t;

Register& s_gp0 = *reinterpret_cast<Register*>(0xbf801810);
Register& s_gp1 = *reinterpret_cast<Register*>(0xbf801814);

struct DmaChannel {
    Register address, count, control;
};

DmaChannel& s_dma2 = *reinterpret_cast<DmaChannel*>(0xbf8010a0);
Register& s_dmaInterrupts = *reinterpret_cast<Register*>(0xbf8010f4);

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

#define HOT [[gnu::noinline, gnu::optimize("O2")]]

using Packet = psyqo::Fragments::SimpleFragment<psyqo::Prim::Triangle>;
static_assert(sizeof(Packet) == 20);

constexpr unsigned c_most = 1024;
Packet s_packets[c_most];
uint32_t s_data[256];

void waitUntilDrawn() {
    while (s_dma2.control & 0x01000000);
    while ((s_gp1 & 0x14000000) != 0x14000000);
}

// --8<-- [start:by-word]
HOT void sendByWord(const Packet* packets, unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        auto words = &packets[i].head + 1;
        while ((s_gp1 & 0x04000000) == 0);
        s_gp0 = words[0];
        s_gp0 = words[1];
        s_gp0 = words[2];
        s_gp0 = words[3];
    }
}
// --8<-- [end:by-word]

// --8<-- [start:by-queue]
HOT void sendByQueue(const Packet* packets, unsigned count) {
    s_gp1 = 0x04000001;  // Bit 25 now means "there is room".
    for (unsigned i = 0; i < count; i++) {
        auto words = &packets[i].head + 1;
        for (unsigned j = 0; j < 4; j++) {
            while ((s_gp1 & 0x02000000) == 0);
            s_gp0 = words[j];
        }
    }
}
// --8<-- [end:by-queue]

uint32_t dmaAddress(const void* pointer) {
    return reinterpret_cast<uint32_t>(pointer) & 0x00ffffff;
}

// --8<-- [start:by-dma]
HOT uint32_t linkPackets(Packet* packets, unsigned count) {
    uint32_t next = 0x00ffffff;
    for (unsigned i = count; i-- > 0;) {
        packets[i].head = (4 << 24) | next;
        next = dmaAddress(&packets[i]);
    }
    return next;
}

HOT void startDma(uint32_t first) {
    psyqo::Kernel::dmaReleaseBarrier();
    while ((s_gp1 & 0x10000000) == 0);
    s_gp1 = 0x04000002;
    s_dma2.address = first;
    s_dma2.count = 0;
    s_dma2.control = 0x01000401;
}

void sendByDma(Packet* packets, unsigned count) {
    startDma(linkPackets(packets, count));
}
// --8<-- [end:by-dma]

// Work that only needs the CPU's own registers.
HOT void workInRegisters(unsigned turns) {
    asm volatile(
        ".set push; .set noreorder\n"
        "1: bnez %0, 1b\n"
        "   addiu %0, %0, -1\n"
        ".set pop\n"
        : "+r"(turns));
}

// Work that reads main RAM all the time.
HOT uint32_t workInMemory(unsigned turns) {
    uint32_t total = 0;
    for (unsigned i = 0; i < turns; i++) {
        total += *const_cast<volatile uint32_t*>(&s_data[i & 255]);
    }
    return total;
}

constexpr int c_left = 124;
constexpr int c_top = 40;
constexpr int c_side = 192;

void setTriangle(Packet& packet, unsigned index, int x, int y, int side) {
    psyqo::Color shades[] = {{{.r = 0xf0, .g = 0x98, .b = 0x28}},
                             {{.r = 0xb8, .g = 0x58, .b = 0x20}}};
    auto& triangle = packet.primitive;
    triangle.setColor(shades[index & 1]);
    triangle.pointA = {{.x = int16_t(x), .y = int16_t(y)}};
    triangle.pointB = {{.x = int16_t(x + side), .y = int16_t(y)}};
    triangle.pointC = {{.x = int16_t(x), .y = int16_t(y + side)}};
}

// Small separate triangles, on a grid that starts over when it's full.
void makeSmall(unsigned count, int side) {
    unsigned perRow = c_side / side;
    for (unsigned i = 0; i < count; i++) {
        unsigned cell = i % (perRow * perRow);
        setTriangle(s_packets[i], cell + cell / perRow,
                    c_left + cell % perRow * side,
                    c_top + cell / perRow * side, side);
    }
}

// One right triangle, cut into split * split equal ones.
unsigned makeSplit(int split) {
    int side = c_side / split;
    unsigned count = 0;
    for (int row = 0; row < split; row++) {
        for (int column = 0; column < split - row; column++) {
            int x = c_left + column * side;
            int y = c_top + row * side;
            setTriangle(s_packets[count++], 0, x, y, side);
            if (column == split - row - 1) continue;
            setTriangle(s_packets[count++], 1, x + side, y + side, -side);
        }
    }
    return count;
}

struct Send {
    unsigned count;
    int side;
};

const Send c_sends[] = {{10, 16}, {100, 16}, {200, 16},
                        {200, 8}, {200, 32}, {200, 64}};
constexpr unsigned c_sendCount = sizeof(c_sends) / sizeof(c_sends[0]);

const int c_splits[] = {1, 2, 4, 8, 16, 32};
constexpr unsigned c_splitCount = sizeof(c_splits) / sizeof(c_splits[0]);

constexpr unsigned c_framesPerTest = 15;
constexpr unsigned c_tests = c_sendCount + c_splitCount + 1;

// The fastest of all the runs so far, in CPU cycles.
struct SendResult {
    uint32_t wordCpu, wordDone, queueCpu, queueDone, dmaCpu, dmaDone;
};

struct Results {
    SendResult sends[c_sendCount];
    uint32_t splits[c_splitCount];
    uint32_t first, second;
    uint32_t registersAlone, registersDuring;
    uint32_t memoryAlone, memoryDuring;
};

void keep(uint32_t& best, uint32_t value) {
    if (best == 0 || value < best) best = value;
}

void startTimer(bool byEight) {
    s_timerMode = byEight ? 0x0200 : 0;
    s_timerCount = 0;
}

class Sending final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
};

class SendingScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;
    void runSend(unsigned index);
    void runSplit(unsigned index);
    void runWaiting();
    void showResults();

    Results m_best = {};
    unsigned m_turn = 0;
};

Sending sending;
SendingScene sendingScene;

}  // namespace

void Sending::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Sending::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&sendingScene);
}

void SendingScene::start(StartReason) {
    // Nothing is visible before the first flip without this.
    gpu().enableScissor();
    for (unsigned i = 0; i < 256; i++) s_data[i] = i;
}

void SendingScene::runSend(unsigned index) {
    const Send& send = c_sends[index];
    SendResult& best = m_best.sends[index];
    makeSmall(send.count, send.side);
    waitUntilDrawn();

    startTimer(true);
    sendByWord(s_packets, send.count);
    keep(best.wordCpu, s_timerCount * 8);
    waitUntilDrawn();
    keep(best.wordDone, s_timerCount * 8);

    startTimer(true);
    sendByQueue(s_packets, send.count);
    keep(best.queueCpu, s_timerCount * 8);
    waitUntilDrawn();
    keep(best.queueDone, s_timerCount * 8);

    startTimer(true);
    sendByDma(s_packets, send.count);
    keep(best.dmaCpu, s_timerCount * 8);
    waitUntilDrawn();
    keep(best.dmaDone, s_timerCount * 8);
}

void SendingScene::runSplit(unsigned index) {
    unsigned count = makeSplit(c_splits[index]);
    uint32_t first = linkPackets(s_packets, count);
    waitUntilDrawn();
    startTimer(true);
    startDma(first);
    waitUntilDrawn();
    keep(m_best.splits[index], s_timerCount * 8);
}

void SendingScene::runWaiting() {
    makeSplit(1);
    waitUntilDrawn();
    sendByWord(s_packets, 1);  // Brings the code into the cache.
    waitUntilDrawn();
    startTimer(false);
    sendByWord(s_packets, 1);
    uint32_t first = s_timerCount;
    sendByWord(s_packets, 1);
    uint32_t second = s_timerCount;
    keep(m_best.first, first);
    keep(m_best.second, second - first);
    waitUntilDrawn();

    constexpr unsigned count = 200;
    makeSmall(count, 32);
    auto time = [](auto work, unsigned turns, bool during) {
        work(1);
        startTimer(true);
        uint16_t begin = 0;
        if (during) {
            sendByDma(s_packets, count);
            begin = s_timerCount;
        }
        work(turns);
        uint32_t cycles = uint16_t(s_timerCount - begin) * 8;
        // The work has to end before the drawing, or this means nothing.
        if (during && (s_dma2.control & 0x01000000) == 0) cycles = 0xffff;
        waitUntilDrawn();
        return cycles;
    };
    keep(m_best.registersAlone, time(workInRegisters, 20000, false));
    keep(m_best.registersDuring, time(workInRegisters, 20000, true));
    keep(m_best.memoryAlone, time(workInMemory, 3000, false));
    keep(m_best.memoryDuring, time(workInMemory, 3000, true));
}

void SendingScene::showResults() {
    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = sending.m_font;
    const auto& best = m_best.sends[2];
    int16_t y = 16;
    auto line = [&](const char* name, uint32_t value) {
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%s%7u", name,
                    value);
        y += 16;
    };
    font.print(gpu(), "200 triangles", {{.x = 16, .y = y}}, white);
    y += 16;
    line("word  ", best.wordDone);
    line("queue ", best.queueDone);
    line("DMA   ", best.dmaDone);
    y += 8;
    font.print(gpu(), "Same area", {{.x = 16, .y = y}}, white);
    y += 16;
    for (unsigned i = 0; i < c_splitCount; i++, y += 16) {
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%4u  %7u",
                    c_splits[i] * c_splits[i], m_best.splits[i]);
    }
}

void SendingScene::frame() {
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});

    // One test at a time. psyqo listens to this DMA channel's interrupt, so
    // turn it off while the tests use the channel.
    unsigned test = m_turn / c_framesPerTest;
    psyqo::Kernel::fastEnterCriticalSection();
    uint32_t interrupts = s_dmaInterrupts & 0x00ff7fff;
    s_dmaInterrupts = interrupts & ~0x00040000;
    if (test < c_sendCount) {
        runSend(test);
    } else if (test < c_sendCount + c_splitCount) {
        runSplit(test - c_sendCount);
    } else {
        runWaiting();
    }
    m_turn = (m_turn + 1) % (c_tests * c_framesPerTest);
    s_dmaInterrupts = interrupts;
    s_gp1 = 0x04000001;  // What psyqo expects between transfers.
    psyqo::Kernel::fastLeaveCriticalSection();

    showResults();

#ifdef BOOK_CI
    static bool s_reported = false;
    if (s_reported || gpu().getFrameCount() < 300) return;
    s_reported = true;

    // Adds up what is in the square the tests draw in.
    struct Sum {
        unsigned drawn, hash;
    };
    auto look = [this]() {
        waitUntilDrawn();
        int top = c_top + (gpu().getParity() == 1 ? 256 : 0);
        s_gp0 = 0xc0000000;
        s_gp0 = top << 16 | c_left;
        s_gp0 = c_side << 16 | c_side;
        while ((s_gp1 & 0x08000000) == 0);
        Sum sum = {0, 0};
        for (unsigned i = 0; i < c_side * c_side / 2; i++) {
            uint32_t two = s_gp0;
            if (two & 0xffff) sum.drawn++;
            if (two >> 16) sum.drawn++;
            sum.hash = sum.hash * 31 + two;
        }
        return sum;
    };

    psyqo::Kernel::fastEnterCriticalSection();
    s_dmaInterrupts = interrupts & ~0x00040000;

    // However finely it's cut, the triangle covers the same pixels.
    unsigned whole = 0, same = 0;
    for (unsigned i = 0; i < c_splitCount; i++) {
        unsigned count = makeSplit(c_splits[i]);
        gpu().clear();
        waitUntilDrawn();
        sendByDma(s_packets, count);
        unsigned drawn = look().drawn;
        if (i == 0) whole = drawn;
        if (drawn > 0 && drawn == whole) same++;
        ramsyscall_printf("%u triangles: %u pixels, %u cycles\n", count,
                          drawn, m_best.splits[i]);
    }

    // All ways of sending draw the same picture.
    unsigned equal = 0;
    for (unsigned i = 0; i < c_sendCount; i++) {
        const auto& best = m_best.sends[i];
        makeSmall(c_sends[i].count, c_sends[i].side);
        gpu().clear();
        waitUntilDrawn();
        sendByWord(s_packets, c_sends[i].count);
        Sum byWord = look();
        gpu().clear();
        waitUntilDrawn();
        sendByQueue(s_packets, c_sends[i].count);
        Sum byQueue = look();
        gpu().clear();
        waitUntilDrawn();
        sendByDma(s_packets, c_sends[i].count);
        Sum byDma = look();
        if (byWord.drawn > 0 && byWord.hash == byDma.hash &&
            byWord.hash == byQueue.hash) {
            equal++;
        }
        ramsyscall_printf(
            "%u of side %d: word cpu %u done %u, queue cpu %u done %u, dma "
            "cpu %u done %u, "
            "%u pixels\n",
            c_sends[i].count, c_sends[i].side, best.wordCpu, best.wordDone,
            best.queueCpu, best.queueDone, best.dmaCpu, best.dmaDone,
            byWord.drawn);
    }
    ramsyscall_printf("first %u, second %u\n", m_best.first, m_best.second);
    ramsyscall_printf("registers: alone %u, during DMA %u\n",
                      m_best.registersAlone, m_best.registersDuring);
    ramsyscall_printf("memory: alone %u, during DMA %u\n",
                      m_best.memoryAlone, m_best.memoryDuring);
    s_dmaInterrupts = interrupts;
    s_gp1 = 0x04000001;
    psyqo::Kernel::fastLeaveCriticalSection();
    if (same == c_splitCount && equal == c_sendCount) {
        BOOK_CI_PASS("sending splits=%u sends=%u", same, equal);
    }
#endif
}

int main() { return sending.run(); }
