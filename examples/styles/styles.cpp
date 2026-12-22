// Finds a file on the disc and reads it, three times: with callbacks, with
// a task queue, and with a coroutine. Chapter 9, "CD-ROM".

#include <stdint.h>

#include "EASTL/string_view.h"
#include "ci.hh"
#include "common/syscalls/syscalls.h"
#include "psyqo/adler32.hh"
#include "psyqo/application.hh"
#include "psyqo/cdrom-device.hh"
#include "psyqo/coroutine.hh"
#include "psyqo/font.hh"
#include "psyqo/gpu.hh"
#include "psyqo/iso9660-parser.hh"
#include "psyqo/scene.hh"
#include "psyqo/task.hh"

namespace {

// Every PlayStation disc has this file, and it fits in one sector.
constexpr eastl::string_view c_name = "SYSTEM.CNF;1";

constexpr const char* c_styles[] = {"callbacks", "task queue", "coroutine"};

class Styles final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    psyqo::Font<> m_font;
    psyqo::CDRomDevice m_cdrom;
    psyqo::ISO9660Parser m_iso = psyqo::ISO9660Parser(&m_cdrom);
};

class StylesScene final : public psyqo::Scene {
    void frame() override;

    void loadWithCallbacks();
    void loadWithTasks();
    psyqo::Coroutine<> loadWithCoroutine();

    bool usable() const;
    void finish(bool success);

    psyqo::ISO9660Parser::ReadRequest m_request;
    psyqo::TaskQueue m_tasks;
    psyqo::Coroutine<> m_coroutine;

    bool m_busy = false;
    unsigned m_done = 0;
    uint32_t m_begin = 0;
    struct {
        bool success;
        uint32_t micros;
        uint32_t sum;
    } m_results[3];
};

uint8_t s_file[2048];

Styles styles;
StylesScene stylesScene;

}  // namespace

void Styles::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320)
        .set(psyqo::GPU::VideoMode::AUTO)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    m_cdrom.prepare();
}

void Styles::createScene() {
    m_font.uploadSystemFont(gpu());
    // Start the motor before anything is timed. Nothing moves on the screen
    // yet, so here it is fine to wait. A failure shows up again below.
    m_cdrom.resetBlocking(gpu());
    m_cdrom.readSectorsBlocking(16, 1, s_file, gpu());
    pushScene(&stylesScene);
}

// The search succeeds even when there is no such file: then the entry is
// not a FILE. And the buffer only holds one sector.
bool StylesScene::usable() const {
    auto& entry = m_request.entry;
    return entry.type == psyqo::ISO9660Parser::DirEntry::FILE &&
           entry.size > 0 && entry.size <= sizeof(s_file);
}

// --8<-- [start:callbacks]
void StylesScene::loadWithCallbacks() {
    styles.m_iso.initialize([this](bool success) {
        if (!success) return finish(false);
        styles.m_iso.getDirentry(
            c_name, &m_request.entry, [this](bool success) {
                if (!success || !usable()) return finish(false);
                styles.m_cdrom.readSectors(
                    m_request.entry.LBA, 1, s_file,
                    [this](bool success) { finish(success); });
            });
    });
}
// --8<-- [end:callbacks]

// --8<-- [start:tasks]
void StylesScene::loadWithTasks() {
    m_request.buffer = s_file;
    m_tasks.startWith(styles.m_iso.scheduleInitialize())
        .then(styles.m_iso.scheduleGetDirentry(c_name, &m_request.entry))
        .then([this](auto task) { task->complete(usable()); })
        .then(styles.m_iso.scheduleReadRequest(&m_request))
        .then([this](auto task) {
            finish(true);
            task->resolve();
        })
        .butCatch([this](auto queue) { finish(false); })
        .run();
}
// --8<-- [end:tasks]

// --8<-- [start:coroutine]
psyqo::Coroutine<> StylesScene::loadWithCoroutine() {
    auto& entry = m_request.entry;
    bool success = co_await styles.m_iso.initialize() &&
                   co_await styles.m_iso.getDirentry(c_name, &entry) &&
                   usable() &&
                   co_await styles.m_cdrom.readSectorsForCoroutine(
                       entry.LBA, 1, s_file);
    finish(success);
}
// --8<-- [end:coroutine]

void StylesScene::finish(bool success) {
    auto& result = m_results[m_done];
    result.success = success;
    result.micros = gpu().now() - m_begin;
    result.sum = success ? psyqo::adler32(s_file, m_request.entry.size) : 0;
    ramsyscall_printf("%s: %s, %u us, sum %08x\n", c_styles[m_done],
                      success ? "read" : "failed", result.micros,
                      result.sum);
    m_done++;
    m_busy = false;
}

void StylesScene::frame() {
    // --8<-- [start:next]
    if (!m_busy && m_done < 3) {
        m_busy = true;
        __builtin_memset(s_file, 0, sizeof(s_file));
        m_begin = gpu().now();
        switch (m_done) {
            case 0:
                loadWithCallbacks();
                break;
            case 1:
                loadWithTasks();
                break;
            case 2:
                m_coroutine = loadWithCoroutine();
                m_coroutine.resume();
                break;
        }
    }
    // --8<-- [end:next]

    constexpr psyqo::Color white = {{.r = 0xff, .g = 0xff, .b = 0xff}};
    auto& font = styles.m_font;
    gpu().clear({{.r = 0x10, .g = 0x12, .b = 0x28}});
    font.print(gpu(), c_name, {{.x = 16, .y = 24}}, white);
    for (unsigned i = 0; i < m_done; i++) {
        auto& result = m_results[i];
        int16_t y = 48 + i * 32;
        font.printf(gpu(), {{.x = 16, .y = y}}, white, "%s: %s",
                    c_styles[i], result.success ? "read" : "failed");
        font.printf(gpu(), {{.x = 32, .y = int16_t(y + 14)}}, white,
                    "%u ms, checksum %08x", result.micros / 1000,
                    result.sum);
    }

#ifdef BOOK_CI
    // All three found the file and got the same bytes.
    static bool s_reported = false;
    if (m_done == 3 && !s_reported) {
        s_reported = true;
        bool same = true;
        for (auto& result : m_results) {
            same &= result.success && result.sum == m_results[0].sum;
        }
        if (same)
            BOOK_CI_PASS("styles same=3 size=%u", m_request.entry.size);
    }
#endif
}

int main() { return styles.run(); }
