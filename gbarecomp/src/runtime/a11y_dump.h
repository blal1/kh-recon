// a11y_dump.h — low-overhead diagnostics for the Phase-2 text reader.
//
// GBARECOMP_A11Y_DUMP=<path> records the *visible* text-background tile grids
// every ~30 guest frames. Each cell contains tile-index/pixel-signature, which
// is enough to build GBARECOMP_A11Y_GLYPHS maps without relying on unstable tile
// indices. This helper intentionally remains header-only and opt-in.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "a11y_text_reader.h"

namespace gbarecomp {

struct A11yDumpState {
    FILE* out = nullptr;
    bool on = false;
    uint64_t last_frame = 0;
};

inline A11yDumpState& a11y_dump_state() {
    static A11yDumpState s;
    return s;
}

inline void a11y_dump_stop() {
    A11yDumpState& s = a11y_dump_state();
    if (s.out) {
        std::fprintf(s.out, "a11y_dump end\n");
        std::fclose(s.out);
    }
    s = {};
}

inline void a11y_dump_start() {
    a11y_dump_stop();
    A11yDumpState& s = a11y_dump_state();
    const char* path = std::getenv("GBARECOMP_A11Y_DUMP");
    if (!path || !*path) return;
    s.out = std::fopen(path, "wb");
    s.on = s.out != nullptr;
    if (s.on) {
        std::fprintf(s.out,
            "a11y_dump begin\n"
            "# cell format: tile_index/pixel_hash_low32; dots are blank tiles\n");
    }
}

inline uint16_t a11y_dump_rd16(const uint8_t* p, uint32_t off) {
    return static_cast<uint16_t>(p[off]) |
           (static_cast<uint16_t>(p[off + 1]) << 8);
}

inline bool a11y_dump_text_bg(int mode, int bg) {
    return mode == 0 || (mode == 1 && (bg == 0 || bg == 1));
}

inline void a11y_dump_map_dims(int size, int* width, int* height) {
    *width = (size == 1 || size == 3) ? 64 : 32;
    *height = (size == 2 || size == 3) ? 64 : 32;
}

inline uint32_t a11y_dump_entry_off(uint32_t map_base, int map_width,
                                     int tx, int ty) {
    const int block_x = tx / 32;
    const int block_y = ty / 32;
    const int blocks_per_row = map_width / 32;
    const int block = block_y * blocks_per_row + block_x;
    return map_base + static_cast<uint32_t>(block * 0x800 +
        ((ty & 31) * 32 + (tx & 31)) * 2);
}

inline bool a11y_dump_blank_tile(const uint8_t* vram, uint32_t char_base,
                                  uint16_t entry, bool eight_bpp) {
    constexpr uint32_t kVramSize = 96u * 1024u;
    const uint32_t bytes = eight_bpp ? 64u : 32u;
    const uint32_t off = char_base + (entry & 0x03FFu) * bytes;
    if (off + bytes > kVramSize) return true;
    for (uint32_t i = 0; i < bytes; ++i) {
        if (vram[off + i] != 0) return false;
    }
    return true;
}

// Called once per completed guest frame. `io` is the 0x04000000 page and
// `vram` is the 96 KiB GBA VRAM region.
inline void a11y_dump_frame(const uint8_t* io, const uint8_t* vram,
                            uint64_t frame_number) {
    A11yDumpState& s = a11y_dump_state();
    if (!s.on || !io || !vram) return;
    if (s.last_frame != 0 && frame_number < s.last_frame + 30) return;
    s.last_frame = frame_number;

    const uint16_t disp = a11y_dump_rd16(io, 0x000);
    const int mode = disp & 0x07;
    std::fprintf(s.out, "\n--- frame=%llu DISPCNT=0x%04X mode=%d\n",
                 static_cast<unsigned long long>(frame_number), disp, mode);

    for (int bg = 0; bg < 4; ++bg) {
        // BG enable lives in DISPCNT bits 8..11. The previous diagnostic
        // mistakenly tested BGCNT bit 7 (8-bpp palette mode), silently omitting
        // all 4-bpp text layers.
        if (!a11y_dump_text_bg(mode, bg) ||
            (disp & (1u << (8 + bg))) == 0)
            continue;

        const uint16_t cnt =
            a11y_dump_rd16(io, 0x008u + static_cast<uint32_t>(bg * 2));
        const bool eight_bpp = (cnt & 0x0080u) != 0;
        const uint32_t char_base =
            static_cast<uint32_t>((cnt >> 2) & 0x03) * 0x4000u;
        const uint32_t map_base =
            static_cast<uint32_t>((cnt >> 8) & 0x1F) * 0x800u;
        int map_width = 32;
        int map_height = 32;
        a11y_dump_map_dims((cnt >> 14) & 0x03, &map_width, &map_height);
        const int first_x =
            (a11y_dump_rd16(io, 0x010u + static_cast<uint32_t>(bg * 4)) &
             0x01FFu) / 8;
        const int first_y =
            (a11y_dump_rd16(io, 0x012u + static_cast<uint32_t>(bg * 4)) &
             0x01FFu) / 8;

        std::fprintf(s.out,
                     "BG%d BGCNT=0x%04X bpp=%d char=0x%04X map=0x%04X "
                     "size=%dx%d scroll_tile=%d,%d\n",
                     bg, cnt, eight_bpp ? 8 : 4, char_base, map_base,
                     map_width, map_height, first_x, first_y);

        for (int sy = 0; sy < 21; ++sy) {
            for (int sx = 0; sx < 31; ++sx) {
                const int tx = (first_x + sx) % map_width;
                const int ty = (first_y + sy) % map_height;
                const uint32_t off =
                    a11y_dump_entry_off(map_base, map_width, tx, ty);
                const uint16_t entry = a11y_dump_rd16(vram, off);
                if (a11y_dump_blank_tile(vram, char_base, entry, eight_bpp)) {
                    std::fprintf(s.out, " .... /........");
                } else {
                    const uint64_t hash = a11y_tile_signature(
                        vram, char_base, entry, eight_bpp);
                    std::fprintf(s.out, " %04X/%08llX", entry & 0x03FFu,
                                 static_cast<unsigned long long>(
                                     hash & 0xFFFFFFFFu));
                }
            }
            std::fputc('\n', s.out);
        }
    }
    std::fflush(s.out);
}

}  // namespace gbarecomp
