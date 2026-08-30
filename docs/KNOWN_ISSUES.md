# KNOWN_ISSUES — Bugs, limitations and the honest state of each

Living catalog of known issues. **Required reading** before using the project
or before opening an issue on GitHub: much of what looks like a bug is already
a known, documented (and in some cases accepted) limitation.

Each entry has an identifier, severity, status, and (where applicable) the log
evidence.

---

## Critical / Audio

### LP-001 — [FIXED] Host audio endpoint was mono S16
- **Severity:** medium (audible/output-device limitation, not a break).
- **Description:** the host output path used to open SDL/WASAPI as `mono S16`
  at 65,536 Hz.
- **Fix:** the host device is now opened as 65,536 Hz stereo S16. The canonical
  GBA mixer still produces the same verified mono sample stream internally, and
  `HostWindow` expands it to dual-mono left/right frames at presentation time.
  This preserves existing audio-diff/oracle semantics while exposing a stereo
  endpoint to Windows mixers and capture devices.
- **Status:** fixed for the host output format. True hardware-style stereo
  panning/routing remains separate accuracy work in the shared GBA audio model.

### LP-002 — [CLOSED / SUPERSEDED] Slightly accelerated BIOS chime timing
- **Severity:** low historical validation artifact.
- **Description:** an older mGBA-based BIOS-chime comparison reported 12
  sample-level differences and a subjective "slightly fast" presentation.
- **Current evidence:** the later NanoBoyAdvance audio burndown compares the
  BIOS chime against a cycle-accurate oracle and reports the stream
  drift-GREEN: -1 sample lag, Pearson `r=0.9906`, all 8 onsets matched, max
  onset error below 5 ms, and pitch error below 6 cents. The old mGBA sample
  delta is therefore no longer tracked as a KHRecomp user-facing defect.
- **Status:** closed for KHRecomp. Do not change FIFO/sample-event ordering
  just to chase the old 12-sample mGBA delta unless a fresh oracle run exposes
  a real audible or state-affecting regression.

---

## Stability / Runtime

### KN-001 — "terminate called without an active exception" when closing the window
- **Severity:** low (only on close; does not corrupt save).
- **Description:** when closing the window in some scenarios, the runtime
  emits `terminate called without an active exception` (unhandled C++
  exception) in the logs. The process still exits.
- **Evidence:** present in 5 logs (terminate at shutdown).
- **Root cause (fixed):** two joinable-`std::thread` destruction hazards
  were left on exit paths:
  1. The guest-PC sampler (`runtime_bus_bridge.cpp`) kept a static
     `std::thread` whose join was registered via `std::atexit` at runtime.
     Per C++ `[basic.start.term]`, atexit handlers run *after* the
     destructors of statics whose init completed before registration, so
     the join ran too late — the joinable-thread destructor fired
     `std::terminate` first (and the exit histogram dump would also have
     read the destroyed map). Replaced with an RAII holder whose
     destructor joins during static destruction; the histogram now dumps
     from inside the thread loop at exit.
  2. Five early-return paths in `run_game` (input-record/replay
     validation errors) skipped `overlay_loader_shutdown()`, leaving the
     static overlay-compiler worker joinable at process exit → the same
     terminate. All five now shut the loader down before returning.
- **Status:** fixed (join ordering corrected + all exit paths covered).
  Re-check with a `GBARECOMP_SAMPLE` run and with invalid
  `GBARECOMP_INPUT_RECORD`/`GBARECOMP_INPUT_REPLAY` values; the shutdown
  should be clean in both cases.

### KN-002 — Call-return stack overflow (rare cold soak)
- **Severity:** medium (rare).
- **Description:** in early cold soaks, occasionally
  `generated call-return stack overflow` appeared when a recursive
  BIOS/intro dialog overflowed the runtime's call-return stack.
- **Status:** mitigated with the larger call-return stack; **not reproduced**
  in the current Release build. Monitor.

### KN-003 — Busy-spin hang (MC-HP-002 legacy)
- **Severity:** low (described, not reproduced in the current build).
- **Description:** "busy-spin hang" bug class in certain RAM regions,
  historically documented (MC-HP-002). No occurrence in the current Release.
- **Evidence:** old diagnostic file (`hang_dump`).

---

## Self-heal / Coverage — honesty

### LOSGEND — Coverage reported as NOT_STATIC (by design)
- **Severity:** it is a **feature**, not a bug.
- **Description:** the runtime refuses `STATIC` while **any** PC was
  interpreted or served from cache in this session. The `NOT_STATIC` label
  does not mean the port is broken — it means the project holds itself to
  honesty.
- **Proof that the ROM is 100% native:** with `GBARECOMP_STRICT_STATIC=1` the
  runtime aborts on the first unmapped PC. The only observed abort is
  `pc=0x02038D48` (EWRAM). **No ROM address (`0x08...`) aborts** — the entire
  ROM is covered by AOT precompilation.
- **Real value (20,000-frame warm soak, run 2026-08-03):**
  `dispatch_misses=13` (all EWRAM/IWRAM, none ROM), `interpreted_insns=4842`
  out of `native_calls=788411` (0.6%), `healed_native=3377`, `failed=0`,
  `exit=0`.
- **Technical note:** the 13 misses are **dynamic RAM code** the game itself
  generates at runtime (EWRAM/IWRAM) — impossible to precompile in any
  recompiler (FireRedLeafGreenRecomp, EmeraldRecomp etc. recompile this
  on the fly the same way).

### HE-001 — Heal failures in partial cache (`failed=3–8`)
- **Severity:** low.
- **Description:** in runs with a partially populated disk cache (cold
  client), there may be `failed=3–8` in the IWRAM region. The runtime re-heals
  and continues.
- **Status:** benign — a hot cache rises to `failed=0` (verified in the final
  soaks).

---

## Expanded view — partial game coverage

### WS-001 — [OPEN / ACCEPTED LIMITATION] 284×160 surface is safe, but authentic KH widescreen is incomplete
- **Severity:** enhancement limitation; native gameplay is unaffected.
- **Implemented:** KHRecomp opts into a 284×160 logical surface, clamps larger
  requests, preserves the central 240×160 image exactly and applies a per-frame
  fail-closed scene policy.
- **Current coverage:** the first 3,000 campaign frames use 256-pixel tilemaps
  or affine/bitmap modes, and OBJ-enabled scenes are now explicitly refused
  until KH-specific coordinate/culling behavior is validated. Both margins
  remain black for those scenes; no stale/wrapped VRAM or unverified OBJ
  placement is exposed.
- **Status:** accepted limitation, not fixed. Remaining work is KH-specific
  camera, tile-streaming, room-boundary, mode-1/3, OBJ and culling support. See
  `docs/WIDESCREEN.md`.

---

## Accessibility — work in progress

### A11-001 — [OPEN / NATIVE ACCEPTANCE PENDING] Windows NVDA/SAPI speech backend stack
- **Implemented:** the global Shift+A hotkey and automatic reader now use one
  coordinator with direct NVDA Controller Client, optional Prism, and system
  SAPI backends. `GBARECOMP_A11Y_BACKEND=auto` tries direct NVDA first, Prism
  second, then SAPI; explicit `nvda`, `prism`, `sapi`, and `off` modes are
  available for diagnosis.
- **Packaging:** no NVDA client is vendored. Place an architecture-matching
  `nvdaclient.dll` / `nvdaControllerClient.dll` beside the executable (or set
  `GBARECOMP_NVDA_CLIENT_DLL`). SAPI is loaded only from Windows System32.
- **Status:** open until a real Windows run proves audible output through both
  direct NVDA and system SAPI. Implementation, Linux/no-Prism builds, parser
  tests, and Windows branch syntax checks are complete, but syntax coverage is
  not the same as user-facing assistive-tech acceptance. Use
  `KHRecompA11yProbe.exe` before the game.

### A11-002 — [OPEN / ACCEPTED LIMITATION] Automatic text reader (Phase 2) is partial
- **Implemented:** a source-string observer chains the translated
  function-entry hook, resolves ROM/RAM pointers safely, decodes Latin-1 to
  UTF-8 and suppresses repeated announcements. The pinned EU runner contains a
  verified call-site default and announces `Select a file to use.` on the file
  screen.
- **Fallback implemented:** the visible text-background decoder supports
  modes 0/1, all regular map sizes, scrolling, flips, 4/8-bpp glyph hashes,
  stable-frame debounce and diagnostic traces.
- **Phase 2D implemented:** exact per-game source rules now constrain PC,
  register, pointer shape and codec; the KH European codec accepts embedded
  flow controls and Windows-1252 punctuation. Rebindable review keys provide
  repeat/current-screen/status/help and a 64-entry previous/next history.
- **Phase 2E/2F/2G/2H semantic coverage:** exact observers now announce the
  File 1/File 2 cursor, the five-entry European language selector, the
  title-screen `Press Start` action, and the verified empty-save `New Game`
  selection. The New Game rule follows a scene-owned child pointer and uses a
  relative activity guard; only value 0 is named, so save-bearing variants fail
  closed instead of receiving guessed labels.
- **Phase 2I–2O coverage:** visible OAM dialogue/tutorial text now fails closed on
  unknown glyphs and waits for reviewed completion invariants; Phase 2M adds a
  generic read-only numeric EWRAM observer with burst coalescing and
  transition-only tracing. Phase 2N verifies KH's European current/max HP
  fields from guest code and adds focus-free `Shift+V`. Phase 2O defines the
  opt-in combat narration policy (damage/heal deltas, <=25% critical threshold,
  depleted cue, silent initial baseline) and makes numeric speech non-interrupting.
- **Still open:** archived real-combat replay acceptance, enemy/target state, additional
  dialogue/menu call sites, the complete KH glyph map, additional post-Start
  title choices with a valid save, confirmation screens, pause, deck/card and
  combat screens, and broad in-game validation. History/current-screen
  fallback must not be described as selected-item support.
- **User-facing guard:** `Shift+S` status and `Shift+H` help now explicitly say
  coverage is partial and verified screen by screen, so a working NVDA/SAPI
  backend cannot be mistaken for full-game accessibility.
- **Discovery tools:** use `GBARECOMP_A11Y_SOURCE_TRACE=<path>` with
  `GBARECOMP_A11Y_SOURCE_AUTO=1` for source candidates, or
  `GBARECOMP_A11Y_DUMP` / `GBARECOMP_A11Y_TRACE` for tile mapping.
  `GBARECOMP_EWRAM_DUMP=<path>` captures final EWRAM for exact-field discovery.
  `GBARECOMP_A11Y_ENTRY_TRACE=<path>` plus its START/END frame bounds produces a
  sorted callback histogram without unbounded per-call logging.
  `GBARECOMP_SAVE_STATE_AT_EXIT=<path>` saves a clean deterministic resume point
  for a deeply nested screen.
  Auto source scanning is intentionally noisy and is not the play-mode default.

---

## Shared GBA engine accuracy — work in progress

### GBA-001 — [OPEN / ACCEPTED LIMITATION] Hardware-accuracy burndown still has engine gaps
- **Severity:** medium for cross-game/hardware-exact claims; normal KH play is
  guarded by the current KH validation matrix.
- **Implemented:** the shared engine has strong ARM/THUMB semantics coverage,
  faithful open-bus fixes, cycle-driven PPU/timer/audio stepping, a
  self-heal/coverage honesty report, and the NanoBoyAdvance audio-drift
  comparator used to close the old BIOS-chime artifact.
- **Still open:** dynamic `WAITCNT` and GamePak prefetch timing, a hardware
  test-ROM harness, absolute timestamp ordering for interrupt/event timing,
  DMA cycle-stealing follow-ups, sub-scanline PPU raster effects, mosaic,
  bitmap modes 3/4/5, PSG per-channel captures, hardware stereo routing, RTC
  determinism and PSG savestate serialization.
- **Status:** accepted limitation, not fixed. Do not describe the shared engine
  as globally hardware-accurate or all axes GREEN. See
  `gbarecomp/GBA_ACCURACY_BURNDOWN.md` for the per-axis source of truth.

---

## HONEST roadmap to "100% static native"

**Current state (2026-08-03): ROM already 100% AOT, proven by `STRICT_STATIC`**
(the only abort is in RAM; zero aborts in `0x08...`). What remains is the
game's dynamic RAM code, which is already recompiled on the fly with
`failed=0`.

1. ✅ Close the ROM `dispatch_misses` — **done**: 3,275 `extra_func` in
   `game_static.toml`; zero ROM misses observed.
2. Keep monitoring the on-the-fly recovered IWRAM/EWRAM: reducing the 13
   dynamic RAM misses remains ongoing work (identify stable handlers and move
   them to AOT when possible), but it will never be zero — runtime RAM code is
   inherent to the GBA.
3. Instrument `GBARECOMP_STRICT_STATIC` in CI to **prove** (with each release)
   that no ROM PC is bridged — the real, achievable goal.

Always-standing caveat: game-generated dynamic RAM code can never be literal
static AOT — it is always recompiled on the fly. That is inherent to the GBA,
not a limitation of this project.
