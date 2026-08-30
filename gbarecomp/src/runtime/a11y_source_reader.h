// a11y_source_reader.h — observes source text pointers passed by recompiled code.
//
// Many GBA games keep menu/dialogue strings in ROM and pass a pointer to a
// renderer.  The recompiler's function-entry hook exposes R0..R3 before each
// translated function executes, allowing accessibility to recover that source
// text before it becomes game-specific tiles.  This complements (rather than
// replaces) A11yTextReader's VRAM tile decoder.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "a11y_source_rules.h"

namespace gbarecomp {

extern "C" void a11y_source_fn_entry_hook(uint32_t pc);

class A11ySourceTextReader {
public:
    A11ySourceTextReader();
    ~A11ySourceTextReader();

    A11ySourceTextReader(const A11ySourceTextReader&) = delete;
    A11ySourceTextReader& operator=(const A11ySourceTextReader&) = delete;

    // Installs a chaining function-entry hook. Existing observability hooks are
    // preserved and invoked first. Safe to call more than once.
    void install();
    void uninstall();

    void reload_from_environment();
    void set_default_pcs(const uint32_t* pcs, std::size_t count);
    void set_default_rules(const A11ySourceRule* rules, std::size_t count);
    void set_default_focus_rules(const A11yFocusRule* rules,
                                 std::size_t count);
    void set_default_presence_rules(const A11yPresenceRule* rules,
                                    std::size_t count);
    void reset();
    void set_enabled(bool enabled) { enabled_ = enabled; }

    // Returns newly observed source strings for the completed frame. Empty
    // means that the tile decoder should remain the fallback.
    std::string observe(uint64_t frame_number);

    // Returns semantic focus announcements observed during the completed
    // frame, for example "File 2 selected.". Focus events are independent of
    // source-text repeat suppression: moving back to a previously selected
    // item must still be announced immediately.
    std::string observe_focus(uint64_t frame_number);

    bool installed() const { return installed_; }
    bool tracing() const { return trace_ != nullptr; }

private:
    struct Hit {
        uint64_t frame = 0;
        uint32_t pc = 0;
        uint32_t address = 0;
        int reg = -1;
        int score = 0;
        bool indirect = false;
        A11yTextEncoding encoding = A11yTextEncoding::Latin1;
        std::string text;
    };

    struct FocusState {
        A11yFocusRule rule{};
        bool have_value = false;
        uint32_t value = 0;
        uint64_t last_seen_frame = 0;
        bool have_announced_value = false;
        uint32_t announced_value = 0;
        // The paired value (rule.value) that accompanied the last spoken
        // announcement, so a changed count with an unchanged focus is still
        // announced while a fully identical pair stays silent.
        bool have_announced_paired = false;
        uint32_t announced_paired_value = 0;
        // The most recently *read* paired value, regardless of whether it was
        // spoken. The change gate compares against this last-seen state so an
        // announce_initial=false rule keeps its baseline completely silent and
        // a later count-only change still produces a hit; observe_focus()
        // separately suppresses an identical re-announce of a spoken pair.
        bool have_seen_paired = false;
        uint32_t seen_paired_value = 0;
    };

    struct FocusHit {
        uint64_t frame = 0;
        std::size_t rule_index = 0;
        uint32_t value = 0;
        bool force_announce = false;
        bool has_paired = false;
        uint32_t paired_value = 0;
        std::string text;
    };

    struct PresenceState {
        A11yPresenceRule rule{};
        bool active = false;
        uint64_t last_seen_frame = 0;
    };

    struct PresenceHit {
        uint64_t frame = 0;
        std::size_t rule_index = 0;
        std::string text;
    };

    struct EntryTraceStat {
        uint64_t calls = 0;
        uint64_t first_frame = 0;
        uint64_t last_frame = 0;
        uint32_t first_regs[4]{};
        uint32_t last_regs[4]{};
    };

    void on_function_entry(uint32_t pc);
    bool decode_pointer(uint32_t address, A11yTextEncoding encoding,
                        std::string* out, bool* from_rom) const;
    bool read_u32(uint32_t address, uint32_t* out) const;
    bool read_value(uint32_t address, uint8_t width, uint32_t* out) const;
    void consider_pointer(uint32_t pc, int reg, uint32_t address,
                          bool indirect, A11yTextEncoding encoding);
    void observe_focus_rule(std::size_t index, uint32_t pc, uint64_t frame);
    void observe_presence_rule(std::size_t index, uint32_t pc,
                               uint64_t frame);
    void open_trace(const char* path);
    void open_entry_trace(const char* path);
    void flush_entry_trace();
    bool pc_allowed(uint32_t pc) const;

    bool installed_ = false;
    bool enabled_ = false;
    bool auto_scan_ = true;
    // Explicit, opt-in broad discovery. Normal game builds keep using exact
    // per-game rules; discovery temporarily scans R0-R3 only inside a bounded
    // frame window so long runs do not produce unbounded false-positive logs.
    bool discovery_mode_ = false;
    bool env_pcs_supplied_ = false;
    bool inspect_indirect_ = true;
    A11yTextEncoding discovery_encoding_ = A11yTextEncoding::Latin1;
    int min_score_ = 90;
    int max_per_frame_ = 8;
    int repeat_frames_ = 180;
    std::FILE* trace_ = nullptr;
    std::FILE* entry_trace_ = nullptr;
    uint64_t entry_trace_start_ = 0;
    uint64_t entry_trace_end_ = std::numeric_limits<uint64_t>::max();
    uint64_t source_trace_start_ = 0;
    uint64_t source_trace_end_ = std::numeric_limits<uint64_t>::max();
    std::deque<Hit> hits_;
    std::deque<FocusHit> focus_hits_;
    std::deque<PresenceHit> presence_hits_;
    std::unordered_map<std::string, uint64_t> recently_emitted_;
    std::unordered_set<uint32_t> allowed_pcs_;
    std::vector<A11ySourceRule> rules_;
    std::vector<FocusState> focus_rules_;
    std::vector<PresenceState> presence_rules_;
    std::unordered_map<uint32_t, EntryTraceStat> entry_trace_stats_;
    std::unordered_set<std::string> traced_hits_;
    void (*previous_hook_)(uint32_t) = nullptr;

    friend void a11y_source_fn_entry_hook(uint32_t pc);
};

}  // namespace gbarecomp
