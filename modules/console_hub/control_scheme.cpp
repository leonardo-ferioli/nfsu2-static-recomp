#include "control_scheme.hpp"

#include <algorithm>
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

// The port's own tables, written to match how each console version plays. They are NOT read from the discs: neither console build carries text
// naming a preset, so its mapping lives in that console's executable, which this port does not translate. Correct these against the real game.
const std::vector<ActionBinding>& ps2_default() {
    static const std::vector<ActionBinding> bindings = {
        {DriveAction::accelerate, PadButton::face_south},       // Cross
        {DriveAction::brake_reverse, PadButton::face_west},     // Square
        {DriveAction::handbrake, PadButton::face_east},         // Circle
        {DriveAction::camera, PadButton::face_north},           // Triangle
        {DriveAction::nitrous, PadButton::trigger_right},       // R2
        {DriveAction::look_back, PadButton::trigger_left},      // L2
        {DriveAction::shift_up, PadButton::shoulder_right},     // R1
        {DriveAction::shift_down, PadButton::shoulder_left},    // L1
        {DriveAction::steer_left, PadButton::left_stick},
        {DriveAction::steer_right, PadButton::left_stick},
        {DriveAction::pause, PadButton::start},
        {DriveAction::accept, PadButton::face_south},            // Cross confirms on a PAL or US disc
        {DriveAction::back, PadButton::face_east},               // Circle goes back
    };
    return bindings;
}

const std::vector<ActionBinding>& xbox_default() {
    static const std::vector<ActionBinding> bindings = {
        {DriveAction::accelerate, PadButton::face_south},       // A
        {DriveAction::brake_reverse, PadButton::face_west},     // X
        {DriveAction::handbrake, PadButton::face_east},         // B
        {DriveAction::camera, PadButton::face_north},           // Y
        {DriveAction::nitrous, PadButton::trigger_right},
        {DriveAction::look_back, PadButton::trigger_left},
        {DriveAction::shift_up, PadButton::shoulder_right},     // Black
        {DriveAction::shift_down, PadButton::shoulder_left},    // White
        {DriveAction::steer_left, PadButton::left_stick},
        {DriveAction::steer_right, PadButton::left_stick},
        {DriveAction::pause, PadButton::start},
        {DriveAction::accept, PadButton::face_south},
        {DriveAction::back, PadButton::face_east},
    };
    return bindings;
}

// The PC game's own default for an unknown pad with eight buttons or more: SPEED2.EXE, function 0x5c11a0, read statically out of the translated
// code (nfsu2-joystick-mapping.md, section 4, marked as read in code). The numbers are DirectInput buttons; the game's b0 is button_1 here.
// What it does NOT bind is kept unbound on purpose, because that is what the game does: Pause, Engage, World Map and SMS sit on no button for an
// unknown pad with six buttons or more. Buttons 9 and 10 hold the hydraulics, which this module has no action for.
// Two parts are inferred rather than read, and are said so: accept on button 1 (the front end puts action 31 there, whose meaning is not
// verified) and accelerating on the negative side of the combined Rz axis (the digital buttons below are the read part).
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
    {DriveAction::camera, "camera", "Camera"},
    {DriveAction::pause, "pause", "Pause"},
    {DriveAction::accept, "accept", "Accept"},
    {DriveAction::back, "back", "Back"},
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

}  // namespace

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
    static const std::vector<ControlScheme> schemes = {
        ControlScheme{"ps2_default", "PlayStation 2", ConsolePlatform::ps2, SchemeSource::port_default, kPadImage, ps2_default()},
        ControlScheme{"xbox_default", "Xbox", ConsolePlatform::xbox, SchemeSource::port_default, kPadImage, xbox_default()},
        // The PC game's own default, not a guess: see pc_executable_default().
        ControlScheme{"pc_exe", "PC", ConsolePlatform::pc, SchemeSource::pc_executable, kPadImage, pc_executable_default()},
    };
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
    switch (family) {
        case PadFamily::playstation: return find_scheme("ps2_default");
        case PadFamily::xbox: return find_scheme("xbox_default");
        case PadFamily::unknown: break;
    }
    // No pad says what it is: the profile decides, so the skin and the prompts agree.
    switch (profile) {
        case ConsolePlatform::ps2: return find_scheme("ps2_default");
        case ConsolePlatform::xbox: return find_scheme("xbox_default");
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
