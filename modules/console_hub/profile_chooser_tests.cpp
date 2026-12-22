// Which front end is in force by the device in use: the rules of profile_chooser.hpp, with no input and no game.
#include "profile_chooser.hpp"

#include <cstdio>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
}
constexpr int64_t kSecond = 1'000'000'000;
}  // namespace

int main() {
    ProfileSetting setting;
    check(parse_profile_setting(" Auto ", setting) && setting == ProfileSetting::automatic, "auto");
    check(parse_profile_setting("xbox", setting) && setting == ProfileSetting::xbox, "xbox");
    check(parse_profile_setting("PlayStation", setting) && setting == ProfileSetting::ps2, "playstation");
    check(parse_profile_setting("ps2", setting) && setting == ProfileSetting::ps2, "ps2");
    check(parse_profile_setting("pc", setting) && setting == ProfileSetting::pc, "pc");
    check(!parse_profile_setting("gamecube", setting), "otra cosa no");
    check(platform_of(used_device_of(PadFamily::unknown)) == ConsolePlatform::xbox, "un mando desconocido cuenta como de Xbox");

    {   // Nothing used yet: what is plugged in says.
        ProfileChooser chooser;
        check(chooser.profile() == ConsolePlatform::pc, "arranca en PC");
        check(chooser.on_pads({PadFamily::xbox}) && chooser.profile() == ConsolePlatform::xbox, "se conecta un mando de Xbox: Xbox");
        check(chooser.on_pads({PadFamily::xbox, PadFamily::playstation}) && chooser.profile() == ConsolePlatform::ps2, "sin usar nada, manda el ultimo conectado");
        check(chooser.on_pads({}) && chooser.profile() == ConsolePlatform::pc, "sin mandos: PC");
    }
    {   // The device used last, not the one plugged in last.
        ProfileChooser chooser;
        chooser.on_pads({PadFamily::xbox});
        check(!chooser.on_used(UsedDevice::xbox_pad, 1 * kSecond) && chooser.profile() == ConsolePlatform::xbox, "se usa el de Xbox");
        check(!chooser.on_pads({PadFamily::xbox, PadFamily::playstation}) && chooser.profile() == ConsolePlatform::xbox, "conectar otro mando no cambia nada");
        check(!chooser.on_used(UsedDevice::playstation_pad, 2 * kSecond) && chooser.profile() == ConsolePlatform::xbox, "ni usarlo mientras el otro esta en uso");
        check(!chooser.on_used(UsedDevice::xbox_pad, 2 * kSecond + 1) && chooser.profile() == ConsolePlatform::xbox, "el de Xbox sigue");
        check(chooser.on_used(UsedDevice::playstation_pad, 5 * kSecond) && chooser.profile() == ConsolePlatform::ps2, "tras dos segundos quieto el de Xbox, manda el de PlayStation");
        check(chooser.on_used(UsedDevice::keyboard, 8 * kSecond) && chooser.profile() == ConsolePlatform::pc, "y luego el teclado");
        check(!chooser.on_used(UsedDevice::playstation_pad, 8 * kSecond + 500'000'000) && chooser.profile() == ConsolePlatform::pc, "sin vaiven: medio segundo no basta");
    }
    {   // The pad in force is unplugged.
        ProfileChooser chooser;
        chooser.on_pads({PadFamily::playstation, PadFamily::xbox});
        chooser.on_used(UsedDevice::playstation_pad, kSecond);
        check(chooser.profile() == ConsolePlatform::ps2, "PlayStation en uso");
        check(chooser.on_pads({PadFamily::xbox}) && chooser.profile() == ConsolePlatform::xbox, "se desconecta: el otro que queda");
        check(chooser.on_pads({}) && chooser.profile() == ConsolePlatform::pc, "se desconecta el ultimo: PC");
        chooser.on_used(UsedDevice::keyboard, 2 * kSecond);
        check(!chooser.on_pads({PadFamily::xbox}) && chooser.profile() == ConsolePlatform::pc, "con el teclado en uso, conectar un mando no cambia nada");
    }
    {   // A fixed setting holds whatever is used; back to automatic follows the device in use.
        ProfileChooser chooser(ProfileSetting::xbox);
        check(chooser.profile() == ConsolePlatform::xbox, "fijado en Xbox");
        check(!chooser.on_used(UsedDevice::keyboard, kSecond) && chooser.profile() == ConsolePlatform::xbox, "el teclado no lo mueve");
        check(!chooser.on_pads({PadFamily::playstation}) && chooser.profile() == ConsolePlatform::xbox, "ni un mando");
        check(chooser.on_setting(ProfileSetting::automatic) && chooser.profile() == ConsolePlatform::pc, "en automatico, lo que estaba en uso: el teclado");
        check(chooser.on_setting(ProfileSetting::ps2) && chooser.profile() == ConsolePlatform::ps2, "y fijado otra vez");
    }
    {   // The round a key goes: every setting once, and back.
        ProfileSetting at = ProfileSetting::automatic;
        const ProfileSetting round[] = {ProfileSetting::pc, ProfileSetting::xbox, ProfileSetting::ps2, ProfileSetting::automatic};
        for (ProfileSetting want : round) { at = next_setting(at); check(at == want, "la vuelta de la tecla"); }
    }
    if (failures == 0) std::printf("profile_chooser: todo pasa\n");
    return failures == 0 ? 0 : 1;
}
