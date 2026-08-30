#include "a11y_value_reader.h"

#include <algorithm>
#include <cstdlib>

namespace gbarecomp {
namespace {

constexpr std::uint32_t kEwramBase = 0x02000000u;
constexpr std::uint32_t kEwramSize = 256u * 1024u;

bool env_enabled(const char* name, bool fallback = false) {
    const char* s = std::getenv(name);
    if (!s || !*s) return fallback;
    return s[0] != '0';
}

bool read_ewram_value(const std::uint8_t* ewram, std::uint32_t address,
                      std::uint8_t width, std::uint32_t* out) {
    if (!ewram || !out) return false;
    if (width != 1 && width != 2 && width != 4) return false;
    if (address < kEwramBase) return false;
    const std::uint32_t off = address - kEwramBase;
    if (off > kEwramSize || width > kEwramSize - off) return false;
    std::uint32_t value = ewram[off];
    if (width >= 2)
        value |= static_cast<std::uint32_t>(ewram[off + 1]) << 8;
    if (width == 4) {
        value |= static_cast<std::uint32_t>(ewram[off + 2]) << 16;
        value |= static_cast<std::uint32_t>(ewram[off + 3]) << 24;
    }
    *out = value;
    return true;
}

}  // namespace

A11yValueReader::A11yValueReader() { reload_from_environment(); }

A11yValueReader::~A11yValueReader() {
    if (trace_) std::fclose(trace_);
}

void A11yValueReader::set_default_rules(const A11yValueRule* rules,
                                        std::size_t count) {
    rules_.clear();
    if (rules && count) rules_.assign(rules, rules + count);
    states_.assign(rules_.size(), RuleState{});
}

void A11yValueReader::open_trace(const char* path) {
    if (trace_) {
        std::fclose(trace_);
        trace_ = nullptr;
    }
    if (!path || !*path) return;
    trace_ = std::fopen(path, "w");
    if (!trace_) {
        std::fprintf(stderr, "[a11y-value] cannot open trace %s\n", path);
        return;
    }
    std::fprintf(trace_, "# gbarecomp accessibility numeric-value trace\n"
                         "# frame,rule,label,current,maximum,valid\n");
    std::fflush(trace_);
}

void A11yValueReader::reload_from_environment() {
    automatic_enabled_ = env_enabled("GBARECOMP_A11Y_VALUE_AUTO", false);
    open_trace(std::getenv("GBARECOMP_A11Y_VALUE_TRACE"));
    reset();
}

void A11yValueReader::reset() {
    states_.assign(rules_.size(), RuleState{});
}

bool A11yValueReader::same(const Snapshot& a, const Snapshot& b) {
    return a.valid == b.valid && a.current == b.current &&
           a.maximum == b.maximum;
}

A11yValueReader::Snapshot A11yValueReader::read_rule(
    const A11yValueRule& rule, const std::uint8_t* ewram) const {
    Snapshot out;
    if (!rule.label || !*rule.label) return out;
    if (!read_ewram_value(ewram, rule.current_address, rule.width,
                          &out.current))
        return out;
    if (out.current < rule.current_min || out.current > rule.current_max)
        return out;

    if (rule.maximum_address != 0) {
        if (!read_ewram_value(ewram, rule.maximum_address, rule.width,
                              &out.maximum))
            return out;
        if (out.maximum < rule.maximum_min || out.maximum > rule.maximum_max)
            return out;
        if (rule.require_current_le_maximum && out.current > out.maximum)
            return out;
    }
    out.valid = true;
    return out;
}

std::string A11yValueReader::format(const A11yValueRule& rule,
                                    const Snapshot& value) {
    if (!value.valid || !rule.label) return {};
    std::string out(rule.label);
    out += " ";
    out += std::to_string(value.current);
    if (rule.maximum_address != 0) {
        out += " of ";
        out += std::to_string(value.maximum);
    }
    out += ".";
    return out;
}

bool A11yValueReader::is_critical(const A11yValueRule& rule,
                                  const Snapshot& value) {
    if (!value.valid || rule.maximum_address == 0 ||
        rule.critical_percent == 0 || value.maximum == 0)
        return false;
    return static_cast<std::uint64_t>(value.current) * 100u <=
           static_cast<std::uint64_t>(value.maximum) *
               rule.critical_percent;
}

std::string A11yValueReader::format_change(const A11yValueRule& rule,
                                           const Snapshot* previous,
                                           const Snapshot& value) {
    std::string out = format(rule, value);
    if (out.empty() || !rule.describe_change || !previous ||
        !previous->valid)
        return out;

    if (value.current < previous->current) {
        out += " Damage ";
        out += std::to_string(previous->current - value.current);
        out += ".";
    } else if (value.current > previous->current) {
        out += " Healed ";
        out += std::to_string(value.current - previous->current);
        out += ".";
    }

    if (rule.maximum_address != 0 && value.maximum != previous->maximum) {
        if (value.maximum > previous->maximum) {
            out += " Maximum increased by ";
            out += std::to_string(value.maximum - previous->maximum);
        } else {
            out += " Maximum decreased by ";
            out += std::to_string(previous->maximum - value.maximum);
        }
        out += ".";
    }

    const bool was_critical = is_critical(rule, *previous);
    const bool now_critical = is_critical(rule, value);
    if (!was_critical && now_critical)
        out += " Critical health.";
    else if (was_critical && !now_critical)
        out += " Health no longer critical.";

    if (value.current == 0 && previous->current != 0)
        out += " Health depleted.";
    return out;
}

void A11yValueReader::trace_change(std::size_t index,
                                   const A11yValueRule& rule,
                                   const Snapshot& value,
                                   std::uint64_t frame_number) {
    if (!trace_) return;
    std::fprintf(trace_, "%llu,%zu,\"%s\",%u,%u,%u\n",
                 static_cast<unsigned long long>(frame_number), index,
                 rule.label ? rule.label : "", value.current, value.maximum,
                 value.valid ? 1u : 0u);
    std::fflush(trace_);
}

std::string A11yValueReader::observe(const std::uint8_t* ewram,
                                     std::uint64_t frame_number) {
    if (states_.size() != rules_.size()) states_.assign(rules_.size(), {});

    for (std::size_t i = 0; i < rules_.size(); ++i) {
        const A11yValueRule& rule = rules_[i];
        RuleState& state = states_[i];
        const Snapshot value = read_rule(rule, ewram);

        if (!state.have_traced || !same(value, state.traced)) {
            trace_change(i, rule, value, frame_number);
            state.traced = value;
            state.have_traced = true;
        }

        if (!value.valid) {
            state.have_pending = false;
            state.pending_frames = 0;
            // A true scene exit re-arms announce_initial for the next valid
            // entry, while preserving the trace's last raw value separately.
            state.have_emitted = false;
            continue;
        }

        if (!state.have_pending || !same(value, state.pending)) {
            state.pending = value;
            state.have_pending = true;
            state.pending_frames = 1;
        } else if (state.pending_frames < 0xFFFFu) {
            ++state.pending_frames;
        }

        if (!automatic_enabled_) continue;
        const std::uint16_t settle = std::max<std::uint16_t>(1, rule.settle_frames);
        if (state.pending_frames < settle) continue;
        if (state.have_emitted && same(state.pending, state.emitted)) continue;
        if (!state.have_emitted && !rule.announce_initial) {
            state.emitted = state.pending;
            state.have_emitted = true;
            continue;
        }
        const Snapshot previous = state.emitted;
        const bool had_previous = state.have_emitted;
        state.emitted = state.pending;
        state.have_emitted = true;
        return format_change(rule, had_previous ? &previous : nullptr,
                             state.pending);
    }
    return {};
}

std::string A11yValueReader::read_current(const std::uint8_t* ewram) const {
    std::string out;
    for (const A11yValueRule& rule : rules_) {
        const Snapshot value = read_rule(rule, ewram);
        if (!value.valid) continue;
        if (!out.empty()) out += " ";
        out += format(rule, value);
    }
    return out;
}

}  // namespace gbarecomp
