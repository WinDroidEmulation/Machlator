// Tiny Glade (Pounce Light, Steam). It ran on the core alone before this profile and still gets the same (whole_core_set,
// its own bundle id). What the profile adds is what the Steam client would know of its pad (PR 113, Sasha123453):
//
// - The game ships its Steam Input action manifest but never names it (SetInputActionManifestFilePath): the client loads
//   it from the game's Steamworks settings. Without it the game sees no Steam controller.
// - CameraPan is read in screen coordinates: down is positive, where the stick gives up as positive.
// - In its Menu set both triggers are the primary mouse button; in GameControls the layout gives them actions of their own.
//
// The right stick moving the mouse (cursor_move, absolute_mouse with os_mouse) is read from the manifest by the core.

#include <string>
#include <utility>

#include "../../frameworks/steam_input.hpp"
#include "../../game/game_profile.hpp"

namespace machlator::profiles::tinyglade {
namespace {

class TinyGladeProfile final : public game::GameProfile {
public:
    const char* id() const override { return "tinyglade"; }
    const char* bundle_id() const override { return "games.pouncelight.tinyglade"; }
    // The game ran without a profile before this one: the core gives it the same as then.
    bool whole_core_set(const game::RunnerConfig&) const override { return true; }
    const char* display_name() const override { return "Tiny Glade"; }
    // Used only when the launcher names no bundle and no executable (it always does).
    const char* bundle_name() const override { return "Tiny Glade.app"; }
    const char* executable_name() const override { return "tiny-glade"; }

    void prepare(const game::RunnerConfig&) override {
        frameworks::SteamInputDefaults d;
        d.manifest = "assets/steam-controller/steam_input_manifest.vdf";  // relative to the game's working directory
        d.screen_y_actions = {"CameraPan"};
        d.trigger_click_sets = {"Menu"};
        frameworks::set_steam_input_defaults(std::move(d));
    }
};

TinyGladeProfile g_profile;
const game::ProfileRegistration g_registration{&g_profile};

}  // namespace
}  // namespace machlator::profiles::tinyglade
