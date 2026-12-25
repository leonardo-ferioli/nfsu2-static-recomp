// The pad's driving buttons as the consoles' own code assigns them.
//
// The consoles bind each action by name (JOY_EVENT_NITRO_BOOST_ALTERNATE ...) to a place on the pad, in a table their code looks up by action and
// control configuration; tools/console_controls_table.py reads it off the user's disc into Controls_<console>.txt. The PC's build has the same table
// under the same names, with its own action numbers where the consoles have buttons, and gives a pad it does not know a fixed assignment (A brakes,
// B accelerates). Joining the two by name gives the console's assignment in the PC's numbers, with no list of keys written here; the game's hooks
// put it into the game's own assignment of the pad (mods_console_hub.cpp, pad_controls_frame).
//
// Plain logic: no game, no window.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "console_profile.hpp"

namespace nfsu2::consolehub {

struct ControlRecord {
    std::string action;                 // the name the consoles' code gives it
    std::vector<int> configurations;    // -1: all
    uint32_t place = 0;                 // what of the pad: see pad_place
    bool menus = false;                 // read in the menus, the replay and while paused, not while driving (the record's byte at +0x16)
};
// The file's lines ("name configurations place how"); those that are not one are left out.
std::vector<ControlRecord> read_controls(std::string_view text);

// A place on the pad, in the Xbox pad's order, which is what the game gets every pad of a console in.
struct PadPlace {
    enum class Kind : uint8_t { none, button, dpad, trigger } kind = Kind::none;
    int index = 0;                      // button: A B X Y LB RB Back Start L3 R3; dpad: down up left right (the game's order); trigger: left right
};
PadPlace pad_place(ConsolePlatform console, uint32_t place);

// "JOY_EVENT_THROTTLE_ANALOG_ALTERNATE" -> "JOY_EVENT_THROTTLE": the consoles' analog and second bindings of the action the PC names plainly.
std::string_view plain_action(std::string_view name);

// The first configuration of each console's standard pad (control type 1): its own code adds the type to it.
constexpr int first_configuration(ConsolePlatform console) { return console == ConsolePlatform::ps2 ? 30 : 10; }

struct PcAction { std::string name; uint32_t number = 0; };   // from the PC game's own table
struct PadAssignment {
    uint32_t buttons[10] = {};          // the action's number on each button, 0: the console leaves it free
    uint32_t dpad[4] = {};
    uint32_t left_trigger = 0, right_trigger = 0;
    int bound = 0;
};
// The table's order decides when two actions share a place, as the console's own look-up does (the hydraulics' come after the handbrake).
PadAssignment assign(ConsolePlatform console, const std::vector<ControlRecord>& records, int configuration, const std::vector<PcAction>& actions);

}  // namespace nfsu2::consolehub
