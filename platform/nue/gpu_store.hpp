// Reads the GPU texture store (gpu_store_format.hpp) in place: the bytes are a mapping that the caller keeps alive for as long as the pointers it hands out are used.
// Thread: [any] after open (read only).
#pragma once
#include "platform/nue/gpu_store_format.hpp"
#include <algorithm>
#include <string>

namespace nfsu2::platform::gpu_store {

struct Found {
    const void* data = nullptr;     // ASTC 4x4 blocks of the level, 16 byte aligned if the mapping is
    uint32_t size = 0;              // bytes
    uint32_t format = kBlockFormatAstc4x4Unorm;
    bool paletted = false;          // made with the palette whose crc32 the record holds
};

class View {
public:
    // Validates the header, the index (crc32) and that every record lies inside the file. The data is not read.
    bool open(const void* data, size_t size, std::string* why = nullptr) {
        auto fail = [&](const char* m) { if (why) *why = m; base_ = nullptr; count_ = 0; return false; };
        if (size < sizeof(Header)) return fail("the GPU texture store is too short");
        Header h;
        std::memcpy(&h, data, sizeof h);
        if (std::memcmp(h.magic, "NUEGPUS1", 8) != 0) return fail("not a GPU texture store");
        if (h.version != kVersion) return fail("a GPU texture store of another version");
        if (h.header_crc32 != crc32_soft(&h, sizeof h - 4)) return fail("the GPU texture store header is damaged");
        if (h.total_size != size) return fail("the GPU texture store has another size than it says (cut short?)");
        if (h.block_format != kBlockFormatAstc4x4Unorm) return fail("the GPU texture store holds another block format");
        const uint64_t index_bytes = uint64_t(h.record_count) * sizeof(Record);
        if (h.index_offset < sizeof(Header) || h.index_offset + index_bytes > size || h.data_offset > size) return fail("the GPU texture store index lies outside the file");
        const uint8_t* b = static_cast<const uint8_t*>(data);
        if (crc32_soft(b + h.index_offset, size_t(index_bytes)) != h.index_crc32) return fail("the GPU texture store index is damaged");
        const Record* r = reinterpret_cast<const Record*>(b + h.index_offset);
        if (reinterpret_cast<uintptr_t>(r) % alignof(Record) != 0) return fail("the GPU texture store index is not aligned");
        for (uint32_t i = 0; i < h.record_count; ++i)
            if (r[i].data_offset < h.data_offset || r[i].data_offset + r[i].gpu_size > size) return fail("a GPU texture store record points outside the file");
        base_ = b; records_ = r; count_ = h.record_count;
        return true;
    }
    uint32_t count() const { return count_; }
    const Record* records() const { return records_; }
    const uint8_t* base() const { return base_; }

    // `crc` is the CRC-32 of the level's `size` bytes (the caller usually has it already; 0 with `bytes` computes it). `bytes` lets the second hash confirm a CRC hit (null: trust crc,
    // size and format). `palette_crc` is 0 for the formats without a palette.
    bool find(uint32_t d3d_format, uint32_t width, uint32_t height, uint32_t size, uint32_t crc, const void* bytes, uint32_t palette_crc, Found& out) const {
        if (!count_) return false;
        if (!crc && bytes) crc = crc32(bytes, size);
        const Record* first = std::lower_bound(records_, records_ + count_, crc, [](const Record& r, uint32_t c) { return r.crc32 < c; });
        bool have_check = false;
        uint32_t check = 0;
        for (const Record* r = first; r != records_ + count_ && r->crc32 == crc; ++r) {
            if (r->d3d_format != d3d_format || r->width != width || r->height != height || r->src_size != size) continue;
            if ((r->flags & kFlagPaletted) && r->palette_crc != palette_crc) continue;
            if (bytes) { if (!have_check) { check = level_check(bytes, size); have_check = true; } if (r->check != check) continue; }
            out.data = base_ + r->data_offset; out.size = r->gpu_size; out.format = kBlockFormatAstc4x4Unorm; out.paletted = (r->flags & kFlagPaletted) != 0;
            return true;
        }
        return false;
    }

private:
    const uint8_t* base_ = nullptr;
    const Record* records_ = nullptr;
    uint32_t count_ = 0;
};

}  // namespace nfsu2::platform::gpu_store
