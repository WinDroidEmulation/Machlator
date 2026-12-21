// Where an Unreal game keeps its saved configuration (Engine.ini, GameUserSettings.ini) under its home folder.
#pragma once

#include <dirent.h>
#include <sys/stat.h>

#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace machlator::engines {

struct ConfigDir {
    std::string path;  // the folder with Engine.ini
    std::string name;  // for the log
};

// Two places:
// - <home>/Library/Application Support/Epic/<project>/Saved/Config/Mac (Unreal 5's default), or a game's own
//   <company>/<project>[/<store>]/Saved/Config/Mac (Frostpunk 2: 11bitstudios/Frostpunk2/MacSteam/Saved), up to three
//   levels down;
// - <home>/Library/Preferences/<project>/MacNoEditor (Unreal 4: Dead Island 2, Lies of P, Stray). Not looked at until
//   0.5.29, so no console variable set for such a game ever reached it.
inline std::vector<ConfigDir> saved_config_dirs(const std::string& home) {
    auto is_dir = [](const std::string& p) {
        struct stat st{};
        return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    };
    auto folders = [&](const std::string& at) {
        std::vector<std::string> out;
        DIR* d = ::opendir(at.c_str());
        if (!d) return out;
        while (dirent* e = ::readdir(d)) {
            if (e->d_name[0] != '.' && is_dir(at + "/" + e->d_name)) out.emplace_back(e->d_name);
        }
        ::closedir(d);
        return out;
    };
    std::vector<ConfigDir> dirs;
    const std::string support = home + "/Library/Application Support";
    std::function<void(const std::string&, int)> walk = [&](const std::string& rel, int depth) {
        const std::string at = rel.empty() ? support : support + "/" + rel;
        if (depth > 0 && is_dir(at + "/Saved/Config/Mac")) {
            dirs.push_back({at + "/Saved/Config/Mac", rel});
            return;
        }
        if (depth >= 3) return;
        for (const auto& s : folders(at)) {
            if (s != "Unreal Engine") walk(rel.empty() ? s : rel + "/" + s, depth + 1);
        }
    };
    walk("", 0);
    const std::string prefs = home + "/Library/Preferences";
    for (const auto& s : folders(prefs)) {
        const std::string cfg = prefs + "/" + s + "/MacNoEditor";
        if (is_dir(cfg)) dirs.push_back({cfg, "Preferences/" + s});
    }
    return dirs;
}

}  // namespace machlator::engines
