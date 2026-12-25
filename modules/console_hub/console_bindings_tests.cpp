// console_bindings: the consoles' table of controls joined with the PC game's, on a few made-up records.
#include "console_bindings.hpp"

#include <cstdio>

using namespace nfsu2::consolehub;

namespace {
int failures = 0;
void check(bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; } }
}  // namespace

int main() {
    const std::vector<PcAction> pc = {{"JOY_EVENT_ONE", 101}, {"JOY_EVENT_TWO", 102}, {"JOY_EVENT_THREE", 103}, {"JOY_EVENT_FOUR", 104}, {"JOY_EVENT_DEBUG_CAMERA", 105}};
    const auto records = read_controls("JOY_EVENT_ONE_ANALOG 10,12 00480000 00000000\n"
                                       "basura\n"
                                       "JOY_EVENT_TWO_ANALOG_ALTERNATE 11 00480000 00000000\n"
                                       "JOY_EVENT_TWO 10 00100000 000000ff\n"
                                       "JOY_EVENT_FOUR 10 00100000 00000000\n"
                                       "JOY_EVENT_FOUR -1 00050001 00010000\n"
                                       "JOY_EVENT_DEBUG_CAMERA -1 00050001 00000000\n"
                                       "JOY_EVENT_THREE -1 00050001 00000000\n"
                                       "JOY_EVENT_NOT_ON_PC -1 00060001 00000000\n"
                                       "JOY_EVENT_FOUR 10 00010001 00000000\n");
    check(records.size() == 9, "las lineas que no son un registro se saltan");
    check(records[0].configurations.size() == 2 && records[0].configurations[1] == 12, "las configuraciones");
    check(plain_action("JOY_EVENT_TWO_ANALOG_ALTERNATE") == "JOY_EVENT_TWO", "analogico y alternativo son la misma accion");
    const PadAssignment a = assign(ConsolePlatform::xbox, records, 10, pc);
    check(a.right_trigger == 101 && a.left_trigger == 0, "el gatillo derecho, de su configuracion");
    check(a.buttons[0] == 102, "en un boton con dos acciones manda la primera de la tabla");
    check(a.buttons[7] == 103 && a.buttons[6] == 0, "Start: la de los menus no cuenta; Back se queda libre: el PC no tiene esa accion");
    check(a.dpad[1] == 104 && a.bound == 4, "cruceta arriba");
    check(assign(ConsolePlatform::xbox, records, 11, pc).right_trigger == 102, "otra configuracion, otra accion");
    const PadPlace cross = pad_place(ConsolePlatform::ps2, 0x00700001), start = pad_place(ConsolePlatform::ps2, 0x00130001), r1 = pad_place(ConsolePlatform::ps2, 0x00880001);
    check(cross.kind == PadPlace::Kind::button && cross.index == 0, "PS2: la presion de la equis");
    check(start.index == 7 && r1.kind == PadPlace::Kind::button && r1.index == 5, "PS2: Start y R1");
    check(pad_place(ConsolePlatform::ps2, 0x00300001).kind == PadPlace::Kind::none, "una palanca no es un boton");
    if (failures) return 1;
    std::printf("console_bindings: todo pasa\n");
    return 0;
}
