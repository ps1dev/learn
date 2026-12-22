// A small synthesizer. It encodes two ADPCM samples at compile time,
// uploads them to the SPU's sound RAM, and plays them from the pad while
// drawing each voice's live envelope as a bar. Chapter 10, "Sound".

#include <stdint.h>

#include "adpcm.hh"
#include "ci.hh"
#include "common/hardware/spu.h"
#include "psyqo/application.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/kernel.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/scene.hh"
#include "psyqo/simplepad.hh"
#include "psyqo/spu.hh"
#include "soundram.hh"

namespace {

// --8<-- [start:tone]
// One cycle of a sine, the 28 numbers of a single ADPCM block. Encoding
// this by hand is the exercise at the end of the chapter.
constexpr int16_t c_sine[28] = {
    0,      2670,   5207,   7482,  9382,  10812,  11699,
    12000,  11699,  10812,  9382,  7482,  5207,   2670,
    0,      -2670,  -5207,  -7482, -9382, -10812, -11699,
    -12000, -11699, -10812, -9382, -7482, -5207,  -2670,
};

// The playable tone is that cycle twice over, so the loop has a block to
// come back to: the SPU jumps from the end of the second block to the start
// of the first and plays forever.
struct ToneWave {
    int16_t s[56];
};
constexpr ToneWave makeTone() {
    ToneWave wave = {};
    for (unsigned i = 0; i < 56; i++) wave.s[i] = c_sine[i % 28];
    return wave;
}
constexpr ToneWave c_toneWave = makeTone();
constexpr adpcm::Sample<2> c_tone = adpcm::encode<2>(c_toneWave.s, 0);
// --8<-- [end:tone]

// A longer, lower tone, built with an integer sine so the compiler can make
// all of it. It is 32 blocks, 896 samples, and loops back to the start.
constexpr int isin(int deg, int amp) {
    bool negative = deg >= 180;
    if (negative) deg -= 180;
    int v = 4 * deg * (180 - deg) * amp / (40500 - deg * (180 - deg));
    return negative ? -v : v;
}

constexpr unsigned c_padBlocks = 32;
struct PadWave {
    int16_t s[c_padBlocks * 28];
};
constexpr PadWave makePad() {
    PadWave wave = {};
    for (unsigned i = 0; i < c_padBlocks * 28; i++) {
        wave.s[i] = isin((i * 360 / 112) % 360, 11000);
    }
    return wave;
}
constexpr PadWave c_padWave = makePad();
constexpr adpcm::Sample<c_padBlocks> c_pad =
    adpcm::encode<c_padBlocks>(c_padWave.s, 0);

// Where each sample goes in sound RAM. Anything from 0x1010 up is free;
// below it are the capture buffers and psyqo's own silent block.
constexpr uint32_t c_toneAddr = 0x1010;
constexpr uint32_t c_padAddr = 0x1800;

// A pitch of 0x1000 plays a sample at 44100 Hz, the rate it was written
// for. These eight multiply that by the frequency ratios of a major scale.
constexpr uint16_t c_pitch[8] = {0x1000, 0x11f6, 0x1428, 0x155b,
                                 0x17f9, 0x1ae9, 0x1e34, 0x2000};

// A plucked envelope: fast attack, a slow decay through a held sustain,
// then a half-second release when the key goes up. The fields are laid out
// in the chapter: attack shift 2, decay shift 10, sustain level 10, release
// shift 14.
constexpr uint32_t c_keyAdsr = 0x5f0e'08aa;

// The eight keys of the keyboard, and the voice each one owns.
constexpr psyqo::SimplePad::Button c_keys[8] = {
    psyqo::SimplePad::Left,   psyqo::SimplePad::Down,
    psyqo::SimplePad::Right,  psyqo::SimplePad::Up,
    psyqo::SimplePad::Square, psyqo::SimplePad::Cross,
    psyqo::SimplePad::Circle, psyqo::SimplePad::Triangle};

// Returns a voice's current envelope level, 0 to 0x7fff, read straight from
// the SPU. This is the ENVX register.
// --8<-- [start:envx]
uint16_t envelopeOf(unsigned voice) {
    return SPU_VOICES[voice].currentVolume;
}
// --8<-- [end:envx]

volatile uint16_t& s_timerCount =
    *reinterpret_cast<volatile uint16_t*>(0xbf801120);
volatile uint16_t& s_timerMode =
    *reinterpret_cast<volatile uint16_t*>(0xbf801124);

class Voices final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::SimplePad m_pad;
};

class VoicesScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;
    void press(psyqo::SimplePad::Button button);
    void release(psyqo::SimplePad::Button button);

    int keyOf(psyqo::SimplePad::Button button);
    int m_octave = 0;
    bool m_demo = true;  // Plays by itself until the first key is pressed.
    unsigned m_demoNote = 0;
};

// A rising major scale, so there is something to see and hear with no pad.
constexpr unsigned c_demoSteps[8] = {0, 1, 2, 3, 4, 5, 6, 7};

Voices voices;
VoicesScene voicesScene;

// --8<-- [start:play]
void playKey(unsigned voice, uint16_t pitch) {
    psyqo::SPU::ChannelPlaybackConfig config = {};
    config.sampleRate.value = pitch;  // 0x1000 is the rate it was made for.
    config.volumeLeft = 0x3fff;
    config.volumeRight = 0x3fff;
    config.adsr = c_keyAdsr;
    psyqo::SPU::playADPCM(voice, c_toneAddr, config, true);
}
// --8<-- [end:play]

}  // namespace

void Voices::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
}

void Voices::createScene() {
    m_font.uploadSystemFont(gpu());
    // --8<-- [start:upload]
    // Both samples go up to sound RAM once, before anything plays.
    psyqo::SPU::dmaWrite(c_toneAddr, &c_tone, sizeof(c_tone));
    psyqo::SPU::dmaWrite(c_padAddr, &c_pad, sizeof(c_pad));
    // --8<-- [end:upload]
    m_pad.initialize();
    pushScene(&voicesScene);
}

int VoicesScene::keyOf(psyqo::SimplePad::Button button) {
    for (int i = 0; i < 8; i++) {
        if (c_keys[i] == button) return i;
    }
    return -1;
}

void VoicesScene::press(psyqo::SimplePad::Button button) {
    m_demo = false;  // The player has taken over.
    int key = keyOf(button);
    if (key >= 0) {
        uint16_t pitch = c_pitch[key] << m_octave;
        if (pitch > 0x3fff) pitch = 0x3fff;  // The SPU clamps here anyway.
        playKey(key, pitch);
        return;
    }
    if (button == psyqo::SimplePad::L1 && m_octave > -1) m_octave--;
    if (button == psyqo::SimplePad::R1 && m_octave < 2) m_octave++;
    if (button == psyqo::SimplePad::Start) {
        // The long pad sample, on the last voice, held until Start is up.
        psyqo::SPU::ChannelPlaybackConfig config = {};
        config.sampleRate.value = 0x1000;
        config.volumeLeft = config.volumeRight = 0x3fff;
        config.adsr = 0x1fc0'0fff;
        psyqo::SPU::playADPCM(23, c_padAddr, config, true);
    }
}

void VoicesScene::release(psyqo::SimplePad::Button button) {
    int key = keyOf(button);
    if (key >= 0) {
        SPU_KEY_OFF_LOW = 1 << key;  // Start the release phase.
    }
    if (button == psyqo::SimplePad::Start)
        SPU_KEY_OFF_HIGH = 1 << (23 - 16);
}

void VoicesScene::start(StartReason) {
    s_timerMode = 0;
    voices.m_pad.setOnEvent([this](psyqo::SimplePad::Event event) {
        if (event.pad != psyqo::SimplePad::Pad1) return;
        if (event.type == psyqo::SimplePad::Event::ButtonPressed) {
            press(event.button);
        } else if (event.type == psyqo::SimplePad::Event::ButtonReleased) {
            release(event.button);
        }
    });
}

void VoicesScene::frame() {
    constexpr psyqo::Color white = {{.r = 0xf0, .g = 0xf0, .b = 0xf0}};
    constexpr psyqo::Color green = {{.r = 0x30, .g = 0xd0, .b = 0x70}};
    gpu().clear({{.r = 0x10, .g = 0x14, .b = 0x20}});
    voices.m_font.printf(gpu(), {{.x = 16, .y = 16}}, white,
                         "voices: envelope of each key");

#ifndef BOOK_CI
    // With no pad, step through the scale, one note every 24 frames.
    if (m_demo && (gpu().getFrameCount() % 24) == 0) {
        unsigned key = c_demoSteps[m_demoNote % 8];
        m_demoNote++;
        playKey(key, c_pitch[key]);
    }
#endif

    // --8<-- [start:bars]
    // One bar per key, its height the voice's current envelope level.
    for (unsigned key = 0; key < 8; key++) {
        uint16_t level = envelopeOf(key);
        int16_t height = level >> 8;  // 0x7fff maps to 127 pixels.
        psyqo::Prim::Rectangle bar(green);
        bar.position = {
            {.x = int16_t(24 + key * 34), .y = int16_t(200 - height)}};
        bar.size = {{.x = 24, .y = height}};
        gpu().sendPrimitive(bar);
    }
    // --8<-- [end:bars]
    voices.m_font.printf(gpu(), {{.x = 16, .y = 212}}, white,
                         "octave %d   L1/R1 shift   Start: pad", m_octave);

#ifdef BOOK_CI
    static int s_step = 0;
    if (gpu().getFrameCount() < 30) return;

    if (s_step == 0) {
        // Claim 1: the bytes we uploaded are the bytes in sound RAM. Read
        // the pad sample back and compare, and time the upload while we are
        // at it.
        psyqo::Kernel::fastEnterCriticalSection();
        uint16_t begin = s_timerCount;
        psyqo::SPU::dmaWrite(c_padAddr, &c_pad, sizeof(c_pad));
        uint16_t end = s_timerCount;
        psyqo::Kernel::fastLeaveCriticalSection();
        uint32_t cycles = uint16_t(end - begin);

        static adpcm::Sample<c_padBlocks> readback;
        readSoundRam(c_padAddr, &readback, sizeof(readback));
        const uint8_t* a = reinterpret_cast<const uint8_t*>(&c_pad);
        const uint8_t* b = reinterpret_cast<const uint8_t*>(&readback);
        unsigned wrong = 0;
        for (unsigned i = 0; i < sizeof(c_pad); i++) {
            if (a[i] != b[i]) wrong++;
        }
        unsigned us = cycles * 1000u / 33869u;
        ramsyscall_printf("upload %u bytes: %u cycles, %u us\n",
                          unsigned(sizeof(c_pad)), cycles, us);
        ramsyscall_printf("readback: %u of %u bytes differ\n", wrong,
                          unsigned(sizeof(c_pad)));
        if (wrong != 0) return;  // No pass if sound RAM did not match.
        s_step = 1;
        return;
    }

    if (s_step == 1) {
        // Claim 2: a linear attack with shift 11, step 0 steps the envelope
        // by 7 every sample, so it climbs from 0 to 0x7fff in 0x7fff/7 =
        // 4681 samples, about 106 ms. Key the pad voice on with that
        // envelope, then time how long ENVX takes to reach the top.
        psyqo::SPU::ChannelPlaybackConfig config = {};
        config.sampleRate.value = 0x1000;
        config.volumeLeft = config.volumeRight = 0x3fff;
        config.adsr =
            0x001f'2cff;  // Attack lin, shift 11, step 0; sus max.
        psyqo::SPU::playADPCM(23, c_padAddr, config, true);

        // Interrupts off, or a vblank handler can hide a 16-bit timer wrap
        // and make the climb look shorter than it is.
        uint16_t atKeyOn = envelopeOf(23);
        psyqo::Kernel::fastEnterCriticalSection();
        uint32_t cycles = 0;
        uint16_t last = s_timerCount;
        bool rose = false;
        for (unsigned guard = 0; guard < 8000000u; guard++) {
            uint16_t now = s_timerCount;
            cycles += uint16_t(now - last);
            last = now;
            uint16_t level = envelopeOf(23);
            if (level > 0) rose = true;
            if (level >= 0x7ff0) break;
        }
        psyqo::Kernel::fastLeaveCriticalSection();
        unsigned us = cycles * 1000u / 33869u;
        unsigned predicted = 106140;  // 4681 samples at 44100 Hz.
        ramsyscall_printf("attack: predicted %u us, measured %u us\n",
                          predicted, us);
        // The envelope began near zero, rose, and reached the top within a
        // fifth of the prediction.
        unsigned low = predicted - predicted / 5;
        unsigned high = predicted + predicted / 5;
        if (atKeyOn < 0x1000 && rose && us > low && us < high) {
            BOOK_CI_PASS("voices upload=%u attack=%u",
                         unsigned(sizeof(c_pad)), us);
        }
        s_step = 2;
    }
#endif
}

int main() { return voices.run(); }
