// Interface layout for screens wider than 4:3: anchored HUD scaling in races, and full-width backdrops elsewhere.
//
// The game turns interface coordinates (a virtual space as wide as the screen's aspect ratio times 480, 480 tall) into screen
// positions in exactly two routines: the one that draws an interface quad (four corners) and the one that draws a line/arc segment
// (two end points). Both are hooked at the loads of those coordinates; the handler pushes the (moved) coordinate instead.
//
// In a race, when the HUD is scaled (FEScale), the projection shrinks everything towards the screen centre; an element is moved so
// that its scaled self keeps its screen zone (corner, edge or centre):
//   translation = (pivot - centre) * (1/s - 1)     with pivot = 0, centre or the full extent for the low, middle and high zone,
// because the projection then scales by s about the centre: final = centre + s * (x' - centre) = pivot + s * (x - pivot).
// Elements that fill the screen stay filling it.
//
// Pieces that belong together must move together or the picture tears (the letters of a text, the ring and the markers of the map):
//  - every interface object is drawn as a list of quads (one batch); the whole batch gets one decision, from the box around all its
//    quads (routine 0x51a5d0 is hooked at its start and its end);
//  - objects (and segments) that touch an object seen earlier in the same frame join its group and take its decision, so a widget made
//    of several objects keeps its shape; the decision comes from the zone of the first object of the group.
//
// Everywhere else (menus, dialogs, loading screens) nothing is scaled; a backdrop that is as tall as the screen and as wide as the
// 4:3 area is stretched to the full width, so the picture has no black bars at the sides.
#include "mods_internal.hpp"
#include "mods_hud_lab_hook.hpp"
#include "mods_interface_math.hpp"
#include "x87_hooks.hpp"
#include "modules/portrait/portrait.hpp"
#include "modules/portrait/title_extension.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace nfsu2raw::mods {
HudLabHook& hud_lab_hook() {
    static HudLabHook hook;
    return hook;
}
float current_fe_scale();      // mods_frontend.cpp: the scale the interface is drawn with now (1 outside races)
bool fe_in_race();
bool fe_movie_active();        // a video is playing (its own scale applies)
std::pair<float, float> drawn_fe_scale();                               // mods_frontend.cpp: the scale the projection was last set with (x, y)
bool hud_table_offset(float x, float y, float& dx, float& dy);          // mods_rendering.cpp: an element of the mod's HUD table at (x, y) is drawn moved by (dx, dy)

namespace {
WidescreenSettings g_settings;
uint32_t g_frame = 0;

struct Screen { float width, height; };
// The virtual size of the interface space, from the factors the game itself multiplies positions with.
bool screen_size(Screen& screen) {
    const float sx = f32_at(address_of("hud_scale_x")), sy = f32_at(address_of("fe_scale_y"));
    if (!(sx > 0.0f) || !(sy > 0.0f)) return false;
    screen = {2.0f / sx, 2.0f / sy};
    return true;
}

using interface_math::Decision;
using interface_math::Extent;

struct Group {
    Extent extent;
    Decision decision;
    uint16_t lab_key = 0;
};
constexpr size_t kMaxGroups = 32;
std::array<Group, kMaxGroups> g_groups;
size_t g_group_count = 0;
uint32_t g_group_frame = 0;

float apply(const Decision& d, float value, bool y);

// The lab sees every object of a group: where the game places it and where it is drawn.
// `left`: what the box's x = 0 is in the interface's space (portrait: decide_portrait; else 0).
void lab_observe(const Group& g, const Extent& box, float left = 0.0f) {
    const HudLabHook& hook = hud_lab_hook();
    if (!hook.active || !hook.observe || !g.lab_key) return;
    // Where it ends up on screen: apply() gives the coordinate the game is handed; the race projection then scales it by the HUD scale about the centre
    // (see the comment at the top), so the outline does the same.
    Screen screen;
    const bool have_screen = screen_size(screen);
    const auto on_screen = [&](float value, bool y) {
        const float moved = apply(g.decision, value, y);
        if (!have_screen || g.decision.scale == 1.0f) return moved;
        const float center = (y ? screen.height : screen.width) * 0.5f;
        return center + (moved - center) * g.decision.scale;
    };
    const float xs[2] = {on_screen(box.min_x + left, false), on_screen(box.max_x + left, false)};
    const float ys[2] = {on_screen(box.min_y, true), on_screen(box.max_y, true)};
    hook.observe(g.lab_key, {box.min_x, box.max_x, box.min_y, box.max_y}, {std::min(xs[0], xs[1]), std::max(xs[0], xs[1]), std::min(ys[0], ys[1]), std::max(ys[0], ys[1])});
}

// The race HUD in the portrait mode. `box` is where the game places the piece in the interface's space, which is narrower than the 640-unit layout centred
// on it; everything here is in the layout's own 640 x 480 (what the HUD layouts are written in, for a 4:3 screen), and only the pivot goes back.
Decision decide_portrait(const Extent& placed, bool allow_fill, float virtual_width) {
    namespace pt = nfsu2::portrait;
    const float s = current_fe_scale(), left = pt::layout_left(virtual_width);
    const Extent box{placed.min_x - left, placed.max_x - left, placed.min_y, placed.max_y};
    Decision d;
    if (!(s > 0.05f)) return d;
    d.scale = s;
    if (allow_fill && box.max_y - box.min_y >= 0.85f * pt::kLayoutHeight) {   // as tall as the picture (a fade, a filter): the whole screen; its 640 units across already are
        d.unscale_y = true;
        return d;
    }
    if (g_group_frame != g_frame) { g_group_frame = g_frame; g_group_count = 0; }
    const float margin_x = 0.08f * pt::kLayoutWidth, margin_y = 0.12f * pt::kLayoutHeight;
    for (size_t i = 0; i < g_group_count; ++i) {
        Extent& e = g_groups[i].extent;
        const bool touches = box.min_x <= e.max_x + margin_x && box.max_x >= e.min_x - margin_x && box.min_y <= e.max_y + margin_y && box.max_y >= e.min_y - margin_y;
        const float union_w = std::max(e.max_x, box.max_x) - std::min(e.min_x, box.min_x), union_h = std::max(e.max_y, box.max_y) - std::min(e.min_y, box.min_y);
        if (touches && union_w <= 0.60f * pt::kLayoutWidth && union_h <= 0.60f * pt::kLayoutHeight) {
            e = {std::min(e.min_x, box.min_x), std::max(e.max_x, box.max_x), std::min(e.min_y, box.min_y), std::max(e.max_y, box.max_y)};
            lab_observe(g_groups[i], box, left);
            return g_groups[i].decision;
        }
    }
    Group made{box, d, 0};
    HudLabTransform t;
    const bool lab = hud_lab_hook().active && hud_lab_hook().lookup;
    if (lab) hud_lab_hook().lookup({box.min_x, box.max_x, box.min_y, box.max_y}, made.lab_key, t);
    const float inset = pt::inset_units(g_settings.portrait_top, aspect_ratio());
    d.dy = pt::edge_translation(0.5f * (box.min_y + box.max_y), s, std::clamp(g_settings.fe_anchor_zone, 0.05f, 0.5f), pt::Edge(t.edge), inset);
    if (lab) {
        d.lab = true;
        d.lab_pivot_x = t.pivot_x + left;
        d.lab_pivot_y = t.pivot_y + d.dy;
        d.lab_dx = t.dx;
        d.lab_dy = t.dy;
        d.lab_scale = t.scale;
        d.lab_hidden = t.hidden;
    }
    made.decision = d;
    if (g_group_count < kMaxGroups) g_groups[g_group_count++] = made;
    lab_observe(made, box, left);
    return d;
}

// The front end in the portrait mode: the strip of the title and the icons, and that of the buttons, leave the original picture (portrait.hpp). Which
// strips the screen has is known from what was drawn in this frame or the one before.
struct MenuStrips { uint32_t header = 0, buttons = 0, window = 0, panel = 0; } g_menu_strips;   // the last frame each was drawn in, plus one
bool drawn_lately(uint32_t frame) { return frame != 0 && g_frame + 1 - frame <= 1; }

float portrait_menu_translation(const Extent& box, bool quads, float virtual_width) {
    namespace pt = nfsu2::portrait;
    if (i32_at(address_of("game_state")) != 3) return 0.0f;
    if (quads) {
        const float left = pt::layout_left(virtual_width);
        switch (pt::menu_background(box.min_x - left, box.max_x - left, box.min_y, box.max_y)) {
        case pt::MenuPart::header: g_menu_strips.header = g_frame + 1; break;
        case pt::MenuPart::buttons: g_menu_strips.buttons = g_frame + 1; break;
        case pt::MenuPart::panel: g_menu_strips.panel = g_frame + 1; break;
        case pt::MenuPart::window: g_menu_strips.window = g_frame + 1; break;
        case pt::MenuPart::other: break;
        }
    }
    if (drawn_lately(g_menu_strips.window)) return 0.0f;
    return pt::menu_translation(box.min_y, box.max_y, drawn_lately(g_menu_strips.header), drawn_lately(g_menu_strips.buttons), drawn_lately(g_menu_strips.panel), current_fe_scale(),
                                pt::inset_units(g_settings.portrait_top, aspect_ratio()));
}

Decision decide_layout(const Extent& box, bool allow_fill) {
    Decision d;
    Screen screen;
    if (!screen_size(screen) || fe_movie_active()) return d;
    const float width = box.max_x - box.min_x, height = box.max_y - box.min_y;

    if (!fe_in_race()) {
        if (portrait_active(g_settings)) { d.dy = portrait_menu_translation(box, allow_fill, screen.width); return d; }
        // A backdrop as tall as the screen and about as wide as the 4:3 area becomes as wide as the screen.
        if (g_settings.fe_stretch_backdrops && allow_fill && screen.width > 640.0f * 1.02f && height >= 0.90f * screen.height && width >= 0.90f * 640.0f && width <= 1.12f * 640.0f)
            d.stretch_x = screen.width / 640.0f;
        return d;
    }
    if (portrait_active(g_settings)) return decide_portrait(box, allow_fill, screen.width);

    const float s = current_fe_scale();
    const bool lab = hud_lab_hook().active;    // the lab groups the HUD even when nothing is scaled
    if (!(s > 0.05f) || (!lab && std::fabs(s - 1.0f) < 0.001f)) return d;
    d.scale = s;
    if (g_settings.fe_anchor == false && !lab) return d;
    if (allow_fill && (width >= 0.85f * screen.width || height >= 0.85f * screen.height)) {   // fills the screen: stays full
        d.unscale_x = width >= 0.85f * screen.width;
        d.unscale_y = height >= 0.85f * screen.height;
        return d;
    }
    // Touching a group seen in this frame? Then move as part of it.
    if (g_group_frame != g_frame) { g_group_frame = g_frame; g_group_count = 0; }
    const float margin_x = 0.08f * screen.width, margin_y = 0.12f * screen.height;
    for (size_t i = 0; i < g_group_count; ++i) {
        Extent& e = g_groups[i].extent;
        const bool touches = box.min_x <= e.max_x + margin_x && box.max_x >= e.min_x - margin_x && box.min_y <= e.max_y + margin_y && box.max_y >= e.min_y - margin_y;
        const float union_w = std::max(e.max_x, box.max_x) - std::min(e.min_x, box.min_x), union_h = std::max(e.max_y, box.max_y) - std::min(e.min_y, box.min_y);
        if (touches && union_w <= 0.60f * screen.width && union_h <= 0.60f * screen.height) {
            e = {std::min(e.min_x, box.min_x), std::max(e.max_x, box.max_x), std::min(e.min_y, box.min_y), std::max(e.max_y, box.max_y)};
            lab_observe(g_groups[i], box);
            return g_groups[i].decision;
        }
    }
    interface_math::anchor_translation(box, screen.width, screen.height, s, std::clamp(g_settings.fe_anchor_zone, 0.05f, 0.5f), d.dx, d.dy);
    Group made{box, d, 0};
    if (lab && hud_lab_hook().lookup) {
        HudLabTransform t;
        hud_lab_hook().lookup({box.min_x, box.max_x, box.min_y, box.max_y}, made.lab_key, t);
        made.decision.lab_pivot_x = apply(d, t.pivot_x, false);    // `d` has no lab part yet: the pivot as the game places it, with the scale and anchoring
        made.decision.lab_pivot_y = apply(d, t.pivot_y, true);
        made.decision.lab = true;
        made.decision.lab_dx = t.dx;
        made.decision.lab_dy = t.dy;
        made.decision.lab_scale = t.scale;
        made.decision.lab_hidden = t.hidden;
        d = made.decision;
    }
    if (g_group_count < kMaxGroups) g_groups[g_group_count++] = made;
    lab_observe(made, box);
    return d;
}

// ---- what was drawn where: the hit test (below) maps a button's rectangle like the element drawn there -------------------------------------------
// Every decision for an element that is drawn as quads (an object's list, a lone quad) is kept with the box the game placed it at, for the frame being
// drawn and the one before it (the game may test the mouse before it draws).
struct Drawn { Extent box; Decision decision; };
constexpr size_t kMaxDrawn = 512;
std::array<std::array<Drawn, kMaxDrawn>, 2> g_drawn;
std::array<size_t, 2> g_drawn_count{0, 0};
size_t g_drawn_current = 0;
uint32_t g_drawn_frame = 0;

void record_drawn(const Extent& box, const Decision& d) {
    if (g_drawn_frame != g_frame) {
        g_drawn_frame = g_frame;
        g_drawn_current ^= 1;
        g_drawn_count[g_drawn_current] = 0;
    }
    size_t& count = g_drawn_count[g_drawn_current];
    if (count < kMaxDrawn) g_drawn[g_drawn_current][count++] = {box, d};
}

// The decision of the drawn element that best matches a rectangle of the layout (none: the element is drawn as the game places it).
Decision drawn_decision(const Extent& rect) {
    float best = 0.0f;
    Decision found;
    for (size_t list = 0; list < 2; ++list)
        for (size_t i = 0; i < g_drawn_count[list]; ++i) {
            const float score = interface_math::overlap_score(rect, g_drawn[list][i].box);
            if (score > best) { best = score; found = g_drawn[list][i].decision; }
        }
    return found;
}

Decision decide(const Extent& box, bool allow_fill) {
    const Decision d = decide_layout(box, allow_fill);
    if (allow_fill) record_drawn(box, d);
    return d;
}

float apply(const Decision& d, float value, bool y) {
    Screen screen;
    if (!screen_size(screen)) return value;
    return interface_math::apply_decision(d, value, (y ? screen.height : screen.width) * 0.5f, y);
}

Decision g_quad, g_line, g_batch;
bool g_batch_active = false;
bool g_quad_outside = false, g_line_outside = false;   // portrait menus: nothing of the piece is inside the original picture, it gets no area

// In a race the pieces go to the edges of the screen instead (decide_portrait), and those parked outside stay outside.
bool outside_picture(const Extent& box) {
    return portrait_active(g_settings) && !fe_in_race() && !fe_movie_active() && nfsu2::portrait::outside_picture(box.min_y, box.max_y);
}

// The title picture on an upright screen: its extension above and below (title_extension.hpp), drawn just before the picture with the game's own quad
// routine. `node`: the picture's quad in its object's list; `texture`: its texture's record.
bool g_extending = false;   // the quads being drawn are the extension's: their coordinates are final
std::function<bool(float)> g_title_picture;   // portrait: the title's tall picture, at that brightness; false when there is none
float g_title_brightness = -1.0f;                // from the start of the title picture's drawing to its end: how bright it is

void extend_title(uint32_t node, uint32_t texture, const Extent& box) {
    constexpr uint32_t kQuadRoutine = 0x5c5020;   // cdecl (quad, texture record, flag): binds the texture with the record's blending and draws
    constexpr uint32_t kQuadBytes = 0x74, kRecordBytes = 0x7c, kBlendByte = 0x56;   // the record's blending: 0 none (the title picture's), 1 by alpha
    static uint8_t* quad = static_cast<uint8_t*>(guest_storage(kQuadBytes));
    static uint8_t* record = static_cast<uint8_t*>(guest_storage(kRecordBytes));
    static std::vector<nfsu2::portrait::ExtensionQuad> quads;
    static Extent made{};
    static float made_reach = -1.0f;
    const float s = current_fe_scale();
    if (!(s > 0.05f) || s >= 1.0f) return;
    const float reach = 0.5f * nfsu2::portrait::kLayoutHeight * (1.0f / s - 1.0f) + 1.0f;   // to the screen's edges, and a little over
    // The tall picture made for the title goes in place of the game's own one; without that file, the game's picture is carried on.
    // It goes over it once the game has drawn it (batch_end): the game keeps the same list of quads from frame to frame, so it is left as it is.
    const float brightness = float(nfsu2::guest::ptr<uint8_t>(node + 0x10)[0x60]) / 127.0f;   // 127: the game's full brightness
    if (g_title_picture && g_title_picture(brightness)) { g_title_brightness = brightness; return; }
    if (reach != made_reach || box.min_x != made.min_x || box.max_x != made.max_x) {
        quads = nfsu2::portrait::title_extension(box.min_x, box.max_x, reach);
        made = box;
        made_reach = reach;
        char line[160];
        std::snprintf(line, sizeof line, "portrait: title picture extended by %.0f units above and below (%zu quads)", reach, quads.size());
        GuestPlatform::active()->log_line(line);
    }
    for (int i = 0; i < 8; ++i) {   // the picture's own corners (u, v): off the edge of the repeating texture, or a line shows where the extension begins
        float& t = *nfsu2::guest::ptr<float>(node + 0x10 + 0x40 + 4 * i);
        t = nfsu2::portrait::inside_texture(t);
    }
    std::memcpy(quad, nfsu2::guest::ptr<uint8_t>(node + 0x10), kQuadBytes);
    std::memcpy(record, nfsu2::guest::ptr<uint8_t>(texture), kRecordBytes);
    record[kBlendByte] = 1;
    const uint8_t* own = nfsu2::guest::ptr<uint8_t>(node + 0x10) + 0x60;   // the picture's colours, a byte each for r, g, b, a: it may be fading
    g_extending = true;
    for (const auto& q : quads) {
        for (int i = 0; i < 4; ++i) {
            const auto& p = q.corner[i];
            const float xy[2] = {p.x, p.y}, uv[2] = {p.u, p.v}, tint[3] = {p.r, p.g, p.b};
            std::memcpy(quad + 0x10 * i, xy, sizeof xy);
            std::memcpy(quad + 0x40 + 8 * i, uv, sizeof uv);
            for (int k = 0; k < 3; ++k) quad[0x60 + 4 * i + k] = uint8_t(std::lround(float(own[4 * i + k]) * tint[k]));
            quad[0x60 + 4 * i + 3] = uint8_t(std::lround(255.0f * q.alpha));
        }
        GuestPlatform::active()->call_guest(kQuadRoutine, 0, 0, {nfsu2::guest::to_guest(quad), nfsu2::guest::to_guest(record), 0});
    }
    g_extending = false;
}

std::function<void()> g_menu_backdrop;   // portrait: drawn over the front end's 3D scene, before the first piece of its interface

// An interface object is about to draw its list of quads: one decision for all of them, from the box around the whole list.
void batch_begin(Cpu& c) {
    const uint32_t batch = reg(c, ECX), head = batch + 0x18;
    if (g_menu_backdrop && portrait_front_end_scene()) g_menu_backdrop();
    Extent box{std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    int quads = 0;
    for (uint32_t node = u32_at(head); node && node != head && quads < 512; node = u32_at(node), ++quads) {
        for (int corner = 0; corner < 4; ++corner) {
            const float x = f32_at(node + 0x10 + 0x10 * corner), y = f32_at(node + 0x10 + 0x10 * corner + 4);
            box = {std::min(box.min_x, x), std::max(box.max_x, x), std::min(box.min_y, y), std::max(box.max_y, y)};
        }
    }
    g_batch_active = false;
    if (quads == 0) return;
    constexpr uint32_t kTitlePicture = 0xc51ce6f1;   // PC_LOAD
    if (portrait_active(g_settings) && quads == 1 && !fe_in_race() && !fe_movie_active() && box.min_y <= 1.0f && box.max_y >= nfsu2::portrait::kLayoutHeight - 1.0f)
        if (const uint32_t texture = u32_at(batch + 0x14); texture && u32_at(texture + 0x24) == kTitlePicture) extend_title(u32_at(head), texture, box);
    g_batch = decide(box, true);
    g_batch_active = true;
}
void batch_end(Cpu&) {
    g_batch_active = false;
    if (g_title_brightness >= 0.0f) { g_title_picture(g_title_brightness); g_title_brightness = -1.0f; }
}

// One coordinate of a quad corner: the quad is the structure at ESI (x,y of four corners, 16 bytes apart). Inside an object's list the
// object's decision applies; otherwise the first coordinate read (x of corner 0) decides for the quad.
template <int Corner, bool Y>
void quad_load(Cpu& c) {
    const uint32_t quad = reg(c, ESI);
    const float value = f32_at(quad + 0x10 * Corner + (Y ? 4 : 0));
    if (g_extending) { x87_push_f32(c, value); return; }
    if (Corner == 0 && !Y) {
        Extent box{std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
        for (int corner = 0; corner < 4; ++corner) {
            const float x = f32_at(quad + 0x10 * corner), y = f32_at(quad + 0x10 * corner + 4);
            box = {std::min(box.min_x, x), std::max(box.max_x, x), std::min(box.min_y, y), std::max(box.max_y, y)};
        }
        g_quad_outside = outside_picture(box);
        if (!g_batch_active) g_quad = decide(box, true);
    }
    x87_push_f32(c, g_quad_outside ? 0.0f : apply(g_batch_active ? g_batch : g_quad, value, Y));
}

// One coordinate of an end point of a line/arc segment: the points are at EBX and EBP; the first coordinate read (x of the first point)
// decides for the whole segment.
template <bool B, bool Y>
void line_load(Cpu& c) {
    const uint32_t a = reg(c, EBX), b = reg(c, EBP);
    if (!B && !Y) {
        const float ax = f32_at(a), ay = f32_at(a + 4), bx = f32_at(b), by = f32_at(b + 4);
        const Extent box{std::min(ax, bx), std::max(ax, bx), std::min(ay, by), std::max(ay, by)};
        g_line_outside = outside_picture(box);
        g_line = decide(box, false);
    }
    x87_push_f32(c, g_line_outside ? 0.0f : apply(g_line, f32_at((B ? b : a) + (Y ? 4 : 0)), Y));
}

// ---- the hit test follows the layout --------------------------------------------------------------------------------------------------------------
// 0x52d020 (x, y, object): is the point inside the object's rectangle (0x51d9f0, the layout's coordinates relative to the interface origin)? The game
// asks it with the mouse (x and y: the mouse object's position minus the origin) to find the button under the pointer. The mouse position itself is
// already in the virtual space (the mod sets the factor 0x797d58 to its width and the origin 0x797d50 to its centre), so in the front end and the pause
// menu the pointer and the layout agree. What the game cannot know is where this module and the HUD offsets move an element after the layout:
//  - in races the interface scale (FEScale) shrinks the projection about the centre, and the anchoring moves each group to keep its zone;
//  - HUD elements of the mod's table (mods_rendering.cpp) are drawn moved towards the sides;
//  - the HUD lab moves and scales groups.
// For the mouse, the object's rectangle is mapped like the element drawn there, and the pointer tested against that. Backdrops widened in the front
// end are left as the game has them (they are not buttons). Whatever is not moved (4:3 menus, FEScale 1 outside the lab) gives the game's own answer.
bool g_pointer_trace = false;
uint32_t g_rect_buffer = 0;   // guest memory for the rectangle 0x51d9f0 writes
struct TraceKey { uint32_t object = 0; bool game = false, drawn = false; } g_last_trace;

bool point_is_mouse(float x, float y) {
    const float mouse_x = float(i32_at(address_of("mouse_x"))) - f32_at(address_of("hud_pos_x_global"));
    const float mouse_y = float(i32_at(address_of("mouse_y"))) - f32_at(address_of("fe_origin_y"));
    return std::fabs(x - mouse_x) < 0.01f && std::fabs(y - mouse_y) < 0.01f;
}

void hit_test(Cpu& c) {
    const uint32_t x_bits = argument(c, 0), y_bits = argument(c, 1), object = argument(c, 2);
    const float x = as_float(x_bits), y = as_float(y_bits);
    Screen screen;
    if (!object || !g_rect_buffer || !point_is_mouse(x, y) || !screen_size(screen)) {
        set_reg(c, EAX, call_original("fe_hit_test", 0, 0, {x_bits, y_bits, object}));
        return;
    }
    if (!(call_function("fn_fe_object_rect", 0, 0, {object, g_rect_buffer}) & 0xff)) { set_reg(c, EAX, 0); return; }
    const Extent layout{f32_at(g_rect_buffer), f32_at(g_rect_buffer + 8), f32_at(g_rect_buffer + 4), f32_at(g_rect_buffer + 12)};
    const bool game_answer = interface_math::contains(layout, x, y);
    if (fe_movie_active()) { set_reg(c, EAX, game_answer ? 1u : 0u); return; }   // a video has its own scale and no buttons
    // An object at a position of the mod's HUD table is drawn moved by its offset (its own position is the centre of its rectangle).
    Extent rect = layout;
    if (const uint32_t data = u32_at(object + 0x2c)) {
        const float px = f32_at(data + 0x1c), py = f32_at(data + 0x20);
        float dx = 0.0f, dy = 0.0f;
        if (std::fabs(0.5f * (rect.min_x + rect.max_x) - px) < 0.5f && std::fabs(0.5f * (rect.min_y + rect.max_y) - py) < 0.5f && hud_table_offset(px, py, dx, dy))
            rect = {rect.min_x + dx, rect.max_x + dx, rect.min_y + dy, rect.max_y + dy};
    }
    // In the virtual space (the origin is its centre in x, 240 in y), as the drawn elements are recorded.
    const float origin_x = f32_at(address_of("hud_pos_x_global")), origin_y = f32_at(address_of("fe_origin_y"));
    const Extent placed{rect.min_x + origin_x, rect.max_x + origin_x, rect.min_y + origin_y, rect.max_y + origin_y};
    if (outside_picture(placed)) { set_reg(c, EAX, 0); return; }   // not drawn (see quad_load)
    Decision d = drawn_decision(placed);
    d.stretch_x = 1.0f;   // a widened backdrop is not a button
    const auto [scale_x, scale_y] = drawn_fe_scale();
    const bool moved = rect.min_x != layout.min_x || rect.min_y != layout.min_y || scale_x != 1.0f || scale_y != 1.0f ||
                       !interface_math::decision_axis(d, 0.5f * screen.width, false).identity() || !interface_math::decision_axis(d, 0.5f * screen.height, true).identity();
    // Drawn where the game placed it: its own answer, to the last bit.
    const Extent drawn = moved ? interface_math::drawn_rect(placed, interface_math::drawn_axis(d, scale_x, 0.5f * screen.width, false),
                                                            interface_math::drawn_axis(d, scale_y, 0.5f * screen.height, true))
                               : placed;
    const bool answer = moved ? interface_math::contains(drawn, x + origin_x, y + origin_y) : game_answer;
    set_reg(c, EAX, answer ? 1u : 0u);
    // NFSU2_POINTER_TRACE=1: every object the mouse is on (by the game's layout or by what is drawn), once until the pointer is on another.
    if (g_pointer_trace && (game_answer || answer) && (g_last_trace.object != object || g_last_trace.game != game_answer || g_last_trace.drawn != answer)) {
        g_last_trace = {object, game_answer, answer};
        char line[384];
        std::snprintf(line, sizeof line, "pointer: mouse (%d, %d) = (%.1f, %.1f) in the %.1fx%.1f interface; object %08x placed [%.1f..%.1f]x[%.1f..%.1f], drawn [%.1f..%.1f]x[%.1f..%.1f] (scale %.3f%s): game %s, now %s",
                      i32_at(address_of("mouse_x")), i32_at(address_of("mouse_y")), x + origin_x, y + origin_y, screen.width, screen.height, object, placed.min_x, placed.max_x,
                      placed.min_y, placed.max_y, drawn.min_x, drawn.max_x, drawn.min_y, drawn.max_y, scale_x, rect.min_x != layout.min_x ? ", HUD table offset" : "",
                      game_answer ? "hit" : "miss", answer ? "hit" : "miss");
        GuestPlatform::active()->log_line(line);
    }
}

// Where a rectangle of the interface (relative to its origin) is drawn, in the same units.
Extent drawn_where(const Extent& rect, const Screen& screen, bool& moved) {
    const float origin_x = f32_at(address_of("hud_pos_x_global")), origin_y = f32_at(address_of("fe_origin_y"));
    const Extent placed{rect.min_x + origin_x, rect.max_x + origin_x, rect.min_y + origin_y, rect.max_y + origin_y};
    Decision d = drawn_decision(placed);
    d.stretch_x = 1.0f;   // a widened backdrop is not a button
    const auto [scale_x, scale_y] = drawn_fe_scale();
    const auto map_x = interface_math::drawn_axis(d, scale_x, 0.5f * screen.width, false), map_y = interface_math::drawn_axis(d, scale_y, 0.5f * screen.height, true);
    moved = !map_x.identity() || !map_y.identity();
    if (!moved) return rect;
    const Extent drawn = interface_math::drawn_rect(placed, map_x, map_y);
    return {drawn.min_x - origin_x, drawn.max_x - origin_x, drawn.min_y - origin_y, drawn.max_y - origin_y};
}
}  // namespace

void fe_drawn_rect(float& x0, float& y0, float& x1, float& y1) {
    Screen screen;
    bool moved = false;
    if (!screen_size(screen) || fe_movie_active()) return;
    const Extent e = drawn_where({x0, x1, y0, y1}, screen, moved);
    if (moved) { x0 = e.min_x; x1 = e.max_x; y0 = e.min_y; y1 = e.max_y; }
}
void set_portrait_menu_backdrop(std::function<void()> draw) { g_menu_backdrop = std::move(draw); }
void set_portrait_title_picture(std::function<bool(float)> draw) { g_title_picture = std::move(draw); }

void install_interface_anchoring(const WidescreenSettings& settings) {
    g_settings = settings;
    // The hit test follows what is drawn (see hit_test): always on with the fix, it gives the game's own answer wherever nothing is moved.
    if (!g_rect_buffer) g_rect_buffer = nfsu2::guest::to_guest(guest_storage(16));
    if (const char* trace = std::getenv("NFSU2_POINTER_TRACE"); trace && *trace && *trace != '0') g_pointer_trace = true;
    install_hook("fe_hit_test", hit_test);
    const bool scaled = settings.fe_scale != 1.0f || settings.auto_fit_fe;
    if (!(settings.fe_anchor && scaled) && !settings.fe_stretch_backdrops && !hud_lab_hook().active && !settings.portrait) return;
    events().process.push_back([] {
        ++g_frame;
        const HudLabHook& hook = hud_lab_hook();
        Screen screen{0.0f, 0.0f};
        if (hook.active && hook.begin_frame) {
            screen_size(screen);
            // In portrait the layout is the game's own, 640 units wide, whatever the screen (decide_portrait).
            hook.begin_frame(g_frame, portrait_active(g_settings) ? nfsu2::portrait::kLayoutWidth : screen.width, screen.height);
        }
    });
    install_hook("fe_batch_begin", batch_begin);
    install_hook("fe_batch_end", batch_end);
    install_hook("fe_quad_x0", quad_load<0, false>);
    install_hook("fe_quad_y0", quad_load<0, true>);
    install_hook("fe_quad_x1", quad_load<1, false>);
    install_hook("fe_quad_y1", quad_load<1, true>);
    install_hook("fe_quad_x2", quad_load<2, false>);
    install_hook("fe_quad_y2", quad_load<2, true>);
    install_hook("fe_quad_x3", quad_load<3, false>);
    install_hook("fe_quad_y3", quad_load<3, true>);
    install_hook("fe_line_ax", line_load<false, false>);
    install_hook("fe_line_ay", line_load<false, true>);
    install_hook("fe_line_bx", line_load<true, false>);
    install_hook("fe_line_by", line_load<true, true>);
}
}  // namespace nfsu2raw::mods
