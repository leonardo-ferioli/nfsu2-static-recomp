#include "hud_lab_image.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>

namespace nfsu2::hudlab {

uint32_t crc32_ieee(const uint8_t* data, size_t size, uint32_t crc) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    uint32_t c = ~crc;
    for (size_t i = 0; i < size; ++i) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

uint32_t adler32(const uint8_t* data, size_t size) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

PixelBox to_pixels(const Box& b, float virtual_width, float virtual_height, int frame_w, int frame_h) {
    const float sx = virtual_width > 0 ? float(frame_w) / virtual_width : 1.0f, sy = virtual_height > 0 ? float(frame_h) / virtual_height : 1.0f;
    return {int(std::lround(b.min_x * sx)), int(std::lround(b.min_y * sy)), int(std::lround(b.max_x * sx)), int(std::lround(b.max_y * sy))};
}

namespace {
// 3x5 glyphs for 0-9 and a-f, one row per 3 bits (MSB = left pixel).
constexpr uint8_t kGlyph[16][5] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1}, {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1},
    {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7}, {2, 5, 7, 5, 5}, {6, 5, 6, 5, 6}, {3, 4, 4, 4, 3}, {6, 5, 5, 5, 6}, {7, 4, 6, 4, 7}, {7, 4, 6, 4, 4}};

void put(Frame& f, int x, int y, uint32_t bgra) {
    if (x < 0 || y < 0 || x >= f.width || y >= f.height) return;
    uint8_t* p = &f.bgra[(size_t(y) * size_t(f.width) + size_t(x)) * 4];
    p[0] = uint8_t(bgra);
    p[1] = uint8_t(bgra >> 8);
    p[2] = uint8_t(bgra >> 16);
    p[3] = 255;
}

void fill_rect(Frame& f, int x0, int y0, int x1, int y1, uint32_t bgra) {
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) put(f, x, y, bgra);
}

void outline(Frame& f, int x0, int y0, int x1, int y1, int t, uint32_t bgra) {
    fill_rect(f, x0, y0, x1 + 1, y0 + t, bgra);
    fill_rect(f, x0, y1 - t + 1, x1 + 1, y1 + 1, bgra);
    fill_rect(f, x0, y0, x0 + t, y1 + 1, bgra);
    fill_rect(f, x1 - t + 1, y0, x1 + 1, y1 + 1, bgra);
}

constexpr uint32_t kColors[] = {0xFF0040FFu, 0xFF00C8FFu, 0xFF30E030u, 0xFFFF8000u, 0xFFFF40FFu, 0xFFFFFF00u, 0xFF4040FFu, 0xFF00FFC0u};
}  // namespace

void draw_text(Frame& f, int x, int y, const std::string& text, int scale, uint32_t fg, uint32_t bg) {
    const int w = int(text.size()) * 4 * scale + scale, h = 5 * scale + 2 * scale;
    fill_rect(f, x, y, x + w, y + h, bg);
    int cx = x + scale;
    for (char ch : text) {
        int g = -1;
        if (ch >= '0' && ch <= '9') g = ch - '0';
        else if (ch >= 'a' && ch <= 'f') g = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') g = ch - 'A' + 10;
        if (g >= 0) {
            for (int row = 0; row < 5; ++row)
                for (int col = 0; col < 3; ++col)
                    if (kGlyph[g][row] & (4 >> col)) fill_rect(f, cx + col * scale, y + scale + row * scale, cx + (col + 1) * scale, y + scale + (row + 1) * scale, fg);
        }
        cx += 4 * scale;
    }
}

PixelBox fit_area(float vw, float vh, int fw, int fh) {
    if (!(vw > 0) || !(vh > 0) || fw <= 0 || fh <= 0) return {0, 0, fw, fh};
    const float scale = std::min(float(fw) / vw, float(fh) / vh);
    const int w = int(std::lround(vw * scale)), h = int(std::lround(vh * scale));
    const int x = (fw - w) / 2, y = (fh - h) / 2;
    return {x, y, x + w, y + h};
}

int outline_groups(Frame& frame, const std::vector<GroupSeen>& groups, const std::vector<uint16_t>& only, float virtual_width, float virtual_height, PixelBox area) {
    if (area.x1 <= area.x0 || area.y1 <= area.y0) area = {0, 0, frame.width, frame.height};
    int drawn = 0;
    const int scale = std::max(2, frame.height / 240);
    int index = 0;
    for (const GroupSeen& g : groups) {
        if (!only.empty() && std::find(only.begin(), only.end(), g.key) == only.end()) continue;
        const uint32_t color = kColors[size_t(index++) % (sizeof kColors / sizeof kColors[0])];
        PixelBox p = to_pixels(g.shown, virtual_width, virtual_height, area.x1 - area.x0, area.y1 - area.y0);
        p.x0 += area.x0; p.x1 += area.x0; p.y0 += area.y0; p.y1 += area.y0;
        if (p.x1 < p.x0) std::swap(p.x0, p.x1);
        if (p.y1 < p.y0) std::swap(p.y0, p.y1);
        if (p.x1 - p.x0 < 4) p.x1 = p.x0 + 4;
        if (p.y1 - p.y0 < 4) p.y1 = p.y0 + 4;
        outline(frame, p.x0, p.y0, p.x1, p.y1, std::max(1, scale / 2), color);
        const int label_h = 7 * scale;
        const int ly = p.y0 - label_h >= 0 ? p.y0 - label_h : p.y0;
        draw_text(frame, p.x0, ly, key_text(g.key), scale, 0xFF000000u, color);
        ++drawn;
    }
    return drawn;
}

namespace {
void be32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t(x >> 24));
    v.push_back(uint8_t(x >> 16));
    v.push_back(uint8_t(x >> 8));
    v.push_back(uint8_t(x));
}
void chunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& data) {
    be32(out, uint32_t(data.size()));
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    out.insert(out.end(), body.begin(), body.end());
    be32(out, crc32_ieee(body.data(), body.size()));
}
}  // namespace

bool write_png(const std::string& path, const Frame& frame, std::string& error, bool alpha) {
    if (frame.width <= 0 || frame.height <= 0 || frame.bgra.size() < size_t(frame.width) * size_t(frame.height) * 4) {
        error = "empty frame";
        return false;
    }
    // Raw image data: a filter byte (0) and RGB for every row.
    std::vector<uint8_t> raw;
    const size_t channels = alpha ? 4 : 3;
    raw.reserve(size_t(frame.height) * (1 + size_t(frame.width) * channels));
    for (int y = 0; y < frame.height; ++y) {
        raw.push_back(0);
        const uint8_t* row = &frame.bgra[size_t(y) * size_t(frame.width) * 4];
        for (int x = 0; x < frame.width; ++x) {
            raw.push_back(row[x * 4 + 2]);
            raw.push_back(row[x * 4 + 1]);
            raw.push_back(row[x * 4 + 0]);
            if (alpha) raw.push_back(row[x * 4 + 3]);
        }
    }
    // zlib stream of stored (uncompressed) deflate blocks.
    std::vector<uint8_t> z = {0x78, 0x01};
    for (size_t pos = 0; pos < raw.size() || pos == 0;) {
        const size_t n = std::min<size_t>(65535, raw.size() - pos);
        const bool last = pos + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(uint8_t(n & 0xFF));
        z.push_back(uint8_t(n >> 8));
        z.push_back(uint8_t(~n & 0xFF));
        z.push_back(uint8_t((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + std::ptrdiff_t(pos), raw.begin() + std::ptrdiff_t(pos + n));
        pos += n;
        if (last) break;
    }
    const uint32_t ad = adler32(raw.data(), raw.size());
    be32(z, ad);

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    be32(ihdr, uint32_t(frame.width));
    be32(ihdr, uint32_t(frame.height));
    ihdr.insert(ihdr.end(), {8, uint8_t(alpha ? 6 : 2), 0, 0, 0});  // 8 bit, truecolour (with alpha), deflate, no filter method, no interlace
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", z);
    chunk(png, "IEND", {});
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        error = "cannot create " + path;
        return false;
    }
    out.write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
    out.close();
    if (!out) {
        error = "write failed";
        return false;
    }
    return true;
}

}  // namespace nfsu2::hudlab
