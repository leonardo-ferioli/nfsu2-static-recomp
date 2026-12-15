#include "mods_detail.hpp"
#include "mods_internal.hpp"
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <initializer_list>
#include <string>

namespace nfsu2raw {
namespace {
using namespace mods;

// ---- track streamer look-ahead ------------------------------------------------------------------------------------------------------------
// The game's track streamer (SPEED2.EXE v1.2, the object at 0x88eb00) keeps two streaming positions, one per player, of 0x5c bytes from +0xb0:
//   +0x00 car index (-1: use the position below), +0x04/+0x08 position x/y, +0x0c/+0x10 velocity x/y, +0x14 active.
// Every frame the race code (0x44efe0, after the streamer has run) clears both and sets one per player present (0x5d6020 / 0x5d6040).
// The streamer (0x5e5300) takes the drivable section under each active position and loads the union of the sections listed for them
// (0x5e5110), keeping 2400/2500/2600 and the track's own list. It predicts ahead only inside STREAMER_PREDICTION triggers of the map
// (0x5e4f20: 1.5 s at the car's speed, at most 100 m, and only into the sections the trigger names), so on most roads it starts loading
// the next sections when the car enters them. In a one-player race the second position is free: the look-ahead puts the point
// `seconds` ahead of the player's car there before the streamer runs (the main-loop hook, earlier in the same frame).
constexpr uint32_t kStreamer = 0x88eb00, kSlot0 = kStreamer + 0xb0, kSlotSize = 0x5c, kCarList = 0x890080;
float g_lookahead = 0.0f;

bool code_matches(uint32_t address, std::initializer_list<uint8_t> bytes) {
    for (const uint8_t b : bytes) if (u8_at(address++) != b) return false;
    return true;
}
// The places the layout above was read from, as the image holds them: the slot setter with velocity and the car read of the prediction.
bool streamer_layout_matches() {
    return code_matches(0x5d6040, {0x8b, 0x44, 0x24, 0x04, 0x6b, 0xc0, 0x5c, 0x8d, 0x84, 0x08, 0xb0, 0x00, 0x00, 0x00}) &&
           code_matches(0x5e4f31, {0x8b, 0x15, 0x80, 0x00, 0x89, 0x00, 0x8b, 0x4c, 0x8a, 0x1c, 0xd9, 0x41, 0x64, 0x8b, 0x51, 0x60}) &&
           code_matches(0x5e4f47, {0xd9, 0x41, 0x74, 0x8b, 0x49, 0x70});
}

void lookahead_frame() {
    const uint32_t first = kSlot0, second = kSlot0 + kSlotSize;
    if (!u8_at(first + 0x14)) return;                                // no player position (front end, loading screens)
    if (u8_at(second + 0x14) && i32_at(second) >= 0) return;         // a second player's car holds the slot
    float x, y, vx, vy;
    const int32_t car_index = i32_at(first);
    if (car_index >= 0) {
        if (car_index >= 64) return;
        const uint32_t list = u32_at(kCarList);
        if (!list) return;
        const uint32_t car = u32_at(list + 0x1c + 4u * uint32_t(car_index));
        if (!car) return;
        x = f32_at(car + 0x60); y = f32_at(car + 0x64); vx = f32_at(car + 0x70); vy = f32_at(car + 0x74);
    } else {
        x = f32_at(first + 0x04); y = f32_at(first + 0x08); vx = f32_at(first + 0x0c); vy = f32_at(first + 0x10);
    }
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(vx) || !std::isfinite(vy)) return;
    i32_at(second) = -1;
    f32_at(second + 0x04) = x + vx * g_lookahead;
    f32_at(second + 0x08) = y + vy * g_lookahead;
    f32_at(second + 0x0c) = vx;
    f32_at(second + 0x10) = vy;
    u8_at(second + 0x14) = 1;
}

// ---- sections drawn per view -------------------------------------------------------------------------------------------------------------
// The hook `visible_sections` (tools/mods/detail.py) runs at 0x5e98b6, where 0x5e96b0 has built a view's list of sections (EBP = the
// words, ESI = how many, [esp+1Ch] = room) from the map's visibility data. Every other section the streamer holds loaded (the table at
// 0x883ec0 by section id: a non-null entry whose +4, the loaded data, is non-null; ids below 2800, the table's size) is appended, up to
// the room. 0x5e99c0 then draws each listed section's instances through the same culling and LOD tests as the game's own.
constexpr uint32_t kSectionTable = 0x883ec0, kSectionIds = 2800;
uint64_t g_lists = 0, g_listed = 0, g_appended = 0;   // views listed, sections the game listed, sections appended (NFSU2_STREAM_TRACE)

void visible_sections(Cpu& c) {
    const uint32_t list = reg(c, EBP);
    uint32_t count = reg(c, ESI);
    const uint32_t room = u32_at(reg(c, ESP) + 0x1c);
    if (!list || count >= room || room > 0x400) return;
    static uint8_t listed[kSectionIds];
    std::memset(listed, 0, sizeof listed);
    auto* words = nfsu2::guest::ptr<int16_t>(list);
    for (uint32_t i = 0; i < count; ++i) if (words[i] >= 0 && uint32_t(words[i]) < kSectionIds) listed[words[i]] = 1;
    for (uint32_t id = 0; id < kSectionIds && count < room; ++id) {
        if (listed[id]) continue;
        const uint32_t entry = u32_at(kSectionTable + 4 * id);
        if (!entry || !u32_at(entry + 4)) continue;
        words[count++] = int16_t(id);
    }
    ++g_lists; g_listed += reg(c, ESI); g_appended += count - reg(c, ESI);
    set_reg(c, ESI, count);
}

// The views' instance lists (hooks instance_slot_a/b, on the compare of the next free entry EAX with the view's end [ECX+0x50]):
// instances appended, and instances dropped because the list was full.
uint64_t g_instances = 0, g_dropped = 0;
void instance_slot(Cpu& c) {
    const uint32_t view = reg(c, ECX), next = reg(c, EAX), end = u32_at(view + 0x50);
    if (next >= end) ++g_dropped; else ++g_instances;
}

// Where ScenerySection_AddInstance (0x5d6570) drops instances (hooks funnel_*, tools/mods/detail.py): how many reach each point.
enum Funnel { kEntry, kVisible, kInView, kBigEnough, kLodA, kModel, kNoModel, kLodAMissing, kFunnel };
uint64_t g_funnel[kFunnel] = {};
void funnel_entry(Cpu&) { ++g_funnel[kEntry]; }
void funnel_visible(Cpu&) { ++g_funnel[kVisible]; }
void funnel_in_view(Cpu&) { ++g_funnel[kInView]; }
void funnel_big_enough(Cpu& c) {
    ++g_funnel[kBigEnough];
    const uint32_t model = u32_at(reg(c, EDI) + 0x30);           // the detailed model (LOD A): absent or not loaded scores 0
    if (!model || !u32_at(model + 0xc)) ++g_funnel[kLodAMissing];
}
void funnel_lod_a(Cpu&) { ++g_funnel[kLodA]; }
void funnel_model(Cpu& c) { ++g_funnel[reg(c, EBX) ? kModel : kNoModel]; }

// NFSU2_NO_FRUSTUM=1 (diagnostic): the view frustum test's "outside" (EAX = 0 after 0x48ac60) becomes "crossing" (1) for sections and
// instances, so everything loaded and listed is drawn whatever the camera's frustum says.
void frustum_off(Cpu& c) { if (reg(c, EAX) == 0) set_reg(c, EAX, 1); }

// ---- streamer trace (NFSU2_STREAM_TRACE=1) ------------------------------------------------------------------------------------------------
// Once a second on stderr: what held the streamer's state machine (0x5e6a70) in the frames of that second, and whether the car's own section
// was active. Layout (docs: loader-pipeline-re notes): section records at [0x88eb00], count +0x4, 0x50 bytes each, +0x8 id (word),
// +0xc status (1 to load, 2 reading, 3 loaded, 4 active); phase +0x168 (0..6), outstanding reads +0x20, pool lent +0x6a8, skip this frame
// +0x294 (byte), the car loader's busy flag [0x8a329c]; the car's section is slot 0's +0x16 (word); active queued files [0x8650f4].
struct StreamStats {
    uint64_t frames = 0, car_busy = 0, lent = 0, skip = 0, idle = 0, issue = 0, wait_reads = 0, reserve = 0, car_not_active = 0, activated = 0;
    int last_car_section = -1, last_status = 0, worst_status = 4;
    std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
};
StreamStats g_stream;
uint32_t g_prev_active = 0;

void stream_trace_frame() {
    StreamStats& st = g_stream;
    if (!u8_at(kSlot0 + 0x14)) return;                                // not in a race
    ++st.frames;
    const int32_t phase = i32_at(kStreamer + 0x168), outstanding = i32_at(kStreamer + 0x20);
    const uint32_t records = u32_at(kStreamer), count = u32_at(kStreamer + 4);
    const int car_section = int(*nfsu2::guest::ptr<int16_t>(kSlot0 + 0x16));
    int car_status = 0;
    uint32_t by_status[5] = {}, pending_load = 0;
    for (uint32_t i = 0; records && i < count && i < 4096; ++i) {
        const uint32_t r = records + i * 0x50;
        const uint32_t status = u32_at(r + 0xc);
        if (status < 5) ++by_status[status];
        if (status == 1) ++pending_load;
        if (int(*nfsu2::guest::ptr<uint16_t>(r + 8)) == car_section) car_status = int(status);
    }
    if (u8_at(kStreamer + 0x294)) ++st.skip;
    else if (phase == 0) ++st.idle;
    else if (i32_at(kStreamer + 0x6a8) > 0) ++st.lent;
    else if (i32_at(0x8a329c) != 0) ++st.car_busy;
    else if (phase == 2 || phase == 4 || phase == 6) ++st.issue;
    else if (outstanding > 0) ++st.wait_reads;
    else if (pending_load) ++st.reserve;                             // phase 1/3/5, no read out, sections to load: the pool reservation failed
    if (car_status != 4) ++st.car_not_active;
    if (car_status < st.worst_status) st.worst_status = car_status;
    if (by_status[4] > g_prev_active) st.activated += by_status[4] - g_prev_active;
    g_prev_active = by_status[4];
    st.last_car_section = car_section; st.last_status = car_status;
    const auto now = std::chrono::steady_clock::now();
    if (now - st.since < std::chrono::seconds(1)) return;
    std::fprintf(stderr, "stream trace: %llu frames: held by skip %llu, idle(phase 0) %llu, pool lent %llu, car loader busy %llu, issuing %llu, waiting reads %llu, "
                 "pool reservation failed %llu; car section %d status %d (worst %d, not active in %llu frames); sections to load %u reading %u loaded %u active %u "
                 "(+%llu); outstanding %d, phase %d, queued files active %u\n",
                 (unsigned long long)st.frames, (unsigned long long)st.skip, (unsigned long long)st.idle, (unsigned long long)st.lent,
                 (unsigned long long)st.car_busy, (unsigned long long)st.issue, (unsigned long long)st.wait_reads, (unsigned long long)st.reserve,
                 st.last_car_section, st.last_status, st.worst_status, (unsigned long long)st.car_not_active, by_status[1], by_status[2], by_status[3], by_status[4],
                 (unsigned long long)st.activated, outstanding, phase, u32_at(0x8650f4));
    if (g_lists) std::fprintf(stderr, "stream trace: views listed %llu, sections per view %.1f listed by the game + %.1f loaded ones appended\n",
                              (unsigned long long)g_lists, double(g_listed) / double(g_lists), double(g_appended) / double(g_lists));
    g_lists = g_listed = g_appended = 0;
    std::fprintf(stderr, "stream trace: scenery instances listed %.0f per frame, dropped (view list full) %.0f per frame\n",
                 st.frames ? double(g_instances) / double(st.frames) : 0.0, st.frames ? double(g_dropped) / double(st.frames) : 0.0);
    g_instances = g_dropped = 0;
    if (st.frames) {
        const double f = double(st.frames);
        std::fprintf(stderr, "stream trace: scenery instances per frame: tested %.0f, past the visibility bits %.0f, in a view and over 1 px %.0f, "
                     "main view over the pixel limit %.0f (detailed model not loaded %.0f), detailed model taken %.0f, a model to draw %.0f, no model %.0f\n",
                     double(g_funnel[kEntry]) / f, double(g_funnel[kVisible]) / f, double(g_funnel[kInView]) / f, double(g_funnel[kBigEnough]) / f,
                     double(g_funnel[kLodAMissing]) / f, double(g_funnel[kLodA]) / f, double(g_funnel[kModel]) / f, double(g_funnel[kNoModel]) / f);
    }
    for (auto& n : g_funnel) n = 0;
    st = StreamStats{};
}
}  // namespace

std::string install_detail(const DetailSettings& settings) {
    // Scenery (ScenerySection_AddInstance, main views): the pixel limit is a patch point of the translated code, the LOD A ratio a
    // float of .rdata that only this test reads. The same test scores a detailed model that is not loaded (or absent) as 0, which
    // must stay below the ratio so that the coarse model is drawn then: "max" uses a ratio just above 0, never 0.
    // The pixels are those of a virtual screen 512 wide whatever the resolution: the scenery's pixel scale is 256 / tan(half the horizontal field of view)
    // (0x5c80ad: 256.0 at 0x78d860), so on a 2496-wide screen the game's 17 px are about 83 real pixels, 4 px about 20 and 2 px about 10. Objects of 1 px or
    // less are dropped before this test by its own check (0x5d6646), so 2 is the smallest limit that changes anything.
    static const struct { uint32_t min_pixels; float ratio; const char* name; } levels[] = {
        {17, 4.0f, "original"}, {8, 2.0f, "high (detailed models twice as far, objects down to 8 px)"},
        {4, 0.01f, "max (detailed models whenever loaded, objects down to 4 px)"},
        {2, 0.01f, "ultra (detailed models whenever loaded, objects down to 2 px: twice as far as max)"},
        {2, 0.01f, "extreme (ultra, without the map's precomputed visibility, every loaded section drawn, the streamer 2 s ahead)"}};
    const int level = settings.world < 0 ? 0 : settings.world > 4 ? 4 : settings.world;
    // extreme: the instances the map's visibility bits would hide go on to the frustum and size tests (tools/mods/detail.py).
    set_var("world_ignore_visibility_bits", level == 4 ? 1u : 0u);
    set_var("world_min_pixels", levels[level].min_pixels);
    f32_at(address_of("lod_a_ratio")) = levels[level].ratio;
    // Cars and tyres: the engine's overrides, -1 = automatic, 0 = LOD A.
    i32_at(address_of("force_car_lod")) = settings.cars ? 0 : -1;
    i32_at(address_of("force_tire_lod")) = settings.cars ? 0 : -1;
    std::string report = std::string("detail: scenery ") + levels[level].name + ", cars " + (settings.cars ? "always detailed" : "original");
    const float lookahead = level == 4 && settings.streamer_lookahead <= 0.0f ? 2.0f : settings.streamer_lookahead;
    if (lookahead > 0.0f) {
        if (!streamer_layout_matches()) {
            report += ", streamer look-ahead not installed (the streamer code is not the one it was written for)";
        } else {
            static bool registered = false;
            g_lookahead = std::fmin(lookahead, 10.0f);
            if (!registered) { events().process.push_back(lookahead_frame); registered = true; }
            char text[96];
            std::snprintf(text, sizeof text, ", streamer look-ahead %.1f s", double(g_lookahead));
            report += text;
        }
    }
    if (settings.full_map) {
        report += "; " + install_full_map();   // its rule tables decide which loaded sections are drawn (it takes the hook visible_sections)
    } else if (settings.draw_loaded_sections || level == 4) {
        install_hook("visible_sections", visible_sections);
        report += ", every loaded section drawn";
    }
    if (const char* off = std::getenv("NFSU2_NO_FRUSTUM"); off && *off && *off != '0') {
        install_hook("frustum_section", frustum_off);
        install_hook("frustum_instance", frustum_off);
        report += ", view frustum test off (NFSU2_NO_FRUSTUM)";
    }
    if (const char* trace = std::getenv("NFSU2_STREAM_TRACE"); trace && *trace && *trace != '0') {
        static bool traced = false;
        if (!traced) {
            events().process.push_back(stream_trace_frame);
            install_hook("instance_slot_a", instance_slot);
            install_hook("instance_slot_b", instance_slot);
            install_hook("funnel_entry", funnel_entry);
            install_hook("funnel_visible", funnel_visible);
            install_hook("funnel_in_view", funnel_in_view);
            install_hook("funnel_big_enough", funnel_big_enough);
            install_hook("funnel_lod_a", funnel_lod_a);
            install_hook("funnel_model", funnel_model);
            traced = true;
        }
        report += ", streamer trace on (NFSU2_STREAM_TRACE)";
    }
    return report;
}
}
