#pragma once

#include <string>
#include <vector>

namespace machlator::frameworks {

// What the Steam client knows of a game and this offline interface cannot find out by itself. A game profile sets it in
// its prepare() (runtime/profiles/<id>); without one everything is empty and the game gets only what it asks for.
struct SteamInputDefaults {
    // The action manifest the game ships but leaves to the client to load, relative to its working directory. Loaded at
    // Init when the game has named none itself; one it names later replaces it.
    std::string manifest;
    // Analog actions the game reads in screen coordinates (down positive), where the pad's stick gives up as positive.
    std::vector<std::string> screen_y_actions;
    // Action sets in which either trigger is the primary mouse button: the game's mouse-driven menus.
    std::vector<std::string> trigger_click_sets;
};
void set_steam_input_defaults(SteamInputDefaults defaults);

// ISteamInput of the offline Steam API (steam_input.cpp): the launcher's pad under the layout file the game ships.
inline constexpr int kSteamInputMethods = 48;  // SteamInput006
// The interface object for a version string; nullptr for a version whose methods are laid out differently.
void* steam_input_interface(const char* version);
// The flat C functions (SteamAPI_ISteamInput_<name>), 0 .. kSteamInputMethods - 1.
struct SteamInputExport {
    const char* name;
    void* fn;
};
SteamInputExport steam_input_export(int i);
// SteamAPI_RegisterCallback / UnregisterCallback / RunCallbacks for Steam Input's own notices (2801 - 2804). false: not one.
bool steam_input_register_callback(void* object, int id);
void steam_input_unregister_callback(void* object);
void steam_input_run_callbacks();

}  // namespace machlator::frameworks
