#include <cstdio>
#include <cstdlib>

#include "kh_widescreen.h"

namespace {

using gbarecomp::ExtendedViewFrameState;
using gbarecomp::ExtendedViewMarginBoth;
using gbarecomp::ExtendedViewMarginNone;

[[noreturn]] void fail(const char* message) {
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}

ExtendedViewFrameState base_state() {
    ExtendedViewFrameState state;
    state.view_width = 284;
    state.extra_left = 22;
    state.extra_right = 22;
    state.dispcnt = 0x0300;  // mode 0, BG0 + BG1 enabled
    state.bgcnt[0] = static_cast<std::uint16_t>((24u << 8) | (1u << 14));
    state.bgcnt[1] = static_cast<std::uint16_t>((26u << 8) | (1u << 14));
    return state;
}

void expect(const ExtendedViewFrameState& state, std::uint8_t expected,
            const char* label) {
    const std::uint8_t actual = khrecomp::extended_view_policy(state);
    if (actual != expected) {
        std::fprintf(stderr, "%s: expected mask %u, got %u\n", label,
                     static_cast<unsigned>(expected),
                     static_cast<unsigned>(actual));
        std::exit(1);
    }
}

}  // namespace

int main() {
    ExtendedViewFrameState state = base_state();
    expect(state, ExtendedViewMarginBoth, "wide mode-0 tilemaps");

    state = base_state();
    state.view_width = 240;
    expect(state, ExtendedViewMarginNone, "native view");

    state = base_state();
    state.dispcnt |= 0x0080;
    expect(state, ExtendedViewMarginNone, "forced blank");

    state = base_state();
    state.dispcnt = static_cast<std::uint16_t>(state.dispcnt | 0x0001);
    expect(state, ExtendedViewMarginNone, "affine mode");

    state = base_state();
    state.dispcnt = static_cast<std::uint16_t>(
        (state.dispcnt & ~0x0007u) | 0x0003u);
    expect(state, ExtendedViewMarginNone, "bitmap mode");

    state = base_state();
    state.dispcnt |= 0x2000;
    expect(state, ExtendedViewMarginNone, "WIN0 scene");

    state = base_state();
    state.dispcnt |= 0x1000;
    expect(state, ExtendedViewMarginNone, "OBJ scene");

    state = base_state();
    state.bgcnt[1] &= static_cast<std::uint16_t>(~(3u << 14));
    expect(state, ExtendedViewMarginNone, "narrow enabled BG");

    state = base_state();
    state.bgcnt[0] = static_cast<std::uint16_t>((31u << 8) | (1u << 14));
    expect(state, ExtendedViewMarginNone, "invalid 64x32 screenblock span");

    state = base_state();
    state.bgcnt[0] = static_cast<std::uint16_t>((29u << 8) | (3u << 14));
    expect(state, ExtendedViewMarginNone, "invalid 64x64 screenblock span");

    state = base_state();
    state.dispcnt = 0;
    expect(state, ExtendedViewMarginNone, "no BG");

    std::puts("kh_widescreen_policy_tests: PASS");
    return 0;
}
