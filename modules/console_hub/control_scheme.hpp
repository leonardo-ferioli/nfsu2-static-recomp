// The native control schemes of the console versions: what each button does, which preset is in force, and the pad drawing that goes with it.
//
// Where each part of this comes from, because the three parts have very different standing:
//
//  - The actions are the game's own, read out of its language files: Accelerate, Brake / Reverse, Handbrake, Nitrous, Look Back, Shift Up,
//    Shift Down and Steer, with the settings it offers next to them (Steering Assist, Shift Assist, Vibration, Rumble Feature). Those are the names
//    the options screen shows, so they are evidence, not invention.
//  - The buttons of each pad are the hardware's: a PlayStation 2 pad has Cross, Circle, Square, Triangle, L1, L2, R1, R2, L3, R3, Start, Select and
//    the d-pad; an Xbox pad has A, B, X, Y, Black, White, the two triggers, the two stick presses, Start, Back and the d-pad.
//  - The console preset mappings are NOT taken from the discs. The console builds carry no text naming a preset (the language files of both discs
//    hold no "configuration 1/2/3" or anything like it), so the schemes are hardwired in each console executable, which is MIPS on the PlayStation 2
//    and a different build on the Xbox; neither is translated yet (XBOX_CONTROLS.md says how far the Xbox one has got). The console tables below
//    are therefore the port's own defaults, meant to be corrected against the real thing.
//  - The PC scheme IS the game's own: the default the PC executable gives an unknown pad with eight buttons or more (SPEED2.EXE, 0x5c11a0),
//    read by static analysis of the translated code. Two limits: it was never checked with a pad in hand, and it names DirectInput buttons by
//    number, so which physical button is "button 1" depends on the pad's driver. It also leaves Pause, Engage, the world map and the phone on no
//    button at all, which is the game's own gap and is kept, not filled in.
//  `source` on each scheme says which of these it is, and the options screen is free to show that.
//
// The pad drawing is real and comes from the user's own discs: every build references one texture, Loading_controller_ps2.tga, and each platform's
// texture pack holds its own image under that name, which is why switching profile switches the drawing.
//
// Plain logic: no window, no game memory, no files read here.
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

#include "console_profile.hpp"
#include "pad_family.hpp"

namespace nfsu2::consolehub {

// What the game lets a button do, named as its own options screen names it.
enum class DriveAction : uint8_t {
    accelerate, brake_reverse, handbrake, nitrous, look_back, shift_up, shift_down,
    steer_left, steer_right, camera, pause, accept, back,
};

const char* name(DriveAction);          // the key, e.g. "brake_reverse"
const char* display_name(DriveAction);  // as the game writes it, e.g. "Brake / Reverse"

// A pad's buttons, by the names printed on it. One enum covers both pads: which names are shown is the glyph set's business.
enum class PadButton : uint8_t {
    none,
    // The face buttons, in the positions a pad has them: south is the bottom one (Cross, A), east the right one (Circle, B), and so on.
    face_south, face_east, face_west, face_north,
    shoulder_left, shoulder_right,      // L1 / R1, or the Xbox pad's white and black
    trigger_left, trigger_right,        // L2 / R2, or the Xbox pad's analogue triggers
    stick_left, stick_right,            // L3 / R3
    start, select_back,
    dpad_up, dpad_down, dpad_left, dpad_right,
    left_stick, right_stick,            // the sticks themselves, for steering and looking
    // A DirectInput button by its number, counted from 1 as Windows shows it (the game's own b0 is button_1). Where it sits on the pad is the
    // driver's business, so it has no face position; the PC executable's own scheme is written in these.
    button_1, button_2, button_3, button_4, button_5, button_6, button_7, button_8, button_9, button_10,
};

// What that button is called on a given pad: "Cross" or "A", "L1" or "White", "Select" or "Back".
const char* button_label(PadButton, GlyphSet);

struct ActionBinding {
    DriveAction action = DriveAction::accelerate;
    PadButton button = PadButton::none;
};

// Where a preset's mapping comes from, so nothing here passes itself off as extracted from a disc.
enum class SchemeSource : uint8_t {
    port_default,   // this port's own table, written to match the console version; to be confirmed against the real game
    pc_executable,  // the PC game's own default, read statically out of SPEED2.EXE; never checked with a pad in hand
    from_disc,      // read out of the user's own disc
    user,           // the user changed it
};

const char* name(SchemeSource);

struct ControlScheme {
    std::string_view key;                   // "ps2_default", "xbox_default", ...
    std::string_view display;               // what the options screen shows
    ConsolePlatform platform = ConsolePlatform::pc;
    SchemeSource source = SchemeSource::port_default;
    std::string_view pad_image;             // the texture with the pad drawing, as every build names it
    std::vector<ActionBinding> bindings;

    // The button an action sits on, or PadButton::none when the scheme does not bind it.
    PadButton button_for(DriveAction) const;
};

// Every scheme the port knows, both consoles' and the PC's.
const std::vector<ControlScheme>& control_schemes();
// The schemes of one platform, in the order the options screen should list them.
std::vector<const ControlScheme*> schemes_for(ConsolePlatform);
const ControlScheme* find_scheme(std::string_view key);

// Which scheme a connected pad should bring up by itself: the user asked for the game to recognise the pad and pick without being told.
// `profile` is what is used when no pad names a family, so the PlayStation 2 skin on a keyboard still reads like a PlayStation 2.
const ControlScheme* scheme_for_pad(PadFamily, ConsolePlatform profile);

// Holds the scheme in force and follows the pads as they come and go.
class SchemeChooser {
public:
    SchemeChooser(ConsolePlatform profile, PadFamily family = PadFamily::unknown);

    const ControlScheme& scheme() const { return *scheme_; }
    PadFamily family() const { return family_; }
    bool chosen_by_user() const { return chosen_by_user_; }
    const char* reason() const { return reason_; }

    // A pad arrived or left. True when the scheme in force changed. Ignored once the user has picked one by hand.
    bool on_pads(const std::vector<PadDescription>& pads);
    // The profile was switched; what a keyboard falls back to moves with it.
    bool on_profile(ConsolePlatform profile);
    // The user picked a scheme in the options screen. False when there is no such scheme.
    bool choose(std::string_view key);
    // Back to following the pad.
    bool follow_pad_again();

private:
    bool decide();

    ConsolePlatform profile_;
    PadFamily family_;
    const ControlScheme* scheme_ = nullptr;
    bool chosen_by_user_ = false;
    const char* reason_ = "";
};

}  // namespace nfsu2::consolehub
