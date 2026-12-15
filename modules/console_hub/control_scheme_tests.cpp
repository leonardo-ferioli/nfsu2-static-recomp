// The native control schemes without a window: the presets read off the discs, checked against what the game itself shows, and that plugging a
// pad in picks its console's scheme.
#include "control_scheme.hpp"

#include <cstdio>
#include <string_view>
#include <vector>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
PadDescription pad(uint16_t vendor, const char* label) {
    PadDescription info;
    info.vendor_id = vendor;
    info.name = label;
    return info;
}
const ControlScheme& scheme(const char* key) {
    const ControlScheme* found = find_scheme(key);
    if (found == nullptr) {
        std::fprintf(stderr, "FAIL no existe el esquema %s\n", key);
        ++failures;
        static ControlScheme empty;
        return empty;
    }
    return *found;
}
}  // namespace

int main() {
    // ---- the actions are the game's own, spelled as its language files spell them
    check(std::string_view(display_name(DriveAction::brake_reverse)) == "Brake / Reverse", "Brake / Reverse");
    check(std::string_view(display_name(DriveAction::engage)) == "Enter Shop / Challenge Opponent", "Enter Shop / Challenge Opponent");
    check(std::string_view(display_name(DriveAction::race_stats)) == "Career Statistics", "Career Statistics");
    check(std::string_view(name(DriveAction::shift_down)) == "shift_down", "la clave de una accion");

    // ---- the same button reads differently on each pad
    check(std::string_view(button_label(PadButton::face_south, GlyphSet::playstation)) == "Cross", "Cross");
    check(std::string_view(button_label(PadButton::face_south, GlyphSet::xbox)) == "A", "A");
    check(std::string_view(button_label(PadButton::shoulder_left, GlyphSet::xbox)) == "White", "White");
    check(std::string_view(button_label(PadButton::shoulder_right, GlyphSet::xbox)) == "Black", "Black");

    // ---- the PlayStation 2 table against the game itself: the user's three captures of the Controls screen, button by button
    struct Seen { PadButton button; DriveAction action[3]; };
    const Seen captures[] = {
        {PadButton::trigger_left, {DriveAction::shift_down, DriveAction::shift_down, DriveAction::nitrous}},          // L2
        {PadButton::shoulder_left, {DriveAction::nitrous, DriveAction::nitrous, DriveAction::shift_down}},            // L1
        {PadButton::trigger_right, {DriveAction::shift_up, DriveAction::shift_up, DriveAction::handbrake}},           // R2
        {PadButton::shoulder_right, {DriveAction::handbrake, DriveAction::look_back, DriveAction::shift_up}},         // R1
        {PadButton::face_east, {DriveAction::look_back, DriveAction::handbrake, DriveAction::look_back}},             // Circle
        {PadButton::face_north, {DriveAction::camera, DriveAction::camera, DriveAction::camera}},                     // Triangle
        {PadButton::face_south, {DriveAction::accelerate, DriveAction::accelerate, DriveAction::accelerate}},         // Cross
        {PadButton::face_west, {DriveAction::brake_reverse, DriveAction::brake_reverse, DriveAction::brake_reverse}}, // Square
        {PadButton::dpad_up, {DriveAction::engage, DriveAction::engage, DriveAction::engage}},
        {PadButton::dpad_left, {DriveAction::world_map, DriveAction::world_map, DriveAction::world_map}},
        {PadButton::dpad_down, {DriveAction::race_stats, DriveAction::race_stats, DriveAction::race_stats}},
        {PadButton::dpad_right, {DriveAction::sms, DriveAction::sms, DriveAction::sms}},
        {PadButton::left_stick, {DriveAction::steer_left, DriveAction::steer_left, DriveAction::steer_left}},
    };
    const char* ps2_keys[3] = {"ps2_config_1", "ps2_config_2", "ps2_config_3"};
    for (int c = 0; c < 3; ++c) {
        const ControlScheme& s = scheme(ps2_keys[c]);
        for (const Seen& seen : captures) {
            if (s.button_for(seen.action[c]) != seen.button) {
                std::fprintf(stderr, "FAIL %s: %s no esta en %s como en la captura\n", ps2_keys[c], name(seen.action[c]),
                             button_label(seen.button, GlyphSet::playstation));
                ++failures;
            }
        }
        // The right stick accelerates and brakes in every configuration, as its callout says ("Up: Accelerate / Down: Brake / Reverse").
        bool stick_accelerates = false;
        for (const ActionBinding& b : s.bindings) {
            if (b.action == DriveAction::accelerate && b.button == PadButton::right_stick) stick_accelerates = true;
        }
        check(stick_accelerates, "el stick derecho acelera en PS2");
        check(s.seen_on_screen, "las configuraciones 1-3 de PS2 se vieron en pantalla");
    }
    // Configurations 4 and 5 are in the table but were not in the captures.
    check(!scheme("ps2_config_4").seen_on_screen && !scheme("ps2_config_5").seen_on_screen, "la 4 y la 5 no se vieron");
    // Configuration 5 leaves L2 and R2 unused and drives from the right stick: Cross is the handbrake and Square the nitrous.
    {
        const ControlScheme& five = scheme("ps2_config_5");
        check(five.button_for(DriveAction::handbrake) == PadButton::face_south, "config 5: Cross freno de mano");
        check(five.button_for(DriveAction::nitrous) == PadButton::face_west, "config 5: Square nitro");
        check(five.button_for(DriveAction::accelerate) == PadButton::right_stick, "config 5: acelera con el stick derecho");
        for (const ActionBinding& b : five.bindings) {
            if (b.button == PadButton::trigger_left || b.button == PadButton::trigger_right) {
                std::fprintf(stderr, "FAIL config 5 ata algo a L2/R2, que el juego deja sin uso\n");
                ++failures;
            }
        }
    }

    // ---- the Xbox table, through the Controller S drawing: triggers brake and accelerate in configuration 1
    {
        const ControlScheme& one = scheme("xbox_config_1");
        check(one.button_for(DriveAction::brake_reverse) == PadButton::trigger_left, "Xbox 1: gatillo L frena");
        check(one.button_for(DriveAction::accelerate) == PadButton::trigger_right, "Xbox 1: gatillo R acelera");
        check(one.button_for(DriveAction::shift_down) == PadButton::face_north, "Xbox 1: Y baja marcha");
        check(one.button_for(DriveAction::nitrous) == PadButton::face_east, "Xbox 1: B nitro");
        check(one.button_for(DriveAction::look_back) == PadButton::shoulder_right, "Xbox 1: Negro mira atras");
        check(one.button_for(DriveAction::camera) == PadButton::shoulder_left, "Xbox 1: Blanco camara");
        check(one.button_for(DriveAction::handbrake) == PadButton::face_south, "Xbox 1: A freno de mano");
        check(one.button_for(DriveAction::shift_up) == PadButton::face_west, "Xbox 1: X sube marcha");
        check(one.button_for(DriveAction::steer_left) == PadButton::left_stick, "Xbox 1: stick izquierdo gira");
        check(one.button_for(DriveAction::engage) == PadButton::dpad_up, "Xbox 1: cruceta arriba tienda/desafio");
    }
    // The control type: 0-3 steer with the stick, 5-8 with the d-pad, 4 is shared (DETAILS_PS2.md, the PlayStation 2's Controls code).
    for (int t = 0; t <= 4; ++t) check(!steers_with_dpad(t), "0-4 giran con el stick");
    for (int t = 5; t <= 8; ++t) check(steers_with_dpad(t), "5-8 giran con la cruceta");
    check(!steers_with_dpad(9) && !steers_with_dpad(-1), "fuera de rango no es cruceta");
    check(shown_number(0) == 1 && shown_number(3) == 4 && shown_number(5) == 1 && shown_number(8) == 4, "cada mitad se ve como 1-4");
    check(shown_number(4) == 5 && shown_number(9) == 0, "el 4 se ve como 5; fuera de rango, 0");
    // The d-pad half of the table moves the left-hand callouts by one: Steer goes to callout 3, where the alternate drawing points at the
    // d-pad, and the d-pad's own actions move down to the callouts that drawing points at the left stick.
    for (int t = 0; t < 4; ++t) {
        check(preset_label(PadLayout::playstation, 7, t) == ControlLabel::steer, "stick: girar en la llamada 7");
        check(preset_label(PadLayout::playstation, 3, t + kFirstDpadType) == ControlLabel::steer, "cruceta: girar en la llamada 3");
        check(preset_label(PadLayout::playstation, 3, t) == preset_label(PadLayout::playstation, 4, t + kFirstDpadType), "Engage baja una llamada");
    }
    // White changes camera in every Xbox configuration: it is what tells the Xbox table apart.
    for (int c = 0; c < kControlTypes; ++c) {
        check(preset_label(PadLayout::xbox, 12, c) == ControlLabel::camera, "Blanco = camara en todas las configuraciones de Xbox");
        check(preset_label(PadLayout::playstation, 14, c) == ControlLabel::stick_accelerate_brake, "stick derecho de PS2 en todas");
    }
    check(preset_label(PadLayout::xbox, 0, 0) == ControlLabel::not_used && preset_label(PadLayout::xbox, 1, kControlTypes) == ControlLabel::not_used
              && preset_label(PadLayout::xbox, 1, -1) == ControlLabel::not_used,
          "fuera de rango no lee la tabla");
    check(callout_button(PadLayout::xbox, 11) == PadButton::shoulder_right && callout_button(PadLayout::playstation, 1) == PadButton::trigger_left,
          "las flechas de los dibujos");

    // ---- every console scheme binds everything a race needs; the PC one keeps the game's own gap (no pause)
    const DriveAction needed[] = {DriveAction::accelerate, DriveAction::brake_reverse, DriveAction::handbrake,
                                  DriveAction::nitrous,    DriveAction::look_back,     DriveAction::shift_up,
                                  DriveAction::shift_down, DriveAction::pause,         DriveAction::accept,
                                  DriveAction::back};
    for (const ControlScheme& s : control_schemes()) {
        for (DriveAction action : needed) {
            if (s.platform == ConsolePlatform::pc && action == DriveAction::pause) continue;
            if (s.button_for(action) == PadButton::none) {
                std::fprintf(stderr, "FAIL %s no ata %s\n", s.key.data(), name(action));
                ++failures;
            }
        }
        check(!s.pad_image.empty(), "cada esquema nombra el dibujo del mando");
        if (s.platform == ConsolePlatform::pc) {
            check(s.source == SchemeSource::pc_executable, "el de PC se declara del exe de PC");
            check(s.button_for(DriveAction::pause) == PadButton::none, "el juego no da pausa a un mando desconocido");
        } else {
            check(s.source == SchemeSource::from_disc, "los de consola se declaran del disco");
            check(s.control_type >= 0 && s.control_type < kSchemeTypes, "cada esquema de consola es un tipo 0-4");
            check(!steers_with_dpad(s.control_type), "los esquemas son de la mitad del stick");
        }
    }
    check(schemes_for(ConsolePlatform::ps2).size() == 5, "cinco configuraciones de PS2");
    check(schemes_for(ConsolePlatform::xbox).size() == 5, "cinco configuraciones de Xbox");

    // ---- the PC game's own default (SPEED2.EXE 0x5c11a0)
    const ControlScheme& pc = scheme("pc_exe");
    check(pc.button_for(DriveAction::brake_reverse) == PadButton::button_1, "PC: b0 frena");
    check(pc.button_for(DriveAction::accelerate) == PadButton::button_2, "PC: b1 acelera");
    check(std::string_view(button_label(PadButton::button_1, GlyphSet::playstation)) == "Button 1", "Button 1");

    // ---- the pad picks the scheme by itself, which is what the user asked for
    check(scheme_for_pad(PadFamily::playstation, ConsolePlatform::xbox)->key == "ps2_config_1", "manda el mando, no el perfil");
    check(scheme_for_pad(PadFamily::xbox, ConsolePlatform::ps2)->key == "xbox_config_1", "y al reves igual");
    check(scheme_for_pad(PadFamily::unknown, ConsolePlatform::ps2)->key == "ps2_config_1", "sin mando decide el perfil");
    check(scheme_for_pad(PadFamily::unknown, ConsolePlatform::pc)->key == "pc_exe", "perfil pc sin mando: el del exe de PC");

    SchemeChooser chooser(ConsolePlatform::ps2);
    check(chooser.scheme().key == "ps2_config_1", "arranca con el del perfil");
    check(chooser.on_pads({pad(kVendorMicrosoft, "Controller")}), "conectar un mando de Xbox cambia el esquema");
    check(chooser.scheme().key == "xbox_config_1", "y pasa a ser el de Xbox");
    check(!chooser.on_pads({pad(kVendorMicrosoft, "Controller")}), "el mismo mando no cambia nada");
    check(chooser.on_pads({}), "desconectarlo vuelve al del perfil");
    check(chooser.scheme().key == "ps2_config_1", "que es el de PS2");
    check(chooser.on_profile(ConsolePlatform::xbox), "cambiar de perfil sin mando cambia el esquema");
    check(chooser.scheme().key == "xbox_config_1", "al de Xbox");

    // ---- once the user picks a configuration in the options screen, pads stop deciding
    check(chooser.choose("ps2_config_3"), "elegir la configuracion 3 en ajustes");
    check(chooser.scheme().key == "ps2_config_3" && chooser.chosen_by_user(), "queda la elegida");
    check(!chooser.on_pads({pad(kVendorMicrosoft, "Controller")}), "un mando ya no la cambia");
    check(!chooser.on_profile(ConsolePlatform::pc), "ni el perfil");
    check(!chooser.choose("no_existe"), "una clave inexistente no cambia nada");
    check(chooser.scheme().key == "ps2_config_3", "y deja la que habia");
    check(chooser.follow_pad_again(), "volver a seguir al mando");
    check(chooser.scheme().key == "xbox_config_1", "y entonces manda el mando conectado");

    if (failures == 0) std::printf("control_scheme: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
