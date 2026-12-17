// HUD lab: edit the race HUD live while the 64-bit game runs, to turn a copy of the original HUD into the touch HUD.
//
// The game draws every HUD piece as an "interface object" (a list of quads) at 640x480-style virtual coordinates (the virtual width is 480 times the
// aspect ratio). The widescreen layer (mods_anchor.cpp) already decides, per object or group of touching objects, where the piece is drawn. The lab adds
// one more step there: every group gets a stable key (a hash of where the original game places it), may be moved / scaled / hidden by an override, and is
// listed so a screenshot can outline and label it.
//
// This file is plain logic with no platform calls (tested without a window): keys, overrides, named layouts (an ini per layout), the text commands and
// the list of groups seen. Drawing the outlines and writing the PNG is hud_lab_image.hpp. The launcher wires both to the game (--hud-lab).
//
// Commands (one per line, answered in plain text), see execute():
//   list                          the groups seen in the last frames: key, name, original box, override
//   set <key|name> k=v ...        dx= dy= scale= hide=0|1   (virtual units; scale about the group's centre)
//   to <key|name> x y             move the group so its centre is at (x, y) (virtual units, original layout space)
//   reset <key|name|all>          drop overrides
//   name <key> <name>             give a group a readable name (kept in the layout file)
//   layouts | load <layout> | save <layout> | copy <from> <to>
//   snap [file] [keys|all]        screenshot with the groups outlined (the launcher answers it: needs the frame)
//   status | help
#pragma once
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace nfsu2::hudlab {

struct Box {
    float min_x = 0, max_x = 0, min_y = 0, max_y = 0;
    float center_x() const { return 0.5f * (min_x + max_x); }
    float center_y() const { return 0.5f * (min_y + max_y); }
    float width() const { return max_x - min_x; }
    float height() const { return max_y - min_y; }
};

// What the lab does to a group. dx / dy are added to the translation the widescreen layer already computed; scale is about the group's centre;
// hidden collapses the group to a point.
struct Override {
    float dx = 0, dy = 0, scale = 1;
    bool hidden = false;
    bool is_default() const { return dx == 0 && dy == 0 && scale == 1 && !hidden; }
};

// 16-bit key of a group, from where the original game puts its first object (the box is rounded to 2 virtual units, so the tiny float noise of
// animations does not change it). 0 is never returned.
uint16_t group_key(const Box& first_object_box);
std::string key_text(uint16_t key);                 // "a3f1"
bool parse_key(const std::string& text, uint16_t& out);

struct GroupSeen {
    uint16_t key = 0;
    Box original;                                   // union of the group's objects, as the game places them
    Box shown;                                      // where it is drawn now (translation, lab override)
    uint32_t last_frame = 0;
};

// One named layout: overrides and names per key. "original" is the empty layout (the game as it is).
struct Layout {
    std::map<uint16_t, Override> overrides;
    std::map<uint16_t, std::string> names;
    // Where each changed group was last seen (original coordinates). A piece whose key changes (the game draws the instrument another way,
    // after a crash for instance) and that sits in that region moves with the group, even when the group itself is no longer drawn.
    std::map<uint16_t, Box> regions;
};

std::string format_layout(const std::string& name, const std::string& based_on, const Layout& layout);
// Returns false (and an error) for a line that is neither a comment, a section nor a known key.
bool parse_layout(const std::string& text, Layout& out, std::string& error);

// Result of a command that the launcher must finish (it owns the frame capture).
struct SnapRequest {
    bool pending = false;
    std::string file;                               // "" = the lab picks a name
    bool all = true;
    std::vector<uint16_t> keys;
};

class Lab {
public:
    // Layouts live in <directory>/<name>.ini.
    explicit Lab(std::string directory) : dir_(std::move(directory)) {}

    void set_active(bool on) { active_ = on; }
    bool active() const { return active_; }

    // ---- called by the interface hooks (the game's thread) -----------------------------------------------------------------------------------
    void begin_frame(uint32_t frame);
    // A group was seen this frame: its key, the union box in original coordinates and where it ends up (already includes the override).
    void observe(uint16_t key, const Box& original, const Box& shown);
    Override override_for(uint16_t key) const;
    // The changed groups with a known region: what a piece with no change of its own follows when it sits in one (hud_lab_glue's lookup).
    struct FollowTarget { uint16_t key; Box region; Override change; };
    std::vector<FollowTarget> follow_targets() const;

    // ---- commands -----------------------------------------------------------------------------------------------------------------------------
    std::string execute(const std::string& line);
    // The snapshot the last command asked for (and clears it).
    SnapRequest take_snap_request();
    // Groups seen in the last `frames` frames, sorted top to bottom, left to right.
    std::vector<GroupSeen> groups(uint32_t frames = 90) const;
    // True when the game drew one of the pieces of its race HUD the layout knows (named, changed, or inside a changed piece's region) in the
    // last `frames` frames. The race intro, the talking before a race and the map hide the game's HUD: then this is false. When the layout
    // names a piece "velocimetro" (the speedometer: the game lets the player drive when it shows it), only that piece, or a piece inside its
    // region, counts.
    bool known_hud_drawn(uint32_t frames) const;
    // Any piece of the game's HUD drawn in the last `frames` frames with a part on screen (the interface's 480 rows; pieces parked above or
    // below it, which some race HUDs keep for their intros, do not count). For the race HUDs other than the single race (drag, drift ...).
    bool any_hud_on_screen(uint32_t frames) const;
    // The piece `key` drawn in the last `frames` frames (a race HUD's own indicator: drag's needle panel cea0).
    bool key_drawn(uint16_t key, uint32_t frames) const;
    std::string name_of(uint16_t key) const;
    const Layout& layout() const { return layout_; }
    const std::string& layout_name() const { return layout_name_; }
    uint32_t frame() const { return frame_; }
    bool load_layout_file(const std::string& name, std::string& error);

private:
    bool resolve(const std::string& word, uint16_t& key, std::string& error) const;
    std::string path_for(const std::string& name) const;

    std::string dir_;
    bool active_ = false;
    mutable std::mutex mutex_;
    uint32_t frame_ = 0;
    std::map<uint16_t, GroupSeen> seen_;
    Layout layout_;
    std::string layout_name_ = "original";
    SnapRequest snap_;
};

}  // namespace nfsu2::hudlab
