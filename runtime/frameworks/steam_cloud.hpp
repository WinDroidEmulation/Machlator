#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace machlator::frameworks {

// Steam Cloud saves on Android, download only (MACHLATOR_CLOUD_SAVES=download, set by the launcher for every start
// with Steam; "off" among the debug variables turns it off): before the
// game starts, its Auto-Cloud files are taken from the cloud into the folders its Steam Cloud rules give them on macOS
// in the game's home. The rules come from the launcher (<data_dir>/steam_cloud_rules.vdf, appinfo "ufs" read through
// its own Steam session), the files from Valve's client the game uses (Cloud.EnumerateUserFiles, then ISteamHTTP).
// A file here that differs is replaced only when the cloud's copy is newer, and kept first in
// <data_dir>/steam-cloud-backup/<time>/. Nothing is uploaded or deleted. Does nothing outside Steam mode, and nothing on
// other systems (the Linux build syncs both ways in its host).
void steam_cloud_before_start(const std::string& data_dir);

// Files that changed both here and in the cloud since they last were the same (or differ at the first download): the
// player chooses on the game's start screen. The sink (the launcher, through JNI) gets one line of tab-separated
// numbers (files, first download 0/1, the cloud's newest time and bytes, the phone's newest time and bytes) and
// returns 0 for the cloud's copies, 1 for the phone's, -1 without an answer (then the phone's stay).
struct CloudChoiceInfo {
    size_t files = 0;
    bool first = false;
    uint64_t cloud_time = 0, cloud_bytes = 0, phone_time = 0, phone_bytes = 0;
};
using CloudChoiceSink = int (*)(const char* line);
void set_cloud_choice_sink(CloudChoiceSink sink);

}  // namespace machlator::frameworks
