// Reads every connected controller through psyqo's AdvancedPad, shows the
// raw halfwords and the decoded state, draws the left stick as a dot inside
// a box with a radial dead zone, and measures what one poll costs. Chapter
// 11, "Controllers".

#include <stdarg.h>
#include <stdint.h>

#include "ci.hh"
#include "common/syscalls/syscalls.h"
#include "psyqo/advancedpad.hh"
#include "psyqo/application.hh"
#include "psyqo/fixed-point.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/hardware/sio.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"
#include "psyqo/soft-math.hh"

using namespace psyqo::Hardware;
using namespace psyqo::fixed_point_literals;
using psyqo::FixedPoint;

namespace {

// The free-running timer, counting one tick per CPU cycle. Chapter 2 used
// it the same way.
volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

// --8<-- [start:transceive]
// Send one byte, wait for the reply to arrive, return it. SIO0 is
// full-duplex: every byte we send clocks a byte back.
uint8_t transceive(uint8_t out) {
    SIO::Ctrl |= SIO::Control::CTRL_ERRRES;  // clear any stale error
    CPU::IReg.clear(CPU::IRQ::Controller);   // clear the last ACK flag
    SIO::Data = out;
    while (!(SIO::Stat & SIO::Status::STAT_RXRDY)) {
    }
    return SIO::Data;
}

// Wait for the pad to pulse /ACK, with a time-out. A real pad answers
// within about 100 us; the kernel driver gives up at the same point.
bool waitForAck() {
    int cycles = 0;
    while (!CPU::IReg.isSet(CPU::IRQ::Controller) && ++cycles < 0x137) {
    }
    return cycles < 0x137;
}
// --8<-- [end:transceive]

// --8<-- [start:rawpoll]
// One poll of port 1, by hand: select the port, send 01h 42h and three
// zeros, keep every reply byte. A byte counts as received once the pad has
// pulsed /ACK for the one before it, so a pad that stops early, or an empty
// port, returns fewer than five. Writes the elapsed CPU cycles to *cycles
// and returns how many of the five bytes arrived.
unsigned rawPoll(uint8_t* reply, uint32_t* cycles) {
    static const uint8_t command[5] = {0x01, 0x42, 0x00, 0x00, 0x00};

    SIO::Ctrl = SIO::Control::CTRL_IR;  // reset the port
    SIO::Baud = 0x88;                   // 0x88 reloads to ~250 kHz
    SIO::Mode = 0x0d;                   // 8-bit, no parity, idle-high clock
    SIO::Ctrl = 0;

    SIO::Ctrl = SIO::Control::CTRL_DTR;  // pull /CS low on port 1
    SIO::Baud = 0x88;
    while (SIO::Stat & SIO::Status::STAT_RXRDY) SIO::Data.throwAway();
    SIO::Ctrl |= SIO::Control::CTRL_TXEN | SIO::Control::CTRL_ACKIRQEN;
    for (unsigned i = 0; i < 100; i++) asm("");  // let the port settle

    for (int i = 0; i < 5; i++) reply[i] = 0xff;  // floating until received
    unsigned received = 0;
    uint16_t begin = s_timerCount;
    for (int i = 0; i < 5; i++) {
        reply[i] = transceive(command[i]);
        received = i + 1;
        if (i == 4) break;
        if (!waitForAck()) break;  // the pad asked for no more bytes
        while (SIO::Stat & SIO::Status::STAT_ACK) {
        }
    }
    uint16_t end = s_timerCount;

    SIO::Ctrl = 0;  // release /CS
    *cycles = uint16_t(end - begin);
    return received;
}
// --8<-- [end:rawpoll]

// --8<-- [start:deadzone]
// A radial dead zone, in 20.12 fixed point. The stick is read as two bytes,
// 00h..FFh with 80h at rest. We turn the offset from the center into a
// fraction of full scale, drop everything shorter than `dz`, and rescale
// the rest so the edge of the dead zone reads as zero and a full push along
// one axis reads one. A corner is longer than one, so we clamp it back onto
// the unit circle. Both axes take the same factor, so the direction holds.
struct Stick {
    FixedPoint<> x, y;  // each in [-1, 1], the pair no longer than 1
};

Stick applyDeadZone(uint8_t rawX, uint8_t rawY, FixedPoint<> dz) {
    FixedPoint<> x = FixedPoint<>(int32_t(rawX) - 128, int32_t(0)) / 128;
    FixedPoint<> y = FixedPoint<>(int32_t(rawY) - 128, int32_t(0)) / 128;
    FixedPoint<> magnitude = psyqo::SoftMath::squareRoot(x * x + y * y);
    if (magnitude <= dz) return {FixedPoint<>(0.0), FixedPoint<>(0.0)};
    FixedPoint<> scaled = (magnitude - dz) / (FixedPoint<>(1.0) - dz);
    if (scaled > FixedPoint<>(1.0)) scaled = FixedPoint<>(1.0);  // clamp
    FixedPoint<> factor = scaled / magnitude;  // rescale, keep direction
    return {x * factor, y * factor};
}
// --8<-- [end:deadzone]

constexpr FixedPoint<> c_deadZone = 0.25_fp;

class Pads final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::AdvancedPad m_pad;
    uint32_t m_pollCycles = 0;
    unsigned m_pollReceived = 0;
    uint8_t m_rawReply[5] = {0xff, 0xff, 0xff, 0xff, 0xff};
};

class PadsScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    void print(int col, int row, bool on, const char* fmt, ...);
    void drawStick(psyqo::AdvancedPad::Pad pad);
    psyqo::AdvancedPad::Pad m_selected = psyqo::AdvancedPad::Pad::Pad1a;

    const char* c_names[8] = {"1a", "1b", "1c", "1d",
                              "2a", "2b", "2c", "2d"};
};

Pads pads;
PadsScene padsScene;

const psyqo::Color c_white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
const psyqo::Color c_gray = {{.r = 0x40, .g = 0x40, .b = 0x40}};

}  // namespace

void Pads::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    // Fast mode polls both ports every frame, which cuts the lag between a
    // press and our reading it. See the chapter on polling in time.
    m_pad.initialize(psyqo::AdvancedPad::PollingMode::Fast);
}

void Pads::createScene() {
    m_font.uploadSystemFont(gpu());
    pushScene(&padsScene);
}

void PadsScene::start(StartReason) {
    s_timerMode = 0;  // free run, one count per CPU cycle
    // Measure one poll, interrupts off so nothing else is counted. A poll
    // that stops short of five bytes took a wrong, shorter time, so we time
    // only the ones that got all five, and keep the fastest of those along
    // with the bytes it read. If no poll completes (an empty port), we hold
    // on to the last attempt so the screen can show what came back.
    uint32_t best = 0xffff;
    unsigned bestReceived = 0;
    for (int i = 0; i < 8; i++) {
        uint8_t reply[5];
        uint32_t cycles;
        psyqo::Kernel::fastEnterCriticalSection();
        unsigned received = rawPoll(reply, &cycles);
        psyqo::Kernel::fastLeaveCriticalSection();
        if (received == 5 && cycles < best) {
            best = cycles;
            bestReceived = received;
            for (int b = 0; b < 5; b++) pads.m_rawReply[b] = reply[b];
        } else if (bestReceived == 0) {
            pads.m_pollReceived = received;
            for (int b = 0; b < 5; b++) pads.m_rawReply[b] = reply[b];
        }
    }
    if (bestReceived == 5) {
        pads.m_pollCycles = best;
        pads.m_pollReceived = 5;
    }

    using namespace psyqo::timer_literals;
    pads.gpu().armPeriodicTimer(2_s, [this](auto) {
        for (unsigned i = 0; i < 8; i++) {
            if (pads.m_pad.isPadConnected(++m_selected)) return;
        }
        m_selected = psyqo::AdvancedPad::Pad::Pad1a;
    });
}

void PadsScene::print(int col, int row, bool on, const char* fmt, ...) {
    va_list args;
    psyqo::Vertex pos = {{.x = int16_t(col * 8), .y = int16_t(row * 15)}};
    va_start(args, fmt);
    pads.m_font.vprintf(pads.gpu(), pos, on ? c_white : c_gray, fmt, args);
    va_end(args);
}

void PadsScene::drawStick(psyqo::AdvancedPad::Pad pad) {
    constexpr int16_t cx = 255, cy = 172, r = 40;
    auto& gpu = pads.gpu();

    // The box.
    auto edge = [&](int16_t x, int16_t y, int16_t w, int16_t h) {
        psyqo::Prim::Rectangle box(c_gray);
        box.position = {{.x = x, .y = y}};
        box.size = {{.x = w, .y = h}};
        gpu.sendPrimitive(box);
    };
    edge(cx - r, cy - r, 2 * r, 1);
    edge(cx - r, cy + r, 2 * r, 1);
    edge(cx - r, cy - r, 1, 2 * r);
    edge(cx + r, cy - r, 1, 2 * r + 1);

    // The dead zone, a circle of radius dz * r, plotted with the integer
    // square root from chapter 8's toolbox.
    int16_t rz = (c_deadZone * r).integer();
    for (int16_t dx = -rz; dx <= rz; dx++) {
        int16_t dy =
            psyqo::SoftMath::squareRoot(uint32_t(rz * rz - dx * dx));
        for (int16_t s : {int16_t(-dy), dy}) {
            psyqo::Prim::Pixel dot(c_gray);
            dot.position = {{.x = int16_t(cx + dx), .y = int16_t(cy + s)}};
            gpu.sendPrimitive(dot);
            psyqo::Prim::Pixel dot2(c_gray);
            dot2.position = {{.x = int16_t(cx + s), .y = int16_t(cy + dx)}};
            gpu.sendPrimitive(dot2);
        }
    }

    // The raw stick position, gray, and the position after the dead zone,
    // white.
    uint8_t rx = pads.m_pad.getAdc(pad, 2);  // left stick X
    uint8_t ry = pads.m_pad.getAdc(pad, 3);  // left stick Y
    auto blob = [&](int16_t px, int16_t py, psyqo::Color c) {
        psyqo::Prim::Rectangle b(c);
        b.position = {{.x = int16_t(px - 2), .y = int16_t(py - 2)}};
        b.size = {{.x = 4, .y = 4}};
        gpu.sendPrimitive(b);
    };
    blob(cx + (int(rx) - 128) * r / 128, cy + (int(ry) - 128) * r / 128,
         c_gray);
    Stick s = applyDeadZone(rx, ry, c_deadZone);
    blob(cx + (s.x * r).integer(), cy + (s.y * r).integer(), c_white);
}

void PadsScene::frame() {
    auto& gpu = pads.gpu();
    auto& pad = pads.m_pad;
    gpu.clear({{.r = 0x10, .g = 0x12, .b = 0x20}});

    print(0, 0, true, "Controllers");
    // 33.8688 cycles per microsecond; keep a tenth of a microsecond.
    uint32_t us10 = (pads.m_pollCycles * 1000 + 1694) / 3387;
    print(14, 0, true, "poll %u cy = %u.%u us", pads.m_pollCycles,
          us10 / 10, us10 % 10);
    print(0, 1, true, "port1 wire: %02x %02x %02x %02x %02x  (%u/5)",
          pads.m_rawReply[0], pads.m_rawReply[1], pads.m_rawReply[2],
          pads.m_rawReply[3], pads.m_rawReply[4], pads.m_pollReceived);

    // The slot list on the left.
    for (int i = 0; i < 8; i++) {
        auto p = static_cast<psyqo::AdvancedPad::Pad>(i);
        bool conn = pad.isPadConnected(p);
        char mark = (m_selected == p && conn) ? '>' : ' ';
        print(0, 3 + i, conn, "%cpad %s", mark, c_names[i]);
    }

    // The selected pad in detail on the right.
    auto sel = m_selected;
    int t = pad.getPadType(sel);
    print(9, 3, true, "id 5a%02x  type %02x", t, t);
    print(9, 4, true, "hw %04x %04x %04x %04x", pad.getHalfword(sel, 0),
          pad.getHalfword(sel, 1), pad.getHalfword(sel, 2),
          pad.getHalfword(sel, 3));

    using B = psyqo::AdvancedPad::Button;
    struct {
        B b;
        const char* n;
    } buttons[] = {
        {B::Up, "Up"},     {B::Down, "Dn"},      {B::Left, "Lf"},
        {B::Right, "Rt"},  {B::Cross, "X"},      {B::Circle, "O"},
        {B::Square, "[]"}, {B::Triangle, "/\\"}, {B::L1, "L1"},
        {B::R1, "R1"},     {B::Start, "St"},     {B::Select, "Se"}};
    for (int i = 0; i < 12; i++) {
        int col = 9 + (i % 6) * 4;
        int row = 6 + i / 6;
        print(col, row, pad.isButtonPressed(sel, buttons[i].b), "%s",
              buttons[i].n);
    }

    if (pad.hasAnalog(sel)) {
        print(9, 9, true, "L %02x,%02x  R %02x,%02x", pad.getAdc(sel, 2),
              pad.getAdc(sel, 3), pad.getAdc(sel, 0), pad.getAdc(sel, 1));
        drawStick(sel);
    } else {
        print(9, 9, false, "no analog sticks");
    }

    // Once a second, log the raw halfwords of each connected pad over the
    // serial line, so a capture shows the real bytes.
    static unsigned s_tick = 0;
    if ((s_tick++ % 60) == 0) {
        ramsyscall_printf(
            "poll=%u cycles received=%u/5 wire=%02x %02x %02x %02x %02x\n",
            pads.m_pollCycles, pads.m_pollReceived, pads.m_rawReply[0],
            pads.m_rawReply[1], pads.m_rawReply[2], pads.m_rawReply[3],
            pads.m_rawReply[4]);
        for (int i = 0; i < 8; i++) {
            auto p = static_cast<psyqo::AdvancedPad::Pad>(i);
            if (!pad.isPadConnected(p)) continue;
            ramsyscall_printf(
                "pad %s type=5a%02x raw=%04x %04x %04x %04x\n", c_names[i],
                pad.getPadType(p), pad.getHalfword(p, 0),
                pad.getHalfword(p, 1), pad.getHalfword(p, 2),
                pad.getHalfword(p, 3));
        }
    }

#ifdef BOOK_CI
    static unsigned s_frames = 0;
    if (++s_frames < 120) return;
    static bool s_done = false;
    if (s_done) return;
    s_done = true;
    // Port 1 holds a digital pad; CI forces Start down through Lua. Prove
    // we read the right id and that the forced press shows up decoded.
    auto p1 = psyqo::AdvancedPad::Pad::Pad1a;
    bool connected = pad.isPadConnected(p1);
    int id = pad.getPadType(p1);
    bool start = pad.isButtonPressed(p1, psyqo::AdvancedPad::Button::Start);
    ramsyscall_printf("pad1 connected=%d id=5a%02x start=%d raw=%04x\n",
                      connected, id, start, pad.getHalfword(p1, 1));
    ramsyscall_printf(
        "raw poll of port 1: %02x %02x %02x %02x %02x (%u/5)\n",
        pads.m_rawReply[0], pads.m_rawReply[1], pads.m_rawReply[2],
        pads.m_rawReply[3], pads.m_rawReply[4], pads.m_pollReceived);
    // The hand poll must have clocked all five bytes, with the id and the
    // fixed 5Ah where they belong, before we trust the number timed from
    // it.
    bool wholePoll = pads.m_pollReceived == 5 &&
                     pads.m_rawReply[1] == 0x41 &&
                     pads.m_rawReply[2] == 0x5a;
    if (connected && id == 0x41 && start && wholePoll) {
        BOOK_CI_PASS("pads id=5a%02x poll=%u bytes=%u", id,
                     pads.m_pollCycles, pads.m_pollReceived);
    }
#endif
}

int main() { return pads.run(); }
