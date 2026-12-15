// Full map ([detail] full_map=on, --full-map on): the whole region streamed in, activated in the loading screen and drawn as real
// geometry in LOD A, instead of the coarse stand-ins ("panoramas") and the late pop-in of the game's zone streaming.
//
// A port of the "full map" and "LOD A" parts of NFSU2 ForceLOD 2 by LUCENT (https://github.com/Lucent-Mods/NFSU2_ForceLOD2, commit
// 75e991ec9f4421dcb00ca52775a01751f32c1dc1), MIT License, Copyright (c) 2026 LUCENT: see third_party/forcelod2/LICENSE and PROVENANCE.txt.
// The logic below follows their src/fullmap.cpp, src/pools.cpp and src/lod.cpp, the per-region rule tables are theirs (copied unchanged
// into third_party/forcelod2), and so are the addresses, data layouts and reasons in the comments (their docs/full_map.md, docs/lod_a.md).
// The plug-in patches the running SPEED2.EXE; here the same places are patch points of the translated code (tools/mods/fullmap.py) and
// this file holds their handlers. Left out: static batching, the RTX Remix profile (capture, guard radius), the world flares hook, the
// despawn / flare distances, the memory and LAA fixes, the menu.
#include "mods_detail.hpp"
#include "mods_internal.hpp"
#include "third_party/forcelod2/fullmap_replace.h"
#include "third_party/forcelod2/fullmap_tables.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace nfsu2raw {
namespace {
using namespace mods;
using Clock = std::chrono::steady_clock;

// ---- game data (SPEED2.EXE v1.2; layouts from ForceLOD 2's docs) -------------------------------------------------------------------------
constexpr uint32_t kStreamer = 0x88eb00;      // TheTrackStreamer: +0 unit records (0x50 bytes, +8 number), +4 count, +0x298 wanted count
constexpr uint32_t kSectionTable = 0x883ec0;  // section slot per section id (slot +4 = header, header +0x28 = root of the cull tree)
constexpr int kSections = 0xa8c;              // 2700 ids in that table
constexpr uint32_t kLoadedList = 0x88ead4;    // loaded sections: node +0 next, +0xc id (the head is the end)
constexpr uint32_t kSlotSentinel = 0x88a284;  // TheVisibleSectionManager's free list of section slots (0x1c bytes: next, prev, ...)
constexpr uint32_t kTrackInfo = 0x883dac;     // TrackInfo::LoadedTrackInfo, region name at +0x40
constexpr uint32_t kPlayers = 0x89e7c0;       // 2 = split screen
constexpr uint32_t kRelocating = 0x864f60;    // pointer delta while loaded chunks are relocated (models parked): no binding then
constexpr uint32_t kBooBoo = 0x8832c0;        // precull BooBoo map, 128 x 128 bits of 32 m cells

bool split_screen() { return i32_at(kPlayers) == 2; }
bool trace_on() {
    static const bool on = [] { const char* t = std::getenv("NFSU2_STREAM_TRACE"); return t && *t && *t != '0'; }();
    return on;
}

// ---- per-region rules (third_party/forcelod2/fullmap_tables.h, fullmap_replace.h) ---------------------------------------------------------
// pan: panorama sections (stand-ins), never drawn as extras; never: never drawn as extras; blocked + zone: per camera zone, the real sections
// that must not be drawn as extras (within 8 m of a shown panorama, duplicates, clear overlaps); rdrop / rblocked / rzone: replace mode, city
// panoramas fully covered by real geometry are hidden in player views and their real sections drawn instead.
struct RegionRules {
    const char* name; uint32_t crc; const int16_t* pan; int pan_n; const int16_t* never; int never_n;
    const int16_t* blocked; const int32_t (*zone)[3]; int zone_n;
    const int16_t* rdrop; int rdrop_n; const int16_t* rblocked; const int32_t (*rzone)[3]; int rzone_n;
};
#define FULLMAP_RULES(tag, NAME)                                                                                                              \
    {NAME, k_##tag##_crc, k_##tag##_pan, int(sizeof(k_##tag##_pan) / 2), k_##tag##_never, int(sizeof(k_##tag##_never) / 2),               \
     k_##tag##_blocked, k_##tag##_zone, int(sizeof(k_##tag##_zone) / 12), k_##tag##_rdrop, int(sizeof(k_##tag##_rdrop) / 2),              \
     k_##tag##_rblocked, k_##tag##_rzone, int(sizeof(k_##tag##_rzone) / 12)}
const RegionRules kRegions[] = {FULLMAP_RULES(l4ra, "L4RA"), FULLMAP_RULES(l4rb, "L4RB"), FULLMAP_RULES(l4rc, "L4RC"), FULLMAP_RULES(l4rd, "L4RD"),
                                FULLMAP_RULES(l4rf, "L4RF"), FULLMAP_RULES(l4rg, "L4RG"), FULLMAP_RULES(l4rh, "L4RH"), FULLMAP_RULES(l4rr, "L4RR")};
#undef FULLMAP_RULES
constexpr bool kReplacePanoramas = true;   // ForceLOD 2's ReplacePanoramas (default on)

const RegionRules* g_rules = nullptr;
char g_region[16] = "";
uint8_t g_is_pan[kSections], g_is_never[kSections], g_is_drop[kSections];
int g_blocked_zone = -1;
uint8_t g_blocked[kSections];
uint32_t g_last_zone = 0;   // the last drivable zone the camera was in (region data)

bool same_name(const char* a, const char* b) {
    for (; *a && *b; ++a, ++b) if (std::toupper(uint8_t(*a)) != std::toupper(uint8_t(*b))) return false;
    return *a == *b;
}

bool g_region_picked = false;
void pick_region() {
    char name[16] = "";
    if (const uint32_t info = u32_at(kTrackInfo)) {
        std::memcpy(name, nfsu2::guest::ptr<char>(info + 0x40), 15);
        name[15] = 0;
    }
    if (g_region_picked && std::strcmp(name, g_region) == 0) return;
    g_region_picked = true;
    std::memcpy(g_region, name, sizeof g_region);
    g_rules = nullptr;
    g_blocked_zone = -1;
    g_last_zone = 0;
    for (const RegionRules& r : kRegions)
        if (same_name(r.name, name)) { g_rules = &r; break; }
    std::memset(g_is_pan, 0, sizeof g_is_pan);
    std::memset(g_is_never, 0, sizeof g_is_never);
    std::memset(g_is_drop, 0, sizeof g_is_drop);
    auto mark = [](uint8_t* set, const int16_t* list, int n) { for (int i = 0; i < n; ++i) if (list[i] >= 0 && list[i] < kSections) set[list[i]] = 1; };
    if (g_rules) {
        mark(g_is_pan, g_rules->pan, g_rules->pan_n);
        mark(g_is_never, g_rules->never, g_rules->never_n);
        if (kReplacePanoramas) mark(g_is_drop, g_rules->rdrop, g_rules->rdrop_n);
    }
    // BooBoo cells: with rules, precull stays on there (the panoramas are walked without it, see list_ready); without, the game as it is.
    set_var("full_map_booboo_precull", g_rules ? 1u : 0u);
    std::fprintf(stderr, "full map: region '%s' -> %s\n", name, g_rules ? "rule table found: whole region streamed in, extra sections drawn"
                                                                          : "no rule table: only the LOD A units added, drawing as the game");
}

void build_blocked(int zone) {
    if (zone == g_blocked_zone) return;
    g_blocked_zone = zone;
    std::memset(g_blocked, 0, sizeof g_blocked);
    const int32_t (*rows)[3] = kReplacePanoramas ? g_rules->rzone : g_rules->zone;
    const int n = kReplacePanoramas ? g_rules->rzone_n : g_rules->zone_n;
    const int16_t* list = kReplacePanoramas ? g_rules->rblocked : g_rules->blocked;
    for (int i = 0; i < n; ++i) {
        if (rows[i][0] != zone) continue;
        for (int k = 0; k < rows[i][2]; ++k) {
            const int s = list[rows[i][1] + k];
            if (s >= 0 && s < kSections) g_blocked[s] = 1;
        }
        return;
    }
}

uint32_t section_header(int s) {
    if (s < 0 || s >= kSections) return 0;
    const uint32_t slot = u32_at(kSectionTable + 4 * uint32_t(s));
    if (!slot) return 0;
    const uint32_t header = u32_at(slot + 4);
    return header && u32_at(header + 0x28) ? header : 0;
}
bool section_loaded(int s) {
    const uint32_t slot = u32_at(kSectionTable + 4 * uint32_t(s));
    return slot && u32_at(slot + 4);
}

// ---- streamer limits (ForceLOD 2 src/pools.cpp) -------------------------------------------------------------------------------------------
// Stream heap block nodes: 192 inline, taken without an empty check (0x5da5c1). After each StreamHeap_ctor (InitMemoryPool) 1024 more are
// appended to the free list at heap+0xc, in the constructor's own layout {next, prev, addr, size, used}. The destructor frees no node, so
// the same array serves the next InitMemoryPool.
constexpr uint32_t kExtraNodes = 1024, kNodeSize = 0x14;
uint32_t g_nodes = 0;
void heap_built(Cpu& c) {
    const uint32_t heap = reg(c, EAX);
    if (!heap || !g_nodes) return;
    const uint32_t sentinel = heap + 0x0c;
    for (uint32_t i = 0; i < kExtraNodes; ++i) {
        const uint32_t n = g_nodes + i * kNodeSize, tail = u32_at(sentinel + 4);
        u32_at(n + 8) = 0; u32_at(n + 12) = 0; u8_at(n + 16) = 0;
        u32_at(tail) = n; u32_at(sentinel + 4) = n; u32_at(n) = sentinel; u32_at(n + 4) = tail;
    }
    std::fprintf(stderr, "full map: stream heap %08x: %u block nodes appended (192 + %u)\n", heap, kExtraNodes, kExtraNodes);
}

// World slot pools (bNewSlotPool 0x440df0, cdecl size, count, name, flags): fixed counts, never grown, and the game does not check for null
// everywhere; with the whole region loaded TexturePackSlotPool ran out (crash at 0x491a00). Raised to whole-region counts; running out of
// eModel slots would silently drop LOD models, so that pool gets the most.
struct PoolGrow { const char* name; int32_t min_count; };
const PoolGrow kPoolGrow[] = {
    {"TexturePackSlotPool", 2048}, {"eStreamingPackSlotPool", 1024}, {"eModelSlotPool", 65536}, {"eTextureBucketSlotPool", 32768},
    {"eMeshRender", 262144}, {"eLightMaterialPlatInfoSlotPool", 2048}, {"eAnimTextureSlotPool", 2048}, {"TopologyTreeSlotPool", 1024},
    {"WorldModelSlotPool", 1024}, {"SpaceNodeSlotPool", 1024}};
void new_slot_pool(Cpu& c) {
    const uint32_t sp = reg(c, ESP), name = u32_at(sp + 0xc);
    if (!name) return;
    char text[48];
    std::memcpy(text, nfsu2::guest::ptr<char>(name), sizeof text - 1);   // pool names are short literals of .rdata
    text[sizeof text - 1] = 0;
    for (const PoolGrow& g : kPoolGrow) {
        if (std::strcmp(text, g.name) != 0) continue;
        const int32_t count = i32_at(sp + 8), size = i32_at(sp + 4);
        if (count < g.min_count) {
            i32_at(sp + 8) = g.min_count;
            std::fprintf(stderr, "full map: slot pool %s %d -> %d (%d KB)\n", g.name, count, g.min_count, int(int64_t(size) * g.min_count / 1024));
        }
        return;
    }
}

// Section slots: TheVisibleSectionManager has 512 inline slots on a free list (sentinel 0x88a284); 0x5db680 takes one per activated section
// without an empty check (L4RA has 606 sections). Slots are reached only through that list and the slot table, so 2048 more are appended
// to its tail, once, on the first track load (after the static initializer has built the list).
constexpr uint32_t kExtraSlots = 2048, kSlotSize = 0x1c;
uint32_t g_slots = 0;
bool g_slots_added = false;
void add_section_slots() {
    if (g_slots_added || !g_slots) return;
    g_slots_added = true;
    for (uint32_t i = 0; i < kExtraSlots; ++i) {
        const uint32_t n = g_slots + i * kSlotSize, tail = u32_at(kSlotSentinel + 4);
        u32_at(tail) = n; u32_at(n + 4) = tail; u32_at(n) = kSlotSentinel; u32_at(kSlotSentinel + 4) = n;
    }
    std::fprintf(stderr, "full map: %u section slots appended (512 + %u)\n", kExtraSlots, kExtraSlots);
}

// ---- stream in everything (ForceLOD 2 src/lod.cpp BuildWantedHook) --------------------------------------------------------------------------
// After the game's BuildWantedList (only caller SwitchZones, the hook runs on the instruction after the call): every unit of the region is
// added through AddSectionsToLoad 0x5dacb0 (thiscall ts, int16 list, count, slot), for slot 0 and slot 1 like the game's own fixed list,
// except the split-screen set X/Y 50+. A region without a rule table gets only the X/Y units below 50, which hold the shared LOD A solids
// (X) and their textures (Y). AddSectionsToLoad rewrites the list it is given, so each call gets its own copy. Nothing in split screen.
int16_t* g_units = nullptr;
int16_t* g_units_copy = nullptr;
int g_units_logged = -1;
void wanted_built(Cpu&) {
    if (split_screen()) return;
    add_section_slots();
    pick_region();
    const bool all = g_rules != nullptr;
    const uint32_t records = u32_at(kStreamer), count = u32_at(kStreamer + 4);
    int n = 0;
    for (uint32_t i = 0; records && i < count && n < 1024; ++i) {
        const int num = *nfsu2::guest::ptr<int16_t>(records + i * 0x50 + 8);
        const int letter = num / 100;                       // 1..26 = A..Z
        if (letter < 1 || letter > 26) continue;
        const bool xy = letter == 24 || letter == 25;
        if (xy ? num % 100 < 50 : all) g_units[n++] = int16_t(num);
    }
    if (!n) return;
    std::memcpy(g_units_copy, g_units, size_t(n) * sizeof(int16_t));
    call_function("fn_add_sections_to_load", kStreamer, 0, {nfsu2::guest::to_guest(g_units), uint32_t(n), 0});
    call_function("fn_add_sections_to_load", kStreamer, 0, {nfsu2::guest::to_guest(g_units_copy), uint32_t(n), 1});
    if (n != g_units_logged) {
        g_units_logged = n;
        std::fprintf(stderr, all ? "full map: %d units wanted (whole region)\n" : "full map: %d X/Y units kept wanted (LOD A)\n", n);
    }
}

// ---- loading screen (ForceLOD 2 src/fullmap.cpp LoaderStepHook) -----------------------------------------------------------------------------
// Vanilla activates one drivable unit per frame after the start: with the whole region wanted that is seconds of pop-in. After loader
// step 7 (the streaming traffic cars' step) TrackStreamer_BlockUntilLoaded reads and activates everything wanted before the start.
void loader_step(Cpu&) {
    g_last_zone = 0;   // a new load: the zone pointers of the old data are gone
    if (!g_rules || split_screen()) return;
    const auto t0 = Clock::now();
    call_function("fn_block_until_loaded", kStreamer, 0, {});
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    std::fprintf(stderr, "full map: loading screen activated everything in %lld ms (wanted %d, activated %d, skipped %d)\n", ms,
                 i32_at(kStreamer + 0x298), i32_at(kStreamer + 0x24), i32_at(kStreamer + 0x28));
}

// ---- drawing (ForceLOD 2 src/fullmap.cpp DrawVisibleSectionsFull) ---------------------------------------------------------------------------
// DrawVisibleSections 0x5e99c0 (once per view, EBX = its cull info) asks GetVisibleSectionList for a list of 128 sections on its stack and
// walks each through the cull tree walk 0x5d69b0. Here the list goes to a guest buffer with room for 1024 (full_map_list_buffer), and once
// the game has filled it (full_map_list_ready) it is completed:
//   - camera outside every drivable zone (free cameras, high replay cameras): vanilla lists every loaded xx00..xx09 section and the rules
//     have no zone (black ground and sea); the last zone the camera was in is used instead, precull off;
//   - replace mode (player views): city panoramas fully covered by real geometry are dropped, their real sections come as extras;
//   - BooBoo cells (precull kept on there by the forced jump at 0x5e9b5a): panorama sections are walked without precull;
//   - extras (player views): every other loaded real section except 26xx, the listed ones, panoramas, `never` and the zone's blocked list,
//     each once, precull off (the 32 m precull cells wrap every 1024 m: their bits mean nothing for other zones).
// The game's loop then reads the list from the buffer (full_map_list_entry, which also sets the cull info's precull cell +0x84 for each
// section) and the cull info's precull is restored at the loop's end (full_map_list_done). Cull info: +0x40 view, +0x44 pass flags (0x6000
// player views, 0x1800 reflection / environment), +0x60 camera position, +0x84 precull cell (-1 = off).
constexpr uint32_t kListRoom = 1024, kListCapacity = 4096;
int16_t* g_list = nullptr;
uint8_t g_list_off[kListCapacity];   // per entry: walk with precull off
uint32_t g_list_count = 0, g_view = 0, g_zone_seen = 0;
int32_t g_saved_precull = -1;
bool g_zone_recorded = false;
uint8_t g_listed[kSections], g_walked[kSections];
struct DrawStats { uint64_t views = 0, listed = 0, extras = 0, outside = 0, dropped = 0; int zone = -1; Clock::time_point since = Clock::now(); } g_draw;

// GetVisibleSectionList at the end of its list (the hook `visible_sections` of tools/mods/detail.py, 0x5e98b6): [esp+10h] is the drivable
// zone it found for the camera (0: none).
void record_zone(Cpu& c) {
    g_zone_seen = u32_at(reg(c, ESP) + 0x10);
    g_zone_recorded = true;
}

void list_buffer(Cpu& c) {   // replaces `push 80h ; lea eax,[esp+14h] ; push eax`
    const uint32_t sp = reg(c, ESP) - 8, buffer = nfsu2::guest::to_guest(g_list);
    u32_at(sp + 4) = kListRoom;
    u32_at(sp) = buffer;
    set_reg(c, ESP, sp);
    set_reg(c, EAX, buffer);
}

// 26xx sections and the zone's own list (+0x10 count, +0x14 int16 ids), loaded ones only: GetVisibleSectionList for a given zone.
uint32_t zone_list(uint32_t zone, int16_t* out, uint32_t room) {
    uint32_t n = 0;
    for (int s = 2600; s < 2700 && n < room; ++s) if (section_loaded(s)) out[n++] = int16_t(s);
    const int32_t count = i32_at(zone + 0x10);
    for (int32_t i = 0; i < count && n < room; ++i) {
        const int s = *nfsu2::guest::ptr<int16_t>(zone + 0x14 + 2 * uint32_t(i));
        if (s >= 0 && s < kSections && section_loaded(s)) out[n++] = int16_t(s);
    }
    return n;
}

void list_ready(Cpu& c) {
    const uint32_t ci = reg(c, EBX);
    uint32_t n = std::min<uint32_t>(reg(c, EAX), kListRoom);
    if (int32_t(reg(c, EAX)) < 0) n = 0;
    g_view = ci;
    g_saved_precull = i32_at(ci + 0x84);
    uint32_t zone = g_zone_recorded ? g_zone_seen : 0;
    g_zone_recorded = false;
    const bool player = (u32_at(ci + 0x44) & 0x6000) != 0;
    const bool ours = g_rules != nullptr && !split_screen();
    std::memset(g_list_off, 0, kListRoom);
    if (ours && !zone && g_last_zone) {                  // camera outside every zone: the last zone, precull off
        zone = g_last_zone;
        n = zone_list(zone, g_list, kListRoom);
        std::memset(g_list_off, 1, n);
        ++g_draw.outside;
    } else if (ours && zone) {
        g_last_zone = zone;
    }
    if (!ours) { g_list_count = n; set_reg(c, EAX, n); return; }
    std::memset(g_listed, 0, sizeof g_listed);
    for (uint32_t i = 0; i < n; ++i) if (g_list[i] >= 0 && g_list[i] < kSections) g_listed[g_list[i]] = 1;
    // BooBoo cell of the camera: the panoramas keep the game's behaviour there (no precull), real sections keep precull.
    const float x = f32_at(ci + 0x60), y = f32_at(ci + 0x64);
    const bool finite = std::fabs(x) < 1.0e7f && std::fabs(y) < 1.0e7f;   // false for NaN too
    const int bit = finite ? (((int(y) >> 5) & 0x7f) << 7) + ((int(x) >> 5) & 0x7f) : 0;
    const bool booboo_cell = finite && ((u8_at(kBooBoo + uint32_t(bit >> 3)) >> (bit & 7)) & 1) != 0;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const int s = g_list[i];
        const bool valid = s >= 0 && s < kSections;
        if (kReplacePanoramas && player && valid && g_is_drop[s]) { ++g_draw.dropped; continue; }   // its real sections come as extras
        g_list[kept] = int16_t(s);
        g_list_off[kept] = uint8_t(g_list_off[i] || (booboo_cell && valid && g_is_pan[s]));
        ++kept;
    }
    n = kept;
    ++g_draw.views;
    g_draw.listed += n;
    if (player && zone) {
        const int zone_number = *nfsu2::guest::ptr<int16_t>(zone + 8);
        build_blocked(zone_number);
        g_draw.zone = zone_number;
        std::memset(g_walked, 0, sizeof g_walked);
        uint32_t nodes = 0;
        for (uint32_t node = u32_at(kLoadedList); node && node != kLoadedList && nodes < 8192 && n < kListCapacity; node = u32_at(node), ++nodes) {
            const int s = i32_at(node + 0xc);
            if (s < 0 || s >= kSections || s / 100 == 26 || g_walked[s]) continue;   // a re-activated section can be linked twice
            g_walked[s] = 1;
            if (g_listed[s] || g_is_pan[s] || g_is_never[s] || g_blocked[s] || !section_header(s)) continue;
            g_list[n] = int16_t(s);
            g_list_off[n] = 1;
            ++n;
            ++g_draw.extras;
        }
    }
    g_list_count = n;
    set_reg(c, EAX, n);
    if (trace_on() && Clock::now() - g_draw.since >= std::chrono::seconds(10)) {
        const double v = g_draw.views ? double(g_draw.views) : 1.0;
        std::fprintf(stderr, "full map: zone %d, %llu views: sections per view %.1f listed + %.1f extras, panoramas replaced %.1f, camera outside every zone %llu views\n",
                     g_draw.zone, (unsigned long long)g_draw.views, double(g_draw.listed) / v, double(g_draw.extras) / v, double(g_draw.dropped) / v,
                     (unsigned long long)g_draw.outside);
        g_draw = DrawStats{};
    }
}

void list_entry(Cpu& c) {   // replaces `movsx eax,word [esp+esi*2+0Ch]`
    const uint32_t i = reg(c, ESI), ci = reg(c, EBX);
    set_reg(c, EAX, i < g_list_count ? uint32_t(int32_t(g_list[i])) : 0xffffffffu);
    if (ci == g_view && i < g_list_count) i32_at(ci + 0x84) = g_list_off[i] ? -1 : g_saved_precull;
}

void list_done(Cpu& c) {
    const uint32_t ci = reg(c, EBX);
    if (ci == g_view) i32_at(ci + 0x84) = g_saved_precull;
    g_view = 0;
}

// ---- LOD A everywhere (ForceLOD 2 src/lod.cpp LodDecide, docs/lod_a.md) -------------------------------------------------------------------
// ScenerySection_AddInstance picks the LOD in 0x5d6653..0x5d673a. The hook runs on its second instruction (EBX = the view's pass flags,
// EAX = pixel size, EDI = SceneryInfo, ESI = SceneryInstance, [EBP+0xc] = cull info). Reflection / environment views and split screen keep
// the game's branch. Elsewhere: below the scenery pixel limit (world_min_pixels, [detail] world_detail) culled; LOD A when it is bound, or
// bound on the spot exactly like the game's loader (eFindSolid -> eModel::SetSolid); LOD A in the data but its solid not in memory: culled
// for this frame, never LOD B (B in one frame and A in the next is the pop the user sees); no LOD A in the data: its only mesh (B, else C).
// SceneryInfo: +0x20 LOD A hash, +0x30/+0x34/+0x38 eModel* A/B/C. eModel: +0xc eSolid* (0 = unbound).
uint32_t g_min_px = 0x11, g_model_chosen = 0, g_culled = 0;
struct Miss { uint32_t hash = 0; Clock::time_point when; };
Miss g_miss[4096];
uint64_t g_lod_a = 0, g_lod_bound = 0, g_lod_missing = 0, g_lod_no_a = 0;

bool bind_lod_a(uint32_t info, uint32_t model) {
    const uint32_t hash = u32_at(info + 0x20);
    if (!hash || hash == 0xbe43edbbu || hash == 0x72923c81u) return false;   // the loader's "no model" hashes (SKYDOME and another)
    if (i32_at(kRelocating) != 0) return false;                              // chunks being relocated: the loader does not bind either
    Miss& m = g_miss[(hash ^ (hash >> 12)) & 4095];
    const auto now = Clock::now();
    if (m.hash == hash && now - m.when < std::chrono::milliseconds(500)) return false;   // not in memory a moment ago: eFindSolid is not cheap
    const uint32_t solid = call_function("fn_find_solid", 0, 0, {hash, 0});
    if (!solid) { m.hash = hash; m.when = now; return false; }
    call_function("fn_model_set_solid", model, 0, {solid});
    ++g_lod_bound;
    return u32_at(model + 0xc) != 0;
}

void lod_a(Cpu& c) {
    if ((reg(c, EBX) & 0x1800) || split_screen()) return;
    if (int32_t(reg(c, EAX)) < int32_t(g_min_px)) { c.pc = g_culled; return; }
    const uint32_t info = reg(c, EDI), a = u32_at(info + 0x30);
    uint32_t model;
    if (a) {
        if (!u32_at(a + 0xc) && !bind_lod_a(info, a)) { ++g_lod_missing; c.pc = g_culled; return; }
        model = a;
        ++g_lod_a;
    } else {
        model = u32_at(info + 0x34);
        if (!model) model = u32_at(info + 0x38);
        ++g_lod_no_a;
    }
    set_reg(c, EBX, model);   // 0x5d673a culls a null model
    c.pc = g_model_chosen;
}

void lod_trace_frame() {
    static Clock::time_point since = Clock::now();
    if (Clock::now() - since < std::chrono::seconds(10)) return;
    since = Clock::now();
    std::fprintf(stderr, "full map: LOD A drawn %llu, bound on the spot %llu, LOD A not in memory -> culled %llu, no LOD A in the data %llu (last 10 s)\n",
                 (unsigned long long)g_lod_a, (unsigned long long)g_lod_bound, (unsigned long long)g_lod_missing, (unsigned long long)g_lod_no_a);
    g_lod_a = g_lod_bound = g_lod_missing = g_lod_no_a = 0;
}
}  // namespace

std::string install_full_map() {
    static bool installed = false;
    static std::string report;
    if (installed) return report;
    static const char* const hooks[] = {"full_map_heap_built", "full_map_new_slot_pool", "full_map_wanted_built", "full_map_loader_step",
                                        "full_map_list_buffer", "full_map_list_ready", "full_map_list_entry", "full_map_list_done",
                                        "full_map_lod_a", "visible_sections"};
    static const char* const vars[] = {"full_map_wanted_offset", "full_map_deferred_offset", "full_map_draw_list_start", "full_map_draw_list_end",
                                       "full_map_poly_bytes", "full_map_replay_alloc", "full_map_replay_size", "full_map_vertex_buffers_at_load",
                                       "full_map_booboo_precull", "world_min_pixels"};
    for (const char* h : hooks) if (mod_hook_index(h) < 0) return std::string("full map not installed: the translated code has no hook ") + h;
    for (const char* v : vars) if (mod_var_index(v) < 0) return std::string("full map not installed: the translated code has no variable ") + v;
    installed = true;
    // All or nothing, as ForceLOD 2 applies the streamer limits: a half-moved list is worse than none.
    // Wanted and deferred lists: 1024-entry guest arrays, reached through the 14 + 4 operands TrackStreamer+disp (base TheTrackStreamer).
    const uint32_t wanted = nfsu2::guest::to_guest(guest_array<uint32_t>(1024)), deferred = nfsu2::guest::to_guest(guest_array<uint32_t>(1024));
    set_var("full_map_wanted_offset", wanted - kStreamer);
    set_var("full_map_deferred_offset", deferred - kStreamer);
    g_nodes = nfsu2::guest::to_guest(guest_storage(kExtraNodes * kNodeSize));
    g_slots = nfsu2::guest::to_guest(guest_storage(kExtraSlots * kSlotSize));
    // Scenery draw list: 4200 x 12-byte entries for all views together (full -> instances dropped silently): 400 %, in a guest buffer.
    constexpr uint32_t kDrawEntries = 4200 * 4;
    const uint32_t draw = nfsu2::guest::to_guest(guest_storage(kDrawEntries * 12));
    set_var("full_map_draw_list_start", draw);
    set_var("full_map_draw_list_end", draw + kDrawEntries * 12);
    // ePoly / FrameMalloc: the matrices of every drawn instance and car (dry -> instances and whole cars vanish): 400 %.
    set_var("full_map_poly_bytes", 0x64000u * 4);
    // Replay snapshot: one byte per wanted drivable unit, +4 KB.
    set_var("full_map_replay_alloc", 0x181e8u);
    set_var("full_map_replay_size", 0x18000u);
    // Streaming pool (KB): city and two players 200 % (L4RA needs about 101 MB; above 200 % the city lights vanish after a shop visit), L4RG as is.
    const uint32_t pool = address_of("stream_pool_sizes");
    if (u32_at(pool) == 60000) u32_at(pool) = 120000;
    if (u32_at(pool + 4) == 43000) u32_at(pool + 4) = 86000;
    set_var("full_map_vertex_buffers_at_load", 1u);
    g_units = guest_array<int16_t>(1024);
    g_units_copy = guest_array<int16_t>(1024);
    g_list = guest_array<int16_t>(kListCapacity);
    g_min_px = get_var("world_min_pixels");
    g_model_chosen = address_of("lod_model_chosen");
    g_culled = address_of("lod_culled");
    install_hook("full_map_heap_built", heap_built);
    install_hook("full_map_new_slot_pool", new_slot_pool);
    install_hook("full_map_wanted_built", wanted_built);
    install_hook("full_map_loader_step", loader_step);
    install_hook("visible_sections", record_zone);
    install_hook("full_map_list_buffer", list_buffer);
    install_hook("full_map_list_ready", list_ready);
    install_hook("full_map_list_entry", list_entry);
    install_hook("full_map_list_done", list_done);
    install_hook("full_map_lod_a", lod_a);
    if (trace_on()) events().process.push_back(lod_trace_frame);
    report = "full map on (port of NFSU2 ForceLOD 2 by LUCENT, MIT): whole region streamed in and activated in the loading screen, extra sections "
             "by its rule tables, LOD A everywhere (not in memory: culled), streamer limits raised (lists 1024, heap +1024 nodes, streaming pool 200 %, "
             "draw list and ePoly 400 %, replay +4 KB), world slot pools raised";
    return report;
}
}  // namespace nfsu2raw
