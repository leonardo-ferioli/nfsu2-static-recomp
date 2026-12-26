// The HUD lab without a window: group keys, overrides, layout files, the text commands, outlines and the PNG writer.
#include "hud_lab.hpp"
#include "hud_lab_image.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace nfsu2::hudlab;
namespace fs = std::filesystem;

namespace {
int failures = 0;
bool verbose = false;
void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", what); ++failures; }
    else if (verbose) std::fprintf(stderr, "ok   %s\n", what);
}
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
uint32_t be32(const std::vector<uint8_t>& v, size_t at) { return uint32_t(v[at]) << 24 | uint32_t(v[at + 1]) << 16 | uint32_t(v[at + 2]) << 8 | v[at + 3]; }
}  // namespace

int main(int argc, char** argv) {
    verbose = argc > 1 && std::string(argv[1]) == "-v";
    // ---- keys: stable, tolerant to float noise, text round trip
    const Box speedo{520, 630, 380, 470};
    const uint16_t k = group_key(speedo);
    check(k != 0, "key is never 0");
    check(group_key({520.4f, 629.7f, 380.3f, 470.2f}) == k, "float noise does not change the key");
    check(group_key({10, 120, 380, 470}) != k, "another place, another key");
    uint16_t back = 0;
    check(parse_key(key_text(k), back) && back == k, "key text round trip");
    check(!parse_key("zzzz", back) && !parse_key("123", back) && !parse_key("0000", back), "bad keys refused");

    // ---- overrides + layout text
    Layout layout;
    layout.overrides[k] = {-120.0f, 40.0f, 0.8f, false};
    layout.overrides[0x00ab] = {0, 0, 1, true};
    layout.names[k] = "speedometer";
    const std::string text = format_layout("touch", "original", layout);
    Layout parsed;
    std::string error;
    check(parse_layout(text, parsed, error), "layout text parses");
    check(parsed.overrides.size() == 2 && parsed.overrides.at(k).dx == -120.0f && parsed.overrides.at(k).scale == 0.8f, "override values survive");
    check(parsed.overrides.at(0x00ab).hidden && parsed.names.at(k) == "speedometer", "hidden flag and name survive");
    check(!parse_layout("[group 12]\ndx=1\n", parsed, error) && has(error, "line 1"), "bad group key refused with a line number");
    check(!parse_layout("[group 00ab]\nscale=99\n", parsed, error), "scale out of range refused");
    check(parse_layout("[group 00ab]\ndy=-318\nanchor=top\n", parsed, error) && parsed.overrides.at(0x00ab).edge == 1 &&
              parse_layout(format_layout("p", "p", parsed), parsed, error) && parsed.overrides.at(0x00ab).edge == 1, "a portrait anchor is read and survives the file");
    check(!parse_layout("[group 00ab]\nanchor=left\n", parsed, error) && has(error, "anchor"), "an unknown anchor is refused");
    check(!parse_layout("[group 00ab]\nspeed=3\n", parsed, error) && has(error, "unknown key"), "unknown key refused");
    check(!parse_layout("dx=1\n", parsed, error), "value outside a section refused");

    // ---- commands
    const fs::path dir = fs::temp_directory_path() / "nfsu2_hud_lab_test";
    fs::remove_all(dir);
    Lab lab(dir.string());
    lab.begin_frame(10);
    lab.observe(k, speedo, speedo);
    lab.observe(k, {620, 640, 400, 410}, {620, 640, 400, 410});  // a second object of the same group in the same frame grows the box
    lab.observe(0x00ab, {10, 60, 20, 40}, {10, 60, 20, 40});
    auto groups = lab.groups();
    check(groups.size() == 2 && groups[0].key == 0x00ab, "groups sorted top to bottom");
    check(groups[1].original.max_x == 640.0f && groups[1].original.min_x == 520.0f, "objects of one group are united within a frame");
    check(has(lab.execute("list"), key_text(k)), "list names the group");
    check(has(lab.execute("name " + key_text(k) + " speedometer"), "speedometer"), "name");
    check(has(lab.execute("set speedometer dx=-100 dy=20 scale=0.75"), "dx=-100"), "set by name");
    Override o = lab.override_for(k);
    check(o.dx == -100.0f && o.dy == 20.0f && o.scale == 0.75f && !o.hidden, "override stored");
    check(has(lab.execute("set " + key_text(k) + " hide=1"), "hidden") && lab.override_for(k).hidden, "hide");
    check(has(lab.execute("set " + key_text(k) + " scale=abc"), "error"), "bad number refused");
    check(has(lab.execute("set " + key_text(k) + " scale=-1"), "error"), "negative scale refused");
    check(has(lab.execute("set nobody dx=1"), "no group"), "unknown name refused");
    lab.execute("reset " + key_text(k));
    check(lab.override_for(k).is_default(), "reset");
    lab.execute("to speedometer 100 50");  // the group's box is 520..640 x 380..470: its centre is (580, 425)
    o = lab.override_for(k);
    check(std::abs(o.dx - (100.0f - 580.0f)) < 0.01f && std::abs(o.dy - (50.0f - 425.0f)) < 0.01f, "to: centre moves to the target");
    check(has(lab.execute("to 00ff 1 1"), "not been seen"), "to an unseen group is refused");

    // ---- layout files
    check(has(lab.execute("save touch"), "saved"), "save");
    check(fs::exists(dir / "touch.ini"), "file written");
    lab.execute("reset all");
    check(lab.override_for(k).is_default(), "reset all");
    check(has(lab.execute("load touch"), "loaded") && lab.override_for(k).dy == o.dy && lab.name_of(k) == "speedometer", "load restores overrides and names");
    check(has(lab.execute("layouts"), "touch"), "layouts lists the file");
    check(has(lab.execute("copy touch touch2"), "saved") && fs::exists(dir / "touch2.ini"), "copy");
    check(has(lab.execute("save original"), "error") && has(lab.execute("save ../x"), "error"), "save names are restricted");
    check(has(lab.execute("load missing"), "error"), "load missing file");
    check(has(lab.execute("load original"), "loaded") && lab.override_for(k).is_default(), "original is the empty layout");

    // ---- snap request
    check(has(lab.execute("snap"), "queued"), "snap");
    SnapRequest r = lab.take_snap_request();
    check(r.pending && r.all && r.file.empty(), "snap request: all groups");
    check(!lab.take_snap_request().pending, "request is taken once");
    lab.execute("snap shot1.png 00ab");
    r = lab.take_snap_request();
    check(r.pending && !r.all && r.keys.size() == 1 && r.keys[0] == 0x00ab && r.file == "shot1.png", "snap with a file and a group");
    check(has(lab.execute("frobnicate"), "unknown command") && lab.execute("   ").empty(), "unknown and empty commands");

    // ---- image: outline + labels + PNG
    Frame f;
    f.width = 640;
    f.height = 360;
    f.bgra.assign(size_t(f.width) * size_t(f.height) * 4, 0x20);
    const std::vector<GroupSeen> list = lab.groups();
    check(outline_groups(f, list, {}, 640.0f * 16.0f / 12.0f * 0.75f, 480.0f) == 2, "two groups outlined");
    check(outline_groups(f, list, {0x00ab}, 640.0f, 480.0f) == 1, "only the chosen group");
    const PixelBox pb = to_pixels({0, 100, 0, 240}, 200.0f, 480.0f, 400, 480);
    check(pb.x0 == 0 && pb.x1 == 200 && pb.y1 == 240, "pixel mapping");
    const PixelBox wide = fit_area(640.0f, 480.0f, 1280, 720);   // 4:3 in a 16:9 frame: bars at the sides
    check(wide.y0 == 0 && wide.y1 == 720 && wide.x0 == 160 && wide.x1 == 1120, "fit_area: pillarbox");
    const PixelBox tall = fit_area(853.0f, 480.0f, 800, 800);    // wide interface in a square frame: bars above and below
    check(tall.x0 == 0 && tall.x1 == 800 && tall.y0 > 100 && tall.y1 < 700, "fit_area: letterbox");
    Frame g2;
    g2.width = 1280; g2.height = 720; g2.bgra.assign(size_t(1280) * 720 * 4, 0);
    check(outline_groups(g2, list, {}, 640.0f, 480.0f, wide) == 2, "outlines inside the fitted area");
    check(g2.bgra[(size_t(10) * 1280 + 10) * 4 + 3] == 0, "nothing is drawn in the bars");
    const std::string png_path = (dir / "t.png").string();
    check(write_png(png_path, f, error), "png written");
    std::ifstream in(png_path, std::ios::binary);
    std::vector<uint8_t> png((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();  // an open file would stop remove_all on Windows
    check(png.size() > 100 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G', "png signature");
    // Walk the chunks: every CRC must match, IHDR holds the size, the stored zlib blocks hold exactly the RGB rows.
    size_t pos = 8;
    bool crc_ok = true, saw_end = false;
    std::vector<uint8_t> idat;
    uint32_t w = 0, h = 0;
    while (pos + 12 <= png.size()) {
        const uint32_t len = be32(png, pos);
        const std::string type(png.begin() + std::ptrdiff_t(pos + 4), png.begin() + std::ptrdiff_t(pos + 8));
        if (pos + 12 + len > png.size()) { crc_ok = false; break; }
        if (crc32_ieee(&png[pos + 4], len + 4) != be32(png, pos + 8 + len)) crc_ok = false;
        if (type == "IHDR") { w = be32(png, pos + 8); h = be32(png, pos + 12); }
        if (type == "IDAT") idat.insert(idat.end(), png.begin() + std::ptrdiff_t(pos + 8), png.begin() + std::ptrdiff_t(pos + 8 + len));
        if (type == "IEND") saw_end = true;
        pos += 12 + len;
    }
    check(crc_ok && saw_end && w == 640 && h == 360, "png chunks, CRCs and size");
    std::vector<uint8_t> raw;
    size_t zp = 2;
    while (zp + 5 <= idat.size() - 4) {
        const bool last = idat[zp] & 1;
        const size_t n = size_t(idat[zp + 1]) | size_t(idat[zp + 2]) << 8;
        raw.insert(raw.end(), idat.begin() + std::ptrdiff_t(zp + 5), idat.begin() + std::ptrdiff_t(zp + 5 + n));
        zp += 5 + n;
        if (last) break;
    }
    check(raw.size() == size_t(360) * (1 + 640 * 3), "decoded size");
    check(be32(idat, idat.size() - 4) == adler32(raw.data(), raw.size()), "adler32 of the zlib stream");
    // pixel (100,100) of the frame equals the decoded one (RGB order)
    const uint8_t* px = &f.bgra[(size_t(100) * 640 + 100) * 4];
    const uint8_t* rp = &raw[size_t(100) * (1 + 640 * 3) + 1 + 100 * 3];
    check(rp[0] == px[2] && rp[1] == px[1] && rp[2] == px[0], "pixels survive");
    check(!write_png((dir / "no_such_dir" / "x.png").string(), f, error), "unwritable path reported");

    // ---- remembered regions: a changed group's place is kept, for the pieces that follow it when its key changes (after a crash the game draws
    //      the speedometer another way: new keys, and the speedometer's own key is not drawn any more)
    {
        Layout with_region;
        with_region.overrides[0x8960].dy = -150;
        with_region.regions[0x8960] = {588, 951, 214, 577};
        Layout back;
        check(parse_layout(format_layout("r", "original", with_region), back, error) && back.regions.count(0x8960) &&
                  back.regions[0x8960].min_x == 588 && back.regions[0x8960].max_y == 577, "a region survives the layout file");
        check(!parse_layout("[group 00ab]\nregion=1 2 3\n", back, error) && has(error, "bad region"), "a short region is refused");
        Lab r(dir.string());
        r.execute("set 8960 dy=-150");
        r.begin_frame(1);
        r.observe(0x8960, {600, 900, 300, 560}, {600, 900, 150, 410});
        r.observe(0x00cd, {10, 60, 20, 40}, {10, 60, 20, 40});          // unchanged: no region kept
        r.begin_frame(500);                                              // long after: 8960 is not drawn any more
        const auto targets = r.follow_targets();
        check(targets.size() == 1 && targets[0].key == 0x8960 && targets[0].region.min_x == 600 && targets[0].change.dy == -150,
              "the changed group's region is remembered when it is no longer drawn; unchanged groups have none");
        // The game's HUD on screen (the player can drive): the speedometer, or a piece in its region, drawn in the last frames.
        check(!r.known_hud_drawn(10), "nothing drawn lately: the game's HUD is not on screen");
        r.execute("name 8960 velocimetro");
        r.observe(0x00cd, {10, 60, 20, 40}, {10, 60, 20, 40});
        check(!r.known_hud_drawn(10), "with a named speedometer, another piece does not count");
        r.observe(0x0aa3, {627, 925, 330, 530}, {627, 925, 180, 380});   // the speedometer drawn with a new key, inside its region
        check(r.known_hud_drawn(10), "the speedometer under a new key, inside its region, counts");
        r.begin_frame(520);
        check(!r.known_hud_drawn(10), "and stops counting when it is not drawn any more");
        // The other race HUDs: any piece on screen; pieces parked above or below the screen do not count.
        check(!r.any_hud_on_screen(10), "nothing drawn lately: no HUD on screen");
        r.observe(0x31af, {379, 469, -129, -112}, {379, 469, -129, -112});
        r.observe(0xa4ac, {261, 413, 798, 919}, {261, 413, 798, 919});
        check(!r.any_hud_on_screen(10), "pieces parked off screen (a race intro) do not count");
        r.observe(0xe197, {9, 166, 14, 142}, {9, 166, 14, 142});
        check(r.any_hud_on_screen(10), "a piece on screen counts");
        r.begin_frame(540);
        check(!r.any_hud_on_screen(10), "and stops counting when it is not drawn any more");
        check(!r.key_drawn(0xcea0, 10), "drag's indicator not drawn yet");
        r.observe(0xcea0, {0, 189, 308, 539}, {0, 189, 308, 539});
        check(r.key_drawn(0xcea0, 10) && !r.key_drawn(0x0ee5, 10), "drag's indicator drawn; another key is not");
        r.begin_frame(560);
        check(!r.key_drawn(0xcea0, 10), "and not any more");
    }

    // ---- screens of other shapes: the game keeps each piece at a fixed distance from the left edge, the centre or the right edge of an interface
    //      480 x aspect wide (hud_lab.hpp, kAnchors). A layout taken on the PC (tactil_v1: a 1284x744 window, 828.387 wide) keeps working on
    //      3:2, 16:9, 19.5:9 and 20:9 screens, and on the PC itself nothing changes.
    {
        struct Piece { float anchor, min_x, max_x, min_y, max_y; };   // min_x / max_x as placed on a screen `taken` wide
        const float taken = 828.387f;
        const auto place = [&](const Piece& p, float width) { return at_width({p.min_x, p.max_x, p.min_y, p.max_y}, p.anchor, taken, width); };
        const Piece minimap{0.0f, 5.3f, 155.2f, 300.4f, 460.1f}, speedo{1.0f, 585.3f, 955.1f, 210.4f, 580.3f}, menu_icon{0.5f, 349.2f, 381.4f, 8.3f, 40.6f},
                    arc_part{1.0f, 700.6f, 760.2f, 300.3f, 340.7f}, needle{0.5f, 120.3f, 309.1f, 308.2f, 539.4f}, other{0.5f, 500.2f, 560.6f, 100.1f, 120.3f};
        const uint16_t k_minimap = group_key(place(minimap, taken)), k_speedo = group_key(place(speedo, taken)), k_icon = group_key(place(menu_icon, taken));
        const uint16_t k_needle = group_key(place(needle, kDefaultLayoutWidth));   // the program's key, taken on the 16:9 window
        Layout pc;
        pc.virtual_width = taken;
        pc.overrides[k_minimap] = {-4, -417, 1, false};
        pc.overrides[k_icon] = {112.7f, -36, 0.5f, false};
        pc.overrides[k_speedo] = {0, -150, 1, false};
        pc.names[k_speedo] = "velocimetro";
        pc.regions[k_speedo] = place(speedo, taken);
        Layout back;
        check(parse_layout(format_layout("tactil_v1", "tactil_v1", pc), back, error) && std::fabs(back.virtual_width - taken) < 0.001f,
              "the layout's width survives the file (3 decimals)");
        Layout one;
        one.widths[0x00ab] = 1066.667f;
        one.names[0x00ab] = "x";
        check(parse_layout(format_layout("w", "w", one), back, error) && std::fabs(back.widths[0x00ab] - 1066.667f) < 0.001f, "a group's width survives the file");
        check(!parse_layout("[group 00ab]\nwidth=abc\n", back, error) && has(error, "bad width"), "a bad width is refused");
        {
            std::ofstream(dir / "shapes.ini", std::ios::binary) << format_layout("shapes", "shapes", pc);
        }
        const struct { const char* name; float width; } screens[] = {{"the PC's window (828.387)", taken}, {"3:2", 720.0f}, {"16:9", 853.333f},
                                                                    {"19.5:9", 1040.0f}, {"20:9 (1920x864)", 1066.667f}};
        for (const auto& screen : screens) {
            const float w = screen.width;
            const std::string on = std::string(" on ") + screen.name;
            Lab lab(dir.string());
            check(lab.load_layout_file("shapes", error), ("the layout loads" + on).c_str());
            lab.set_virtual_width(w);
            lab.begin_frame(100);
            check(lab.key_for(place(minimap, w)) == k_minimap, ("a piece at the left edge keeps its key" + on).c_str());
            check(lab.key_for(place(speedo, w)) == k_speedo, ("the speedometer (right edge) is found" + on).c_str());
            check(lab.key_for(place(menu_icon, w)) == k_icon, ("a centred piece is found" + on).c_str());
            lab.watch_key(k_needle, kDefaultLayoutWidth);
            check(lab.key_for(place(needle, w)) == k_needle, ("a watched key taken at 16:9 is found" + on).c_str());
            check(lab.key_for(place(other, w)) == group_key(place(other, w)), ("a piece the layout does not know keeps its own key" + on).c_str());
            if (w == taken)
                for (const Piece* p : {&minimap, &speedo, &menu_icon, &arc_part, &other})
                    check(lab.key_for(place(*p, w)) == group_key(place(*p, w)), "on the screen the layout was taken on, every key is the piece's own");
            // The race intro: nothing of the HUD; then the speedometer (or a piece of it under another key) shows the controls.
            check(!lab.known_hud_drawn(10), ("no HUD drawn: the controls wait" + on).c_str());
            lab.observe(group_key(place(other, w)), place(other, w), place(other, w));
            check(!lab.known_hud_drawn(10), ("another piece is not the speedometer" + on).c_str());
            const uint16_t arc_key = lab.key_for(place(arc_part, w));
            lab.observe(arc_key, place(arc_part, w), place(arc_part, w));
            check(lab.known_hud_drawn(10), ("a part of the speedometer under its own key, inside its region, counts" + on).c_str());
            // That part moves with the speedometer, about the speedometer's centre as placed on this screen.
            Override change;
            float px = 0, py = 0;
            const Box region_here = place(speedo, w);
            check(lab.follow(arc_key, place(arc_part, w), change, px, py) && change.dy == -150 && std::fabs(px - region_here.center_x()) < 0.01f &&
                      std::fabs(py - region_here.center_y()) < 0.01f,
                  ("a part of the speedometer follows its change, pivot on this screen" + on).c_str());
            check(!lab.follow(group_key(place(minimap, w)), place(minimap, w), change, px, py), ("a piece outside every region follows nothing" + on).c_str());
            lab.begin_frame(200);
            lab.observe(k_speedo, place(speedo, w), place(speedo, w));
            check(lab.known_hud_drawn(10), ("the speedometer itself counts" + on).c_str());
            const auto targets = lab.follow_targets();
            check(targets.size() >= 1 && std::fabs(targets.back().region.min_x - speedo.min_x) < 0.01f,
                  ("the speedometer's region stays at the width it was taken at" + on).c_str());
            std::string notes;
            for (const std::string& n : lab.take_notes()) notes += n + "\n";
            check(has(notes, key_text(k_speedo) + " (velocimetro) found as") == (w != taken), ("the log says when a key is found on a screen of another width" + on).c_str());
            check(lab.take_notes().empty(), "each note once");
        }
        // Editing on another screen: a group set there is taken at that width (kept when the layout is saved).
        Lab edit(dir.string());
        check(edit.load_layout_file("shapes", error), "the layout loads for editing");
        edit.set_virtual_width(853.333f);
        edit.begin_frame(1);
        const uint16_t k_other = edit.key_for(place(other, 853.333f));
        edit.execute("set " + key_text(k_other) + " dx=10");
        edit.observe(k_other, place(other, 853.333f), place(other, 853.333f));
        edit.observe(k_minimap, place(minimap, 853.333f), place(minimap, 853.333f));
        edit.execute("save shapes2");
        Layout saved;
        std::ifstream in2(dir / "shapes2.ini", std::ios::binary);
        std::stringstream ss2;
        ss2 << in2.rdbuf();
        check(parse_layout(ss2.str(), saved, error) && std::fabs(saved.widths[k_other] - 853.333f) < 0.001f && std::fabs(saved.virtual_width - taken) < 0.001f &&
                  !saved.widths.count(k_speedo),
              "a group set on another screen keeps that width; the others keep the layout's");
        Lab other_screen(dir.string());
        check(other_screen.load_layout_file("shapes2", error), "the edited layout loads");
        other_screen.set_virtual_width(1066.667f);
        check(other_screen.key_for(place(other, 1066.667f)) == k_other && other_screen.key_for(place(speedo, 1066.667f)) == k_speedo,
              "groups taken at two widths are both found on a third");
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("PASS hud_lab\n");
    return 0;
}
