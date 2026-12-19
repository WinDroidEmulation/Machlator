// One game session of a device: driver <data_dir> <Steam mode at start> <Steam mode at the end> <what the game does>
#include "host_cloud.hpp"

#include <signal.h>

#include <cstdlib>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    // The sync after the game, as the host's helper starts it (MACHLATOR_CLOUD_HELPER).
    if (argc > 1 && std::strcmp(argv[1], "--cloud-sync-exit") == 0) {
        return machlator::linux_host::cloud_sync_exit(argc, argv);
    }
    if (argc < 5) return 2;
    setenv("FAKE_MODE", argv[2], 1);
    // Steam's Stop from the stand-in Steam client (FAKE_MODE stop_in_put), or before the start sync (FAKE_QUIT_START).
    signal(SIGUSR1, [](int) { machlator::linux_host::cloud_quit_requested(); });
    if (std::getenv("FAKE_QUIT_START")) machlator::linux_host::cloud_quit_requested();
    machlator::linux_host::cloud_pull(argv[1]);
    if (std::system(argv[4]) != 0) return 3;
    setenv("FAKE_MODE", argv[3], 1);
    // Steam's Stop before the push.
    if (std::getenv("FAKE_QUIT")) machlator::linux_host::cloud_quit_requested();
    machlator::linux_host::cloud_push();
    // What the game still does after it, before its process ends.
    if (const char* late = std::getenv("FAKE_AT_END")) {
        if (std::system(late) != 0) return 3;
    }
    return 0;
}
