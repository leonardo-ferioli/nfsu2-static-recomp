// The native control schemes without a window: the game's own actions, each pad's own button names, and that plugging a pad in picks its scheme.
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
}  // namespace

int main() {
    // ---- the actions are the game's own, spelled as its language files spell them
    check(std::string_view(display_name(DriveAction::brake_reverse)) == "Brake / Reverse", "Brake / Reverse");
    check(std::string_view(display_name(DriveAction::handbrake)) == "Handbrake", "Handbrake");
    check(std::string_view(display_name(DriveAction::nitrous)) == "Nitrous", "Nitrous");
    check(std::string_view(display_name(DriveAction::look_back)) == "Look Back", "Look Back");
    check(std::string_view(name(DriveAction::shift_down)) == "shift_down", "la clave de una accion");

    // ---- the same button reads differently on each pad, which is the point of the glyph set
    check(std::string_view(button_label(PadButton::face_south, GlyphSet::playstation)) == "Cross", "Cross");
    check(std::string_view(button_label(PadButton::face_south, GlyphSet::xbox)) == "A", "A");
    check(std::string_view(button_label(PadButton::face_east, GlyphSet::playstation)) == "Circle", "Circle");
    check(std::string_view(button_label(PadButton::face_east, GlyphSet::xbox)) == "B", "B");
    check(std::string_view(button_label(PadButton::shoulder_left, GlyphSet::playstation)) == "L1", "L1");
    check(std::string_view(button_label(PadButton::shoulder_left, GlyphSet::xbox)) == "White", "White");
    check(std::string_view(button_label(PadButton::select_back, GlyphSet::playstation)) == "Select", "Select");
    check(std::string_view(button_label(PadButton::select_back, GlyphSet::xbox)) == "Back", "Back");
    check(std::string_view(button_label(PadButton::none, GlyphSet::xbox)) == "-", "sin boton");

    // ---- every scheme binds every action a race needs, or it is not a playable scheme
    const DriveAction needed[] = {DriveAction::accelerate, DriveAction::brake_reverse, DriveAction::handbrake,
                                  DriveAction::nitrous,    DriveAction::look_back,     DriveAction::shift_up,
                                  DriveAction::shift_down, DriveAction::pause,         DriveAction::accept,
                                  DriveAction::back};
    // The console schemes are this port's to fill, so they must bind everything; the PC one is the game's own and keeps the game's own gap.
    for (const ControlScheme& scheme : control_schemes()) {
        for (DriveAction action : needed) {
            if (scheme.platform == ConsolePlatform::pc && action == DriveAction::pause) continue;
            if (scheme.button_for(action) == PadButton::none) {
                std::fprintf(stderr, "FAIL %s no ata %s\n", scheme.key.data(), name(action));
                ++failures;
            }
        }
        check(!scheme.pad_image.empty(), "cada esquema nombra el dibujo del mando");
    }

    // Each scheme says where it comes from, and none claims a disc it was not read from.
    for (const ControlScheme& scheme : control_schemes()) {
        check(scheme.source != SchemeSource::from_disc, "ningun esquema dice venir de un disco");
        if (scheme.platform == ConsolePlatform::pc) {
            check(scheme.source == SchemeSource::pc_executable, "el de PC se declara del exe de PC");
        } else {
            check(scheme.source == SchemeSource::port_default, "los de consola se declaran del port");
        }
    }

    // ---- the PC game's own default, as SPEED2.EXE gives it to an unknown pad with eight buttons or more (0x5c11a0)
    const ControlScheme* pc = find_scheme("pc_exe");
    check(pc != nullptr, "el esquema del exe de PC existe");
    if (pc != nullptr) {
        check(pc->button_for(DriveAction::brake_reverse) == PadButton::button_1, "b0 frena");
        check(pc->button_for(DriveAction::accelerate) == PadButton::button_2, "b1 acelera");
        check(pc->button_for(DriveAction::look_back) == PadButton::button_3, "b2 mira atras");
        check(pc->button_for(DriveAction::camera) == PadButton::button_4, "b3 camara");
        check(pc->button_for(DriveAction::nitrous) == PadButton::button_5, "b4 nitro");
        check(pc->button_for(DriveAction::handbrake) == PadButton::button_6, "b5 freno de mano");
        check(pc->button_for(DriveAction::shift_down) == PadButton::button_7, "b6 baja marcha");
        check(pc->button_for(DriveAction::shift_up) == PadButton::button_8, "b7 sube marcha");
        check(pc->button_for(DriveAction::steer_left) == PadButton::dpad_left, "la cruceta dirige");
        // The game's own gap, kept: an unknown pad cannot pause.
        check(pc->button_for(DriveAction::pause) == PadButton::none, "el juego no da pausa a un mando desconocido");
    }
    // A numbered button reads the same on any pad, since its place is the driver's.
    check(std::string_view(button_label(PadButton::button_1, GlyphSet::playstation)) == "Button 1", "Button 1 en PlayStation");
    check(std::string_view(button_label(PadButton::button_10, GlyphSet::xbox)) == "Button 10", "Button 10 en Xbox");

    check(find_scheme("ps2_default") != nullptr && find_scheme("PS2_DEFAULT") != nullptr, "buscar por clave, sin distinguir mayusculas");
    check(find_scheme("gamecube_default") == nullptr, "una clave que no existe no devuelve nada");
    check(schemes_for(ConsolePlatform::ps2).size() == 1, "un esquema de PS2");
    check(schemes_for(ConsolePlatform::xbox).size() == 1, "un esquema de Xbox");

    // ---- the pad picks the scheme by itself, which is what the user asked for
    check(scheme_for_pad(PadFamily::playstation, ConsolePlatform::xbox)->key == "ps2_default", "manda el mando, no el perfil");
    check(scheme_for_pad(PadFamily::xbox, ConsolePlatform::ps2)->key == "xbox_default", "y al reves igual");
    check(scheme_for_pad(PadFamily::unknown, ConsolePlatform::ps2)->key == "ps2_default", "sin mando decide el perfil");
    check(scheme_for_pad(PadFamily::unknown, ConsolePlatform::pc)->key == "pc_exe", "perfil pc sin mando: el del exe de PC");

    SchemeChooser chooser(ConsolePlatform::ps2);
    check(chooser.scheme().key == "ps2_default", "arranca con el del perfil");
    check(chooser.on_pads({pad(kVendorMicrosoft, "Controller")}), "conectar un mando de Xbox cambia el esquema");
    check(chooser.scheme().key == "xbox_default", "y pasa a ser el de Xbox");
    check(!chooser.on_pads({pad(kVendorMicrosoft, "Controller")}), "el mismo mando no cambia nada");
    check(chooser.on_pads({}), "desconectarlo vuelve al del perfil");
    check(chooser.scheme().key == "ps2_default", "que es el de PS2");

    // The profile moving takes the keyboard's fallback with it.
    check(chooser.on_profile(ConsolePlatform::xbox), "cambiar de perfil sin mando cambia el esquema");
    check(chooser.scheme().key == "xbox_default", "al de Xbox");

    // ---- once the user picks one in the options screen, pads stop deciding
    check(chooser.choose("ps2_default"), "elegir en ajustes");
    check(chooser.scheme().key == "ps2_default" && chooser.chosen_by_user(), "queda el elegido");
    check(!chooser.on_pads({pad(kVendorMicrosoft, "Controller")}), "un mando ya no lo cambia");
    check(chooser.scheme().key == "ps2_default", "sigue el elegido");
    check(!chooser.on_profile(ConsolePlatform::pc), "ni el perfil");
    check(!chooser.choose("no_existe"), "una clave inexistente no cambia nada");
    check(chooser.scheme().key == "ps2_default", "y deja el que habia");
    check(chooser.follow_pad_again(), "volver a seguir al mando");
    check(chooser.scheme().key == "xbox_default", "y entonces manda el mando conectado");

    if (failures == 0) std::printf("control_scheme: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
