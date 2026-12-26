// Front-end and video scaling (the mod's FEScale / FMVScale / AutoFitFE / AutoFitFMV): the projection the front-end draws with is
// scaled around the screen centre, and videos get their own scale so a 16:9 video fits any aspect ratio.
#include "mods_internal.hpp"
#include "guest_memory.hpp"
#include "modules/portrait/portrait.hpp"
#include <cstdio>
#include <cstring>
#include <utility>

namespace nfsu2raw::mods {
namespace {
float g_fe_scale = 1.0f, g_calc_fe_scale = 1.0f, g_fmv_scale = 1.0f, g_calc_fmv_scale = 1.0f;
WidescreenSettings g_settings;
bool g_auto_fit_fe = false, g_auto_fit_fmv = true, g_movie = false;
float g_drawn_scale_x = 1.0f, g_drawn_scale_y = 1.0f;   // what the last projection was scaled by, against the game's own (for the hit test)

void update_scales() {
    g_calc_fe_scale = g_fe_scale;
    g_calc_fmv_scale = g_fmv_scale;
    const float aspect = aspect_ratio();
    if (g_auto_fit_fe) g_calc_fe_scale *= aspect / (4.0f / 3.0f);
    if (g_auto_fit_fmv) g_calc_fmv_scale *= aspect / (16.0f / 9.0f);
    if (g_calc_fe_scale > g_fe_scale) g_calc_fe_scale = g_fe_scale;
    if (g_calc_fmv_scale > g_fmv_scale) g_calc_fmv_scale = g_fmv_scale;
}

// The interface scale applies to the in-race HUD only: menus, dialogs and loading screens are laid out as the game does and are not
// scaled (they are built from pieces that only fit together unscaled).
// The game's flow state: 3 is the front end (menus), 6 is racing (the others load or unload something).
bool in_race() { return i32_at(address_of("game_state")) == 6 && !game_paused(); }
// In portrait the interface is fitted to the width everywhere: its 640 units do not fit unscaled.
float fe_scale_in_use() {
    if (portrait_active(g_settings)) return nfsu2::portrait::interface_scale(aspect_ratio());
    return in_race() ? g_calc_fe_scale : 1.0f;
}

// Draw something with the front-end projection so the new transform takes effect (as the mod does).
void refresh_projection() { call_function("fn_set_render_target", 0, 0, {0}); }

void movie_start(Cpu&) { g_movie = true; refresh_projection(); }
void movie_end(Cpu&) { g_movie = false; refresh_projection(); }

// The call that sets the front-end projection: CALL fn(matrix, view). Runs instead of that call; the arguments are on the stack.
void set_transform(Cpu& c) {
    const uint32_t esp = reg(c, ESP);
    float matrix[16];
    std::memcpy(matrix, nfsu2::guest::ptr<const void>(u32_at(esp)), sizeof(matrix));
    const float game_x = matrix[0], game_y = matrix[5];
    if (g_movie) {
        matrix[0] = g_calc_fmv_scale;    // _11
        matrix[5] = g_calc_fmv_scale;    // _22
    } else {
        const float scale = fe_scale_in_use();
        matrix[0] *= scale;
        matrix[5] *= scale;
    }
    if (portrait_active(g_settings) && !g_movie) {
        static float logged = 0.0f;
        if (matrix[0] != logged) {
            logged = matrix[0];
            char line[160];
            std::snprintf(line, sizeof line, "portrait: interface projection %.4f %.4f -> %.4f %.4f", game_x, game_y, matrix[0], matrix[5]);
            GuestPlatform::active()->log_line(line);
        }
    }
    g_drawn_scale_x = game_x != 0.0f ? matrix[0] / game_x : 1.0f;
    g_drawn_scale_y = game_y != 0.0f ? matrix[5] / game_y : 1.0f;
    set_reg(c, EAX, call_function("fn_set_transform", 0, 0, {guest_scratch(matrix, sizeof(matrix)), u32_at(esp + 4)}));
}

// A video that starts without its object would crash the game: continue after the start code instead.
void movie_crash_fix(Cpu& c) {
    if (!reg(c, EAX)) c.pc = address_of("movie_crash_resume");
}
}  // namespace

float current_fe_scale() { return fe_scale_in_use(); }
std::pair<float, float> drawn_fe_scale() { return {g_drawn_scale_x, g_drawn_scale_y}; }
bool fe_in_race() { return in_race(); }
bool fe_movie_active() { return g_movie; }

void install_frontend_scale(const WidescreenSettings& settings) {
    g_settings = settings;
    g_fe_scale = g_calc_fe_scale = settings.fe_scale;
    g_fmv_scale = g_calc_fmv_scale = settings.fmv_scale;
    g_auto_fit_fe = settings.auto_fit_fe;
    g_auto_fit_fmv = settings.auto_fit_fmv;
    if (g_fe_scale == 1.0f && g_fmv_scale == 1.0f && !g_auto_fit_fe && !g_auto_fit_fmv && !settings.portrait) return;
    install_hook("movie_start", movie_start);
    install_hook("movie_end_1", movie_end);
    install_hook("movie_end_2", movie_end);
    install_hook("set_transform", set_transform);
    install_hook("movie_crash_fix", movie_crash_fix);
    events().process.push_back(update_scales);
}
}  // namespace nfsu2raw::mods
