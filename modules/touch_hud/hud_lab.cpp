#include "hud_lab.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace nfsu2::hudlab {
namespace fs = std::filesystem;

uint16_t group_key(const Box& b) {
    const int32_t q[4] = {int32_t(std::lround(b.min_x * 0.5f)), int32_t(std::lround(b.max_x * 0.5f)), int32_t(std::lround(b.min_y * 0.5f)),
                          int32_t(std::lround(b.max_y * 0.5f))};
    uint32_t h = 2166136261u;
    for (int32_t v : q)
        for (int i = 0; i < 4; ++i) {
            h ^= uint32_t(v >> (8 * i)) & 0xFFu;
            h *= 16777619u;
        }
    uint16_t k = uint16_t((h >> 16) ^ (h & 0xFFFFu));
    return k ? k : 1;
}

Box at_width(const Box& b, float anchor, float from_width, float to_width) {
    const float shift = anchor * (to_width - from_width);
    return {b.min_x + shift, b.max_x + shift, b.min_y, b.max_y};
}

std::string key_text(uint16_t key) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "%04x", unsigned(key));
    return buf;
}

bool parse_key(const std::string& text, uint16_t& out) {
    if (text.size() != 4) return false;
    unsigned v = 0;
    for (char c : text) {
        v <<= 4;
        if (c >= '0' && c <= '9') v |= unsigned(c - '0');
        else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
        else return false;
    }
    out = uint16_t(v);
    return out != 0;
}

namespace {
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool valid_name(const std::string& s) {
    if (s.empty() || s.size() > 32) return false;
    for (char c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')) return false;
    return true;
}
bool parse_float(const std::string& s, float& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end != s.c_str() + s.size() || !std::isfinite(v)) return false;
    out = v;
    return true;
}
std::vector<std::string> split_words(const std::string& line) {
    std::vector<std::string> words;
    std::istringstream in(line);
    for (std::string w; in >> w;) words.push_back(w);
    return words;
}
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}
std::string num(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g", double(v));
    return buf;
}
std::string width_text(float v) {   // an interface width: 828.387 (a key is taken on a 2-unit grid; "828.4" would move a right-edge piece 0.013)
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", double(v));
    return buf;
}
}  // namespace

static const char* const kEdgeNames[] = {"", "top", "middle", "bottom"};

std::string format_layout(const std::string& name, const std::string& based_on, const Layout& layout) {
    std::ostringstream out;
    out << "# NUE HUD lab layout. Units: virtual interface units of the original layout (480 tall). Edited by the lab; safe to edit by hand.\n";
    out << "[layout]\nname=" << name << "\nbased_on=" << based_on << "\n";
    if (layout.virtual_width > 0) out << "virtual_width=" << width_text(layout.virtual_width) << "\n";
    std::vector<uint16_t> keys;
    for (const auto& kv : layout.overrides) keys.push_back(kv.first);
    for (const auto& kv : layout.names)
        if (!layout.overrides.count(kv.first)) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for (uint16_t k : keys) {
        out << "\n[group " << key_text(k) << "]\n";
        auto n = layout.names.find(k);
        if (n != layout.names.end()) out << "name=" << n->second << "\n";
        if (auto w = layout.widths.find(k); w != layout.widths.end()) out << "width=" << width_text(w->second) << "\n";
        auto o = layout.overrides.find(k);
        if (o != layout.overrides.end()) {
            out << "dx=" << num(o->second.dx) << "\ndy=" << num(o->second.dy) << "\nscale=" << num(o->second.scale) << "\nhide=" << (o->second.hidden ? 1 : 0) << "\n";
            if (o->second.edge > 0 && o->second.edge < 4) out << "anchor=" << kEdgeNames[o->second.edge] << "\n";
            if (auto r = layout.regions.find(k); r != layout.regions.end())
                out << "region=" << num(r->second.min_x) << " " << num(r->second.min_y) << " " << num(r->second.max_x) << " " << num(r->second.max_y) << "\n";
        }
    }
    return out.str();
}

bool parse_layout(const std::string& text, Layout& out, std::string& error) {
    Layout result;
    std::istringstream in(text);
    std::string raw;
    int line_no = 0;
    bool in_group = false, in_header = false;
    uint16_t key = 0;
    while (std::getline(in, raw)) {
        ++line_no;
        const std::string line = trim(raw);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        auto fail = [&](const std::string& why) {
            error = "line " + std::to_string(line_no) + ": " + why;
            return false;
        };
        if (line.front() == '[') {
            if (line.back() != ']') return fail("unterminated section");
            const std::string body = trim(line.substr(1, line.size() - 2));
            if (lower(body) == "layout") {
                in_header = true;
                in_group = false;
            } else if (lower(body).rfind("group ", 0) == 0) {
                if (!parse_key(trim(body.substr(6)), key)) return fail("bad group key");
                in_group = true;
                in_header = false;
                result.overrides[key];  // a group section without values still exists
                result.overrides.erase(key);
            } else {
                return fail("unknown section");
            }
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) return fail("expected key=value");
        const std::string k = lower(trim(line.substr(0, eq))), v = trim(line.substr(eq + 1));
        float f;
        if (in_header) {   // name, based_on: informative
            if (k == "virtual_width") {
                if (!parse_float(v, f) || !(f >= 100.0f && f <= 5000.0f)) return fail("bad virtual_width");
                result.virtual_width = f;
            }
            continue;
        }
        if (!in_group) return fail("value outside a section");
        if (k == "width") {
            if (!parse_float(v, f) || !(f >= 100.0f && f <= 5000.0f)) return fail("bad width");
            result.widths[key] = f;
        } else if (k == "name") {
            if (!valid_name(v)) return fail("bad name");
            result.names[key] = v;
        } else if (k == "dx" || k == "dy" || k == "scale") {
            if (!parse_float(v, f)) return fail("bad number");
            Override& o = result.overrides[key];
            if (k == "dx") o.dx = f;
            else if (k == "dy") o.dy = f;
            else {
                if (!(f >= 0.0f && f <= 20.0f)) return fail("scale out of range");
                o.scale = f;
            }
        } else if (k == "anchor") {
            int edge = 1;
            while (edge < 4 && lower(v) != kEdgeNames[edge]) ++edge;
            if (edge == 4) return fail("anchor is top, middle or bottom");
            result.overrides[key].edge = edge;
        } else if (k == "hide") {
            result.overrides[key].hidden = (v == "1" || lower(v) == "true");
        } else if (k == "region") {   // min_x min_y max_x max_y
            std::istringstream values(v);
            Box b;
            if (!(values >> b.min_x >> b.min_y >> b.max_x >> b.max_y) || b.max_x < b.min_x || b.max_y < b.min_y) return fail("bad region");
            result.regions[key] = b;
        } else {
            return fail("unknown key '" + k + "'");
        }
    }
    out = std::move(result);
    return true;
}

// ------------------------------------------------------------------------------------------------------------------------------------- Lab

void Lab::begin_frame(uint32_t frame) {
    std::lock_guard<std::mutex> lock(mutex_);
    frame_ = frame;
}

void Lab::observe(uint16_t key, const Box& original, const Box& shown) {
    std::lock_guard<std::mutex> lock(mutex_);
    GroupSeen& g = seen_[key];
    auto unite = [](Box& a, const Box& b) {
        a.min_x = std::min(a.min_x, b.min_x);
        a.max_x = std::max(a.max_x, b.max_x);
        a.min_y = std::min(a.min_y, b.min_y);
        a.max_y = std::max(a.max_y, b.max_y);
    };
    if (g.key == key && g.last_frame == frame_) {
        unite(g.original, original);
        unite(g.shown, shown);
    } else {
        g.key = key;
        g.original = original;
        g.shown = shown;
        g.last_frame = frame_;
    }
    const bool in_layout = layout_.overrides.count(key) || layout_.names.count(key);
    // A layout group seen under its own key on a screen of another width than the one it says it was taken at: it was taken here (or it
    // sits at the left edge, where the width changes nothing). Its width is this one from now on (kept when the layout is saved).
    if (in_layout && virtual_width_ > 0 && !matched_anchor_.count(key) && std::fabs(width_of_locked(key) - virtual_width_) > 0.05f)
        layout_.widths[key] = virtual_width_;
    // A changed group: remember where it is, for the pieces that will follow it when its key changes (at the width the group was taken at).
    if (auto o = layout_.overrides.find(key); o != layout_.overrides.end() && !o->second.is_default()) {
        const float anchor = std::max(0.0f, anchor_of_locked(key));
        layout_.regions[key] = virtual_width_ > 0 ? at_width(g.original, anchor, virtual_width_, width_of_locked(key)) : g.original;
    }
}

void Lab::set_virtual_width(float width) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (width > 0 && std::fabs(width - virtual_width_) > 0.01f) {
        virtual_width_ = width;
        matched_anchor_.clear();
    }
}

float Lab::width_of_locked(uint16_t key) const {
    if (auto w = layout_.widths.find(key); w != layout_.widths.end()) return w->second;
    return layout_.virtual_width > 0 ? layout_.virtual_width : kDefaultLayoutWidth;
}

bool Lab::wanted_locked(uint16_t key, float& width) const {
    if (layout_.overrides.count(key) || layout_.names.count(key)) {
        width = width_of_locked(key);
        return true;
    }
    if (auto w = watched_.find(key); w != watched_.end()) {
        width = w->second;
        return true;
    }
    return false;
}

float Lab::anchor_of_locked(uint16_t key) const {
    if (auto a = matched_anchor_.find(key); a != matched_anchor_.end()) return a->second;
    float width;
    return wanted_locked(key, width) ? 0.0f : -1.0f;   // seen under its own key: as placed where it was taken (or at the left edge)
}

void Lab::note_locked(const std::string& line) const {
    if (std::find(noted_.begin(), noted_.end(), line) != noted_.end() || noted_.size() > 256) return;
    noted_.push_back(line);
    notes_.push_back(line);
}

std::vector<std::string> Lab::take_notes() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> out;
    out.swap(notes_);
    return out;
}

void Lab::watch_key(uint16_t key, float width) {
    std::lock_guard<std::mutex> lock(mutex_);
    watched_.emplace(key, width);
}

uint16_t Lab::key_for(const Box& first) {
    const uint16_t own = group_key(first);
    std::lock_guard<std::mutex> lock(mutex_);
    float width = 0;
    if (!(virtual_width_ > 0) || wanted_locked(own, width)) return own;
    // The widths the wanted keys were taken at, other than this screen's.
    float widths[8];
    size_t count = 0;
    const auto add = [&](float w) {
        if (std::fabs(w - virtual_width_) <= 0.05f || count == 8) return;
        for (size_t i = 0; i < count; ++i)
            if (std::fabs(widths[i] - w) <= 0.05f) return;
        widths[count++] = w;
    };
    for (const auto& kv : layout_.overrides) add(width_of_locked(kv.first));
    for (const auto& kv : layout_.names) add(width_of_locked(kv.first));
    for (const auto& kv : watched_) add(kv.second);
    for (size_t i = 0; i < count; ++i)
        for (float anchor : {1.0f, 0.5f}) {   // the left edge (0) changes nothing: the own key
            const uint16_t key = group_key(at_width(first, anchor, virtual_width_, widths[i]));
            float taken = 0;
            if (key == own || !wanted_locked(key, taken) || std::fabs(taken - widths[i]) > 0.05f) continue;
            if (!matched_anchor_.count(key)) {
                matched_anchor_[key] = anchor;
                const std::string name = layout_.names.count(key) ? " (" + layout_.names.at(key) + ")" : std::string();
                note_locked("group " + key_text(key) + name + " found as " + key_text(own) + " on this " + width_text(virtual_width_) + "-unit-wide screen (taken at " +
                            width_text(widths[i]) + ", anchored to the " + (anchor == 1.0f ? "right edge" : "centre") + ")");
            }
            return key;
        }
    return own;
}

bool Lab::in_region_locked(const Box& piece, float anchor, const Box& region, float region_width, float* used_anchor) const {
    for (float a : kAnchors) {
        if (anchor >= 0 && a != anchor) continue;
        const Box b = virtual_width_ > 0 ? at_width(piece, a, virtual_width_, region_width) : piece;
        const float cx = b.center_x(), cy = b.center_y();
        if (cx >= region.min_x && cx <= region.max_x && cy >= region.min_y && cy <= region.max_y) {
            if (used_anchor) *used_anchor = a;
            return true;
        }
    }
    return false;
}

bool Lab::follow(uint16_t key, const Box& first, Override& change, float& pivot_x, float& pivot_y) const {
    std::lock_guard<std::mutex> lock(mutex_);
    float best_area = 0;
    bool found = false;
    for (const auto& [owner, o] : layout_.overrides) {
        if (owner == key || o.is_default()) continue;
        const auto r = layout_.regions.find(owner);
        if (r == layout_.regions.end()) continue;
        const Box& region = r->second;
        const float region_width = width_of_locked(owner);
        float used = 0;
        // The parts of an instrument share its anchor: the owner's when it was found on this screen, else any.
        const auto known = matched_anchor_.find(owner);
        if (!in_region_locked(first, known != matched_anchor_.end() ? known->second : -1.0f, region, region_width, &used)) continue;
        const float area = region.width() * region.height();
        if (found && area >= best_area) continue;
        found = true;
        best_area = area;
        change = o;
        pivot_x = region.center_x() + (virtual_width_ > 0 ? used * (virtual_width_ - region_width) : 0.0f);   // back on this screen
        pivot_y = region.center_y();
    }
    return found;
}

std::vector<Lab::FollowTarget> Lab::follow_targets() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<FollowTarget> out;
    for (const auto& [key, change] : layout_.overrides) {
        if (change.is_default()) continue;
        if (auto r = layout_.regions.find(key); r != layout_.regions.end()) out.push_back({key, r->second, change});
    }
    return out;
}

Override Lab::override_for(uint16_t key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = layout_.overrides.find(key);
    return it == layout_.overrides.end() ? Override{} : it->second;
}

std::vector<GroupSeen> Lab::groups(uint32_t frames) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<GroupSeen> out;
    for (const auto& kv : seen_)
        if (frame_ - kv.second.last_frame <= frames) out.push_back(kv.second);
    std::sort(out.begin(), out.end(), [](const GroupSeen& a, const GroupSeen& b) {
        if (std::fabs(a.original.min_y - b.original.min_y) > 8.0f) return a.original.min_y < b.original.min_y;
        return a.original.min_x < b.original.min_x;
    });
    return out;
}

bool Lab::known_hud_drawn(uint32_t frames) const {
    std::lock_guard<std::mutex> lock(mutex_);
    uint16_t speedometer = 0;
    for (const auto& [key, name] : layout_.names)
        if (name == "velocimetro" || name == "speedometer") speedometer = key;
    if (speedometer) {
        const auto region = layout_.regions.find(speedometer);
        const float region_width = width_of_locked(speedometer);
        const auto found = matched_anchor_.find(speedometer);   // its anchor, when key_for found it on this screen
        for (const auto& [key, g] : seen_) {
            if (frame_ - g.last_frame > frames) continue;
            if (key == speedometer) return true;
            if (region != layout_.regions.end() && in_region_locked(g.original, found != matched_anchor_.end() ? found->second : -1.0f, region->second, region_width))
                return true;
        }
        return false;
    }
    for (const auto& [key, g] : seen_) {
        if (frame_ - g.last_frame > frames) continue;
        if (layout_.names.count(key)) return true;
        if (auto o = layout_.overrides.find(key); o != layout_.overrides.end() && !o->second.is_default()) return true;
        for (const auto& [k, r] : layout_.regions)
            if (in_region_locked(g.original, -1.0f, r, width_of_locked(k))) return true;
    }
    return false;
}

bool Lab::key_drawn(uint16_t key, uint32_t frames) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = seen_.find(key);
    return it != seen_.end() && frame_ - it->second.last_frame <= frames;
}

bool Lab::any_hud_on_screen(uint32_t frames) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [key, g] : seen_) {
        if (frame_ - g.last_frame > frames) continue;
        if (g.original.max_y > 0.0f && g.original.min_y < 480.0f) return true;
    }
    return false;
}

std::string Lab::name_of(uint16_t key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = layout_.names.find(key);
    return it == layout_.names.end() ? std::string() : it->second;
}

SnapRequest Lab::take_snap_request() {
    std::lock_guard<std::mutex> lock(mutex_);
    SnapRequest r = snap_;
    snap_ = SnapRequest{};
    return r;
}

std::string Lab::path_for(const std::string& name) const { return (fs::path(dir_) / (name + ".ini")).string(); }

bool Lab::resolve(const std::string& word, uint16_t& key, std::string& error) const {
    if (parse_key(word, key)) return true;
    const std::string w = lower(word);
    for (const auto& kv : layout_.names)
        if (lower(kv.second) == w) {
            key = kv.first;
            return true;
        }
    error = "no group '" + word + "' (use the 4-digit key or a name; 'list' shows them)";
    return false;
}

bool Lab::load_layout_file(const std::string& name, std::string& error) {
    if (name == "original") {
        std::lock_guard<std::mutex> lock(mutex_);
        layout_ = Layout{};
        layout_name_ = name;
        return true;
    }
    if (!valid_name(name)) {
        error = "bad layout name";
        return false;
    }
    std::ifstream in(path_for(name), std::ios::binary);
    if (!in) {
        error = "no layout '" + name + "' in " + dir_;
        return false;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    Layout parsed;
    if (!parse_layout(ss.str(), parsed, error)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    layout_ = std::move(parsed);
    layout_name_ = name;
    return true;
}

std::string Lab::execute(const std::string& raw_line) {
    const std::vector<std::string> w = split_words(raw_line);
    if (w.empty()) return "";
    const std::string cmd = lower(w[0]);
    std::string error;

    if (cmd == "help") {
        return "list | set <key|name> dx= dy= scale= hide= | to <key|name> x y | reset <key|name|all> | name <key> <name> | layouts | load <layout> | "
               "save <layout> | copy <from> <to> | snap [file] [keys... | all] | status";
    }
    if (cmd == "status") {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t changed = 0;
        for (const auto& kv : layout_.overrides)
            if (!kv.second.is_default()) ++changed;
        return "layout " + layout_name_ + ", " + std::to_string(changed) + " groups changed, " + std::to_string(seen_.size()) + " groups seen, frame " + std::to_string(frame_);
    }
    if (cmd == "list") {
        const auto list = groups();
        std::ostringstream out;
        out << list.size() << " groups (layout " << layout_name() << ")\n";
        for (const GroupSeen& g : list) {
            const Override o = override_for(g.key);
            const std::string nm = name_of(g.key);
            char line[200];
            std::snprintf(line, sizeof line, "%s %-14s box %.0f,%.0f..%.0f,%.0f  dx=%s dy=%s scale=%s%s\n", key_text(g.key).c_str(), nm.empty() ? "-" : nm.c_str(),
                          double(g.original.min_x), double(g.original.min_y), double(g.original.max_x), double(g.original.max_y), num(o.dx).c_str(), num(o.dy).c_str(),
                          num(o.scale).c_str(), o.hidden ? " hidden" : "");
            out << line;
        }
        return out.str();
    }
    if (cmd == "layouts") {
        std::ostringstream out;
        out << "original (the game as it is)";
        std::error_code ec;
        std::vector<std::string> names;
        for (fs::directory_iterator it(dir_, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".ini") names.push_back(it->path().stem().string());
        std::sort(names.begin(), names.end());
        for (const auto& n : names) out << ", " << n;
        out << "  (current: " << layout_name() << ")";
        return out.str();
    }
    if (cmd == "set" || cmd == "to") {
        uint16_t key;
        if (w.size() < 3) return "error: usage: " + std::string(cmd == "set" ? "set <key|name> dx= dy= scale= hide=" : "to <key|name> x y");
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!resolve(w[1], key, error)) return "error: " + error;
        }
        Override o = override_for(key);
        if (cmd == "to") {
            if (w.size() != 4) return "error: usage: to <key|name> x y";
            float x, y;
            if (!parse_float(w[2], x) || !parse_float(w[3], y)) return "error: x and y must be numbers";
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = seen_.find(key);
            if (it == seen_.end()) return "error: group " + key_text(key) + " has not been seen yet (is it on screen?)";
            o.dx = x - it->second.original.center_x();
            o.dy = y - it->second.original.center_y();
            layout_.overrides[key] = o;
            return key_text(key) + ": dx=" + num(o.dx) + " dy=" + num(o.dy);
        }
        for (size_t i = 2; i < w.size(); ++i) {
            const size_t eq = w[i].find('=');
            if (eq == std::string::npos) return "error: expected k=v, got '" + w[i] + "'";
            const std::string k = lower(w[i].substr(0, eq)), v = w[i].substr(eq + 1);
            float f;
            if (k == "hide") {
                o.hidden = (v == "1" || lower(v) == "true");
            } else if (k == "dx" || k == "dy" || k == "scale") {
                if (!parse_float(v, f)) return "error: '" + v + "' is not a number";
                if (k == "scale" && !(f >= 0.0f && f <= 20.0f)) return "error: scale must be between 0 and 20";
                (k == "dx" ? o.dx : k == "dy" ? o.dy : o.scale) = f;
            } else {
                return "error: unknown key '" + k + "' (dx dy scale hide)";
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        if (o.is_default()) layout_.overrides.erase(key);
        else layout_.overrides[key] = o;
        return key_text(key) + ": dx=" + num(o.dx) + " dy=" + num(o.dy) + " scale=" + num(o.scale) + (o.hidden ? " hidden" : "");
    }
    if (cmd == "reset") {
        if (w.size() != 2) return "error: usage: reset <key|name|all>";
        std::lock_guard<std::mutex> lock(mutex_);
        if (lower(w[1]) == "all") {
            layout_.overrides.clear();
            return "all overrides removed";
        }
        uint16_t key;
        if (!resolve(w[1], key, error)) return "error: " + error;
        layout_.overrides.erase(key);
        return key_text(key) + ": reset";
    }
    if (cmd == "name") {
        if (w.size() != 3) return "error: usage: name <key> <name>";
        uint16_t key;
        if (!parse_key(w[1], key)) return "error: first argument must be a 4-digit key";
        if (!valid_name(w[2])) return "error: names use letters, digits, _ and - (max 32)";
        std::lock_guard<std::mutex> lock(mutex_);
        layout_.names[key] = w[2];
        return key_text(key) + " is now '" + w[2] + "'";
    }
    if (cmd == "load") {
        if (w.size() != 2) return "error: usage: load <layout>";
        if (!load_layout_file(w[1], error)) return "error: " + error;
        return "loaded layout " + w[1];
    }
    if (cmd == "save" || cmd == "copy") {
        const std::string target = cmd == "save" ? (w.size() == 2 ? w[1] : "") : (w.size() == 3 ? w[2] : "");
        if (target.empty() || !valid_name(target) || target == "original") return "error: usage: " + std::string(cmd == "save" ? "save <layout>" : "copy <from> <to>") + " (name: letters, digits, _ -; not 'original')";
        std::string based_on;
        Layout to_write;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            to_write = layout_;
            based_on = layout_name_;
        }
        if (cmd == "copy") {
            if (!load_layout_file(w[1], error)) return "error: " + error;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                to_write = layout_;
            }
            based_on = w[1];
        }
        std::error_code ec;
        fs::create_directories(dir_, ec);
        std::ofstream outf(path_for(target), std::ios::binary);
        if (!outf) return "error: cannot write " + path_for(target);
        outf << format_layout(target, based_on, to_write);
        outf.close();
        if (!outf) return "error: write failed";
        {
            std::lock_guard<std::mutex> lock(mutex_);
            layout_name_ = target;
        }
        return "saved " + path_for(target);
    }
    if (cmd == "snap") {
        SnapRequest r;
        r.pending = true;
        for (size_t i = 1; i < w.size(); ++i) {
            uint16_t key;
            if (lower(w[i]) == "all") {
                r.all = true;
            } else if (w[i].find('.') != std::string::npos) {
                r.file = w[i];
            } else {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!resolve(w[i], key, error)) return "error: " + error;
                r.keys.push_back(key);
                r.all = false;
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        snap_ = r;
        return "snapshot queued (the next presented frame)";
    }
    return "error: unknown command '" + w[0] + "' (help)";
}

}  // namespace nfsu2::hudlab
