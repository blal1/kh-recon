// a11y_obj_text_reader.h — deterministic GBA OBJ-font observer.
//
// Some GBA games render dialogue as one OAM sprite per glyph instead of using
// a text background.  This reader reconstructs those visible glyphs from exact
// game-owned rules.  It is read-only: no guest memory or input is modified.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace gbarecomp {

struct A11yObjGlyph {
    std::uint64_t signature = 0;
    const char* text = nullptr;
};

// One exact OBJ-font layout.  The normal-play path only considers sprites that
// match all geometry/palette/priority fields and lie inside the declared screen
// rectangle.  Unknown glyphs make the candidate fail closed rather than speak
// a misleading partial line.
struct A11yObjTextRule {
    int min_x = 0;
    int max_x = 239;
    int min_y = 0;
    int max_y = 159;
    std::uint8_t obj_width = 16;
    std::uint8_t obj_height = 16;
    std::uint8_t palette_bank = 0;
    std::uint8_t priority = 0;
    std::uint8_t space_gap_pixels = 2;
    std::uint8_t line_tolerance_pixels = 3;
    std::uint16_t min_glyphs = 2;

    // Optional "text complete / advance" marker.  Automatic speech waits for
    // this exact sprite, preventing letter-by-letter announcements while the
    // game is still typing a line.  Explicit screen review can read a partial
    // line without it.
    std::uint64_t completion_marker_signature = 0;
    std::uint8_t marker_width = 0;
    std::uint8_t marker_height = 0;
    std::uint8_t marker_palette_bank = 0;
    std::uint8_t marker_priority = 0;

    const A11yObjGlyph* glyphs = nullptr;
    std::size_t glyph_count = 0;

    // Zero preserves the historical exact palette_bank comparison.  A
    // non-zero mask permits a verified font to mix several OBJ palette banks
    // in one logical line (KH tutorial panels use one bank for the control
    // name and another for the action text).
    std::uint16_t palette_bank_mask = 0;

    // Optional semantic context added only after the entire candidate has
    // decoded successfully.  It is never included in unknown-glyph traces.
    const char* spoken_prefix = nullptr;

    // Optional display-shape gate.  When non-zero, at least one glyph inside
    // this rule must have this exact display signature.  This lets a broad
    // shared font rectangle distinguish one reviewed panel family from other
    // text that happens to use the same palettes and geometry.
    std::uint64_t required_glyph_signature = 0;

    // Optional per-rule automatic-speech debounce.  Zero preserves the global
    // GBARECOMP_A11Y_OBJ_STABLE_FRAMES value.  A larger value is useful for
    // typewriter panels that have no explicit completion-arrow sprite: Shift+T
    // still reads the current candidate immediately, while automatic speech
    // waits until the visible text has stopped changing for this many frames.
    std::uint16_t settle_frames = 0;
};

// FNV-1a signature of one non-affine OAM object's display-oriented pixel
// indices.  Width/height/depth are included, and H/V flips are resolved, so the
// same visible glyph hashes identically even when its tile slot changes.
// Returns zero for a disabled, affine, window/prohibited, invalid, or
// out-of-range object.
std::uint64_t a11y_obj_signature(const std::uint8_t* io,
                                  const std::uint8_t* vram,
                                  const std::uint8_t* oam,
                                  int object_index,
                                  int* visible_left = nullptr,
                                  int* visible_right = nullptr);

class A11yObjTextReader {
public:
    A11yObjTextReader();
    ~A11yObjTextReader();

    A11yObjTextReader(const A11yObjTextReader&) = delete;
    A11yObjTextReader& operator=(const A11yObjTextReader&) = delete;

    void set_default_rules(const A11yObjTextRule* rules, std::size_t count);
    void reload_from_environment();
    void reset();

    std::string observe(const std::uint8_t* io, const std::uint8_t* vram,
                        const std::uint8_t* oam, std::uint64_t frame_number);
    std::string read_current(const std::uint8_t* io, const std::uint8_t* vram,
                             const std::uint8_t* oam) const;

    bool installed() const { return !rules_.empty(); }
    std::size_t rule_count() const { return rules_.size(); }
    std::size_t glyph_count() const;

private:
    struct Candidate {
        std::string text;
        // Diagnostic rendering of the same candidate. Unknown glyphs are
        // represented by their stable pixel signature, while normal speech
        // still fails closed and leaves text empty.
        std::string debug_text;
        int glyphs = 0;
        int unknown_glyphs = 0;
        int rule_index = -1;
        bool complete = false;
    };

    Candidate decode_rule(const A11yObjTextRule& rule, int rule_index,
                          const std::uint8_t* io, const std::uint8_t* vram,
                          const std::uint8_t* oam,
                          bool require_complete) const;
    Candidate decode_best(const std::uint8_t* io, const std::uint8_t* vram,
                          const std::uint8_t* oam,
                          bool require_complete) const;
    void open_trace(const char* path);
    void open_unknown_trace(const char* path);
    void load_external_glyph_map(const char* path);
    void trace_frame(const std::uint8_t* io, const std::uint8_t* vram,
                     const std::uint8_t* oam, std::uint64_t frame_number,
                     const Candidate& candidate);
    void trace_unknown(std::uint64_t frame_number,
                       const Candidate& candidate);

    std::vector<A11yObjTextRule> rules_;
    std::string pending_text_;
    std::string last_emitted_text_;
    int pending_frames_ = 0;
    int blank_frames_ = 0;
    int stable_frames_ = 2;
    std::FILE* trace_ = nullptr;
    std::FILE* unknown_trace_ = nullptr;
    std::uint64_t last_trace_frame_ = 0;
    std::string last_unknown_debug_text_;
    std::unordered_map<std::uint64_t, std::string> external_glyphs_;
};

}  // namespace gbarecomp
