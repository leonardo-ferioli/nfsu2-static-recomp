// Lists the pads as the port's NUE input layer gives them to the game (name, vendor and product, Xbox order or not, axes, buttons, hats) and
// prints what is pressed, for six seconds; no window. Not in CMakeLists.txt: it is compiled by hand with nfsu2_launcher64's own compile and
// link lines, this file in place of launcher64.cpp.
#include "platform/nue/nue_platform.hpp"
#include "nue/nue.h"
#include <chrono>
#include <cstdio>
#include <thread>
#include "nue/entry.h"
int nue_main(int, char**) {
    nue_init_desc d; NUE_STRUCT_INIT(&d); d.app_name = "nfsu2-pad-probe";
    const int r = nue_init(&d); std::printf("nue_init %d %s\n", r, r < 0 ? nue_get_last_error_message() : ""); if (r < 0) return 1;
    {
        auto s = nfsu2::platform::nue_backend::make_services(); size_t seen = 99; uint32_t last = 0xffffffff;
        for (int i = 0; i < 120; ++i) {
            s.input->pump(); auto pads = s.input->gamepads();
            if (pads.size() != seen) { seen = pads.size(); std::printf("t=%.1f gamepads %zu\n", i * 0.05, seen); for (auto& p : pads) std::printf("  \"%s\" %04x:%04x xbox=%d axes %u buttons %u hats %u\n", p.name.c_str(), p.vendor_id, p.product_id, p.xbox_style, p.axes, p.buttons, p.hats); }
            nfsu2::platform::GamepadState st; if (!pads.empty() && s.input->gamepad_state(pads[0].id, st) && (i == 60 || st.buttons != last)) { last = st.buttons; std::printf("  state: buttons %04x hat %x axes %d %d %d %d %d %d\n", st.buttons, st.hats[0], st.axes[0], st.axes[1], st.axes[2], st.axes[3], st.axes[4], st.axes[5]); }
            std::fflush(stdout); std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    nue_shutdown(); return 0;
}
