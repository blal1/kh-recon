// a11y_text_reader.h — deterministic GBA text-tile observer for screen readers.
//
// The reader is deliberately split from Prism.  It turns visible text-mode BG
// tiles into a stable UTF-8 string; runtime.cpp decides when/how to speak it.
// Glyphs are identified by a hash of their 8x8 pixel shape, so games that copy
// the same font into different tile indices still decode consistently.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>

namespace gbarecomp {

// FNV-1a signature of one display-oriented 8x8 tile.  hflip/vflip are the
// screen-entry flags, not preprocessing options: the returned shape always
// matches what the player sees.
uint64_t a11y_tile_signature(const uint8_t* vram, uint32_t char_base,
                             uint16_t screen_entry, bool eight_bpp);

class A11yTextReader {
public:
    A11yTextReader();
    ~A11yTextReader();

    A11yTextReader(const A11yTextReader&) = delete;
    A11yTextReader& operator=(const A11yTextReader&) = delete;

    // Re-read GBARECOMP_A11Y_* settings. Safe to call when accessibility is
    // toggled on, so a mapping can be edited without rebuilding the game.
    void reload_from_environment();

    // Clear debounce and repetition state without discarding the glyph map.
    void reset();

    // Observe one completed guest frame. Returns a newly stable, changed UTF-8
    // string, or an empty string when nothing should be announced.
    std::string observe(const uint8_t* io, const uint8_t* vram,
                        uint64_t frame_number);

    // Immediate, non-mutating review of the currently visible decoded text.
    // Used by the explicit screen-review hotkey; it bypasses stable-frame and
    // repeat suppression but still enforces the configured glyph threshold.
    std::string read_current(const uint8_t* io, const uint8_t* vram) const;

    bool has_glyph_map() const { return !glyphs_.empty(); }
    std::size_t glyph_count() const { return glyphs_.size(); }
    const std::string& mapping_path() const { return mapping_path_; }

private:
    struct Candidate {
        std::string text;
        int bg = -1;
        int known_tiles = 0;
        int nonblank_tiles = 0;
    };

    Candidate decode_best_background(const uint8_t* io,
                                     const uint8_t* vram) const;
    Candidate decode_background(const uint8_t* io, const uint8_t* vram,
                                int bg) const;
    bool load_mapping(const char* path);
    void open_trace(const char* path);
    void trace_frame(const uint8_t* io, const uint8_t* vram,
                     uint64_t frame_number, const Candidate& candidate);

    std::unordered_map<uint64_t, std::string> glyphs_;
    std::string mapping_path_;
    std::string pending_text_;
    std::string last_emitted_text_;
    int pending_frames_ = 0;
    int blank_frames_ = 0;
    int stable_frames_ = 3;
    int min_known_tiles_ = 2;
    int forced_bg_ = -1;
    std::FILE* trace_ = nullptr;
    uint64_t last_trace_frame_ = 0;
};

}  // namespace gbarecomp
