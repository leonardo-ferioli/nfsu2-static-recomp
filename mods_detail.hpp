#pragma once
// Optional detail settings ([detail] in launcher.ini; tools/mods/detail.py finds the places): how far away the game keeps the
// detailed models of the scenery, how small an object may get before it is no longer drawn, and whether cars and tyres always use
// their detailed model. The default (original) leaves the game exactly as it is.
#include <string>

namespace nfsu2raw {
struct DetailSettings {
    // Scenery: 0 original (detailed model from pixels/size >= 4, nothing under 17 px), 1 high (2x farther, 8 px), 2 max (the detailed
    // model whenever it is loaded, 4 px), 3 ultra (as max, 2 px), 4 extreme (ultra without the map's visibility bits, every loaded section drawn, the streamer 2 s ahead). The pixels are those of a 512-wide virtual screen at any resolution. The detailed model still has to be loaded by the game's streamer.
    int world = 0;
    bool cars = false;   // cars and tyres always use their detailed model (the engine's own LOD override)
    // Track streamer look-ahead in seconds (0 = off, the game as it is). The streamer loads the sections listed for the drivable section
    // the player is in; with a look-ahead it also loads those of the point this many seconds ahead at the car's current velocity, through
    // the streamer's second position (the one a second player would use), so the map ahead is loading before the car gets there.
    // Needs the main-loop hook of the widescreen fix (install_widescreen with the fix on).
    float streamer_lookahead = 0.0f;
    // Sections drawn by a view: false = those the map's visibility data names for the camera (the game), true = also every section the
    // streamer holds loaded ([detail] world_sections=loaded): what the game already has in memory is drawn instead of popping in later.
    bool draw_loaded_sections = false;
    // The game's own visual treatments, which soften the picture on purpose: the motion blur of speed, the depth of field (the blurred distance of the
    // races) and the fog (and the horizon fog behind it, which hides what the streamer has not loaded). -1 leaves what the game has saved (its options
    // menu), 0 turns it off, 1 on. The 64-bit launcher writes the choice into the game's saved settings before the game reads them
    // (launcher_ini::apply_game_settings); the 32-bit launcher does not use these.
    int motion_blur = -1, depth_of_field = -1, fog = -1;
    // Full map ([detail] full_map=on, mods_fullmap.cpp, a port of NFSU2 ForceLOD 2 by LUCENT): the whole region streamed in and activated in
    // the loading screen, the far stand-ins replaced by the real sections (drawn by ForceLOD 2's per-region rule tables), LOD A everywhere
    // (an instance whose LOD A is not in memory is culled, never drawn as LOD B), and the streamer's fixed limits raised. Off: the game as it
    // is. With it on, world_sections=loaded and extreme's "every loaded section drawn" give way to the rule tables.
    bool full_map = false;
};
// Applies the settings (before the translated entry point runs); returns a description for the log.
std::string install_detail(const DetailSettings& settings);
// The full map (mods_fullmap.cpp); install_detail calls it when settings.full_map is on, after the scenery pixel limit is set.
std::string install_full_map();
}
