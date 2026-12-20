// Steam Input's layout files (runtime/frameworks/steam_input_layout.hpp). No device, no runtime:
//   g++ -std=c++20 -O1 -o steam_input_test tests/test_steam_input/steam_input_test.cpp && ./steam_input_test
// With the folder of a game's own files (steam_input_manifest.vdf and its layouts) as the argument, those are read too.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include "../../runtime/frameworks/steam_input_layout.hpp"

using namespace machlator::frameworks::steam_input;

namespace {
int g_checks = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    std::exit(1);
}
bool near(float a, float b) { return std::fabs(a - b) < 0.002f; }
constexpr int64_t ms = 1'000'000;

const char* kLayout = R"(// a comment
"controller_mappings"
{
    "version" "3"
    "actions"
    {
        "Menu" { "StickPadGyro" { "Cursor" { "input_mode" "joystick_move" } } "Button" { "SELECT" "#s" "back" "#b" } }
        "Walk"
        {
            "StickPadGyro" { "Move" { } "Camera" { } }
            "AnalogTrigger" { "Gas" "#g" }
            "Button" { "jump" "#j" "fire" "#f" "select" "#again" "hold" "#h" }
        }
    }
    "action_layers" { "Quick" { "set_layer" "1" "Button" { "pick" "#p" } } }
    "group" { "id" "0" "mode" "four_buttons" "inputs" {
        "button_a" { "activators" { "Full_Press" { "bindings" { "binding" "game_action Menu SELECT, , " } } } }
        "button_b" { "activators" { "Full_Press" { "bindings" { "binding" "game_action Menu back, , " } } } } } }
    "group" { "id" "1" "mode" "joystick_move" "inputs" { } "gameactions" { "Menu" "Cursor" } }
    "group" { "id" "2" "mode" "four_buttons" "inputs" {
        "button_a" { "activators" { "Full_Press" { "bindings" { "binding" "game_action Walk jump, , " "binding" "game_action Walk select, , " } } } }
        "button_x" { "activators" { "Long_Press" { "bindings" { "binding" "game_action Walk hold, , " } } "Double_Press" { "bindings" { "binding" "game_action Walk jump, , " } } } }
        "button_y" { "activators" { "Full_Press" { "bindings" { "binding" "xinput_button Y, , " } } } } } }
    "group" { "id" "3" "mode" "trigger" "inputs" {
        "edge" { "activators" { "Full_Press" { "bindings" { "binding" "game_action Walk fire, , " } } } } } }
    "group" { "id" "4" "mode" "joystick_move" "inputs" { } "settings" { "deadzone_inner_radius" "8192" "deadzone_outer_radius" "24575" } "gameactions" { "Walk" "Move" } }
    "group" { "id" "5" "mode" "trigger" "inputs" { } "gameactions" { "Walk" "Gas" } }
    "group" { "id" "6" "mode" "four_buttons" "inputs" {
        "button_a" { "activators" { "Full_Press" { "bindings" { "binding" "game_action Quick pick, , " } } } } } }
    "group" { "id" "7" "mode" "switches" "inputs" {
        "button_escape" { "activators" { "Full_Press" { "bindings" { "binding" "game_action Walk fire, , " } } } }
        "right_bumper" { "activators" { "Full_Press" { "bindings" { "binding" "game_action_analog Walk Gas, , " } } } } } }
    "preset" { "id" "0" "name" "Menu" "group_source_bindings" { "0" "button_diamond active" "1" "joystick active" "2" "button_diamond inactive" } }
    "preset" { "id" "1" "name" "Walk" "group_source_bindings" { "2" "button_diamond active" "3" "right_trigger active" "4" "joystick active" "5" "left_trigger active" "7" "switch active" "6" "button_diamond active modeshift" } }
    "preset" { "id" "2" "name" "Quick" "group_source_bindings" { "6" "button_diamond active" } }
    "settings" { "left_trackpad_mode" "0" }
}
)";

std::string file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

void made_up_layout() {
    Layout l;
    check(l.load(kLayout), "the layout is read");
    check(l.sets.size() == 3 && l.sets[2].layer && !l.sets[0].layer, "two sets and a layer");
    check(l.set_index("MENU") == 0 && l.set_index("walk") == 1 && l.set_index("none") == -1, "sets by name");
    check(l.skipped == 1, "one activator not known");
    const auto d = [&](const char* n) { return Layout::index_of(l.digital, n); };
    const auto a = [&](const char* n) { return Layout::index_of(l.analog, n); };
    check(d("Select") == d("SELECT") && d("jump") >= 0 && d("nothing") == -1 && a("gas") >= 0 && a("move") >= 0, "actions by name");

    Evaluator e;
    e.set_layout(&l);
    check(e.active_set() == 0, "the first set until the game names one");
    Pad p;
    e.feed(p, 0);
    check(!e.digital(d("select")).down && e.digital(d("select")).bound, "bound and up");
    check(!e.digital(d("jump")).bound, "not bound in this set");
    p.a = true;
    e.feed(p, 1 * ms);
    check(e.digital(d("select")).down && !e.digital(d("back")).down, "A is select in the menu");
    check(!e.activate_set(0) && e.activate_set(1) && !e.activate_set(9), "sets change");
    check(e.digital(d("jump")).down && e.digital(d("select")).down, "one button, two actions");
    e.activate_layer(2);
    check(e.digital(d("pick")).down && !e.digital(d("jump")).down && !e.digital(d("jump")).bound, "a layer takes the button");
    p = Pad{};
    p.start = true;
    e.feed(p, 2 * ms);
    check(e.digital(d("fire")).down, "a button the layer does not bind stays the set's");
    e.deactivate_layer(2);
    p = Pad{};
    p.a = true;
    e.feed(p, 3 * ms);
    check(e.digital(d("jump")).down, "the set's again");

    p = Pad{};
    p.x = true;
    e.feed(p, 100 * ms);
    check(!e.digital(d("hold")).down && e.digital(d("hold")).bound, "a long press is not down at once");
    e.feed(p, 600 * ms);
    check(e.digital(d("hold")).down, "and is after a while");

    p = Pad{};
    p.rt = 0.35f;
    e.feed(p, 700 * ms);
    check(e.digital(d("fire")).down, "the trigger's edge");
    p = Pad{};
    p.lx = 0.2f;
    e.feed(p, 701 * ms);
    AnalogValue v = e.analog(a("move"));
    check(v.bound && v.x == 0.0f && v.mode == kModeJoystickMove, "inside the dead zone");
    p.lx = -0.5f;
    e.feed(p, 702 * ms);
    v = e.analog(a("move"));
    check(near(v.x, -0.5f) && v.y == 0.0f, "half way between the two radii");
    p.lx = 0.0f;
    p.ly = 1.0f;
    e.feed(p, 703 * ms);
    check(near(e.analog(a("move")).y, 1.0f), "up is +y, at most 1");
    check(!e.analog(a("camera")).bound && !e.analog(a("cursor")).bound, "analog actions of no group here");
    p = Pad{};
    p.lt = 0.25f;
    e.feed(p, 704 * ms);
    v = e.analog(a("gas"));
    check(v.bound && near(v.x, 0.25f) && v.mode == kModeTrigger, "a trigger as an analog action");
    p.rb = true;
    e.feed(p, 705 * ms);
    check(near(e.analog(a("gas")).x, 1.0f), "a button that drives it");

    int o[8] = {};
    check(e.digital_origins(1, d("jump"), o, 8) == 1 && o[0] == 114, "jump's prompt is A");
    check(e.digital_origins(1, d("fire"), o, 8) == 2 && o[0] + o[1] == 124 + 120, "fire has two prompts");
    check(e.digital_origins(0, d("jump"), o, 8) == 0 && e.digital_origins(7, d("jump"), o, 8) == 0, "none in another set");
    check(e.analog_origins(1, a("move"), o, 8) == 1 && o[0] == 126, "the left stick");

    Layout bad;
    check(!bad.load("\"controller_mappings\" { \"actions\" {"), "a cut file is refused");
    check(!bad.load("") && !bad.load("{}") && !bad.load("\"other\" { \"a\" \"b\" }"), "other text is refused");
    Evaluator none;
    none.feed(p, 0);
    check(!none.digital(0).bound && !none.analog(0).bound && none.digital_origins(0, 0, o, 8) == 0, "no layout, no answers");
}

void game_files(const std::string& dir) {
    const std::string name = layout_path_from_manifest(file(dir + "/steam_input_manifest.vdf"));
    check(name == "controller_xboxone.vdf", "the manifest's Xbox One layout");
    Layout l;
    check(l.load(file(dir + "/" + name)), "the game's layout is read");
    size_t n = 0;
    for (const ActionSet& s : l.sets) {
        n += s.bindings.size() + s.analogs.size();
        std::printf("  %-22s%s %zu buttons, %zu analog\n", s.name.c_str(), s.layer ? " (layer)" : "", s.bindings.size(), s.analogs.size());
        check(!s.bindings.empty(), "every set has buttons");
    }
    std::printf("  %zu button and %zu analog actions, %zu bindings, %d left out\n", l.digital.size(), l.analog.size(), n, l.skipped);
    check(l.sets.size() == 14 && l.skipped == 0, "seven sets, seven layers, nothing left out");
    Evaluator e;
    e.set_layout(&l);
    const auto d = [&](const char* s) { return Layout::index_of(l.digital, s); };
    const auto a = [&](const char* s) { return Layout::index_of(l.analog, s); };
    Pad p;
    p.a = true;
    p.lx = 1.0f;
    e.activate_set(l.set_index("FRONTEND"));
    e.feed(p, 0);
    check(e.digital(d("SELECT")).down && e.analog(a("Cursor")).x > 0.9f, "menu: A selects, the stick moves the cursor");
    e.activate_set(l.set_index("OnFootControls"));
    e.feed(p, 1);
    check(e.digital(d("jump")).down && !e.digital(d("SELECT")).down && e.analog(a("Move")).x > 0.9f, "on foot: A jumps, the stick walks");
    e.activate_layer(l.set_index("OnFootQuickMenu"));
    check(e.digital(d("SELECT")).down && e.digital(d("jump")).down, "the quick menu's A");
    p = Pad{};
    p.rt = 1.0f;
    e.activate_set(l.set_index("ShipControls"));
    e.feed(p, 2);
    check(e.analog(a("acceleration")).x > 0.99f, "ship: the right trigger accelerates");
    p = Pad{};
    p.start = true;
    e.feed(p, 3);
    check(e.digital(d("pause_menu")).down, "ship: Menu is the pause menu");
}
}  // namespace

int main(int argc, char** argv) {
    made_up_layout();
    if (argc > 1) game_files(argv[1]);
    std::printf("%d checks ok\n", g_checks);
    return 0;
}
