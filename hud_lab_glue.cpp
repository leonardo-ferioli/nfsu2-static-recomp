#include "hud_lab_glue.hpp"

#include <atomic>
#include <cctype>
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
};
Session* g_session = nullptr;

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
    // whose key is not stable, such as the nitro arc around the speedometer, whose first object changes while it animates.
    if (touch && o.is_default()) {
        const float cx = 0.5f * (first.min_x + first.max_x), cy = 0.5f * (first.min_y + first.max_y);
        float best_area = 0;
        for (const GroupSeen& g : seen) {
            if (g.key == key) continue;
            const Override other = s.lab->override_for(g.key);
            if (other.is_default()) continue;
            const Box& b = g.original;
            if (cx < b.min_x || cx > b.max_x || cy < b.min_y || cy > b.max_y) continue;
            const float area = (b.max_x - b.min_x) * (b.max_y - b.min_y);
            if (best_area != 0 && area >= best_area) continue;
            best_area = area;
            o = other;
            out.pivot_x = b.center_x();
            out.pivot_y = b.center_y();
        }
    }
    out.dx = o.dx;
    out.dy = o.dy;
    out.scale = o.scale;
    out.hidden = o.hidden;
}

void observe(uint16_t key, const HudLabBox& original, const HudLabBox& shown) { g_session->lab->observe(key, to_box(original), to_box(shown)); }
}  // namespace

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
