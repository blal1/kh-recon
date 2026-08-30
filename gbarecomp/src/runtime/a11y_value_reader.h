// a11y_value_reader.h — read-only semantic numeric-state observer.
//
// Games may expose exact reviewed RAM fields (health, ammo, counters, etc.)
// without coupling those fields to the generic GBA core.  The reader never
// writes guest memory.  Invalid/inconsistent values fail closed.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace gbarecomp {

struct A11yValueRule {
    const char* label = nullptr;
    std::uint32_t current_address = 0;
    std::uint32_t maximum_address = 0;  // zero = scalar value
    std::uint8_t width = 2;             // 1, 2 or 4 bytes

    std::uint32_t current_min = 0;
    std::uint32_t current_max = 0xFFFFFFFFu;
    std::uint32_t maximum_min = 1;
    std::uint32_t maximum_max = 0xFFFFFFFFu;
    bool require_current_le_maximum = true;

    // Automatic speech coalesces quick successive changes and speaks only
    // after this many unchanged frames.  Manual status review is immediate.
    std::uint16_t settle_frames = 6;
    bool announce_initial = true;

    // Optional combat-style narration for paired current/maximum values.
    // When enabled, automatic speech describes the delta relative to the last
    // emitted stable value (damage/heal/max change) instead of repeating only
    // the raw snapshot. critical_percent=0 disables threshold announcements.
    bool describe_change = false;
    std::uint8_t critical_percent = 0;
};

class A11yValueReader {
public:
    A11yValueReader();
    ~A11yValueReader();

    A11yValueReader(const A11yValueReader&) = delete;
    A11yValueReader& operator=(const A11yValueReader&) = delete;

    void set_default_rules(const A11yValueRule* rules, std::size_t count);
    void reload_from_environment();
    void reset();

    // Observe one completed frame. Automatic value speech is deliberately
    // opt-in through GBARECOMP_A11Y_VALUE_AUTO=1 until a game's field mapping
    // has completed dynamic acceptance. Returns at most one announcement.
    std::string observe(const std::uint8_t* ewram, std::uint64_t frame_number);

    // Immediate status text for Shift+S / diagnostics. This does not require
    // automatic value speech to be enabled.
    std::string read_current(const std::uint8_t* ewram) const;

    bool installed() const { return !rules_.empty(); }
    bool automatic_enabled() const { return automatic_enabled_; }
    std::size_t rule_count() const { return rules_.size(); }

private:
    struct Snapshot {
        bool valid = false;
        std::uint32_t current = 0;
        std::uint32_t maximum = 0;
    };
    struct RuleState {
        Snapshot pending;
        Snapshot emitted;
        bool have_pending = false;
        bool have_emitted = false;
        std::uint16_t pending_frames = 0;
        Snapshot traced;
        bool have_traced = false;
    };

    Snapshot read_rule(const A11yValueRule& rule,
                       const std::uint8_t* ewram) const;
    static bool same(const Snapshot& a, const Snapshot& b);
    static std::string format(const A11yValueRule& rule,
                              const Snapshot& value);
    static std::string format_change(const A11yValueRule& rule,
                                     const Snapshot* previous,
                                     const Snapshot& value);
    static bool is_critical(const A11yValueRule& rule,
                            const Snapshot& value);
    void open_trace(const char* path);
    void trace_change(std::size_t index, const A11yValueRule& rule,
                      const Snapshot& value, std::uint64_t frame_number);

    std::vector<A11yValueRule> rules_;
    std::vector<RuleState> states_;
    bool automatic_enabled_ = false;
    std::FILE* trace_ = nullptr;
};

}  // namespace gbarecomp
