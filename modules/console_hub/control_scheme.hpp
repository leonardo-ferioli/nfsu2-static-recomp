// The native control schemes of the console versions: what each button does in each configuration, and the pad drawing that goes with it.
//
// The console versions' Controls screen offers a control type and "Steer With:" (the left stick or the d-pad), and draws the pad with fourteen
// callouts, CButton_1 to CButton_14, each filled with the action on that button. The game keeps one value for both, the control type 0..8,
// which is also the column of the presets table (console-ps2-details, DETAILS_PS2.md; the Xbox reads the same column): 0-3 steer with the
// stick, 5-8 with the d-pad, and "Steer With" moves the value into the other half; 4 is a type both halves leave as it is. Where each part of this module's tables comes from:
//
//  - The presets are read out of the user's own discs (CONTROLS.md says how). Both console executables carry the same two tables of fourteen
//    callouts by nine configurations, one per pad drawing, holding the hash of each callout's text; tools/console_controls.py finds them and
//    writes console_controls.inc. The Xbox code reads its table at 0x3a2fa0 (default.xbe, function 0x1196b0). Configurations 1 to 3 of the
//    PlayStation table were also checked against the game running, callout by callout and in on-screen order, from the user's own captures.
//  - Which button each callout points at comes from the pad drawings on the same discs (the DYNTEX texture pack): on the PlayStation drawing the
//    left callouts run L2, L1, d-pad up, left, down, right, left stick and the right ones R2, R1, Triangle, Circle, Cross, Square, right stick;
//    on the Xbox one (the Controller S) left trigger, left stick, d-pad up, left, down, right, right stick, and right trigger, Y, B, Black, White,
//    A, X. Every line of both drawings was followed to its button.
//  - Pause and the menu buttons are not in the tables (the screen does not draw them): Start pauses, and accept / back follow each console's
//    own convention. Those few bindings are the port's, and the tests keep them apart from what the disc says.
//  - The PC scheme is the PC game's own default for an unknown pad (SPEED2.EXE, 0x5c11a0), read statically and never checked with a pad in
//    hand; it names DirectInput buttons by number, and it leaves Pause, Engage, the world map and the phone unbound, which is kept as it is.
//  `source` on each scheme says which of these it is, and the options screen is free to show that.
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
    engage,       // Enter Shop / Challenge Opponent
    world_map,    // World Map
    race_stats,   // Career Statistics
    sms,          // Display SMS
};

// What a callout of the Controls screen says, as the console executables store it (one hash per text in their tables).
enum class ControlLabel : uint8_t {
    accelerate, brake_reverse, handbrake, nitrous, look_back, shift_up, shift_down, camera, steer,
    world_map, race_stats, sms, engage, not_used,
    stick_accelerate_brake,   // "Up: Accelerate / Down: Brake / Reverse", on a stick
    stick_shift,              // "Shift Up (Down) / Shift Down (Up)", on a stick
};

// Which pad drawing a table is written for.
enum class PadLayout : uint8_t { playstation, xbox };

constexpr int kCallouts = 14;        // CButton_1 .. CButton_14
constexpr int kControlTypes = 9;     // the control type, 0..8: a column of the presets table
constexpr int kFirstDpadType = 5;    // 5..8 steer with the d-pad
constexpr int kSchemeTypes = 5;      // the types this module has schemes for: 0..4 (the d-pad half needs its drawing's callouts, CONTROLS.md)

// Whether a control type steers with the d-pad ("Steer With: D-pad"): what the street HUD's d-pad icon and the alternate pad drawing follow.
bool steers_with_dpad(int control_type);
// The number the screen shows for a control type: 1-4 in each half (0-3 and 5-8); 5 for type 4, which the screen's cycling never reaches.
int shown_number(int control_type);

// What a callout says for a control type, straight from the disc's table. `callout` 1..14, `control_type` 0..8.
ControlLabel preset_label(PadLayout, int callout, int control_type);
// The same callout as the language key the table holds (the text the game sets on CButton_<callout>), or 0 out of range.
uint32_t preset_label_key(PadLayout, int callout, int control_type);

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

// The button a callout of a pad drawing points at, as the drawing on the disc shows it. `callout` 1..14.
PadButton callout_button(PadLayout, int callout);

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
    std::string_view key;                   // "ps2_config_1" .. "ps2_config_5", "xbox_config_1" .. "xbox_config_5" (types 0..4), "pc_exe"
    std::string_view display;               // what the options screen shows
    ConsolePlatform platform = ConsolePlatform::pc;
    SchemeSource source = SchemeSource::port_default;
    std::string_view pad_image;             // the texture with the pad drawing, as every build names it
    int control_type = -1;                  // the control type it is (0..8, the table's column), -1 for the PC scheme
    bool seen_on_screen = false;            // also checked against the game running (PlayStation types 0-2, shown as 1-3)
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
