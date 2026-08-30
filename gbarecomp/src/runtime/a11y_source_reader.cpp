#include "a11y_source_reader.h"

#include "../armv4t/runtime_arm.h"
#include "../gba/gba_bus.h"
#include "../gba/gba_ppu.h"
#include "runtime_bus_bridge.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <sstream>
#include <utility>

namespace gbarecomp {
namespace {

A11ySourceTextReader* g_reader = nullptr;
void (*g_previous_hook)(uint32_t) = nullptr;

bool env_bool(const char* name, bool fallback) {
    const char* s = std::getenv(name);
    if (!s || !*s) return fallback;
    return !(s[0] == '0' && s[1] == '\0');
}

int env_int(const char* name, int fallback, int lo, int hi) {
    const char* s = std::getenv(name);
    if (!s || !*s) return fallback;
    char* end = nullptr;
    long value = std::strtol(s, &end, 0);
    if (!end || *end != '\0') return fallback;
    return std::clamp(static_cast<int>(value), lo, hi);
}

uint64_t env_u64(const char* name, uint64_t fallback) {
    const char* s = std::getenv(name);
    if (!s || !*s) return fallback;
    char* end = nullptr;
    const unsigned long long value = std::strtoull(s, &end, 0);
    if (!end || *end != '\0') return fallback;
    return static_cast<uint64_t>(value);
}

void append_utf8_latin1(std::string& out, uint8_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else {
        out.push_back(static_cast<char>(0xC0u | (c >> 6)));
        out.push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
    }
}

void append_windows_text_byte(std::string& out, uint8_t c) {
    // KH CoM's European script is mostly Latin-1 but uses the Windows-1252
    // punctuation slots. Normalize those to speech-friendly ASCII so every
    // backend pronounces them consistently.
    switch (c) {
        case 0x80u: out += "EUR "; return;
        case 0x85u: out += "..."; return;
        case 0x8Cu: out += "\xC5\x92"; return;  // Œ
        case 0x91u:
        case 0x92u: out.push_back('\''); return;
        case 0x93u:
        case 0x94u: out.push_back('"'); return;
        case 0x96u:
        case 0x97u: out.push_back('-'); return;
        case 0x9Cu: out += "\xC5\x93"; return;  // œ
        case 0x9Fu: out += "\xC5\xB8"; return;  // Ÿ
        default: append_utf8_latin1(out, c); return;
    }
}

std::string normalize_spaces(std::string s) {
    std::string out;
    out.reserve(s.size());
    bool pending_space = false;
    for (unsigned char c : s) {
        if (std::isspace(c)) {
            pending_space = !out.empty();
            continue;
        }
        if (pending_space) out.push_back(' ');
        pending_space = false;
        out.push_back(static_cast<char>(c));
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

bool text_looks_useful(const std::string& text, int alpha, int ascii_alpha,
                       int ascii_printable, int source_bytes, int digits,
                       int spaces, int punctuation) {
    if (text.size() < 3 || text.size() > 180 || alpha < 2 || ascii_alpha < 2)
        return false;
    // European UI text may contain accents, but arbitrary ROM/code bytes often
    // look like long runs of Latin-1 letters. Require a predominantly ASCII
    // source string; isolated accented characters remain supported.
    if (source_bytes <= 0 || ascii_printable * 100 < source_bytes * 75)
        return false;
    const int useful = alpha + digits + spaces + punctuation;
    if (useful < 3) return false;

    // Avoid common non-UI identifiers and source/debug artefacts. This is only
    // a broad safety filter; per-game exact PCs can be supplied via the env var.
    if (text.find("::") != std::string::npos ||
        text.find("\\") != std::string::npos ||
        text.find(".cpp") != std::string::npos ||
        text.find(".h") != std::string::npos ||
        text.find("0x") == 0) {
        return false;
    }
    return true;
}

uint64_t current_frame() {
    if (gba::GbaPpu* ppu = active_ppu()) return ppu->frame_count();
    return 0;
}

}  // namespace

extern "C" void a11y_source_fn_entry_hook(uint32_t pc) {
    // Preserve the previously installed debug hook. It must run with untouched
    // guest arguments, before this observer performs host-only memory reads.
    if (g_previous_hook && g_previous_hook != &a11y_source_fn_entry_hook)
        g_previous_hook(pc);
    if (g_reader) g_reader->on_function_entry(pc);
}

A11ySourceTextReader::A11ySourceTextReader() {
    reload_from_environment();
}

A11ySourceTextReader::~A11ySourceTextReader() {
    uninstall();
    flush_entry_trace();
    if (entry_trace_) std::fclose(entry_trace_);
    if (trace_) std::fclose(trace_);
}

void A11ySourceTextReader::open_trace(const char* path) {
    if (trace_) {
        std::fclose(trace_);
        trace_ = nullptr;
    }
    traced_hits_.clear();
    if (!path || !*path) return;
    trace_ = std::fopen(path, "wb");
    if (!trace_) {
        std::fprintf(stderr, "[a11y-source] cannot open trace %s: %s\n",
                     path, std::strerror(errno));
        return;
    }
    std::fprintf(trace_,
        "# KHRecomp accessibility source-text trace\n"
        "# frame pc register pointer direct/indirect score text\n");
    std::fflush(trace_);
}

void A11ySourceTextReader::open_entry_trace(const char* path) {
    flush_entry_trace();
    if (entry_trace_) {
        std::fclose(entry_trace_);
        entry_trace_ = nullptr;
    }
    entry_trace_stats_.clear();
    if (!path || !*path) return;
    entry_trace_ = std::fopen(path, "wb");
    if (!entry_trace_) {
        std::fprintf(stderr, "[a11y-source] cannot open entry trace %s: %s\n",
                     path, std::strerror(errno));
        return;
    }
    std::fprintf(entry_trace_,
        "# KHRecomp accessibility function-entry histogram\n"
        "# pc calls first_frame last_frame first_R0 first_R1 first_R2 first_R3 "
        "last_R0 last_R1 last_R2 last_R3\n");
    std::fflush(entry_trace_);
}

void A11ySourceTextReader::flush_entry_trace() {
    if (!entry_trace_ || entry_trace_stats_.empty()) return;
    std::vector<std::pair<uint32_t, EntryTraceStat>> rows(
        entry_trace_stats_.begin(), entry_trace_stats_.end());
    std::sort(rows.begin(), rows.end(),
        [](const auto& a, const auto& b) {
            if (a.second.calls != b.second.calls)
                return a.second.calls > b.second.calls;
            return a.first < b.first;
        });
    for (const auto& row : rows) {
        const EntryTraceStat& st = row.second;
        std::fprintf(entry_trace_,
            "%08X %llu %llu %llu %08X %08X %08X %08X "
            "%08X %08X %08X %08X\n",
            row.first, static_cast<unsigned long long>(st.calls),
            static_cast<unsigned long long>(st.first_frame),
            static_cast<unsigned long long>(st.last_frame),
            st.first_regs[0], st.first_regs[1], st.first_regs[2],
            st.first_regs[3], st.last_regs[0], st.last_regs[1],
            st.last_regs[2], st.last_regs[3]);
    }
    std::fflush(entry_trace_);
    entry_trace_stats_.clear();
}

void A11ySourceTextReader::reload_from_environment() {
    auto_scan_ = env_bool("GBARECOMP_A11Y_SOURCE_AUTO", true);
    discovery_mode_ = env_bool("GBARECOMP_A11Y_SOURCE_DISCOVERY", false);
    inspect_indirect_ = env_bool("GBARECOMP_A11Y_SOURCE_INDIRECT", true);
    min_score_ = env_int("GBARECOMP_A11Y_SOURCE_MIN_SCORE", 90, 0, 1000);
    max_per_frame_ = env_int("GBARECOMP_A11Y_SOURCE_MAX", 8, 1, 64);
    repeat_frames_ = env_int("GBARECOMP_A11Y_SOURCE_REPEAT_FRAMES", 180, 0, 36000);
    discovery_encoding_ = A11yTextEncoding::Latin1;
    if (const char* encoding = std::getenv("GBARECOMP_A11Y_SOURCE_ENCODING")) {
        if (std::strcmp(encoding, "kh") == 0 ||
            std::strcmp(encoding, "khcom") == 0)
            discovery_encoding_ = A11yTextEncoding::KhComEuropean;
    }

    allowed_pcs_.clear();
    rules_.clear();
    focus_rules_.clear();
    env_pcs_supplied_ = false;
    if (const char* pcs = std::getenv("GBARECOMP_A11Y_SOURCE_PCS")) {
        env_pcs_supplied_ = pcs[0] != '\0';
        std::stringstream ss(pcs);
        std::string token;
        while (std::getline(ss, token, ',')) {
            char* end = nullptr;
            const unsigned long value = std::strtoul(token.c_str(), &end, 0);
            if (end && end != token.c_str())
                allowed_pcs_.insert(static_cast<uint32_t>(value) & ~1u);
        }
    }
    source_trace_start_ = env_u64("GBARECOMP_A11Y_SOURCE_START_FRAME", 0);
    source_trace_end_ = env_u64("GBARECOMP_A11Y_SOURCE_END_FRAME",
                                std::numeric_limits<uint64_t>::max());
    if (source_trace_end_ < source_trace_start_)
        std::swap(source_trace_start_, source_trace_end_);
    open_trace(std::getenv("GBARECOMP_A11Y_SOURCE_TRACE"));
    entry_trace_start_ = env_u64("GBARECOMP_A11Y_ENTRY_TRACE_START", 0);
    entry_trace_end_ = env_u64("GBARECOMP_A11Y_ENTRY_TRACE_END",
                               std::numeric_limits<uint64_t>::max());
    if (entry_trace_end_ < entry_trace_start_)
        std::swap(entry_trace_start_, entry_trace_end_);
    open_entry_trace(std::getenv("GBARECOMP_A11Y_ENTRY_TRACE"));
    reset();
}


void A11ySourceTextReader::set_default_pcs(const uint32_t* pcs,
                                           std::size_t count) {
    if (discovery_mode_ || env_pcs_supplied_ || !rules_.empty() || !pcs || count == 0) return;
    allowed_pcs_.clear();
    for (std::size_t i = 0; i < count; ++i)
        allowed_pcs_.insert(pcs[i] & ~1u);
}

void A11ySourceTextReader::set_default_rules(const A11ySourceRule* rules,
                                             std::size_t count) {
    if (discovery_mode_ || env_pcs_supplied_ || !rules || count == 0) return;
    rules_.clear();
    rules_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        A11ySourceRule rule = rules[i];
        if (rule.reg > 3) continue;
        rule.pc &= ~1u;
        rules_.push_back(rule);
    }
    if (!rules_.empty()) allowed_pcs_.clear();
}

void A11ySourceTextReader::set_default_focus_rules(
    const A11yFocusRule* rules, std::size_t count) {
    focus_rules_.clear();
    if (!rules || count == 0) return;
    focus_rules_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        A11yFocusRule rule = rules[i];
        const bool uses_base_reg =
            rule.address_mode == A11yFocusAddressMode::RegisterRelative ||
            rule.address_mode == A11yFocusAddressMode::RegisterIndirect ||
            rule.guard_mode == A11yFocusGuardMode::RegisterRelative;
        const bool has_guard =
            rule.guard_mode == A11yFocusGuardMode::RegisterRelative ||
            rule.guard_address != 0;
        // An optional paired value shares the focus rule's address mode and
        // must itself be well-formed: width 1/2/4 enables it, and an Absolute
        // pairing requires a concrete address (register-relative pairings are
        // always resolvable from the verified base register / pointer).
        const A11yFocusValue& paired = rule.value;
        const bool value_enabled = paired.width != 0;
        const bool value_valid =
            !value_enabled ||
            ((paired.width == 1 || paired.width == 2 ||
              paired.width == 4) &&
             (rule.address_mode != A11yFocusAddressMode::Absolute ||
              paired.absolute_address != 0));
        if ((uses_base_reg && rule.base_reg > 15) ||
            (rule.address_mode == A11yFocusAddressMode::Absolute &&
             rule.absolute_address == 0) ||
            (rule.width != 1 && rule.width != 2 && rule.width != 4) ||
            (has_guard && rule.guard_width != 1 &&
             rule.guard_width != 2 && rule.guard_width != 4) ||
            !value_valid ||
            !rule.labels || rule.label_count == 0) {
            continue;
        }
        rule.pc &= ~1u;
        FocusState state;
        state.rule = rule;
        focus_rules_.push_back(state);
    }
}

void A11ySourceTextReader::set_default_presence_rules(
    const A11yPresenceRule* rules, std::size_t count) {
    presence_rules_.clear();
    if (!rules || count == 0) return;
    presence_rules_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        A11yPresenceRule rule = rules[i];
        if (!rule.pc || !rule.text || !*rule.text ||
            (rule.guard_address != 0 && rule.guard_width != 1 &&
             rule.guard_width != 2 && rule.guard_width != 4)) {
            continue;
        }
        rule.pc &= ~1u;
        PresenceState state;
        state.rule = rule;
        presence_rules_.push_back(state);
    }
}

void A11ySourceTextReader::reset() {
    hits_.clear();
    focus_hits_.clear();
    presence_hits_.clear();
    recently_emitted_.clear();
    for (FocusState& state : focus_rules_) {
        state.have_value = false;
        state.value = 0;
        state.last_seen_frame = 0;
        state.have_announced_value = false;
        state.announced_value = 0;
        state.have_announced_paired = false;
        state.announced_paired_value = 0;
        state.have_seen_paired = false;
        state.seen_paired_value = 0;
    }
    for (PresenceState& state : presence_rules_) {
        state.active = false;
        state.last_seen_frame = 0;
    }
}

void A11ySourceTextReader::install() {
    if (installed_) return;
    previous_hook_ = g_runtime_fn_entry_hook;
    g_previous_hook = previous_hook_;
    g_reader = this;
    g_runtime_fn_entry_hook = &a11y_source_fn_entry_hook;
    installed_ = true;
    if (trace_) {
        std::fprintf(trace_, "# hook installed previous=%p\n",
                     reinterpret_cast<void*>(previous_hook_));
        std::fflush(trace_);
    }
}

void A11ySourceTextReader::uninstall() {
    if (!installed_) return;
    if (g_runtime_fn_entry_hook == &a11y_source_fn_entry_hook)
        g_runtime_fn_entry_hook = previous_hook_;
    if (g_reader == this) g_reader = nullptr;
    if (g_previous_hook == previous_hook_) g_previous_hook = nullptr;
    previous_hook_ = nullptr;
    installed_ = false;
}

bool A11ySourceTextReader::pc_allowed(uint32_t pc) const {
    if (discovery_mode_) return true;
    if (!rules_.empty()) {
        const uint32_t normalized = pc & ~1u;
        return std::any_of(rules_.begin(), rules_.end(),
            [&](const A11ySourceRule& rule) { return rule.pc == normalized; });
    }
    if (!allowed_pcs_.empty()) return allowed_pcs_.count(pc & ~1u) != 0;
    return auto_scan_;
}

bool A11ySourceTextReader::decode_pointer(uint32_t address,
                                          A11yTextEncoding encoding,
                                          std::string* out,
                                          bool* from_rom) const {
    if (!out || !from_rom) return false;
    const gba::GbaBus* bus = active_bus();
    if (!bus) return false;

    const uint8_t* base = nullptr;
    std::size_t available = 0;
    *from_rom = false;

    const uint32_t region = address >> 24;
    if (region >= 0x08u && region <= 0x0Du) {
        const uint32_t off = (address - 0x08000000u) & 0x01FFFFFFu;
        if (!bus->rom_ptr() || off >= bus->rom_size()) return false;
        base = bus->rom_ptr() + off;
        available = bus->rom_size() - off;
        *from_rom = true;
    } else if (address >= 0x02000000u && address < 0x02040000u) {
        const uint32_t off = address - 0x02000000u;
        base = bus->ewram_ptr() + off;
        available = 0x40000u - off;
    } else if (address >= 0x03000000u && address < 0x03008000u) {
        const uint32_t off = address - 0x03000000u;
        base = bus->iwram_ptr() + off;
        available = 0x8000u - off;
    } else {
        return false;
    }

    const std::size_t limit = std::min<std::size_t>(available, 192u);
    std::string decoded;
    decoded.reserve(limit);
    int alpha = 0, ascii_alpha = 0, ascii_printable = 0;
    int digits = 0, spaces = 0, punctuation = 0;
    bool terminated = false;
    for (std::size_t i = 0; i < limit; ++i) {
        const uint8_t c = base[i];
        if (c == 0 || c == 0xFFu) {
            terminated = true;
            break;
        }
        if (c == '\r' || c == '\n' || c == '\t') {
            decoded.push_back(' ');
            ++spaces;
            continue;
        }
        if (c < 0x20u) {
            if (encoding != A11yTextEncoding::KhComEuropean) return false;
            // KH script control bytes separate lines, pages, pauses and
            // substitutions. Their payload is handled by the game; for TTS a
            // word boundary is safer than dropping adjacent words together.
            decoded.push_back(' ');
            ++spaces;
            continue;
        }
        if (c >= 0x7Fu && c < 0xA0u) {
            if (encoding != A11yTextEncoding::KhComEuropean) return false;
            append_windows_text_byte(decoded, c);
        } else {
            append_utf8_latin1(decoded, c);
        }
        if (c >= 0x20u && c < 0x7Fu) ++ascii_printable;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            ++alpha;
            ++ascii_alpha;
        } else if (c >= 0xC0u) {
            ++alpha;
        }
        else if (c >= '0' && c <= '9')
            ++digits;
        else if (c == ' ')
            ++spaces;
        else
            ++punctuation;
    }
    if (!terminated) return false;
    decoded = normalize_spaces(decoded);
    if (!text_looks_useful(decoded, alpha, ascii_alpha, ascii_printable,
                           static_cast<int>(decoded.size()), digits, spaces,
                           punctuation))
        return false;
    *out = std::move(decoded);
    return true;
}

bool A11ySourceTextReader::read_u32(uint32_t address, uint32_t* out) const {
    if (!out) return false;
    const gba::GbaBus* bus = active_bus();
    if (!bus || (address & 3u)) return false;
    const uint8_t* p = nullptr;
    if (address >= 0x02000000u && address + 3u < 0x02040000u)
        p = bus->ewram_ptr() + (address - 0x02000000u);
    else if (address >= 0x03000000u && address + 3u < 0x03008000u)
        p = bus->iwram_ptr() + (address - 0x03000000u);
    else if ((address >> 24) >= 0x08u && (address >> 24) <= 0x0Du) {
        const uint32_t off = (address - 0x08000000u) & 0x01FFFFFFu;
        if (!bus->rom_ptr() || off + 3u >= bus->rom_size()) return false;
        p = bus->rom_ptr() + off;
    }
    if (!p) return false;
    *out = static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
    return true;
}

bool A11ySourceTextReader::read_value(uint32_t address, uint8_t width,
                                      uint32_t* out) const {
    if (!out || (width != 1 && width != 2 && width != 4)) return false;
    const gba::GbaBus* bus = active_bus();
    if (!bus) return false;

    const uint8_t* p = nullptr;
    std::size_t available = 0;
    if (address >= 0x02000000u && address < 0x02040000u) {
        const uint32_t off = address - 0x02000000u;
        p = bus->ewram_ptr() + off;
        available = 0x40000u - off;
    } else if (address >= 0x03000000u && address < 0x03008000u) {
        const uint32_t off = address - 0x03000000u;
        p = bus->iwram_ptr() + off;
        available = 0x8000u - off;
    } else if ((address >> 24) >= 0x08u && (address >> 24) <= 0x0Du) {
        const uint32_t off = (address - 0x08000000u) & 0x01FFFFFFu;
        if (!bus->rom_ptr() || off >= bus->rom_size()) return false;
        p = bus->rom_ptr() + off;
        available = bus->rom_size() - off;
    } else {
        return false;
    }
    if (!p || available < width) return false;

    uint32_t value = 0;
    for (uint8_t i = 0; i < width; ++i)
        value |= static_cast<uint32_t>(p[i]) << (i * 8u);
    *out = value;
    return true;
}

void A11ySourceTextReader::observe_focus_rule(std::size_t index,
                                               uint32_t pc,
                                               uint64_t frame) {
    if (index >= focus_rules_.size()) return;
    FocusState& state = focus_rules_[index];
    const A11yFocusRule& rule = state.rule;
    if ((pc & ~1u) != rule.pc) return;

    const auto add_offset = [](uint32_t base, std::int32_t offset) {
        return base + static_cast<uint32_t>(offset);
    };

    uint32_t address = 0;
    // Hoisted so an enabled paired value can follow the same resolved pointer
    // in the RegisterIndirect shape (the scene object owns both fields).
    uint32_t pointer = 0;
    if (rule.address_mode == A11yFocusAddressMode::Absolute) {
        address = rule.absolute_address;
    } else if (rule.address_mode ==
               A11yFocusAddressMode::RegisterRelative) {
        if (rule.base_reg > 15) return;
        address = add_offset(g_cpu.R[rule.base_reg], rule.offset);
    } else {
        if (rule.base_reg > 15) return;
        const uint32_t pointer_address =
            add_offset(g_cpu.R[rule.base_reg], rule.offset);
        if (!read_value(pointer_address, 4, &pointer)) {
            state.have_value = false;
            state.have_seen_paired = false;
            state.last_seen_frame = frame;
            return;
        }
        address = add_offset(pointer, rule.indirect_offset);
    }

    const bool has_guard =
        rule.guard_mode == A11yFocusGuardMode::RegisterRelative ||
        rule.guard_address != 0;
    if (has_guard) {
        uint32_t guard_address = rule.guard_address;
        if (rule.guard_mode == A11yFocusGuardMode::RegisterRelative) {
            if (rule.base_reg > 15) return;
            guard_address =
                add_offset(g_cpu.R[rule.base_reg], rule.guard_offset);
        }
        uint32_t guard = 0;
        if (!read_value(guard_address, rule.guard_width, &guard) ||
            (guard & rule.guard_mask) !=
                (rule.guard_value & rule.guard_mask)) {
            state.have_value = false;
            state.have_seen_paired = false;
            state.last_seen_frame = frame;
            return;
        }
    }

    uint32_t value = 0;
    if (!read_value(address, rule.width, &value) ||
        value < rule.first_value ||
        static_cast<uint64_t>(value - rule.first_value) >= rule.label_count) {
        // A transition value is not a selection. Forget it so the next valid
        // value is announced as a fresh focus rather than compared with stale
        // state from the previous scene.
        state.have_value = false;
        state.have_seen_paired = false;
        state.last_seen_frame = frame;
        return;
    }

    const bool reentered = !state.have_value ||
        frame > state.last_seen_frame + rule.inactive_frames;
    const bool changed = state.have_value && value != state.value;

    // An enabled paired value can justify an announcement even when the focus
    // itself is unchanged (a card count dropping, for example). Read it before
    // the gate so a pair-only change still produces a hit. The read is a
    // host-only guest-RAM peek gated by the same callback and activity guard
    // above; only a value inside the reviewed range counts as present.
    uint32_t paired_value = 0;
    bool have_paired = false;
    const A11yFocusValue& paired = rule.value;
    if (paired.width == 1 || paired.width == 2 || paired.width == 4) {
        uint32_t paired_address = 0;
        switch (rule.address_mode) {
            case A11yFocusAddressMode::Absolute:
                paired_address = paired.absolute_address;
                break;
            case A11yFocusAddressMode::RegisterRelative:
                paired_address =
                    add_offset(g_cpu.R[rule.base_reg], paired.offset);
                break;
            case A11yFocusAddressMode::RegisterIndirect:
                paired_address = add_offset(pointer, paired.indirect_offset);
                break;
        }
        if (read_value(paired_address, paired.width, &paired_value) &&
            paired_value >= paired.min && paired_value <= paired.max) {
            have_paired = true;
        }
    }
    // Compare against the last state actually read, not what was last spoken.
    // The gate only decides whether the callback changed anything; whether a
    // resulting hit re-announces an identical spoken pair is decided in
    // observe_focus() against the announced state. Splitting the two keeps an
    // announce_initial=false rule's baseline fully silent while a later
    // count-only change still produces a hit.
    const bool pair_changed =
        have_paired != state.have_seen_paired ||
        (have_paired && paired_value != state.seen_paired_value);

    state.have_value = true;
    state.value = value;
    state.last_seen_frame = frame;
    state.have_seen_paired = have_paired;
    state.seen_paired_value = paired_value;
    if ((!reentered && !changed && !pair_changed) ||
        (reentered && !rule.announce_initial))
        return;

    const std::size_t label_index =
        static_cast<std::size_t>(value - rule.first_value);
    const char* label = rule.labels[label_index];
    if (!label || !*label) return;

    FocusHit hit;
    hit.frame = frame;
    hit.rule_index = index;
    hit.value = value;
    hit.force_announce = reentered;
    if (rule.prefix) hit.text += rule.prefix;
    hit.text += label;
    hit.text += rule.suffix ? rule.suffix : " selected.";
    if (have_paired) {
        hit.has_paired = true;
        hit.paired_value = paired_value;
        if (!hit.text.empty() && hit.text.back() != ' ')
            hit.text += ' ';
        if (paired.prefix) hit.text += paired.prefix;
        hit.text += std::to_string(paired_value);
        if (paired.suffix) hit.text += paired.suffix;
    }

    // A function can be called more than once in the same frame. Preserve only
    // its final semantic state so transient internal assignments are never
    // spoken.
    for (auto it = focus_hits_.rbegin(); it != focus_hits_.rend(); ++it) {
        if (it->frame != frame) break;
        if (it->rule_index == index) {
            *it = std::move(hit);
            return;
        }
    }
    focus_hits_.push_back(std::move(hit));
    while (focus_hits_.size() > 128) focus_hits_.pop_front();
}

void A11ySourceTextReader::observe_presence_rule(std::size_t index,
                                                  uint32_t pc,
                                                  uint64_t frame) {
    if (index >= presence_rules_.size()) return;
    PresenceState& state = presence_rules_[index];
    const A11yPresenceRule& rule = state.rule;
    if ((pc & ~1u) != rule.pc) return;

    if (rule.guard_address != 0) {
        uint32_t guard = 0;
        if (!read_value(rule.guard_address, rule.guard_width, &guard) ||
            (guard & rule.guard_mask) !=
                (rule.guard_value & rule.guard_mask)) {
            state.active = false;
            state.last_seen_frame = frame;
            return;
        }
    }

    const bool reentered = !state.active ||
        frame > state.last_seen_frame + rule.inactive_frames;
    state.active = true;
    state.last_seen_frame = frame;
    if (!reentered || !rule.announce_initial) return;

    PresenceHit hit;
    hit.frame = frame;
    hit.rule_index = index;
    hit.text = rule.text;
    for (auto it = presence_hits_.rbegin(); it != presence_hits_.rend(); ++it) {
        if (it->frame != frame) break;
        if (it->rule_index == index) {
            *it = std::move(hit);
            return;
        }
    }
    presence_hits_.push_back(std::move(hit));
    while (presence_hits_.size() > 128) presence_hits_.pop_front();
}

void A11ySourceTextReader::consider_pointer(uint32_t pc, int reg,
                                            uint32_t address,
                                            bool indirect,
                                            A11yTextEncoding encoding) {
    std::string text;
    bool from_rom = false;
    if (!decode_pointer(address, encoding, &text, &from_rom)) return;

    int score = from_rom ? 100 : 82;
    if (indirect) score -= 25;
    if (text.find(' ') != std::string::npos) score += 8;
    if (text.back() == '.' || text.back() == '!' || text.back() == '?' ||
        text.back() == ':') score += 6;
    score += std::min<int>(static_cast<int>(text.size()) / 8, 12);

    Hit hit;
    hit.frame = current_frame();
    hit.pc = pc & ~1u;
    hit.address = address;
    hit.reg = reg;
    hit.score = score;
    hit.indirect = indirect;
    hit.encoding = encoding;
    hit.text = std::move(text);

    // Suppress exact duplicates generated by multiple aliases in one frame.
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (it->frame != hit.frame) break;
        if (it->text == hit.text) {
            if (hit.score > it->score) *it = hit;
            return;
        }
    }
    hits_.push_back(hit);
    while (hits_.size() > 512) hits_.pop_front();

    if (trace_) {
        char key[512];
        std::snprintf(key, sizeof(key), "%08X:%08X:%d:%s", hit.pc,
                      hit.address, indirect ? 1 : 0, hit.text.c_str());
        if (traced_hits_.insert(key).second) {
            std::fprintf(trace_, "%llu %08X R%d %08X %s score=%d %s\n",
                         static_cast<unsigned long long>(hit.frame), hit.pc,
                         hit.reg, hit.address,
                         indirect ? "indirect" : "direct", hit.score,
                         hit.text.c_str());
            std::fflush(trace_);
        }
    }
}

void A11ySourceTextReader::on_function_entry(uint32_t pc) {
    if (!enabled_ && !trace_ && !entry_trace_) return;
    const uint32_t normalized = pc & ~1u;
    const uint64_t frame = current_frame();
    if (entry_trace_ && frame >= entry_trace_start_ &&
        frame <= entry_trace_end_) {
        EntryTraceStat& st = entry_trace_stats_[normalized];
        if (st.calls == 0) {
            st.first_frame = frame;
            for (int i = 0; i < 4; ++i) st.first_regs[i] = g_cpu.R[i];
        }
        ++st.calls;
        st.last_frame = frame;
        for (int i = 0; i < 4; ++i) st.last_regs[i] = g_cpu.R[i];
    }
    // An entry histogram is independent of source-string discovery. Do not
    // scan R0-R3 merely because the histogram is enabled while accessibility
    // and the source trace are both off.
    if (!enabled_ && !trace_) return;
    const bool source_allowed =
        frame >= source_trace_start_ && frame <= source_trace_end_ &&
        pc_allowed(pc);
    if (enabled_) {
        for (std::size_t i = 0; i < focus_rules_.size(); ++i) {
            if (focus_rules_[i].rule.pc != normalized) continue;
            observe_focus_rule(i, pc, frame);
        }
        for (std::size_t i = 0; i < presence_rules_.size(); ++i) {
            if (presence_rules_[i].rule.pc != normalized) continue;
            observe_presence_rule(i, pc, frame);
        }
    }
    if (!source_allowed) return;
    if (!rules_.empty()) {
        for (const A11ySourceRule& rule : rules_) {
            if (rule.pc != normalized || rule.reg > 3) continue;
            const uint32_t value = g_cpu.R[rule.reg];
            if (rule.pointer_mode == A11yPointerMode::Direct ||
                rule.pointer_mode == A11yPointerMode::Both) {
                consider_pointer(pc, rule.reg, value, false, rule.encoding);
            }
            if (rule.pointer_mode == A11yPointerMode::Indirect ||
                rule.pointer_mode == A11yPointerMode::Both) {
                uint32_t nested = 0;
                if (read_u32(value, &nested))
                    consider_pointer(pc, rule.reg, nested, true, rule.encoding);
            }
        }
        return;
    }
    for (int reg = 0; reg < 4; ++reg) {
        const uint32_t value = g_cpu.R[reg];
        consider_pointer(pc, reg, value, false, discovery_encoding_);
        if (!inspect_indirect_) continue;
        uint32_t nested = 0;
        if (read_u32(value, &nested))
            consider_pointer(pc, reg, nested, true, discovery_encoding_);
    }
}

std::string A11ySourceTextReader::observe_focus(uint64_t frame_number) {
    if (!enabled_) {
        while (!focus_hits_.empty() &&
               focus_hits_.front().frame + 2 < frame_number)
            focus_hits_.pop_front();
        while (!presence_hits_.empty() &&
               presence_hits_.front().frame + 2 < frame_number)
            presence_hits_.pop_front();
        return {};
    }

    std::vector<PresenceHit> presence_candidates;
    while (!presence_hits_.empty() &&
           presence_hits_.front().frame <= frame_number) {
        PresenceHit hit = std::move(presence_hits_.front());
        presence_hits_.pop_front();
        if (hit.frame + 2 < frame_number) continue;
        auto previous = std::find_if(presence_candidates.begin(),
            presence_candidates.end(), [&](const PresenceHit& old) {
                return old.rule_index == hit.rule_index;
            });
        if (previous == presence_candidates.end())
            presence_candidates.push_back(std::move(hit));
        else
            *previous = std::move(hit);
    }

    std::vector<FocusHit> candidates;
    while (!focus_hits_.empty() && focus_hits_.front().frame <= frame_number) {
        FocusHit hit = std::move(focus_hits_.front());
        focus_hits_.pop_front();
        if (hit.frame + 2 < frame_number) continue;
        auto previous = std::find_if(candidates.begin(), candidates.end(),
            [&](const FocusHit& old) {
                return old.rule_index == hit.rule_index;
            });
        if (previous == candidates.end())
            candidates.push_back(std::move(hit));
        else
            *previous = std::move(hit);
    }
    if (candidates.empty() && presence_candidates.empty()) return {};

    std::stable_sort(candidates.begin(), candidates.end(),
        [](const FocusHit& a, const FocusHit& b) {
            if (a.frame != b.frame) return a.frame < b.frame;
            return a.rule_index < b.rule_index;
        });
    std::string result;
    std::stable_sort(presence_candidates.begin(), presence_candidates.end(),
        [](const PresenceHit& a, const PresenceHit& b) {
            if (a.frame != b.frame) return a.frame < b.frame;
            return a.rule_index < b.rule_index;
        });
    for (const PresenceHit& hit : presence_candidates) {
        if (hit.text.empty()) continue;
        if (!result.empty()) result += " ";
        result += hit.text;
    }
    for (const FocusHit& hit : candidates) {
        if (hit.rule_index >= focus_rules_.size()) continue;
        FocusState& state = focus_rules_[hit.rule_index];
        // A guest callback can expose transient assignments more than once in
        // one frame. Compare the final queued value (and its paired value,
        // when present) with what was actually spoken, not merely with the
        // immediately preceding internal value. A changed paired count with an
        // unchanged focus is still new information and is announced.
        const bool same_focus =
            state.have_announced_value && hit.value == state.announced_value;
        const bool same_paired =
            hit.has_paired == state.have_announced_paired &&
            (!hit.has_paired ||
             hit.paired_value == state.announced_paired_value);
        if (!hit.force_announce && same_focus && same_paired) continue;
        if (!result.empty()) result += " ";
        result += hit.text;
        state.have_announced_value = true;
        state.announced_value = hit.value;
        state.have_announced_paired = hit.has_paired;
        state.announced_paired_value = hit.paired_value;
    }
    return result;
}

std::string A11ySourceTextReader::observe(uint64_t frame_number) {
    if (!enabled_) {
        // Trace mode may collect while speech is disabled; do not let stale
        // boot strings burst out when the user later enables accessibility.
        while (!hits_.empty() && hits_.front().frame + 2 < frame_number)
            hits_.pop_front();
        return {};
    }

    for (auto it = recently_emitted_.begin(); it != recently_emitted_.end();) {
        if (it->second + static_cast<uint64_t>(repeat_frames_) < frame_number)
            it = recently_emitted_.erase(it);
        else
            ++it;
    }

    std::vector<Hit> candidates;
    while (!hits_.empty() && hits_.front().frame <= frame_number) {
        Hit hit = std::move(hits_.front());
        hits_.pop_front();
        if (hit.frame + 2 < frame_number || hit.score < min_score_) continue;
        auto recent = recently_emitted_.find(hit.text);
        if (recent != recently_emitted_.end() &&
            recent->second + static_cast<uint64_t>(repeat_frames_) >= frame_number)
            continue;
        auto duplicate = std::find_if(candidates.begin(), candidates.end(),
            [&](const Hit& old) { return old.text == hit.text; });
        if (duplicate == candidates.end()) candidates.push_back(std::move(hit));
        else if (hit.score > duplicate->score) *duplicate = std::move(hit);
    }
    if (candidates.empty()) return {};

    std::stable_sort(candidates.begin(), candidates.end(),
        [](const Hit& a, const Hit& b) {
            if (a.frame != b.frame) return a.frame < b.frame;
            if (a.pc != b.pc) return a.pc < b.pc;
            return a.reg < b.reg;
        });
    if (static_cast<int>(candidates.size()) > max_per_frame_)
        candidates.resize(static_cast<std::size_t>(max_per_frame_));

    std::string result;
    for (const Hit& hit : candidates) {
        if (!result.empty()) result += ". ";
        result += hit.text;
        recently_emitted_[hit.text] = frame_number;
    }
    return result;
}

}  // namespace gbarecomp
