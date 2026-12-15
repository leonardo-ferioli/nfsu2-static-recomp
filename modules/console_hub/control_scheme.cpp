#include "control_scheme.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace nfsu2::consolehub {
namespace {

bool equal_ignoring_case(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

// Every build of the game references this one texture for the pad drawing; each platform's texture pack holds its own image under the name.
constexpr std::string_view kPadImage = "Loading_controller_ps2.tga";

// ---- the presets, as the discs hold them (console_controls.inc, written by tools/console_controls.py) -------------------------------------

struct TableRow {
    int callout;
    ControlLabel columns[kControlTypes];   // one per control type, 0..8
};

namespace tables {
using enum ControlLabel;
#define CONTROL_TABLE_BEGIN(layout, address) constexpr TableRow layout##_rows[] = {
#define CONTROL_ROW(callout, ...) {callout, {__VA_ARGS__}},
#define CONTROL_TABLE_END };
#define CONTROL_HASHES_BEGIN(layout)
#define CONTROL_HASH_ROW(callout, ...)
#define CONTROL_HASHES_END
#include "console_controls.inc"
#undef CONTROL_TABLE_END
#undef CONTROL_ROW
#undef CONTROL_TABLE_BEGIN
#undef CONTROL_HASHES_BEGIN
#undef CONTROL_HASH_ROW
#undef CONTROL_HASHES_END

// The same tables as the language keys the game sets on the callouts.
#define CONTROL_TABLE_BEGIN(layout, address)
#define CONTROL_ROW(callout, ...)
#define CONTROL_TABLE_END
#define CONTROL_HASHES_BEGIN(layout) constexpr uint32_t layout##_keys[][kControlTypes] = {
#define CONTROL_HASH_ROW(callout, ...) {__VA_ARGS__},
#define CONTROL_HASHES_END };
#include "console_controls.inc"
#undef CONTROL_TABLE_END
#undef CONTROL_ROW
#undef CONTROL_TABLE_BEGIN
#undef CONTROL_HASHES_BEGIN
#undef CONTROL_HASH_ROW
#undef CONTROL_HASHES_END
}  // namespace tables

static_assert(std::size(tables::playstation_keys) == kCallouts, "the PlayStation keys have one row per callout");
static_assert(std::size(tables::xbox_keys) == kCallouts, "the Xbox keys have one row per callout");

static_assert(std::size(tables::playstation_rows) == kCallouts, "the PlayStation table has one row per callout");
static_assert(std::size(tables::xbox_rows) == kCallouts, "the Xbox table has one row per callout");

// ---- which button each callout points at, followed line by line on the disc's own pad drawings (DYNTEX) ---------------------------------

constexpr std::array<PadButton, kCallouts> kPlayStationCallouts = {
    PadButton::trigger_left,    // 1  L2
    PadButton::shoulder_left,   // 2  L1
    PadButton::dpad_up,         // 3
    PadButton::dpad_left,       // 4
    PadButton::dpad_down,       // 5
    PadButton::dpad_right,      // 6
    PadButton::left_stick,      // 7
    PadButton::trigger_right,   // 8  R2
    PadButton::shoulder_right,  // 9  R1
    PadButton::face_north,      // 10 Triangle
    PadButton::face_east,       // 11 Circle
    PadButton::face_south,      // 12 Cross
    PadButton::face_west,       // 13 Square
    PadButton::right_stick,     // 14
};

constexpr std::array<PadButton, kCallouts> kXboxCallouts = {   // the Controller S
    PadButton::trigger_left,    // 1  left trigger
    PadButton::left_stick,      // 2
    PadButton::dpad_up,         // 3
    PadButton::dpad_left,       // 4
    PadButton::dpad_down,       // 5
    PadButton::dpad_right,      // 6
    PadButton::right_stick,     // 7
    PadButton::trigger_right,   // 8  right trigger
    PadButton::face_north,      // 9  Y
    PadButton::face_east,       // 10 B
    PadButton::shoulder_right,  // 11 Black
    PadButton::shoulder_left,   // 12 White
    PadButton::face_south,      // 13 A
    PadButton::face_west,       // 14 X
};

// The actions a callout's text stands for. A stick that accelerates and brakes holds both; "Not Used" holds none.
int actions_of(ControlLabel label, DriveAction out[2]) {
    switch (label) {
        case ControlLabel::accelerate: out[0] = DriveAction::accelerate; return 1;
        case ControlLabel::brake_reverse: out[0] = DriveAction::brake_reverse; return 1;
        case ControlLabel::handbrake: out[0] = DriveAction::handbrake; return 1;
        case ControlLabel::nitrous: out[0] = DriveAction::nitrous; return 1;
        case ControlLabel::look_back: out[0] = DriveAction::look_back; return 1;
        case ControlLabel::shift_up: out[0] = DriveAction::shift_up; return 1;
        case ControlLabel::shift_down: out[0] = DriveAction::shift_down; return 1;
        case ControlLabel::camera: out[0] = DriveAction::camera; return 1;
        case ControlLabel::world_map: out[0] = DriveAction::world_map; return 1;
        case ControlLabel::race_stats: out[0] = DriveAction::race_stats; return 1;
        case ControlLabel::sms: out[0] = DriveAction::sms; return 1;
        case ControlLabel::engage: out[0] = DriveAction::engage; return 1;
        case ControlLabel::steer: out[0] = DriveAction::steer_left; out[1] = DriveAction::steer_right; return 2;
        case ControlLabel::stick_accelerate_brake: out[0] = DriveAction::accelerate; out[1] = DriveAction::brake_reverse; return 2;
        case ControlLabel::stick_shift: out[0] = DriveAction::shift_up; out[1] = DriveAction::shift_down; return 2;
        case ControlLabel::not_used: break;
    }
    return 0;
}

bool is_stick(PadButton button) { return button == PadButton::left_stick || button == PadButton::right_stick; }

// One configuration of one console, from the disc's table. Buttons first and sticks after, so an action held by both (the PlayStation's
// Cross and its right stick both accelerate) reads as its button.
std::vector<ActionBinding> console_bindings(PadLayout layout, int control_type) {
    const auto& callouts = layout == PadLayout::playstation ? kPlayStationCallouts : kXboxCallouts;
    std::vector<ActionBinding> bindings;
    for (const bool sticks : {false, true}) {
        for (int callout = 1; callout <= kCallouts; ++callout) {
            const PadButton button = callouts[callout - 1];
            if (is_stick(button) != sticks) continue;
            DriveAction actions[2];
            const int count = actions_of(preset_label(layout, callout, control_type), actions);
            for (int i = 0; i < count; ++i) bindings.push_back({actions[i], button});
        }
    }
    // Not in the tables, since the screen does not draw them: Start pauses, and the menus take each console's own accept and back.
    bindings.push_back({DriveAction::pause, PadButton::start});
    bindings.push_back({DriveAction::accept, PadButton::face_south});   // Cross / A
    bindings.push_back({DriveAction::back, layout == PadLayout::playstation ? PadButton::face_north : PadButton::face_east});   // Triangle / B
    return bindings;
}

// The PC game's own default for an unknown pad with eight buttons or more: SPEED2.EXE, function 0x5c11a0, read statically out of the translated
// code (nfsu2-joystick-mapping.md, section 4, marked as read in code). The numbers are DirectInput buttons; the game's b0 is button_1 here.
// What it does NOT bind is kept unbound on purpose, because that is what the game does: Pause, Engage, World Map and SMS sit on no button for an
// unknown pad with six buttons or more. Buttons 9 and 10 hold the hydraulics, which this module has no action for.
// Two parts are inferred rather than read: accept on button 1 (the front end puts action 31 there, whose meaning is not verified) and
// accelerating on the negative side of the combined Rz axis (the digital buttons below are the read part).
const std::vector<ActionBinding>& pc_executable_default() {
    static const std::vector<ActionBinding> bindings = {
        {DriveAction::brake_reverse, PadButton::button_1},      // b0
        {DriveAction::accelerate, PadButton::button_2},         // b1
        {DriveAction::look_back, PadButton::button_3},          // b2
        {DriveAction::camera, PadButton::button_4},             // b3
        {DriveAction::nitrous, PadButton::button_5},            // b4
        {DriveAction::handbrake, PadButton::button_6},          // b5
        {DriveAction::shift_down, PadButton::button_7},         // b6
        {DriveAction::shift_up, PadButton::button_8},           // b7
        {DriveAction::steer_left, PadButton::dpad_left},        // POV left (and the X axis)
        {DriveAction::steer_right, PadButton::dpad_right},      // POV right (and the X axis)
        {DriveAction::accept, PadButton::button_1},             // front end: b0 -> action 31 [inferred meaning]
        {DriveAction::back, PadButton::button_2},               // front end: b1 -> action 34, back / Esc
        // pause: no button. The game gives none to an unknown pad.
    };
    return bindings;
}

struct ActionName {
    DriveAction action;
    const char* key;
    const char* display;
};

// The display names are the game's own, as its language files write them.
constexpr ActionName kActionNames[] = {
    {DriveAction::accelerate, "accelerate", "Accelerate"},
    {DriveAction::brake_reverse, "brake_reverse", "Brake / Reverse"},
    {DriveAction::handbrake, "handbrake", "Handbrake"},
    {DriveAction::nitrous, "nitrous", "Nitrous"},
    {DriveAction::look_back, "look_back", "Look Back"},
    {DriveAction::shift_up, "shift_up", "Shift Up"},
    {DriveAction::shift_down, "shift_down", "Shift Down"},
    {DriveAction::steer_left, "steer_left", "Steer"},
    {DriveAction::steer_right, "steer_right", "Steer"},
    {DriveAction::camera, "camera", "Change Camera"},
    {DriveAction::pause, "pause", "Pause"},
    {DriveAction::accept, "accept", "Accept"},
    {DriveAction::back, "back", "Back"},
    {DriveAction::engage, "engage", "Enter Shop / Challenge Opponent"},
    {DriveAction::world_map, "world_map", "World Map"},
    {DriveAction::race_stats, "race_stats", "Career Statistics"},
    {DriveAction::sms, "sms", "Display SMS"},
};

struct ButtonLabels {
    PadButton button;
    const char* playstation;
    const char* xbox;
};

// What is printed on each pad.
constexpr ButtonLabels kButtonLabels[] = {
    {PadButton::face_south, "Cross", "A"},
    {PadButton::face_east, "Circle", "B"},
    {PadButton::face_west, "Square", "X"},
    {PadButton::face_north, "Triangle", "Y"},
    {PadButton::shoulder_left, "L1", "White"},
    {PadButton::shoulder_right, "R1", "Black"},
    {PadButton::trigger_left, "L2", "Left Trigger"},
    {PadButton::trigger_right, "R2", "Right Trigger"},
    {PadButton::stick_left, "L3", "Left Stick Press"},
    {PadButton::stick_right, "R3", "Right Stick Press"},
    {PadButton::start, "Start", "Start"},
    {PadButton::select_back, "Select", "Back"},
    {PadButton::dpad_up, "D-Pad Up", "D-Pad Up"},
    {PadButton::dpad_down, "D-Pad Down", "D-Pad Down"},
    {PadButton::dpad_left, "D-Pad Left", "D-Pad Left"},
    {PadButton::dpad_right, "D-Pad Right", "D-Pad Right"},
    {PadButton::left_stick, "Left Stick", "Left Stick"},
    {PadButton::right_stick, "Right Stick", "Right Stick"},
    // A numbered DirectInput button reads the same on any pad: its place on the pad is the driver's, not the game's.
    {PadButton::button_1, "Button 1", "Button 1"},
    {PadButton::button_2, "Button 2", "Button 2"},
    {PadButton::button_3, "Button 3", "Button 3"},
    {PadButton::button_4, "Button 4", "Button 4"},
    {PadButton::button_5, "Button 5", "Button 5"},
    {PadButton::button_6, "Button 6", "Button 6"},
    {PadButton::button_7, "Button 7", "Button 7"},
    {PadButton::button_8, "Button 8", "Button 8"},
    {PadButton::button_9, "Button 9", "Button 9"},
    {PadButton::button_10, "Button 10", "Button 10"},
    {PadButton::none, "-", "-"},
};

constexpr std::string_view kSchemeKeys[2][kSchemeTypes] = {
    {"ps2_config_1", "ps2_config_2", "ps2_config_3", "ps2_config_4", "ps2_config_5"},
    {"xbox_config_1", "xbox_config_2", "xbox_config_3", "xbox_config_4", "xbox_config_5"},
};
constexpr std::string_view kSchemeNames[2][kSchemeTypes] = {
    {"PlayStation 2 - Configuracion 1", "PlayStation 2 - Configuracion 2", "PlayStation 2 - Configuracion 3",
     "PlayStation 2 - Configuracion 4", "PlayStation 2 - Configuracion 5"},
    {"Xbox - Configuracion 1", "Xbox - Configuracion 2", "Xbox - Configuracion 3", "Xbox - Configuracion 4", "Xbox - Configuracion 5"},
};

}  // namespace

bool steers_with_dpad(int control_type) { return control_type >= kFirstDpadType && control_type < kControlTypes; }

int shown_number(int control_type) {
    if (control_type < 0 || control_type >= kControlTypes) return 0;
    if (control_type == kFirstDpadType - 1) return kFirstDpadType;   // type 4
    return control_type % kFirstDpadType + 1;
}

ControlLabel preset_label(PadLayout layout, int callout, int control_type) {
    if (callout < 1 || callout > kCallouts || control_type < 0 || control_type >= kControlTypes) return ControlLabel::not_used;
    const TableRow* rows = layout == PadLayout::playstation ? tables::playstation_rows : tables::xbox_rows;
    return rows[callout - 1].columns[control_type];
}

uint32_t preset_label_key(PadLayout layout, int callout, int control_type) {
    if (callout < 1 || callout > kCallouts || control_type < 0 || control_type >= kControlTypes) return 0;
    return (layout == PadLayout::playstation ? tables::playstation_keys : tables::xbox_keys)[callout - 1][control_type];
}

PadButton callout_button(PadLayout layout, int callout) {
    if (callout < 1 || callout > kCallouts) return PadButton::none;
    return (layout == PadLayout::playstation ? kPlayStationCallouts : kXboxCallouts)[callout - 1];
}

const char* name(DriveAction action) {
    for (const ActionName& entry : kActionNames) {
        if (entry.action == action) return entry.key;
    }
    return "accelerate";
}

const char* display_name(DriveAction action) {
    for (const ActionName& entry : kActionNames) {
        if (entry.action == action) return entry.display;
    }
    return "Accelerate";
}

const char* button_label(PadButton button, GlyphSet glyphs) {
    for (const ButtonLabels& entry : kButtonLabels) {
        if (entry.button != button) continue;
        return glyphs == GlyphSet::playstation ? entry.playstation : entry.xbox;
    }
    return "-";
}

const char* name(SchemeSource source) {
    switch (source) {
        case SchemeSource::pc_executable: return "del exe de PC (estatico, sin probar con mando)";
        case SchemeSource::from_disc: return "del disco";
        case SchemeSource::user: return "del usuario";
        case SchemeSource::port_default: break;
    }
    return "por defecto del port (sin confirmar)";
}

PadButton ControlScheme::button_for(DriveAction action) const {
    for (const ActionBinding& binding : bindings) {
        if (binding.action == action) return binding.button;
    }
    return PadButton::none;
}

const std::vector<ControlScheme>& control_schemes() {
    static const std::vector<ControlScheme> schemes = [] {
        std::vector<ControlScheme> out;
        for (const PadLayout layout : {PadLayout::playstation, PadLayout::xbox}) {
            const int which = layout == PadLayout::playstation ? 0 : 1;
            for (int type = 0; type < kSchemeTypes; ++type) {
                ControlScheme scheme;
                scheme.key = kSchemeKeys[which][type];
                scheme.display = kSchemeNames[which][type];
                scheme.platform = layout == PadLayout::playstation ? ConsolePlatform::ps2 : ConsolePlatform::xbox;
                scheme.source = SchemeSource::from_disc;
                scheme.pad_image = kPadImage;
                scheme.control_type = type;
                // The user's own captures of the PlayStation 2 game show types 1 to 3 (0 to 2), steering with the stick.
                scheme.seen_on_screen = layout == PadLayout::playstation && type <= 2;
                scheme.bindings = console_bindings(layout, type);
                out.push_back(std::move(scheme));
            }
        }
        ControlScheme pc;
        pc.key = "pc_exe";
        pc.display = "PC";
        pc.platform = ConsolePlatform::pc;
        pc.source = SchemeSource::pc_executable;
        pc.pad_image = kPadImage;
        pc.bindings = pc_executable_default();
        out.push_back(std::move(pc));
        return out;
    }();
    return schemes;
}

std::vector<const ControlScheme*> schemes_for(ConsolePlatform platform) {
    std::vector<const ControlScheme*> out;
    for (const ControlScheme& scheme : control_schemes()) {
        if (scheme.platform == platform) out.push_back(&scheme);
    }
    return out;
}

const ControlScheme* find_scheme(std::string_view key) {
    for (const ControlScheme& scheme : control_schemes()) {
        if (equal_ignoring_case(scheme.key, key)) return &scheme;
    }
    return nullptr;
}

const ControlScheme* scheme_for_pad(PadFamily family, ConsolePlatform profile) {
    // A pad brings up its console's first configuration, which is what the game itself starts a new profile on.
    switch (family) {
        case PadFamily::playstation: return find_scheme("ps2_config_1");
        case PadFamily::xbox: return find_scheme("xbox_config_1");
        case PadFamily::unknown: break;
    }
    // No pad says what it is: the profile decides, so the skin and the prompts agree.
    switch (profile) {
        case ConsolePlatform::ps2: return find_scheme("ps2_config_1");
        case ConsolePlatform::xbox: return find_scheme("xbox_config_1");
        case ConsolePlatform::pc: break;
    }
    return find_scheme("pc_exe");
}

SchemeChooser::SchemeChooser(ConsolePlatform profile, PadFamily family) : profile_(profile), family_(family) {
    decide();
}

bool SchemeChooser::decide() {
    const ControlScheme* before = scheme_;
    scheme_ = scheme_for_pad(family_, profile_);
    reason_ = family_ == PadFamily::playstation ? "mando de PlayStation conectado"
              : family_ == PadFamily::xbox      ? "mando de Xbox conectado"
                                                : "sin mando reconocido: el del perfil";
    return scheme_ != before;
}

bool SchemeChooser::on_pads(const std::vector<PadDescription>& pads) {
    PadFamily found = PadFamily::unknown;
    for (const PadDescription& pad : pads) {
        if (!pad.connected) continue;
        const PadFamily family = family_of(pad);
        if (family != PadFamily::unknown) found = family;
    }
    // Which pad is plugged in is tracked even while the user holds a scheme of their own, so that letting go of it follows the pad that is there
    // now rather than the one that was there when they took over.
    family_ = found;
    if (chosen_by_user_) return false;   // their choice is not overridden by plugging a pad in
    return decide();
}

bool SchemeChooser::on_profile(ConsolePlatform profile) {
    profile_ = profile;
    if (chosen_by_user_) return false;
    return decide();
}

bool SchemeChooser::choose(std::string_view key) {
    const ControlScheme* picked = find_scheme(key);
    if (picked == nullptr) return false;
    const bool changed = picked != scheme_ || !chosen_by_user_;
    scheme_ = picked;
    chosen_by_user_ = true;
    reason_ = "elegido en ajustes";
    return changed;
}

bool SchemeChooser::follow_pad_again() {
    if (!chosen_by_user_) return false;
    chosen_by_user_ = false;
    decide();
    return true;
}

}  // namespace nfsu2::consolehub
