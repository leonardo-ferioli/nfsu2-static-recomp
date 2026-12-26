#include "main_menu_bar.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace nfsu2::touchhud {

namespace {
std::optional<float> read_float(const GuestReader& read, uint32_t address) {
    const auto bits = read.u32(address);
    if (!bits) return std::nullopt;
    float f;
    std::memcpy(&f, &*bits, 4);
    return f;
}

std::string read_name(const GuestReader& read, uint32_t address) {
    std::string out;
    for (uint32_t i = 0; i < 64; ++i) {
        const auto c = read.u8(address + i);
        if (!c || *c == 0) break;
        if (*c < 0x20 || *c > 0x7e) return {};
        out.push_back(char(*c));
    }
    return out;
}

// The pointer in the units of the FE rectangles (the game's hit test 0x52d020).
std::optional<std::pair<float, float>> pointer(const GuestReader& read) {
    const auto x = read.u32(kMouseX), y = read.u32(kMouseY);
    const auto mx = read_float(read, kInterfaceMiddleX), my = read_float(read, kInterfaceMiddleY);
    if (!x || !y || !mx || !my) return std::nullopt;
    return std::make_pair(float(int32_t(*x)) - *mx, float(int32_t(*y)) - *my);
}

bool inside(const Rect& r, float x, float y) { return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1; }
}  // namespace

std::optional<Rect> fe_object_rect(const GuestReader& read, uint32_t object, int depth) {
    if (object == 0 || depth > 4) return std::nullopt;
    const auto type = read.u32(object + kObjectType);
    const auto data = read.u32(object + kObjectData);
    if (!type || !data || *data == 0) return std::nullopt;
    if (*type == 1 || *type == 7 || *type == 9) {
        const auto x = read_float(read, *data + kDataX), y = read_float(read, *data + kDataY);
        const auto w = read_float(read, *data + kDataW), h = read_float(read, *data + kDataH);
        if (!x || !y || !w || !h) return std::nullopt;
        return Rect{*x - *w * 0.5f, *y - *h * 0.5f, *x + *w * 0.5f, *y + *h * 0.5f};
    }
    if (*type == 5) {   // a group: its children's union, moved by the group's position
        std::optional<Rect> all;
        auto child = read.u32(object + kObjectChildren);
        for (int count = 0; child && *child != 0 && count < 64; ++count) {
            if (const auto r = fe_object_rect(read, *child, depth + 1)) {
                if (!all) all = *r;
                else all = Rect{std::min(all->x0, r->x0), std::min(all->y0, r->y0), std::max(all->x1, r->x1), std::max(all->y1, r->y1)};
            }
            child = read.u32(*child + kObjectNext);
        }
        const auto x = read_float(read, *data + kDataX), y = read_float(read, *data + kDataY);
        if (!all || !x || !y) return std::nullopt;
        return Rect{all->x0 + *x, all->y0 + *y, all->x1 + *x, all->y1 + *y};
    }
    return std::nullopt;
}

std::vector<IconBar> icon_bars(const GuestReader& read) {
    std::vector<IconBar> out;
    const auto head = read.u32(kFEngPackageManager + 4);
    if (!head || *head == 0) return out;
    auto link = read.u32(*head);
    for (int count = 0; link && *link != 0 && *link != *head && count < kFEngMaxPackages; ++count) {
        const uint32_t node = *link - 4;
        link = read.u32(*link);
        const auto screen = read.u32(node + kFEngNodeScreenOffset);
        if (!screen || *screen == 0) continue;
        const auto list = read.u32(*screen + kScreenList);
        if (!list || *list != kOptionListVtable) continue;
        IconBar bar;
        bar.screen = *screen;
        bar.vtable = read.u32(*screen).value_or(0);
        if (const auto name = read.u32(*screen + kScreenName); name && *name) bar.name = read_name(read, *name);
        bar.wraps = read.u8(*screen + kScreenWraps).value_or(0) != 0;
        bar.vertical = read.u8(*screen + kScreenVertical).value_or(1) != 0;
        bar.input_on = read.u8(*screen + kScreenInputOn).value_or(0) != 0;
        bar.counter = read.u32(*screen + kScreenCounter).value_or(0);
        bar.selected_item = read.u32(*screen + kScreenSelected).value_or(0);
        bar.selected_index = read.u32(*screen + kScreenIndex).value_or(0);
        const uint32_t end = *screen + kScreenListHead;
        auto n = read.u32(end);
        bool ended = false;
        for (int i = 0; n && i < kMaxItems; ++i) {
            if (*n == end) { ended = true; break; }
            if (*n == 0) break;
            BarIcon icon;
            icon.item = *n - 4;
            icon.id = read.u32(icon.item + kItemId).value_or(0);
            icon.object = read.u32(icon.item + kItemObject).value_or(0);
            icon.type = icon.object ? read.u32(icon.object + kObjectType).value_or(0) : 0;
            icon.disabled = read.u8(icon.item + kItemDisabled).value_or(1) != 0;
            icon.rect = fe_object_rect(read, icon.object);
            if (icon.item == bar.selected_item) bar.selected = int(bar.icons.size());
            bar.icons.push_back(icon);
            n = read.u32(*n);                // [node] = the next node, [node + 4] = the previous one (0x51f820, 0x543ce5)
        }
        if (!ended) bar.icons.clear();   // a broken list: not used
        out.push_back(std::move(bar));
    }
    return out;
}

BarStep icon_bar_step(const GuestReader& read, const DrawnRect& drawn) {
    const auto p = pointer(read);
    if (!p) return {};
    const std::vector<IconBar> bars = icon_bars(read);
    for (auto bar = bars.rbegin(); bar != bars.rend(); ++bar) {
        if (bar->icons.size() < 2 || bar->selected < 0) continue;
        int hit = -1;
        for (size_t i = 0; i < bar->icons.size() && hit < 0; ++i)
            if (const auto& r = bar->icons[i].rect; r && inside(drawn ? drawn(*r) : *r, p->first, p->second)) hit = int(i);
        if (hit < 0) continue;
        if (!bar->input_on || hit == bar->selected || bar->icons[size_t(hit)].disabled) return {};
        // The game's cursor moves one item at a time and skips the disabled ones: count the enabled items passed on the way.
        int steps = 0;
        const int dir = hit > bar->selected ? 1 : -1;
        for (int i = bar->selected + dir; i != hit + dir; i += dir)
            if (!bar->icons[size_t(i)].disabled) ++steps;
        return {dir * steps, bar->vertical};
    }
    return {};
}

std::string describe_icon_bars(const GuestReader& read) {
    char buf[200];
    std::string out = "icon bars:";
    const std::vector<IconBar> bars = icon_bars(read);
    if (bars.empty()) out += " none";
    for (const IconBar& b : bars) {
        std::snprintf(buf, sizeof buf, " | %s screen %08x vtable %08x vertical %d wraps %d input %d counter %u selected %08x (#%d, index %u), items:",
                      b.name.empty() ? "?" : b.name.c_str(), b.screen, b.vtable, b.vertical, b.wraps, b.input_on, b.counter, b.selected_item,
                      b.selected, b.selected_index);
        out += buf;
        for (const BarIcon& i : b.icons) {
            if (i.rect)
                std::snprintf(buf, sizeof buf, " [id %08x type %u%s %.0f,%.0f..%.0f,%.0f]", i.id, i.type, i.disabled ? " off" : "", i.rect->x0, i.rect->y0,
                              i.rect->x1, i.rect->y1);
            else
                std::snprintf(buf, sizeof buf, " [id %08x type %u%s no rect]", i.id, i.type, i.disabled ? " off" : "");
            out += buf;
        }
    }
    if (const auto p = pointer(read)) {
        std::snprintf(buf, sizeof buf, "; pointer from the middle %.0f,%.0f", p->first, p->second);
        out += buf;
    }
    return out;
}

}  // namespace nfsu2::touchhud
