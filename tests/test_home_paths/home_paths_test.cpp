// Paths a game has rebuilt from its home folder (darwin_errno_fs.cpp, rebuilt_home_at): in upper case, or without the first
// '/' and so inside its data folder. They have to reach the home folder, whatever letter case the files there have.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/logger.hpp"
#include "darwin/darwin_abi.hpp"

namespace machlator {
void log_msg(LogLevel, const char*, const char*, ...) {}
bool log_first_time(const char*) { return false; }
LogLevel min_log_level() { return LogLevel::Info; }
void flush_log() {}
namespace vfs {  // no network game
bool active() { return false; }
std::string map_path(const std::string& p) { return p; }
}  // namespace vfs
}  // namespace machlator

namespace fs = std::filesystem;
using machlator::darwin::remap_darwin_path;

namespace {
int g_failed = 0, g_checks = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failed;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
}
void check_path(const std::string& asked, const std::string& want, const char* what) {
    const std::string got = remap_darwin_path(asked.c_str());
    check(got == want, what);
    if (got != want) std::printf("     asked %s\n     got   %s\n     want  %s\n", asked.c_str(), got.c_str(), want.c_str());
}
std::string upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return c >= 'a' && c <= 'z' ? c - 32 : c; });
    return s;
}
void put(const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(path).parent_path());
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
}
std::string text_of(const std::string& path) {
    std::string out;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char b[256];
        out.assign(b, std::fread(b, 1, sizeof(b), f));
        std::fclose(f);
    }
    return out;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string root = argv[1];  // this run's own folder, empty
    const std::string app = root + "/Game.app", data = app + "/Contents/Resources/GAMEDATA";
    const std::string user = root + "/data/com.Test.App/data", home = user + "/home";
    const std::string nms = home + "/Library/Application Support/HelloGames/NMS";
    fs::create_directories(nms);
    fs::create_directories(data + "/PCBANKS");
    put(data + "/PCBANKS/a.pak", "pak");
    machlator::darwin::set_path_mappings(app, user);

    const std::string tail = "/Library/Application Support/HelloGames/NMS/SETTINGS/TkGraphicsSettings.mxml";
    const std::string rebuilt = data + upper(home + tail);  // what the game writes to
    const std::string written = nms + "/SETTINGS/TKGRAPHICSSETTINGS.MXML";

    check_path(rebuilt, written, "a rebuilt path inside the bundle goes to the home folder");
    check_path(home + tail, home + tail, "a plain home path stays as it is");

    put(remap_darwin_path(rebuilt.c_str()), "low");
    check(text_of(written) == "low", "a file written to the rebuilt path is in the home folder");
    check(!fs::exists(rebuilt), "... and not in the bundle");
    check_path(home + tail, written, "the game's own spelling finds it");
    check_path(upper(home) + "/Library", home + "/Library", "a home path in another letter case");
    check_path(upper(home + tail).substr(1), written, "a home path without its first '/'");
    check_path(data + upper(home), home, "the home folder itself");

    // 0.5.22 and before: the player's last settings are in the bundle.
    const std::string old_tail = "/Library/Application Support/HelloGames/NMS/SETTINGS/TkGameSettings.mxml";
    const std::string old_file = data + upper(home + old_tail);
    const std::string taken = nms + "/SETTINGS/TKGAMESETTINGS.MXML";
    put(old_file, "mine");
    check_path(old_file, taken, "an old file's path goes to the home folder too");
    check(text_of(taken) == "mine", "... with what was in it");
    check(!fs::exists(old_file) && text_of(old_file + ".moved") == "mine", "... its old copy is kept under another name");
    ::unlink(taken.c_str());
    remap_darwin_path(old_file.c_str());
    check(!fs::exists(taken), "a file the game removed does not come back");

    put(rebuilt, "old");  // both there: the one at home is the newer one
    remap_darwin_path(rebuilt.c_str());
    check(text_of(written) == "low", "a file that is at home already is not replaced");

    check_path(data + "/PCBANKS/A.PAK", data + "/PCBANKS/a.pak", "the bundle's own files are found as before");
    check_path(data + upper(home) + "X/file", data + upper(home) + "X/file", "a name that only begins like it stays");
    check_path(root + "/other" + home + "/x", root + "/other" + home + "/x", "a copy of the path outside the bundle stays");
    check_path("/Users/someone/Library", home + "/Library", "/Users/<name>");
    check_path("~/Library", home + "/Library", "~");

    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
