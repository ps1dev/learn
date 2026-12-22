// Reads one frame of a memory card by hand, one byte at a time, and
// shows both sides of the conversation. It never writes to the card.
// Chapter 12, "Memory cards".

#include <stdint.h>

#include "ci.hh"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/hardware/sio.hh"
#include "psyqo/kernel.hh"
#include "psyqo/memory-card.hh"
#include "psyqo/scene.hh"

using namespace psyqo::Hardware;

namespace {

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

// --8<-- [start:layout]
constexpr unsigned c_header = 10;  // Address, command, frame number...
constexpr unsigned c_frame = 128;  // ...then the frame itself...
constexpr unsigned c_bytes = c_header + c_frame + 2;  // ...and two more.
// --8<-- [end:layout]

constexpr unsigned c_frameToRead = 0;  // The header of the card.

struct Talk {
    uint8_t sent[c_bytes];
    uint8_t reply[c_bytes];
    uint16_t cycles[c_bytes];  // From sending the byte to the card's ACK.
    unsigned count;            // How many bytes were exchanged.
};

void wait(unsigned cycles) {
    uint16_t begin = s_timerCount;
    while (uint16_t(s_timerCount - begin) < cycles) {
    }
}

// --8<-- [start:exchange]
// Sends one byte and receives one. Returns false if the card doesn't ask
// for another byte within about 1.5 ms.
bool exchange(Talk& talk, uint8_t out) {
    unsigned i = talk.count++;
    CPU::IReg.clear(CPU::IRQ::Controller);
    uint16_t begin = s_timerCount;
    SIO::Data = out;
    while (!(SIO::Stat & SIO::Status::STAT_RXRDY)) {
    }
    talk.sent[i] = out;
    talk.reply[i] = SIO::Data;

    uint16_t cycles;
    bool acknowledged;
    do {
        cycles = s_timerCount - begin;
        acknowledged = CPU::IReg.isSet(CPU::IRQ::Controller);
    } while (!acknowledged && cycles < 50000);
    talk.cycles[i] = cycles;

    while (SIO::Stat & SIO::Status::STAT_ACK) {
    }
    SIO::Ctrl |= SIO::Control::CTRL_ERRRES;
    return acknowledged;
}
// --8<-- [end:exchange]

// --8<-- [start:talk]
void readFrame(Talk& talk, unsigned slot, unsigned frame) {
    const uint8_t high = frame >> 8, low = frame & 0xff;
    const uint8_t opening[] = {0x81, 'R', 0, 0, high, low};

    talk.count = 0;
    SIO::Ctrl =
        SIO::Control::CTRL_DTR | (slot ? SIO::Control::CTRL_PORTSEL : 0);
    SIO::Ctrl |= SIO::Control::CTRL_TXEN | SIO::Control::CTRL_ACKIRQEN;
    wait(1000);

    bool more = true;
    while (more && talk.count < c_bytes) {
        unsigned i = talk.count;
        more = exchange(talk, i < sizeof(opening) ? opening[i] : 0);
    }
    SIO::Ctrl = 0;
}
// --8<-- [end:talk]

// --8<-- [start:check]
bool isGood(const Talk& talk) {
    if (talk.count != c_bytes) return false;
    uint8_t checksum = 0;
    // The confirmed frame number, the 128 bytes, and the checksum itself.
    for (unsigned i = 8; i < c_bytes - 1; i++) checksum ^= talk.reply[i];
    return checksum == 0 && talk.reply[c_bytes - 1] == 'G';
}
// --8<-- [end:check]

class CardTalk final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::MemoryCard m_card;
};

class CardTalkScene final : public psyqo::Scene {
    void frame() override;
    void listen();
    void report();

    Talk m_talk[2];
    unsigned m_slot = 0;
    uint32_t m_nextRead = 0;
};

CardTalk cardTalk;
CardTalkScene cardTalkScene;

uint32_t totalCycles(const Talk& talk) {
    uint32_t total = 0;
    for (unsigned i = 0; i < talk.count; i++) total += talk.cycles[i];
    return total;
}

}  // namespace

void CardTalk::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_card.prepare();  // Sets the speed of the serial port, 250 kHz.
    s_timerMode = 0;   // Free run, one count per CPU cycle.
}

void CardTalk::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&cardTalkScene);
}

void CardTalkScene::listen() {
    for (unsigned slot = 0; slot < 2; slot++) {
        psyqo::Kernel::fastEnterCriticalSection();
        readFrame(m_talk[slot], slot, c_frameToRead);
        psyqo::Kernel::fastLeaveCriticalSection();
    }
    // Show the first slot with a card that answers.
    m_slot = m_talk[0].count > 1 || m_talk[1].count <= 1 ? 0 : 1;
}

void CardTalkScene::frame() {
    if (int32_t(gpu().getFrameCount() - m_nextRead) >= 0) {
        listen();
        m_nextRead = gpu().getFrameCount() + gpu().getRefreshRate();
        report();
    }

    struct Row {
        uint8_t index;
        const char* meaning;
    };
    static const Row c_rows[] = {
        {0, "card, are you there?"},
        {1, "read / FLAG"},
        {2, "card ID"},
        {3, "card ID"},
        {4, "frame, high byte"},
        {5, "frame, low byte"},
        {6, "acknowledge"},
        {7, "acknowledge"},
        {8, "frame, high byte"},
        {9, "frame, low byte"},
        {10, "data"},
        {11, "data"},
        {138, "checksum"},
        {139, "end"},
    };

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    constexpr psyqo::Color soft = {{.r = 0xa0, .g = 0xa0, .b = 0xb0}};
    gpu().clear({{.r = 0x18, .g = 0x10, .b = 0x28}});
    auto& font = cardTalk.m_font;
    const Talk& talk = m_talk[m_slot];
    if (talk.count <= 1) {
        font.print(gpu(), "No memory card in slot 1 or 2",
                   {{.x = 16, .y = 24}}, white);
        return;
    }
    font.printf(gpu(), {{.x = 16, .y = 8}}, white,
                "Slot %u  frame %u  %u cycles", m_slot + 1, c_frameToRead,
                totalCycles(talk));
    int16_t y = 24;
    for (auto& row : c_rows) {
        if (row.index >= talk.count) break;
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%3u  %02x %02x %5u",
                    row.index + 1, talk.sent[row.index],
                    talk.reply[row.index], talk.cycles[row.index]);
        font.print(gpu(), row.meaning, {{.x = 152, .y = y}}, soft);
        y += 14;
    }
    if (isGood(talk)) {
        font.print(gpu(), "The checksum is right.", {{.x = 16, .y = y}},
                   white);
    }
}

void CardTalkScene::report() {
#ifdef BOOK_CI
    static unsigned s_reports = 0;
    if (++s_reports != 3) return;
    auto& card = cardTalk.m_card;
    for (unsigned slot = 0; slot < 2; slot++) {
        const Talk& talk = m_talk[slot];
        ramsyscall_printf("slot %u: %u bytes, %u cycles, good=%u\n",
                          slot + 1, talk.count, totalCycles(talk),
                          isGood(talk));
        if (talk.count <= 1) continue;
        for (unsigned i = 0; i < talk.count; i++) {
            // The data bytes all behave alike.
            if (i > 13 && i < c_bytes - 3) continue;
            ramsyscall_printf("%u: %02x %02x %u\n", i + 1, talk.sent[i],
                              talk.reply[i], talk.cycles[i]);
        }

        // The first 16 frames, with short pauses.
        static Talk s_again;
        unsigned good = 0;
        uint32_t cycles = 0;
        for (unsigned i = 0; i < 16; i++) {
            psyqo::Kernel::fastEnterCriticalSection();
            wait(10000);
            readFrame(s_again, slot, i);
            psyqo::Kernel::fastLeaveCriticalSection();
            if (isGood(s_again)) good++;
            cycles += totalCycles(s_again);
        }
        ramsyscall_printf("16 frames by hand: %u good, %u cycles\n", good,
                          cycles);

        // What a frame number past the end gets.
        psyqo::Kernel::fastEnterCriticalSection();
        wait(10000);
        readFrame(s_again, slot, 0x400);
        psyqo::Kernel::fastLeaveCriticalSection();
        ramsyscall_printf("frame 400h: %u bytes, %02x %02x\n",
                          s_again.count, s_again.reply[8],
                          s_again.reply[9]);

        uint8_t buffer[psyqo::MemoryCard::c_sectorSize];
        good = 0;
        uint32_t begin = gpu().getLiveFrameCount();
        for (unsigned i = 0; i < 64; i++) {
            auto error = card.readSectorBlocking(
                psyqo::MemoryCard::Port(slot), i, buffer);
            if (error == psyqo::MemoryCard::Error::OK) good++;
        }
        uint32_t frames = gpu().getLiveFrameCount() - begin;
        ramsyscall_printf("64 frames with psyqo: %u good, %u vblanks\n",
                          good, frames);
    }
    const Talk& talk = m_talk[m_slot];
    bool formatted =
        talk.reply[c_header] == 'M' && talk.reply[c_header + 1] == 'C';
    ramsyscall_printf("FLAG=%02x formatted=%u\n", talk.reply[1], formatted);
    if (isGood(talk)) {
        BOOK_CI_PASS("cardtalk bytes=%u checksum=good end=%02x", talk.count,
                     talk.reply[c_bytes - 1]);
    }
#endif
}

int main() { return cardTalk.run(); }
