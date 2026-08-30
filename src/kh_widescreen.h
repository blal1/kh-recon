#pragma once

#include <cstdint>

#include "runtime.h"

namespace khrecomp {

// Conservative Kingdom Hearts: Chain of Memories policy for the shared
// expanded-view renderer. It authorizes only text-background scenes whose
// enabled tilemaps are genuinely 512 pixels wide and have no native window
// masks or active OBJ layer. Everything else pillarboxes through the runtime's
// fail-closed policy.
std::uint8_t extended_view_policy(
    const gbarecomp::ExtendedViewFrameState& state);

// Discovery-only CSV profiler. It is inert unless
// GBARECOMP_KH_WS_PROFILE is set, and never changes the policy result or the
// framebuffer. The explicit finish seam exists for deterministic tests; real
// runs also flush it automatically at process exit.
void flush_widescreen_profile();
void finish_widescreen_profile();

}  // namespace khrecomp
