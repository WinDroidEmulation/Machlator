// The Witcher: Enhanced Edition (CD Projekt, eON): its sound. A report for the log, and one repair of the saved settings.
//
// The repair. The game has a setting "DisableSound" (System/Scripts/hwdepsettings.luc): at every start it tries to open a
// sound driver, and when that fails it sets the switch itself and saves it with the others in the registry. Until 0.5.13
// no driver could be opened here, so the switch was saved, and it stays on for good although the sound works since: the
// game closes its driver right after the start (SetDisableSound -> g_bDisableSound, 0xc4dc88) and never opens it again.
// So the saved switch is taken out once, at the first start of a version that has sound; after that it is the player's.
//
// 2026-12-19, log of 0.5.13: eON's mixer gets its sounds, three are played while the game starts, and from then on none,
// although eON's audio graph runs until the end: the game itself stops giving sounds, or keeps them at no volume. Which of
// the two, and at what moment, is in the game's memory: its sound manager (witcher.exe) and the Miles driver (mss32.dll).
// The addresses below are of the one build there is for the Mac; another one is recognised by its header and left alone.
//
// Read every two seconds through the kernel (process_vm_readv on ourselves: an address that is not mapped is an error, not
// a crash), written when something changed, at most kMaxLines times.

#include <sys/uio.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "../../core/logger.hpp"
#include "../../engines/eon/eon_port.hpp"
#include "../../engines/eon/eon_registry.hpp"
#include "../../game/engine_module.hpp"
#include "../../game/game_runner.hpp"
#include "../../loader/dyld_compat.hpp"

namespace machlator::profiles::witcher {
namespace {

constexpr const char* kTag = "MLR_WITCHER";
constexpr const char* kBundle = "com.cdprojektred.TheWitcher";
constexpr int kMaxLines = 120;

// witcher.exe, at the address it was linked for.
constexpr uint32_t kExe = 0x400000, kExeTime = 0x543bd3a4, kExeImage = 0xed3000;
constexpr uint32_t kSoundSlot = 0xedb44c;   // -> the holder of the sound manager
constexpr uint32_t kMilesImport = 0xb38ba0;  // any function of mss32.dll
constexpr uint32_t kSoundFlags = 0xc4dc88;  // g_bDisableSound (the game's own "no sound" setting), its value before that
constexpr uint32_t kMilesImageLeast = 0x8e7c0;
constexpr uint32_t kMilesError = 0x69B30;   // mss32.dll: the text of its last error

// One 32-bit word of the Windows program's memory; false when it has none there.
bool word(uint32_t at, uint32_t* out) {
    iovec here{out, sizeof(*out)};
    iovec there{reinterpret_cast<void*>(static_cast<uintptr_t>(engines::eon::guest_base() + at)), sizeof(*out)};
    return at >= 0x10000 && ::process_vm_readv(getpid(), &here, 1, &there, 1, 0) == static_cast<ssize_t>(sizeof(*out));
}
uint32_t word(uint32_t at) {
    uint32_t v = 0;
    return word(at, &v) ? v : 0;
}
uint32_t byte(uint32_t at) { return (word(at & ~3u) >> ((at & 3u) * 8)) & 0xFF; }
float real(uint32_t at) { return __builtin_bit_cast(float, word(at)); }

std::string text(uint32_t at) {
    std::string out;
    for (char c; out.size() < 120 && (c = static_cast<char>(byte(at + static_cast<uint32_t>(out.size())))) != 0;) {
        out += c >= 0x20 && c < 0x7F ? c : '?';
    }
    return out;
}

bool is_image(uint32_t at, uint32_t time, uint32_t least_size) {
    if ((word(at) & 0xFFFF) != 0x5A4D) return false;  // MZ
    const uint32_t pe = at + word(at + 0x3C);
    return word(pe) == 0x4550 && (time == 0 || word(pe + 8) == time) && word(pe + 80) >= least_size;
}

// mss32.dll's start: the module the import points into.
uint32_t find_miles() {
    const uint32_t f = word(kMilesImport);
    if (f < 0x20000) return 0;
    for (uint32_t at = f & ~0xFFFFu, n = 0; n < 16 && at >= 0x10000; ++n, at -= 0x10000) {
        if ((word(at) & 0xFFFF) == 0x5A4D) return is_image(at, 0, kMilesImageLeast) ? at : 0;
    }
    return 0;
}

std::string state(uint32_t miles) {
    char b[640];
    const uint32_t holder = word(kSoundSlot), s = holder ? word(holder) : 0;
    std::string out;
    if (!s) {
        out = "the game has no sound manager yet";
    } else {
        std::snprintf(b, sizeof(b), "game: ready %u, sounds switched on %u, muted %u, takes no new sounds %u, volumes %.2f %.2f "
                      "%.2f %.2f (kept for the unmute %.2f %.2f %.2f %.2f), sounds at once 2D %u 3D %u, +15c %u, the game's own "
                      "\"disable sound\" setting %s (%u, before %u)",
                      byte(s + 0xD4), byte(s + 0x174), byte(s + 0x130), byte(s + 0x12C),
                      static_cast<double>(real(s + 0x104)), static_cast<double>(real(s + 0x108)),
                      static_cast<double>(real(s + 0x10C)), static_cast<double>(real(s + 0x110)),
                      static_cast<double>(real(s + 0x134)), static_cast<double>(real(s + 0x138)),
                      static_cast<double>(real(s + 0x13C)), static_cast<double>(real(s + 0x140)), byte(s + 0x101),
                      byte(s + 0x102), word(s + 0x15C), word(kSoundFlags) ? "ON" : "off", word(kSoundFlags), word(kSoundFlags + 4));
        out = b;
    }
    const uint32_t d = s ? word(s + 0xD0) : 0;
    if (d && miles) {
        // +0xe70 counts up while the driver is served; only whether it moves belongs in a line that is written on a change.
        std::snprintf(b, sizeof(b), " | Miles: driver %x, buffer stopped %u, asked to stop %u, +14 %x, +e5c %x, +e74 %x, +e78 %x, "
                      "+e14 %x, +e08 %x, globals %x %x %x %x %x %x", d, word(d + 0xCF8), word(d + 0xDEC), word(d + 0x14),
                      word(d + 0xE5C), word(d + 0xE74), word(d + 0xE78), word(d + 0xE14), word(d + 0xE08),
                      word(miles + 0x8E79C), word(miles + 0x8E7A0), word(miles + 0x8E5F0), word(miles + 0x8E7B8),
                      word(miles + 0x69A94), word(miles + 0x69B08));
        out += b;
    } else {
        out += miles ? " | Miles: no driver" : " | Miles: not found";
    }
    if (const std::string e = miles ? text(miles + kMilesError) : ""; !e.empty()) out += ", its last error: " + e;
    return out;
}

void watch() {
    using namespace std::chrono_literals;
    // The program is in place once eON has read it from its archive, some seconds after the start.
    for (int i = 0; !is_image(kExe, kExeTime, kExeImage); ++i) {
        if (i == 60) {
            MLR_LOGW(kTag, "Sound report: witcher.exe is not the build this report is for (header %x, time %x, size %x): no report",
                     word(kExe), word(kExe + word(kExe + 0x3C) + 8), word(kExe + word(kExe + 0x3C) + 80));
            return;
        }
        std::this_thread::sleep_for(1s);
    }
    std::string last;
    uint32_t served = 0;
    bool moving = false;
    for (int lines = 0; lines < kMaxLines;) {
        const uint32_t miles = find_miles();
        std::string now = state(miles);
        const uint32_t holder = word(kSoundSlot), s = holder ? word(holder) : 0, d = s ? word(s + 0xD0) : 0;
        const uint32_t count = d ? word(d + 0xE70) : 0;
        moving = count != served;
        served = count;
        now += moving ? ", served" : ", NOT served since the last look";
        if (now != last) {
            MLR_LOGI(kTag, "Sound: %s (line #%d)", now.c_str(), ++lines);
            last = std::move(now);
        }
        std::this_thread::sleep_for(2s);
    }
    MLR_LOGI(kTag, "Sound: %d lines written, no more in this run", kMaxLines);
}

bool read_all(const std::string& path, std::string* out) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char b[16384];
    for (size_t n; (n = std::fread(b, 1, sizeof(b), f)) != 0;) out->append(b, n);
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok;
}
bool write_all(const std::string& path, const std::string& what) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(what.data(), 1, what.size(), f) == what.size() && std::fflush(f) == 0;
    return (std::fclose(f) == 0) && ok;
}

// Before the program runs: eON reads its registry once, at the first call.
void give_sound_back() {
    const char* home = std::getenv("HOME");
    if (!home) return;
    const std::string path = std::string(home) + engines::eon::kRegistryFile;
    const std::string done = path + ".mlr_sound";  // there: the repair was made, the setting is the player's from now on
    if (::access(done.c_str(), F_OK) == 0) return;
    std::string xml, was;
    if (read_all(path, &xml) && engines::eon::take_switched_on(xml, "disablesound", &was) != 0) {
        const std::string next = path + ".mlr_new";
        if (!write_all(next, xml) || std::rename(next.c_str(), path.c_str()) != 0) {
            MLR_LOGW(kTag, "Sound: the game's saved \"disable sound\" setting could not be taken out of %s", path.c_str());
            ::unlink(next.c_str());
            return;
        }
        MLR_LOGI(kTag, "Sound: the game had saved \"disable sound\" (%s) at a start without sound; taken out once, its sound "
                 "settings decide from now on", was.c_str());
    } else {
        MLR_LOGI(kTag, "Sound: no \"disable sound\" among the game's saved settings (%zu bytes read)", xml.size());
    }
    write_all(done, "1\n");
}

void on_image(loader::LoadedImage& img, const game::RunnerConfig& cfg) {
    static std::atomic<bool> s_started{false};
    if (!img.parsed.has_main || cfg.bundle_id != kBundle || s_started.exchange(true)) return;
    give_sound_back();
    std::thread(watch).detach();
}

game::ImageHookRegistration g_registration(&on_image);

}  // namespace
}  // namespace machlator::profiles::witcher
