#include "kh_widescreen.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace khrecomp {
namespace {

enum class DecisionReason : std::uint8_t {
    SafeWideTextBackgrounds,
    NativeWidth,
    ForcedBlank,
    UnsupportedMode,
    AffineMode,
    BitmapMode,
    NativeWindowMask,
    ObjEnabled,
    NoBackground,
    NarrowBackground,
    InvalidScreenblockSpan,
};

struct Decision {
    std::uint8_t margins;
    DecisionReason reason;
};

const char* reason_name(DecisionReason reason) {
    switch (reason) {
        case DecisionReason::SafeWideTextBackgrounds:
            return "safe-512px-text-backgrounds";
        case DecisionReason::NativeWidth:
            return "native-width";
        case DecisionReason::ForcedBlank:
            return "forced-blank";
        case DecisionReason::UnsupportedMode:
            return "unsupported-bg-mode";
        case DecisionReason::AffineMode:
            return "affine-mode-needs-kh-camera-policy";
        case DecisionReason::BitmapMode:
            return "bitmap-mode-needs-kh-scene-policy";
        case DecisionReason::NativeWindowMask:
            return "native-window-mask";
        case DecisionReason::ObjEnabled:
            return "obj-needs-kh-coordinate-culling-policy";
        case DecisionReason::NoBackground:
            return "no-background";
        case DecisionReason::NarrowBackground:
            return "enabled-bg-is-256px-wide";
        case DecisionReason::InvalidScreenblockSpan:
            return "tilemap-screenblock-span";
    }
    return "unknown";
}

const char* policy_name(const Decision& decision) {
    return decision.margins == gbarecomp::ExtendedViewMarginBoth
               ? "render"
               : "pillarbox";
}

Decision evaluate(const gbarecomp::ExtendedViewFrameState& state) {
    if (state.view_width <= 240)
        return {gbarecomp::ExtendedViewMarginNone,
                DecisionReason::NativeWidth};

    if ((state.dispcnt & 0x0080u) != 0)
        return {gbarecomp::ExtendedViewMarginNone,
                DecisionReason::ForcedBlank};

    // KH uses several display styles. Only mode 0's regular text backgrounds
    // have a hardware-defined continuation that the shared wide renderer can
    // follow without game-specific affine/bitmap reconstruction.
    const unsigned bg_mode = state.dispcnt & 0x0007u;
    if (bg_mode == 1u || bg_mode == 2u)
        return {gbarecomp::ExtendedViewMarginNone,
                DecisionReason::AffineMode};
    if (bg_mode == 3u || bg_mode == 4u || bg_mode == 5u)
        return {gbarecomp::ExtendedViewMarginNone,
                DecisionReason::BitmapMode};
    if (bg_mode != 0u)
        return {gbarecomp::ExtendedViewMarginNone,
                DecisionReason::UnsupportedMode};

    // WIN0/WIN1/OBJWIN rectangles are authored for a 240-pixel scanline. Until
    // KH supplies a scene-specific continuation, fail closed rather than leak
    // scenery around menus, irises or dialogue masks.
    if ((state.dispcnt & 0xE000u) != 0)
        return {gbarecomp::ExtendedViewMarginNone,
                DecisionReason::NativeWindowMask};

    const unsigned enabled_bgs = (state.dispcnt >> 8) & 0x0Fu;
    if (enabled_bgs == 0)
        return {gbarecomp::ExtendedViewMarginNone,
                DecisionReason::NoBackground};

    // Sprites can be world entities, HUD pieces, effects, or transition masks.
    // KH-specific OBJ coordinate interpretation and spawn/culling ranges must
    // be proven before the expanded renderer is allowed to expose them outside
    // the native 240-pixel viewport.
    if ((state.dispcnt & 0x1000u) != 0)
        return {gbarecomp::ExtendedViewMarginNone,
                DecisionReason::ObjEnabled};

    for (unsigned bg = 0; bg < 4; ++bg) {
        if ((enabled_bgs & (1u << bg)) == 0) continue;

        const std::uint16_t bgcnt = state.bgcnt[bg];
        const unsigned size = (bgcnt >> 14) & 0x03u;
        if ((size & 0x01u) == 0) {
            return {gbarecomp::ExtendedViewMarginNone,
                    DecisionReason::NarrowBackground};
        }

        // A 64x32 map consumes two consecutive screenblocks; 64x64 consumes
        // four. Reject malformed/edge placements instead of relying on an
        // out-of-range VRAM read to make the margin look empty.
        const unsigned screen_base = (bgcnt >> 8) & 0x1Fu;
        const unsigned block_count = (size & 0x02u) ? 4u : 2u;
        if (screen_base + block_count > 32u) {
            return {gbarecomp::ExtendedViewMarginNone,
                    DecisionReason::InvalidScreenblockSpan};
        }
    }

    return {gbarecomp::ExtendedViewMarginBoth,
            DecisionReason::SafeWideTextBackgrounds};
}

std::uint64_t decision_signature(
    const gbarecomp::ExtendedViewFrameState& state,
    const Decision& decision) {
    std::uint64_t signature = state.dispcnt;
    for (unsigned bg = 0; bg < 4; ++bg)
        signature = signature * 1315423911u + state.bgcnt[bg];
    signature = signature * 1315423911u + state.winin;
    signature = signature * 1315423911u + state.winout;
    signature = signature * 1315423911u + state.view_width;
    signature = signature * 1315423911u + state.extra_left;
    signature = signature * 1315423911u + state.extra_right;
    signature = signature * 1315423911u + decision.margins;
    signature = signature * 1315423911u +
                static_cast<std::uint8_t>(decision.reason);
    return signature;
}

bool env_truthy(const char* value) {
    if (!value || !value[0]) return false;
    return std::strcmp(value, "0") != 0 &&
           std::strcmp(value, "false") != 0 &&
           std::strcmp(value, "off") != 0 &&
           std::strcmp(value, "no") != 0;
}

bool trace_enabled() {
    static const bool enabled =
        env_truthy(std::getenv("GBARECOMP_KH_WS_TRACE"));
    return enabled;
}

void trace_decision(const gbarecomp::ExtendedViewFrameState& state,
                    const Decision& decision) {
    if (!trace_enabled()) return;

    // Log only transitions. This is useful for identifying KH scenes that can
    // graduate from pillarbox to a game-authored camera/tile-streaming policy
    // without producing one line per frame.
    const std::uint64_t signature = decision_signature(state, decision);

    static std::uint64_t previous_signature = ~std::uint64_t{0};
    if (signature == previous_signature) return;
    previous_signature = signature;

    std::fprintf(stderr,
                 "[kh:widescreen] frame=%" PRIu64
                 " view=%u margins=%u/%u dispcnt=%04X "
                 "bgcnt=%04X,%04X,%04X,%04X "
                 "scroll=%u:%u,%u:%u,%u:%u,%u:%u "
                 "policy=%s reason=%s\n",
                 state.frame_index,
                 static_cast<unsigned>(state.view_width),
                 static_cast<unsigned>(state.extra_left),
                 static_cast<unsigned>(state.extra_right),
                 static_cast<unsigned>(state.dispcnt),
                 static_cast<unsigned>(state.bgcnt[0]),
                 static_cast<unsigned>(state.bgcnt[1]),
                 static_cast<unsigned>(state.bgcnt[2]),
                 static_cast<unsigned>(state.bgcnt[3]),
                 static_cast<unsigned>(state.bghofs[0]),
                 static_cast<unsigned>(state.bgvofs[0]),
                 static_cast<unsigned>(state.bghofs[1]),
                 static_cast<unsigned>(state.bgvofs[1]),
                 static_cast<unsigned>(state.bghofs[2]),
                 static_cast<unsigned>(state.bgvofs[2]),
                 static_cast<unsigned>(state.bghofs[3]),
                 static_cast<unsigned>(state.bgvofs[3]),
                 policy_name(decision), reason_name(decision.reason));
}

struct ProfileSegment {
    bool active = false;
    std::uint64_t signature = 0;
    std::uint64_t start_frame = 0;
    std::uint64_t end_frame = 0;
    std::uint64_t samples = 0;
    gbarecomp::ExtendedViewFrameState first{};
    Decision decision{};
    std::array<std::uint16_t, 4> hofs_min{};
    std::array<std::uint16_t, 4> hofs_max{};
    std::array<std::uint16_t, 4> vofs_min{};
    std::array<std::uint16_t, 4> vofs_max{};
};

struct Profiler {
    bool initialized = false;
    bool enabled = false;
    std::FILE* file = nullptr;
    std::string path;
    ProfileSegment segment{};
};

Profiler& profiler() {
    static Profiler instance;
    return instance;
}

void write_profile_header(std::FILE* file) {
    std::fputs(
        "start_frame,end_frame,samples,policy,reason,view_width,extra_left,"
        "extra_right,dispcnt,mode,forced_blank,enabled_bgs,window_mask,winin,"
        "winout,win0h,win1h,win0v,win1v,bg0cnt,bg1cnt,bg2cnt,bg3cnt,"
        "bg0_hofs_min,bg0_hofs_max,bg0_vofs_min,bg0_vofs_max,"
        "bg1_hofs_min,bg1_hofs_max,bg1_vofs_min,bg1_vofs_max,"
        "bg2_hofs_min,bg2_hofs_max,bg2_vofs_min,bg2_vofs_max,"
        "bg3_hofs_min,bg3_hofs_max,bg3_vofs_min,bg3_vofs_max\n",
        file);
}

void flush_profile_segment(Profiler& p) {
    if (!p.enabled || !p.file || !p.segment.active) return;

    const auto& s = p.segment;
    const auto& state = s.first;
    std::fprintf(
        p.file,
        "%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%s,%s,%u,%u,%u,"
        "%04X,%u,%u,%02X,%u,%04X,%04X,%04X,%04X,%04X,%04X,"
        "%04X,%04X,%04X,%04X",
        s.start_frame, s.end_frame, s.samples,
        policy_name(s.decision), reason_name(s.decision.reason),
        static_cast<unsigned>(state.view_width),
        static_cast<unsigned>(state.extra_left),
        static_cast<unsigned>(state.extra_right),
        static_cast<unsigned>(state.dispcnt),
        static_cast<unsigned>(state.dispcnt & 0x7u),
        static_cast<unsigned>((state.dispcnt >> 7) & 1u),
        static_cast<unsigned>((state.dispcnt >> 8) & 0x0Fu),
        static_cast<unsigned>((state.dispcnt >> 13) & 0x7u),
        static_cast<unsigned>(state.winin),
        static_cast<unsigned>(state.winout),
        static_cast<unsigned>(state.win0h),
        static_cast<unsigned>(state.win1h),
        static_cast<unsigned>(state.win0v),
        static_cast<unsigned>(state.win1v),
        static_cast<unsigned>(state.bgcnt[0]),
        static_cast<unsigned>(state.bgcnt[1]),
        static_cast<unsigned>(state.bgcnt[2]),
        static_cast<unsigned>(state.bgcnt[3]));

    for (unsigned bg = 0; bg < 4; ++bg) {
        std::fprintf(p.file, ",%u,%u,%u,%u",
                     static_cast<unsigned>(s.hofs_min[bg]),
                     static_cast<unsigned>(s.hofs_max[bg]),
                     static_cast<unsigned>(s.vofs_min[bg]),
                     static_cast<unsigned>(s.vofs_max[bg]));
    }
    std::fputc('\n', p.file);
    std::fflush(p.file);
    p.segment.active = false;
}

void finish_profile_at_exit();

void initialize_profiler() {
    Profiler& p = profiler();
    if (p.initialized) return;
    p.initialized = true;

    const char* value = std::getenv("GBARECOMP_KH_WS_PROFILE");
    if (!env_truthy(value)) return;

    p.path = (std::strcmp(value, "1") == 0 ||
              std::strcmp(value, "true") == 0 ||
              std::strcmp(value, "yes") == 0 ||
              std::strcmp(value, "on") == 0)
                 ? "kh_widescreen_profile.csv"
                 : value;
    p.file = std::fopen(p.path.c_str(), "w");
    if (!p.file) {
        std::fprintf(stderr,
                     "[kh:widescreen] cannot open profile CSV: %s\n",
                     p.path.c_str());
        return;
    }

    p.enabled = true;
    write_profile_header(p.file);
    std::fflush(p.file);
    std::atexit(finish_profile_at_exit);
    std::fprintf(stderr, "[kh:widescreen] profiling to %s\n",
                 p.path.c_str());
}

void begin_profile_segment(Profiler& p,
                           const gbarecomp::ExtendedViewFrameState& state,
                           const Decision& decision,
                           std::uint64_t signature) {
    p.segment = {};
    p.segment.active = true;
    p.segment.signature = signature;
    p.segment.start_frame = state.frame_index;
    p.segment.end_frame = state.frame_index;
    p.segment.samples = 1;
    p.segment.first = state;
    p.segment.decision = decision;
    for (unsigned bg = 0; bg < 4; ++bg) {
        p.segment.hofs_min[bg] = state.bghofs[bg];
        p.segment.hofs_max[bg] = state.bghofs[bg];
        p.segment.vofs_min[bg] = state.bgvofs[bg];
        p.segment.vofs_max[bg] = state.bgvofs[bg];
    }
}

void update_profile_segment(ProfileSegment& segment,
                            const gbarecomp::ExtendedViewFrameState& state) {
    segment.end_frame = state.frame_index;
    ++segment.samples;
    for (unsigned bg = 0; bg < 4; ++bg) {
        segment.hofs_min[bg] =
            std::min(segment.hofs_min[bg], state.bghofs[bg]);
        segment.hofs_max[bg] =
            std::max(segment.hofs_max[bg], state.bghofs[bg]);
        segment.vofs_min[bg] =
            std::min(segment.vofs_min[bg], state.bgvofs[bg]);
        segment.vofs_max[bg] =
            std::max(segment.vofs_max[bg], state.bgvofs[bg]);
    }
}

void profile_decision(const gbarecomp::ExtendedViewFrameState& state,
                      const Decision& decision) {
    initialize_profiler();
    Profiler& p = profiler();
    if (!p.enabled || !p.file) return;

    const std::uint64_t signature = decision_signature(state, decision);
    const bool frame_rewound = p.segment.active &&
                               state.frame_index < p.segment.end_frame;
    if (!p.segment.active || p.segment.signature != signature ||
        frame_rewound) {
        flush_profile_segment(p);
        begin_profile_segment(p, state, decision, signature);
        return;
    }

    update_profile_segment(p.segment, state);
}

void finish_profile_at_exit() {
    finish_widescreen_profile();
}

}  // namespace

std::uint8_t extended_view_policy(
    const gbarecomp::ExtendedViewFrameState& state) {
    const Decision decision = evaluate(state);
    trace_decision(state, decision);
    profile_decision(state, decision);
    return decision.margins;
}

void flush_widescreen_profile() {
    Profiler& p = profiler();
    flush_profile_segment(p);
    if (p.file) std::fflush(p.file);
}

void finish_widescreen_profile() {
    Profiler& p = profiler();
    flush_profile_segment(p);
    if (p.file) {
        std::fclose(p.file);
        p.file = nullptr;
    }
    p.enabled = false;
}

}  // namespace khrecomp
