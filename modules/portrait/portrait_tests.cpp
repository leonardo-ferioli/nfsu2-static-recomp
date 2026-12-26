// The portrait mode's arithmetic (portrait.hpp), without the game.
#include "portrait.hpp"
#include "title_extension.hpp"
#include "hub_backdrop.hpp"
#include "../../mods_interface_math.hpp"
#include <cstdio>

using namespace nfsu2::portrait;
namespace im = nfsu2raw::mods::interface_math;

namespace {
int failures = 0;
void check(bool ok, const char* what) { if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); } }
bool near(float a, float b, float tolerance = 1e-2f) { return std::fabs(a - b) <= tolerance; }
}  // namespace

int main() {
    {
        const auto quads = title_extension(-212.0f, 428.0f, 471.0f);
        float top = 0, bottom = kLayoutHeight, sky_light = 1, ground_light = 1;
        bool inside = true, seam = true, covered = true;
        for (const auto& q : quads) {
            covered = covered && q.corner[0].x == -212.0f && q.corner[1].x == 428.0f && q.corner[0].y < q.corner[2].y && q.alpha > 0 && q.alpha <= 1;
            for (const auto& p : q.corner) {
                inside = inside && p.u >= 0 && p.u <= 1 && p.v >= 0 && p.v <= 1 && p.r >= 0 && p.r <= 1 && p.b <= 1;
                if (p.y == 0.0f) seam = seam && near(p.v, inside_texture(0.0f), 1e-5f) && near(p.r, 1);
                if (p.y == kLayoutHeight) seam = seam && near(p.v, inside_texture(1.0f), 1e-5f) && near(p.r, 1);
                if (p.y < top) { top = p.y; sky_light = p.r; }
                if (p.y > bottom) { bottom = p.y; ground_light = p.r; }
            }
        }
        check(!quads.empty() && near(top, -471.0f) && near(bottom, kLayoutHeight + 471.0f), "the title's extension reaches both ends of the screen");
        check(inside && covered, "it only uses the picture, across its whole width");
        check(seam, "it starts with the picture's own edge, as bright as it");
        check(sky_light < 0.3f && ground_light < 0.15f, "it is dark at the ends");
        check(inside_texture(0.0f) * 1024.0f > 1.0f && (1.0f - inside_texture(1.0f)) * 1024.0f > 1.0f && inside_texture(0.5f) == 0.5f, "a texel or more inside the repeating texture");
        check(title_extension(0, 640, 0).empty(), "nothing to extend, no quads");
    }
    for (const float height : {1440.0f, 2340.0f, 2400.0f, 2640.0f}) {   // 3:4, 9:19.5, 9:20, 9:22
        const Backdrop b = hub_backdrop(1080.0f, height, 1080.0f, 1912.0f);
        const float free = 0.5f * (height - 810.0f);
        check(!b.top.empty() && b.top.size() == b.bottom.size(), "the menu's backdrop is there on an upright screen");
        check(b.top.front().y == 0 && b.top.front().v == 0 && b.top.front().alpha == 1 && b.bottom.back().y == height && b.bottom.back().v == 1 && b.bottom.back().alpha == 1, "it begins at the screen's edges, solid");
        check(near(b.top.back().y, free) && near(b.top.back().alpha, 0) && near(b.bottom.front().y, height - free) && near(b.bottom.front().alpha, 0), "it is gone where the menus begin");
        bool ordered = true;
        for (const auto* strip : {&b.top, &b.bottom})
            for (size_t i = 1; i < strip->size(); ++i) ordered = ordered && (*strip)[i].y > (*strip)[i - 1].y && (*strip)[i].v > (*strip)[i - 1].v;
        check(ordered && b.top.back().v <= 0.5f && b.bottom.front().v >= 0.5f, "each strip goes down the picture, in its own half");
    }
    {   // the title's tall picture: the whole screen covered, proportions kept, middle at the middle
        const TitleArea tall = title_area(1080, 2400, 1536, 2720), wide = title_area(1536, 2048, 1536, 2720), none = title_area(1920, 1080, 1536, 2720);
        check(tall.shown && near(tall.v0, 0) && near(tall.v1, 1) && near(tall.u0 + tall.u1, 1) && near((tall.u1 - tall.u0) * 1536 / 2720, 1080.0f / 2400.0f, 1e-3f), "a taller screen: the sides are cut");
        check(wide.shown && near(wide.u0, 0) && near(wide.u1, 1) && near(wide.v0 + wide.v1, 1) && near(1536.0f / ((wide.v1 - wide.v0) * 2720), 1536.0f / 2048.0f, 1e-3f), "a less tall one: the top and the bottom");
        check(!none.shown && !title_area(1080, 2400, 0, 0).shown, "not in landscape, not without a picture");
    }
    check(hub_backdrop(1920, 1080, 1080, 1912).top.empty() && hub_backdrop(1024, 768, 1080, 1912).top.empty() && hub_backdrop(1080, 2400, 0, 0).top.empty(), "no backdrop in landscape, at 4:3 or without a picture");
    {   // the main menu's pieces, as measured
        check(menu_background(38, 600, 15, 167) == MenuPart::header && menu_background(39, 601, 17, 153) == MenuPart::header, "the strip of the title and the icons");
        check(menu_background(171, 602, 429, 480) == MenuPart::buttons && menu_background(36, 168, 429, 480) == MenuPart::other, "the strip of the buttons");
        check(menu_background(38, 600, 25, 437) == MenuPart::window && menu_background(38, 600, 155, 427) == MenuPart::panel, "a dialog; a panel is not one");
        check(menu_background(38, 600, 15, 139) == MenuPart::header && menu_background(47, 595, 389, 427) == MenuPart::other && menu_background(39, 601, 149, 347) == MenuPart::other, "the car lot's title; its figures and a small dialog are no strip");
        check(menu_background(0, 640, 0, 480) == MenuPart::other && menu_background(45, 593, 75, 137) == MenuPart::other, "nor a full picture, nor the icons' own band");
        const float s = 0.3375f, inset = 0.0f;
        const auto on_screen = [&](float y, float dy) { return 240.0f + (y + dy - 240.0f) * s; };
        const float up = menu_translation(15, 167, true, true, true, s, inset), down = menu_translation(429, 480, true, true, true, s, inset);
        check(on_screen(13, up) > 0 && on_screen(13, up) < 12 && on_screen(167, up) < 0.13f * 480, "the title and the icons at the top");
        check(on_screen(429, down) > 0.75f * 480 && on_screen(480, down) < 0.90f * 480, "the buttons between the middle and the bottom");
        check(menu_translation(155, 427, true, true, true, s, inset) == 0 && menu_translation(350, 416, true, true, true, s, inset) == 0, "the panels and the song stay");
        check(menu_translation(15, 167, false, true, true, s, inset) == 0 && menu_translation(429, 480, true, false, true, s, inset) == 0, "a screen without a strip keeps its pieces");
        check(menu_translation(389, 427, true, true, false, s, inset) == down && menu_translation(350, 416, true, true, false, s, inset) == down && menu_translation(331, 347, true, true, false, s, inset) == 0, "no panel: the figures and the song go down with the buttons");
        check(menu_translation(15, 167, true, true, true, 1.0f, inset) == 0, "no room, no move");
    }
    check(outside_picture(-90, -70) && outside_picture(-20, 0) && outside_picture(480, 500), "a piece above or below the picture is not drawn");
    check(!outside_picture(-5, 10) && !outside_picture(470, 490) && !outside_picture(-10, 490) && !outside_picture(200, 220), "a piece with a part inside is drawn whole");
    check(!active(false, 1080, 2400) && !active(true, 2400, 1080) && !active(true, 1000, 1000) && !active(true, 0, 0) && active(true, 1080, 2400), "only when asked for, on a screen taller than wide");

    for (const float aspect : {1080.0f / 2400.0f, 9.0f / 16.0f, 10.0f / 16.0f, 3.0f / 4.0f}) {
        const float width = 480.0f * aspect, s = interface_scale(aspect), left = layout_left(width);
        im::Decision plain;
        const im::AxisMap x = im::drawn_axis(plain, s, 0.5f * width, false);
        check(near(x(left), 0.0f) && near(x(left + kLayoutWidth), width), "the 640 units go from one side of the screen to the other");
        const im::AxisMap menu_y = im::drawn_axis(plain, s, 240.0f, true);
        check(near(menu_y(480.0f) - menu_y(0.0f), 480.0f * s) && near(menu_y(240.0f), 240.0f), "a menu is centred, as tall as its width asks");

        const float inset = inset_units(0.06f, aspect);
        const auto drawn = [&](float y, float mid, Edge edge) {
            im::Decision d; d.scale = s; d.dy = edge_translation(mid, s, 0.30f, edge, inset);
            return im::drawn_axis(d, s, 240.0f, true)(y);
        };
        check(near(drawn(20.0f, 30.0f, Edge::zone), inset + 20.0f * s), "a piece of the top stays at the top, below the cutout");
        check(near(drawn(470.0f, 440.0f, Edge::zone), 480.0f - 10.0f * s), "a piece of the bottom stays at the bottom");
        check(near(drawn(240.0f, 240.0f, Edge::zone), 240.0f), "a piece of the middle stays in the middle");
        check(near(drawn(327.0f, 391.0f, Edge::top), inset + 327.0f * s), "a layout can send a piece of the bottom to the top");

        const float race = camera_zoom_out(aspect, true, 1.0f), menu = camera_zoom_out(aspect, false, 1.0f);
        check(near(menu, std::min(1.0f / s, kFrontEndMaxZoomOut)) && menu < 1.975f, "the front end sees 4:3's width, or as much as its scenery fills");
        check(race > 1.0f && race < 1.0f / s, "a race sees something between");
        check(camera_zoom_out(aspect, true, 100.0f) <= 1.0f / s + 1e-4f && camera_zoom_out(aspect, true, 0.01f) >= 1.0f, "the player's factor stays within both");
    }
    check(camera_zoom_out(kOriginalAspect, true, 1.0f) == 1.0f && camera_zoom_out(16.0f / 9.0f, false, 1.0f) == 1.0f, "4:3 and wider: the camera as it was");
    // The share of the screen's width is the same number of pixels for the HUD (480 units are the height) and the touch controls.
    check(near(inset_units(0.1f, 0.45f) / 480.0f * 2400.0f, 108.0f), "the inset in units is the inset in pixels");
    if (!failures) std::puts("PASS portrait");
    return failures ? 1 : 0;
}
