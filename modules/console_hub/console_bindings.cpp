#include "console_bindings.hpp"

#include <cstdlib>
#include <sstream>

namespace nfsu2::consolehub {
namespace {
bool ends_with(std::string_view text, std::string_view end) { return text.size() >= end.size() && text.substr(text.size() - end.size()) == end; }
}  // namespace

std::vector<ControlRecord> read_controls(std::string_view text) {
    std::vector<ControlRecord> out;
    std::istringstream lines{std::string(text)};
    for (std::string line; std::getline(lines, line);) {
        std::istringstream words(line);
        std::string name, configurations, place, how;
        if (!(words >> name >> configurations >> place >> how) || name.rfind("JOY_EVENT_", 0) != 0) continue;
        ControlRecord record;
        record.action = name;
        std::istringstream list(configurations);
        for (std::string one; std::getline(list, one, ',');) record.configurations.push_back(std::atoi(one.c_str()));
        record.place = uint32_t(std::strtoul(place.c_str(), nullptr, 16));
        record.menus = (std::strtoul(how.c_str(), nullptr, 16) >> 16 & 0xff) != 0;
        out.push_back(std::move(record));
    }
    return out;
}

// The place's third byte is where the console's code looks in the pad's state.
PadPlace pad_place(ConsolePlatform console, uint32_t place) {
    using Kind = PadPlace::Kind;
    const int at = int((place >> 16) & 0xff);
    if (console == ConsolePlatform::ps2) {
        // The DualShock's own report from bit 0x10 on (Select L3 R3 Start, d-pad up right down left, L2 R2 L1 R1, triangle circle cross square),
        // and from 0x40 on the pressures, eight bits each (right left up down, triangle circle cross square, L1 R1 L2 R2).
        static constexpr PadPlace bits[16] = {{Kind::button, 6}, {Kind::button, 8}, {Kind::button, 9}, {Kind::button, 7},
                                              {Kind::dpad, 1}, {Kind::dpad, 3}, {Kind::dpad, 0}, {Kind::dpad, 2},
                                              {Kind::trigger, 0}, {Kind::trigger, 1}, {Kind::button, 4}, {Kind::button, 5},
                                              {Kind::button, 3}, {Kind::button, 1}, {Kind::button, 0}, {Kind::button, 2}};
        static constexpr int pressures[12] = {5, 7, 4, 6, 12, 13, 14, 15, 10, 11, 8, 9};   // as bits above
        if (at >= 0x10 && at < 0x20) return bits[at - 0x10];
        if (at >= 0x40 && at < 0xa0 && at % 8 == 0) return bits[pressures[(at - 0x40) / 8]];
        return {};
    }
    // XINPUT_GAMEPAD of the first Xbox: a half word of digital buttons (bits 0..7: d-pad up down left right, Start, Back, L3, R3), then a byte
    // each for A B X Y Black White and the triggers.
    static constexpr PadPlace digital[8] = {{Kind::dpad, 1}, {Kind::dpad, 0}, {Kind::dpad, 2}, {Kind::dpad, 3},
                                            {Kind::button, 7}, {Kind::button, 6}, {Kind::button, 8}, {Kind::button, 9}};
    static constexpr PadPlace analog[8] = {{Kind::button, 0}, {Kind::button, 1}, {Kind::button, 2}, {Kind::button, 3},
                                           {Kind::button, 5}, {Kind::button, 4}, {Kind::trigger, 0}, {Kind::trigger, 1}};
    if (at >= 1 && at <= 8) return digital[at - 1];
    if (at >= 0x10 && at < 0x50 && at % 8 == 0) return analog[(at - 0x10) / 8];
    return {};
}

std::string_view plain_action(std::string_view name) {
    for (std::string_view end : {std::string_view("_ALTERNATE"), std::string_view("_ANALOG")})
        if (ends_with(name, end)) name.remove_suffix(end.size());
    return name;
}

PadAssignment assign(ConsolePlatform console, const std::vector<ControlRecord>& records, int configuration, const std::vector<PcAction>& actions) {
    PadAssignment out;
    for (const ControlRecord& record : records) {
        bool holds = false;
        for (int c : record.configurations) holds = holds || c == -1 || c == configuration;
        if (!holds || record.menus) continue;
        // The developers' own, still in the tables: a debug camera and two editors, on the same buttons.
        if (record.action.find("_DEBUG_") != std::string::npos || record.action.find("_EDITOR_") != std::string::npos) continue;
        const std::string_view name = plain_action(record.action);
        uint32_t number = 0;
        for (const PcAction& action : actions)
            if (action.name == name) { number = action.number; break; }
        if (!number) continue;
        const PadPlace place = pad_place(console, record.place);
        uint32_t* slot = nullptr;
        switch (place.kind) {
        case PadPlace::Kind::button: slot = &out.buttons[place.index]; break;
        case PadPlace::Kind::dpad: slot = &out.dpad[place.index]; break;
        case PadPlace::Kind::trigger: slot = place.index ? &out.right_trigger : &out.left_trigger; break;
        case PadPlace::Kind::none: break;
        }
        if (!slot || *slot) continue;
        *slot = number;
        ++out.bound;
    }
    return out;
}

}  // namespace nfsu2::consolehub
