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
#include "reverb.hh"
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

// --8<-- [start:pitch]
// A pitch of 0x1000 plays a sample at 44100 Hz, the rate it was written
// for. These eight multiply that by the frequency ratios of a major scale.
constexpr uint16_t c_pitch[8] = {0x1000, 0x11f6, 0x1428, 0x155b,
                                 0x17f9, 0x1ae9, 0x1e34, 0x2000};
// --8<-- [end:pitch]

// --8<-- [start:adsr]
// ADSR1 is the low half. Attack: linear, shift 2. Decay: shift 10, down to
// sustain level 10. ADSR2 is the high half. Sustain: falls, but at the
// slowest setting. Release: linear, shift 15, one second from that level.
constexpr uint32_t c_keyAdsr = 0x5f0f'08aa;
// --8<-- [end:adsr]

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

#ifdef BOOK_CI
#include "measure.hh"
#endif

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
    uint16_t pitchOf(unsigned key) {
        return c_pitch[key] << 3 >> (3 - m_octave);
    }
    // The tone is 1575 Hz at its own rate. Two octaves down is 394 Hz.
    int m_octave = -2;
    bool m_reverb = false;
    bool m_demo = true;  // Plays by itself until the first key is pressed.
    unsigned m_demoNote = 7;
};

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
    setUpReverb();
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
    if (m_demo) SPU_KEY_OFF_LOW = 0xff;  // The player has taken over.
    m_demo = false;
    int key = keyOf(button);
    if (key >= 0) {
        playKey(key, pitchOf(key));
        return;
    }
    if (button == psyqo::SimplePad::L1 && m_octave > -3) m_octave--;
    if (button == psyqo::SimplePad::R1 && m_octave < 1) m_octave++;
    if (button == psyqo::SimplePad::Select) {
        m_reverb = !m_reverb;
        feedReverb(m_reverb ? 0x8000ff : 0);
    }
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
    // With no pad, step through the scale: a new note every 24 frames, and
    // its key goes up 14 frames later.
    if (m_demo) {
        unsigned tick = gpu().getFrameCount() % 24;
        if (tick == 0) {
            m_demoNote = (m_demoNote + 1) % 8;
            playKey(m_demoNote, pitchOf(m_demoNote));
        } else if (tick == 14) {
            SPU_KEY_OFF_LOW = 1 << m_demoNote;
        }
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
    voices.m_font.printf(gpu(), {{.x = 16, .y = 32}}, white,
                         "Start: pad   Select: reverb %s",
                         m_reverb ? "on" : "off");
    voices.m_font.printf(gpu(), {{.x = 16, .y = 212}}, white,
                         "octave %d (L1/R1)", m_octave);

#ifdef BOOK_CI
    static bool s_measured = false;
    if (s_measured || gpu().getFrameCount() < 30) return;
    s_measured = true;
    measureEverything();
#endif
}

int main() { return voices.run(); }
