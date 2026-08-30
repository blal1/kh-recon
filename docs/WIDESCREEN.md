# Widescreen / expanded view — Kingdom Hearts: Chain of Memories

## Status

**Phase 3A implemented on 2026-08-05. Phase 3B observability implemented later
the same day.** The faithful 240×160 path remains the
startup/default configuration. KHRecomp now advertises an opt-in 16:9 logical
surface of **284×160** through the shared gbarecomp expanded-view capability.

The feature is deliberately fail-closed. KHRecomp renders the added 22-pixel
margin on each side only when the current display state proves that every
enabled background is a regular mode-0 text background backed by a genuine
512-pixel-wide tilemap, no WIN0/WIN1/OBJ-window mask is active, and the OBJ
layer is disabled. Every other scene is pillarboxed in black.

This is an infrastructure and safety milestone, not a claim that the whole game
has authentic widescreen content yet. The opening path observed during the
current campaign uses 256-pixel tilemaps and affine/bitmap display modes, so it
correctly remains pillarboxed.

## User controls

The total logical width may be selected with one of the following:

```text
--view-width 284
GBARECOMP_VIEW_WIDTH=284
[video]
view_width = 284
```

The compatibility spelling `--widescreen 22` or
`GBARECOMP_WIDESCREEN=22` maps to `240 + 2×22 = 284`.

Use `--view-width 240` to force the faithful GBA presentation. Requests above
284 are clamped to 284 for this game. A stale widescreen preference cannot
expand a runner that has not opted in through `RunOptions::max_view_width`.

For discovery builds, `GBARECOMP_KH_WS_TRACE=1` logs only display-policy
transitions, for example whether a scene rendered margins or was pillarboxed and
why.

Phase 3B adds a default-off, behavior-neutral CSV profiler:

```text
GBARECOMP_KH_WS_PROFILE=kh_widescreen_profile.csv
```

Using the value `1` selects the default filename
`kh_widescreen_profile.csv`. The profiler groups consecutive frames with the
same display/policy signature instead of writing one row per frame. Each row
records the frame span, policy result and reason, display mode, enabled BGs,
window state, every `BGCNT`, and the minimum/maximum horizontal and vertical
scroll observed for each BG. It flushes on a signature transition, a frame
counter rewind such as save-state restore, and normal process exit.

The profiler never changes the authorization mask, PPU state or framebuffer.
It is intended to identify stable gameplay camera/tile-streaming invariants
before any KH-specific ROM-read or OBJ-coordinate hook is enabled.

Summarize a capture with:

```text
python tools/analyze_widescreen_profile.py kh_widescreen_profile.csv
```

The analyzer reports policy/reason coverage weighted by captured frames and the
longest spans with their per-BG scroll ranges. It does not classify a span as
correct; it only prioritizes evidence for manual room-boundary review.

## Implementation

KHRecomp supplies:

- `RunOptions::max_view_width = 284`;
- `RunOptions::widescreen_view_width = 284`;
- a game-owned `extended_view_policy` callback in
  `src/kh_widescreen.{h,cpp}`.

The shared runtime snapshots the completed-frame index, `DISPCNT`,
`BGCNT0..3`, `BGxHOFS`, `BGxVOFS`, `WIN0H`, `WIN1H`, `WIN0V`, `WIN1V`,
`WININ`, `WINOUT`, width and margin geometry immediately before scanline 0 is
rendered. The callback returns a left/right authorization mask. Any side not
authorized is painted black by the PPU. Native 240×160 rendering never
consults the callback.

The conservative KH policy currently authorizes both margins only when:

1. the logical width is above 240;
2. forced blank is off;
3. display mode is mode 0;
4. WIN0, WIN1 and OBJ-window are disabled;
5. at least one regular background is enabled;
6. OBJ rendering is disabled;
7. every enabled background is 64 tiles / 512 pixels wide; and
8. its complete screenblock span fits inside VRAM screenblocks 0–31.

## Validation

The following checks passed on the pinned European ROM:

- `kh_widescreen_policy_tests`;
- `ppu_smoke_tests`;
- `presentation_layout_tests`;
- `kh_widescreen_profile_tests`;
- full Linux `KHRecomp` compilation;
- 1,000-frame native and 284×160 campaign runs with `failed=0`;
- the wide run's central 240×160 crop was byte-for-byte identical to the native
  screenshot;
- both 22-pixel margins were uniformly black in the unsupported scene;
- a requested width of 999 was clamped to 284.

A 3,000-frame campaign completed in both native and 284×160 modes at the same
guest PC (`0x030036A0`), the same cumulative cycle count (`291230927`) and
`failed=0`. Both runs emitted the historical MC-HP-002-class watchdog once and
then recovered, confirming that warning is not introduced by expanded view.
No scene authorized margin rendering during those 3,000 frames: the observed
opening path used 256-pixel tilemaps or unsupported affine/bitmap modes and was
therefore correctly pillarboxed.

Phase 3B additionally validates that consecutive frames are aggregated into a
single CSV segment, scroll ranges are preserved, and a policy transition to a
native-window scene closes the prior segment and records the fail-closed reason.
The existing accessibility, PPU and presentation tests remain green after the
larger frame-state snapshot was added.

## Accepted limitation / remaining Phase 3 work

The issue is intentionally **not closed** as "authentic KH widescreen". The
current feature is a safe 284×160 presentation surface plus a fail-closed
authorization policy. It does not yet widen KH's real gameplay camera, room
streaming, OBJ placement or culling.

Authentic gameplay margins require KH-specific content work rather than more
shared-PPU plumbing:

1. collect profiles through representative gameplay, menus, battles, room
   boundaries and transitions, then identify the gameplay camera and
   scene-state invariants from those spans;
2. widen or replace the game's 256-pixel tilemap rings without changing the
   native path;
3. extend tile streaming into both margins and clamp it at room boundaries;
4. handle mode-1 affine and mode-3 bitmap scenes where appropriate;
5. validate object coordinates, spawn/culling ranges and transition windows;
6. pillarbox every unsupported menu, cutscene and transition;
7. prove the 240×160 center remains byte-identical with widescreen both off and
   on.

The Pokemon-specific `GBARECOMP_WS_WIP` sidecar remains separate, WIP-gated and
is not used as a correctness layer for KH.

## No-BIOS HLE decision

The separate no-dump BIOS tier remains **deferred and unplanned**. Completing it
would require full timing-sensitive SWI coverage, an HLE IRQ entry path and a
BIOS-region/open-bus policy or a redistributable replacement BIOS. The current
HLE-on-LLE and LLE paths already cover the gameplay objective with the best
fidelity. Revisit only if distribution without a user-supplied BIOS becomes a
real requirement. See `gbarecomp/ENHANCEMENTS.md` for the full tradeoff record.
