#pragma once

namespace machlator::frameworks {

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
