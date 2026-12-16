#include "hud_lab_glue.hpp"

#include <atomic>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <vector>

#include "hud_lab.hpp"
#include "hud_mode.hpp"
#include "hud_lab_image.hpp"
#include "mods_hud_lab_hook.hpp"
#include "mods_internal.hpp"

namespace nfsu2raw::mods { float current_fe_scale(); }   // mods_frontend.cpp: the HUD scale the race projection uses now

namespace nfsu2::hudlab {
namespace fs = std::filesystem;

namespace {
using nfsu2raw::mods::HudLabBox;
using nfsu2raw::mods::HudLabTransform;

struct Session {
    std::unique_ptr<Lab> lab;
    fs::path dir;
    nue_gfx gfx = nullptr;
    float virtual_w = 0, virtual_h = 0;
    int snap_counter = 0;
    uint32_t frame = 0;

    // The answer being built for the commands being run.
    std::string id_line;
    std::vector<std::string> answers;
    int pending_snaps = 0;       // snapshots asked for and not written yet
    std::mutex mutex;            // answers and pending_snaps: a capture callback may come from another thread

    // "scene": a still of the game for the external editor, in layers (see start_scene). Guarded by `mutex`.
    struct Scene {
        bool active = false;
        std::vector<GroupSeen> pieces;   // the groups on screen when it started, with where they were shown
        int step = -1;                   // -1: the clean frame (no HUD); k: pieces[k] alone
        int wait = 0;                    // frames left before the next capture (the hidden state must have reached a presented frame)
        bool capturing = false;
        Frame clean;
        float vw = 0, vh = 0, fe_scale = 1;
        fs::path folder;
        std::vector<std::string> written;
    } scene;
};
Session* g_session = nullptr;
std::atomic<bool> g_scene_busy{false};

Box to_box(const HudLabBox& b) { return {b.min_x, b.max_x, b.min_y, b.max_y}; }

void write_reply_locked(Session& s) {
    const fs::path tmp = s.dir / "reply.tmp", target = s.dir / "reply.txt";
    {
        std::ofstream out(tmp, std::ios::binary);
        if (!out) return;
        if (!s.id_line.empty()) out << s.id_line << "\n";
        for (const std::string& a : s.answers) out << a << "\n";
    }
    std::error_code ec;
    fs::remove(target, ec);
    fs::rename(tmp, target, ec);
}

// What a capture callback needs, copied when the snapshot was asked for.
struct SnapJob {
    Session* session;
    std::string file;
    std::vector<GroupSeen> groups;
    std::vector<uint16_t> only;
    float vw, vh;
    std::string layout;
};

void NUE_CALL on_capture(void* user, int32_t width, int32_t height, int32_t pitch, const void* pixels) {
    std::unique_ptr<SnapJob> job(static_cast<SnapJob*>(user));
    Session& s = *job->session;
    std::string answer;
    if (!pixels || width <= 0 || height <= 0) {
        answer = "error: the capture came back empty";
    } else {
        Frame f;
        f.width = width;
        f.height = height;
        f.bgra.resize(size_t(width) * size_t(height) * 4);
        for (int y = 0; y < height; ++y) std::copy_n(static_cast<const uint8_t*>(pixels) + size_t(y) * size_t(pitch), size_t(width) * 4, &f.bgra[size_t(y) * size_t(width) * 4]);
        const PixelBox area = fit_area(job->vw, job->vh, width, height);
        const int drawn = outline_groups(f, job->groups, job->only, job->vw, job->vh, area);
        std::string error;
        const std::string path = (s.dir / job->file).string();
        if (write_png(path, f, error)) answer = "snapshot " + path + " (" + std::to_string(width) + "x" + std::to_string(height) + ", " + std::to_string(drawn) + " groups outlined, layout " + job->layout + ")";
        else answer = "error: " + error;
    }
    std::lock_guard<std::mutex> lock(s.mutex);
    s.answers.push_back(answer);
    if (--s.pending_snaps <= 0) write_reply_locked(s);
}

// ---- scene: the game's HUD in layers, for modules/touch_hud/tools/touch_hud_editor.html
//   clean.png        the frame with the whole HUD hidden (and no touch controls)
//   piece_<key>.png  each piece of the HUD alone, cut out of its frame against the clean one (straight alpha), at the size it is shown now
//   scene.ini        the frame size, where the interface sits in it, how many interface units a pixel is, and for each piece its picture,
//                    where it is drawn now and the lab change it has (dx, dy in interface units, scale, hide)
// The capture is the presented frame: a scene of a still car, without rain, cuts the pieces cleanest.
void NUE_CALL on_scene_capture(void* user, int32_t width, int32_t height, int32_t pitch, const void* pixels);

void scene_request_locked(Session& s) {
    s.scene.capturing = true;
    if (nue_gfx_request_capture(s.gfx, on_scene_capture, &s) != NUE_OK) {
        s.scene.capturing = false;
        s.scene.active = false;
        g_scene_busy = false;
        s.answers.push_back("error: scene: nue_gfx_request_capture failed");
        write_reply_locked(s);
    }
}

std::string num_text(float v) {
    char t[32];
    std::snprintf(t, sizeof t, "%.3f", double(v));
    return t;
}

void finish_scene_locked(Session& s) {
    Session::Scene& sc = s.scene;
    std::string error;
    if (!write_png((sc.folder / "clean.png").string(), sc.clean, error, false)) s.answers.push_back("error: scene: clean.png: " + error);
    const PixelBox area = fit_area(sc.vw, sc.vh, sc.clean.width, sc.clean.height);
    const float px_per_unit = sc.vw > 0 ? float(area.x1 - area.x0) / sc.vw : 1.0f;
    std::ofstream ini(sc.folder / "scene.ini", std::ios::binary);
    ini << "; A still of the game for modules/touch_hud/tools/touch_hud_editor.html, written by the HUD lab's \"scene\" command.\n"
        << "; units_per_pixel: interface units (what dx / dy in a lab layout count) per pixel of this frame moved on screen.\n"
        << "[scene]\nwidth=" << sc.clean.width << "\nheight=" << sc.clean.height << "\nlayout=" << s.lab->layout_name()
        << "\nvirtual_width=" << num_text(sc.vw) << "\nvirtual_height=" << num_text(sc.vh) << "\nhud_scale=" << num_text(sc.fe_scale)
        << "\nunits_per_pixel=" << num_text(1.0f / (px_per_unit * (sc.fe_scale > 0 ? sc.fe_scale : 1.0f))) << "\nbackground=clean.png\n";
    for (const GroupSeen& g : sc.pieces) {
        const std::string key = key_text(g.key);
        const std::string file = "piece_" + key + ".png";
        if (std::find(sc.written.begin(), sc.written.end(), file) == sc.written.end()) continue;
        PixelBox p = to_pixels(g.shown, sc.vw, sc.vh, area.x1 - area.x0, area.y1 - area.y0);
        const Override o = s.lab->override_for(g.key);
        ini << "\n[piece " << key << "]\nname=" << s.lab->name_of(g.key) << "\nimage=" << file;
        // The picture's rectangle in the frame (the cut is the group's box with a margin, clipped to the frame).
        const int m = 6;
        const int x0 = std::max(0, std::min(p.x0, p.x1) + area.x0 - m), y0 = std::max(0, std::min(p.y0, p.y1) + area.y0 - m);
        const int x1 = std::min(sc.clean.width, std::max(p.x0, p.x1) + area.x0 + m), y1 = std::min(sc.clean.height, std::max(p.y0, p.y1) + area.y0 + m);
        ini << "\nx0=" << x0 << "\ny0=" << y0 << "\nx1=" << x1 << "\ny1=" << y1 << "\ndx=" << num_text(o.dx) << "\ndy=" << num_text(o.dy)
            << "\nscale=" << num_text(o.scale) << "\nhide=" << (o.hidden ? 1 : 0) << "\n";
    }
    ini.close();
    // The whole layout in use, pieces off screen included: the editor keeps their changes when it writes the layout back.
    std::ofstream(sc.folder / "layout.ini", std::ios::binary) << format_layout(s.lab->layout_name(), s.lab->layout_name(), s.lab->layout());
    s.answers.push_back("scene " + sc.folder.string() + ": clean.png, " + std::to_string(sc.written.size()) + " pieces, scene.ini, layout.ini");
    sc.active = false;
    sc.clean = {};
    g_scene_busy = false;
    write_reply_locked(s);
}

void NUE_CALL on_scene_capture(void* user, int32_t width, int32_t height, int32_t pitch, const void* pixels) {
    Session& s = *static_cast<Session*>(user);
    std::lock_guard<std::mutex> lock(s.mutex);
    Session::Scene& sc = s.scene;
    sc.capturing = false;
    if (!sc.active) return;
    if (!pixels || width <= 0 || height <= 0) {
        sc.active = false;
        g_scene_busy = false;
        s.answers.push_back("error: scene: the capture came back empty");
        write_reply_locked(s);
        return;
    }
    Frame f;
    f.width = width;
    f.height = height;
    f.bgra.resize(size_t(width) * size_t(height) * 4);
    for (int y = 0; y < height; ++y) std::copy_n(static_cast<const uint8_t*>(pixels) + size_t(y) * size_t(pitch), size_t(width) * 4, &f.bgra[size_t(y) * size_t(width) * 4]);
    if (sc.step < 0) {
        sc.clean = std::move(f);
    } else if (sc.clean.width == width && sc.clean.height == height) {
        // The piece: where this frame differs from the clean one. Alpha grows with the difference (small differences are noise of the scene).
        const GroupSeen& g = sc.pieces[size_t(sc.step)];
        const PixelBox area = fit_area(sc.vw, sc.vh, width, height);
        PixelBox p = to_pixels(g.shown, sc.vw, sc.vh, area.x1 - area.x0, area.y1 - area.y0);
        const int m = 6;
        const int x0 = std::max(0, std::min(p.x0, p.x1) + area.x0 - m), y0 = std::max(0, std::min(p.y0, p.y1) + area.y0 - m);
        const int x1 = std::min(width, std::max(p.x0, p.x1) + area.x0 + m), y1 = std::min(height, std::max(p.y0, p.y1) + area.y0 + m);
        if (x1 > x0 && y1 > y0) {
            Frame cut;
            cut.width = x1 - x0;
            cut.height = y1 - y0;
            cut.bgra.resize(size_t(cut.width) * size_t(cut.height) * 4);
            int visible = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    const uint8_t* a = &f.bgra[(size_t(y) * size_t(width) + size_t(x)) * 4];
                    const uint8_t* b = &sc.clean.bgra[(size_t(y) * size_t(width) + size_t(x)) * 4];
                    const int d = std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])});
                    const int alpha = std::clamp((d - 10) * 255 / 40, 0, 255);
                    uint8_t* o = &cut.bgra[(size_t(y - y0) * size_t(cut.width) + size_t(x - x0)) * 4];
                    o[0] = a[0]; o[1] = a[1]; o[2] = a[2]; o[3] = uint8_t(alpha);
                    if (alpha > 0) ++visible;
                }
            const std::string file = "piece_" + key_text(g.key) + ".png";
            std::string error;
            if (visible > 0 && write_png((sc.folder / file).string(), cut, error, true)) sc.written.push_back(file);
        }
    }
    ++sc.step;
    if (sc.step >= int(sc.pieces.size())) { finish_scene_locked(s); return; }
    sc.wait = 3;
}

std::string start_scene(Session& s) {
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.scene.active) return "error: a scene is being made already";
    if (!(s.virtual_w > 0) || !(s.virtual_h > 0)) return "error: no race HUD on screen yet (start a race or free roam)";
    std::vector<GroupSeen> pieces;
    for (const GroupSeen& g : s.lab->groups(30))   // on screen: the box overlaps the interface space
        if (g.shown.max_x > 0 && g.shown.min_x < s.virtual_w && g.shown.max_y > 0 && g.shown.min_y < s.virtual_h) pieces.push_back(g);
    if (pieces.empty()) return "error: no piece of the HUD on screen";
    Session::Scene& sc = s.scene;
    sc = {};
    sc.active = true;
    sc.pieces = std::move(pieces);
    sc.step = -1;
    sc.wait = 3;
    sc.vw = s.virtual_w;
    sc.vh = s.virtual_h;
    sc.fe_scale = nfsu2raw::mods::current_fe_scale();
    sc.folder = s.dir / "scene";
    std::error_code ec;
    fs::create_directories(sc.folder, ec);
    for (const auto& entry : fs::directory_iterator(sc.folder, ec))   // a scene made before: its pieces go
        if (entry.path().extension() == ".png" || entry.path().filename() == "scene.ini") fs::remove(entry.path(), ec);
    g_scene_busy = true;
    return "";
}

bool plain_file_name(const std::string& n) {
    if (n.empty() || n.size() > 64 || n.find("..") != std::string::npos) return false;
    for (char c : n)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.')) return false;
    return n.size() > 4 && n.compare(n.size() - 4, 4, ".png") == 0;
}

void poll_commands(Session& s) {
    const fs::path cmd = s.dir / "cmd.txt";
    std::error_code ec;
    if (!fs::exists(cmd, ec)) return;
    std::string text;
    {
        std::ifstream in(cmd, std::ios::binary);
        if (!in) return;
        std::stringstream ss;
        ss << in.rdbuf();
        text = ss.str();
    }
    fs::remove(cmd, ec);
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        s.id_line.clear();
        s.answers.clear();
        s.pending_snaps = 0;
    }
    std::istringstream lines(text);
    std::string line;
    std::vector<std::string> answers;
    int snaps = 0;
    while (std::getline(lines, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        if (line[0] == '#') {
            std::lock_guard<std::mutex> lock(s.mutex);
            s.id_line = line;
            continue;
        }
        if (line == "scene") {
            const std::string error = start_scene(s);
            if (!error.empty()) answers.push_back(error);
            else ++snaps;   // answered when the scene is written
            continue;
        }
        std::string answer = s.lab->execute(line);
        const SnapRequest r = s.lab->take_snap_request();
        if (r.pending) {
            std::string file = r.file.empty() ? "snap_" + std::to_string(++s.snap_counter) + ".png" : r.file;
            if (!plain_file_name(file)) {
                answer = "error: a snapshot file name is letters, digits, _ - . and ends in .png";
            } else {
                auto* job = new SnapJob{&s, file, s.lab->groups(), r.all ? std::vector<uint16_t>{} : r.keys, s.virtual_w, s.virtual_h, s.lab->layout_name()};
                if (nue_gfx_request_capture(s.gfx, on_capture, job) == NUE_OK) {
                    ++snaps;
                    answer = "snapshot asked for: " + file + " (written on the next presented frame)";
                } else {
                    delete job;
                    answer = "error: nue_gfx_request_capture failed";
                }
            }
        }
        answers.push_back(answer);
    }
    std::lock_guard<std::mutex> lock(s.mutex);
    for (const std::string& a : answers) s.answers.push_back(a);
    s.pending_snaps = snaps;
    if (snaps == 0) write_reply_locked(s);
}

void begin_frame(uint32_t frame, float vw, float vh) {
    Session& s = *g_session;
    s.frame = frame;
    if (vw > 0 && vh > 0) {
        s.virtual_w = vw;
        s.virtual_h = vh;
    }
    s.lab->begin_frame(frame);
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.scene.active && !s.scene.capturing) {
            if (s.scene.wait > 0) --s.scene.wait;
            else scene_request_locked(s);
        }
    }
    if (frame % 6 == 0) poll_commands(s);
}

void lookup(const HudLabBox& first, uint16_t& key, HudLabTransform& out) {
    Session& s = *g_session;
    key = group_key(to_box(first));
    // The lab edits the touch HUD only: while the HUD is classic (a keyboard or a gamepad connected, hud_mode.hpp) the game draws its own HUD unchanged.
    const bool touch = nfsu2::hud::current_hud_mode() == nfsu2::hud::HudMode::touch;
    Override o = touch ? s.lab->override_for(key) : Override{};
    // The pivot is the group's centre as seen last frame; the first time, the first object's centre.
    out.pivot_x = 0.5f * (first.min_x + first.max_x);
    out.pivot_y = 0.5f * (first.min_y + first.max_y);
    const std::vector<GroupSeen> seen = s.lab->groups(3);
    for (const GroupSeen& g : seen)
        if (g.key == key) {
            out.pivot_x = g.original.center_x();
            out.pivot_y = g.original.center_y();
            break;
        }
    // A piece with no change of its own that sits inside a changed piece moves with it (same move, scale and centre): the parts of an instrument
    // whose key is not stable, such as the nitro arc around the speedometer, whose first object changes while it animates, or the whole
    // speedometer drawn another way after a crash. The changed pieces' regions are remembered (and kept in the layout), so this works even when
    // the changed piece itself is not drawn any more.
    if (touch && o.is_default()) {
        const float cx = 0.5f * (first.min_x + first.max_x), cy = 0.5f * (first.min_y + first.max_y);
        float best_area = 0;
        for (const Lab::FollowTarget& t : s.lab->follow_targets()) {
            if (t.key == key) continue;
            const Box& b = t.region;
            if (cx < b.min_x || cx > b.max_x || cy < b.min_y || cy > b.max_y) continue;
            const float area = (b.max_x - b.min_x) * (b.max_y - b.min_y);
            if (best_area != 0 && area >= best_area) continue;
            best_area = area;
            o = t.change;
            out.pivot_x = b.center_x();
            out.pivot_y = b.center_y();
        }
    }
    out.dx = o.dx;
    out.dy = o.dy;
    out.scale = o.scale;
    out.hidden = o.hidden;
    // A scene being made: the clean frame hides every piece; then only the piece of the step shows (and a piece with a new key inside it: the
    // parts of an instrument whose key changes).
    std::lock_guard<std::mutex> lock(s.mutex);
    if (s.scene.active) {
        if (s.scene.step < 0 || size_t(s.scene.step) >= s.scene.pieces.size()) { out.hidden = true; return; }
        const GroupSeen& target = s.scene.pieces[size_t(s.scene.step)];
        bool known = false;
        for (const GroupSeen& g : s.scene.pieces) if (g.key == key) known = true;
        const float cx = 0.5f * (first.min_x + first.max_x), cy = 0.5f * (first.min_y + first.max_y);
        const bool inside = cx >= target.original.min_x && cx <= target.original.max_x && cy >= target.original.min_y && cy <= target.original.max_y;
        out.hidden = !(key == target.key || (!known && inside));
    }
}

void observe(uint16_t key, const HudLabBox& original, const HudLabBox& shown) { g_session->lab->observe(key, to_box(original), to_box(shown)); }
}  // namespace

bool hud_lab_scene_busy() { return g_scene_busy.load(); }

bool hud_lab_game_hud_drawn(bool& known) {
    known = g_session && g_session->lab;
    if (!known) return false;
    return g_session->lab->known_hud_drawn(10);   // a few frames: a piece the game draws every other frame does not blink the controls
}

bool hud_lab_key_drawn(uint16_t key, bool& known) {
    known = g_session && g_session->lab;
    if (!known) return false;
    return g_session->lab->key_drawn(key, 10);
}

bool hud_lab_any_hud_on_screen(bool& known) {
    known = g_session && g_session->lab;
    if (!known) return false;
    return g_session->lab->any_hud_on_screen(10);
}

std::string install_hud_lab(const std::string& directory, const std::string& layout, nue_gfx gfx) {
    if (g_session) return "the HUD lab is already installed";
    if (!gfx) return "no graphics device";
    std::error_code ec;
    // Fixed once, as an absolute path: every later use (commands, layouts, snapshots) must not depend on the process's current directory.
    const fs::path folder = fs::absolute(fs::path(std::u8string(directory.begin(), directory.end())), ec);
    if (ec) return "cannot resolve " + directory + ": " + ec.message();
    fs::create_directories(folder, ec);
    if (ec) return "cannot create " + folder.string() + ": " + ec.message();
    auto* s = new Session;
    s->lab = std::make_unique<Lab>(folder.string());
    s->dir = folder;
    s->gfx = gfx;
    if (!layout.empty()) {
        std::string error;
        if (!s->lab->load_layout_file(layout, error)) {
            delete s;
            return error;
        }
    }
    s->lab->set_active(true);
    g_session = s;
    auto& hook = nfsu2raw::mods::hud_lab_hook();
    hook.begin_frame = begin_frame;
    hook.lookup = lookup;
    hook.observe = observe;
    hook.active = true;
    return "";
}

}  // namespace nfsu2::hudlab
