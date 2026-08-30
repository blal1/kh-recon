# Implementation progress — 2026-08-09

## Test-suite continuation (2026-08-09)

Replaced the three remaining stub test binaries with real suites and
corrected stale roadmap claims:

- `tests/timers/test_main.cpp` (was a stub) — full `GbaIo` timer suite:
  prescalers 1/64/256/1024, enable-edge reload, overflow reload + IRQ
  pending, IRQ-enable gating, per-timer IF bits, disable/freeze,
  reload-while-running, cascade no-tick, `cycles_until_next_timer_event`,
  multiple overflows + re-fire after acknowledge, live counter reads.
- `tests/irq/test_main.cpp` (was a stub) — interrupt-controller suite:
  `request_irq` bit set, IE/IME gating, masked IE∩IF intersection,
  16-bit and byte-wise (BIOS STRB) write-1-to-clear, all 14 IRQ source
  bits round-trip, IE/IF independence, SIO-completion Serial IRQ.
- `tests/thumb/test_main.cpp` (was a stub) — all 19 THUMB formats through
  `ThumbDecoder` + interpreter: shift-by-imm, add/sub (reg + imm3),
  ALU imm8, all 16 fmt-4 ALU ops incl. shift-by-register and NEG,
  hi-reg ADD/MOV/BX, PC-relative LDR (with `(PC+4)&~3`), register/imm
  offset LDR/STR/B/H/SB/SH, SP-relative, ADD Rd,PC|SP, ADD/SUB SP,
  PUSH/POP, LDMIA/STMIA, Bcc taken + fallthrough, SWI, B, BL pair
  (LR `(pc+2)|1`, partial-target decode fields).
- `tests/armv4t/test_main.cpp` (was a stub) — ARM-mode suite through
  `ArmDecoder` + interpreter: rotated immediates, shifted-reg and
  reg-shifted-by-register operand2, S-bit flag updates, conditional
  execution (taken + fallthrough), LDR/STR (imm + scaled-reg offset,
  pre/post-indexed, writeback, unaligned byte-rotate), LDRB/STRB,
  LDRH/STRH, LDRSB/LDRSH, LDM/STM IA/IB/DA/DB + writeback + PC load,
  LDM `^` exception return (SPSR restore), STM S-bit user-mode bank,
  MUL/MLA/UMULL/SMULL, SWP/SWPB, MRS/MSR (register + immediate, field
  masks), B / BL link, BX interworking, SWI, PC-visible +8 pipeline
  semantics, and decoder-level field checks.
- CMake: `timer_tests`/`irq_tests` moved to
  `add_gbarecomp_runtime_stack_test` (they drive `GbaIo`, so they need
  the same runtime-stack link as `bus_tests`/`dma_tests`; the previous
  bare `gbarecomp_gba` link left `runtime_arm` symbols unresolved).
- `gbarecomp/docs/ROADMAP.md` Phase 1: marked multiply-long, MLA,
  LDM/STM `^`, MRS/MSR, SWP as implemented — the interpreter has had
  these since the oracle lockstep work; the roadmap list was stale.

Validation (MSYS2 mingw32-make build):

- `timer_tests` — all checks passed
- `irq_tests` — all checks passed
- `thumb_tests` — all checks passed
- 24/24 test binaries pass, including `interpreter_smoke`,
  `decoder_smoke`, `armv4t_tests`, `bus_tests`, `dma_tests`,
  `gpio_tests`, `rtc_tests`, `codegen_tests`, and all a11y/PPU/
  presentation/recompile/heal-gate suites.

## Completed in this continuation

- Extracted and audited the supplied project archive.
- Corrected the accessibility dump's background-enable test: BG visibility is
  read from `DISPCNT` bits 8–11, not `BGCNT` bit 7.
- Added accurate frame numbers, visible grids and tile-shape hashes to the dump.
- Implemented `A11yTextReader` with map-size, scroll, flip and 4/8-bpp support,
  stable-frame detection, repeat suppression and reloadable glyph maps.
- Integrated accessibility servicing into windowed, present-in-place and
  headless frame paths.
- Made Prism Windows-only at build time and supplied a non-Prism stub for
  offline/Linux builds.
- Added `GBARECOMP_BUILD_RECOMPILER=OFF` for offline runtime-only configuration.
- Implemented `A11ySourceTextReader`, including safe ROM/EWRAM/IWRAM pointer
  resolution, one-level string-table dereference, UTF-8 conversion, filtering,
  repeat suppression, tracing and hook chaining.
- Added a conservative KH CoM EU call-site rule at `0x0805E924`.
- Added source-reader and tile-reader unit tests.

## Validation performed

- Full Linux `KHRecomp` target builds successfully.
- `a11y_text_reader_tests`: pass.
- `a11y_source_reader_tests`: pass, including hook chaining and pointer-table
  resolution.
- 1,000-frame deterministic campaign run exits with status 0 and emits exactly:

```text
accessibility_text frame=896 source=source text="Select a file to use."
```

## Next implementation targets

1. Trace and validate the title/confirmation menu after language selection,
   then pause, deck/card and combat menus with the same exact-owner discipline.
2. Build the KH glyph hash map for generated numbers and strings assembled in
   RAM.
3. ~~Pair semantic focus labels with value/help text without reading transient
   internal assignments.~~ *(done — Phase 2P, 2026-08-09)*
4. Run the native speech acceptance matrix on Windows with
   `KHRecompA11yProbe.exe`: direct NVDA client, forced system SAPI, optional
   Prism fallback, then the in-game Shift+A and automatic-text paths.


## Accessibility Phase 2C — native Windows speech backends (completed 2026-08-05)

- Added direct dynamic loading of `nvdaclient.dll` and the official
  `nvdaControllerClient*.dll` names, with no import-library or build-time DLL
  requirement.
- Added a system-only SAPI backend that activates `SAPI.SpVoice` through COM;
  no local `sapi.dll` is accepted.
- Added `GBARECOMP_A11Y_BACKEND=auto|nvda|sapi|prism|off` and
  `GBARECOMP_NVDA_CLIENT_DLL=<path>`.
- Kept Prism as an optional compatibility fallback behind
  `GBARECOMP_ENABLE_PRISM`; direct NVDA and SAPI still compile when Prism is
  disabled.
- Added `KHRecompA11yProbe.exe` on Windows to test speech independently from
  ROM/BIOS startup.
- Added `a11y_backend_config_tests` and preserved the source/tile reader tests.

Validation in the available environment:

- full Linux `KHRecomp` target links;
- a second build with `GBARECOMP_ENABLE_PRISM=OFF` links and passes the relevant
  tests;
- backend parser, source reader, tile reader, widescreen policy/profiler, PPU,
  and presentation tests pass;
- a deterministic 1,000-frame run still announces only
  `Select a file to use.` and exits with `failed=0`;
- Windows-only code paths were syntax-checked against compatibility headers.

Not yet claimed: an actual Windows link/run or audible NVDA/SAPI acceptance.
The probe target is the reproducible acceptance tool for that host test.

## Phase 3A — expanded view (completed 2026-08-05)

- Kept the no-BIOS HLE tier deferred as documented; no behavior or default was
  changed in the BIOS path.
- Opted KHRecomp into the shared expanded-view surface with a validated maximum
  of 284×160 while preserving 240×160 as the default.
- Added a per-frame, game-owned left/right margin policy seam to the runtime.
- Implemented KH's conservative policy: only mode-0 scenes whose every enabled
  BG is a valid 512px tilemap and which use no native window masks may render
  margins. All other scenes pillarbox.
- Added `GBARECOMP_KH_WS_TRACE=1` transition diagnostics and policy unit tests.
- Verified the wide run's central 240×160 image is pixel-identical to native at
  frame 1,000 and that unsupported margins are fully black.
- Verified requests above 284 clamp to the game maximum.

See `docs/WIDESCREEN.md` for design, commands, test evidence and remaining
camera/tile-streaming work.

## Phase 3B — expanded-view scene profiler (completed 2026-08-05)

- Extended the game-policy frame snapshot with the completed-frame index,
  BG0–BG3 scroll registers and all four native window-boundary registers.
- Added `GBARECOMP_KH_WS_PROFILE=<path.csv>` as an opt-in, output-neutral
  discovery profiler. `=1` uses `kh_widescreen_profile.csv`.
- Aggregated consecutive frames by display/policy signature rather than emitting
  per-frame noise; each segment records scroll min/max ranges for every BG.
- Flushes segments on display-policy transitions, frame-counter rewinds and
  normal process exit.
- Kept the 240×160 path and the existing fail-closed authorization policy
  unchanged.
- Added `kh_widescreen_profile_tests` and expanded trace lines with frame and
  BG scroll context.
- Added `tools/analyze_widescreen_profile.py` to summarize reason coverage and
  rank the longest spans without external Python dependencies.

Validation:

- full Linux `KHRecomp` target links successfully;
- `kh_widescreen_policy_tests`: pass;
- `kh_widescreen_profile_tests`: pass;
- `ppu_smoke_tests`: pass;
- `presentation_layout_tests`: pass;
- `a11y_text_reader_tests`: pass;
- `a11y_source_reader_tests`: pass.

The supplied source package contains no ROM or BIOS, so this phase does not
claim a representative gameplay profile yet. The next run on the pinned EU ROM
should collect the CSV through normal rooms, battles, menus and room boundaries;
that evidence decides which camera/tile-streaming patch, if any, is safe to
implement next.

## Accessibility Phase 2D — KH text codec and keyboard review (completed 2026-08-05)

- Added game-owned source rules that identify the exact function PC, argument
  register, direct/indirect pointer shape and text encoding. KH's verified
  prompt now uses `0x0805E924 / R0 / indirect / KhComEuropean`, avoiding broad
  R0–R3 inspection in normal play.
- Added the KH European text codec. Embedded low-byte flow controls become word
  boundaries, Windows-1252 punctuation is normalized, and `0x9C` is decoded as
  `œ`. This was unit-tested with a control-coded multilingual dialogue string.
- Fixed accessibility re-enable so Shift+A reapplies the game-owned rules after
  environment reload instead of silently reverting to broad discovery behavior.
- Added a bounded 64-entry game-text review history with consecutive duplicate
  collapse.
- Added rebindable host-only controls: Shift+R repeat, Shift+T current screen,
  Shift+H help, Shift+S accessibility status, Shift+V verified numeric game
  values, and Shift+PageUp/PageDown history navigation.
  These controls never modify GBA KEYINPUT or guest memory. On Windows they are
  also polled focus-free with rising-edge detection, so NVDA or another focused
  application does not block review and held chords do not repeat.
- Added immediate non-mutating tile review for Shift+T. Until the complete KH
  glyph map exists, it falls back honestly to the newest intercepted source
  text rather than claiming selected-item knowledge.
- Added `a11y_review_history_tests` and expanded source/tile reader tests.

Validation:

- full Linux `KHRecomp` target links;
- eight focused accessibility/widescreen/PPU/presentation tests pass;
- all four accessibility tests also pass with Prism disabled;
- the deterministic 1,000-frame campaign still announces exactly
  `Select a file to use.` at frame 896 and exits with `failed=0`;
- a 1,500-frame KH-codec discovery run exits with `failed=0` and demonstrates
  that full control-coded dialogue strings can now be decoded, but no new
  dialogue call-site is enabled until its pointer invariant is verified.

Not yet claimed: real Windows keyboard/NVDA acceptance for the new review
hotkeys, a complete KH glyph map, or true selected-item/focus semantics.

## Accessibility Phase 2E — semantic file-menu focus (completed 2026-08-05)

- Added the generic game-owned `A11yFocusRule` seam. Each rule is gated by an
  exact translated guest function PC and reads a 1/2/4-byte selection value
  relative to a verified guest base register. It is a host-only observer and
  never writes RAM, KEYINPUT, timing, or PPU state.
- Verified the European KH file-selection invariant with deterministic input
  replay and a generated-code write watchpoint: callback `0x080E820C`, scene
  object in R0, selection byte at `R0 + 0x33E`, writer `0x080E819A`, values
  `0 = File 1` and `1 = File 2`.
- Added initial-focus, changed-focus, scene-reentry and invalid-transition
  handling. Repeated callbacks are silent while the selected value is stable.
- Collapsed multiple internal assignments in one frame to the final semantic
  value and compared it with the last value actually spoken, preventing a
  temporary 0→1→0 update from producing a false announcement.
- Integrated source and focus output into the existing speech/history path.
  Source text, focus text and tile fallback remain independently identified in
  deterministic logs.
- Reapplied focus rules after Shift+A environment reload, alongside the Phase
  2D source rules.

Validation:

- full Linux `KHRecomp` build links with Prism enabled and disabled;
- eight focused accessibility/widescreen/PPU/presentation tests pass;
- all four accessibility tests pass in the no-Prism build;
- a deterministic 1,020-frame Down/Up replay announces the prompt, initial
  File 1 focus, File 2 after Down and File 1 after Up, with no intervening
  focus flood and `failed=0`.

Not yet claimed: semantic focus for any menu other than file selection, full
KH dialogue/card/numeric coverage, or real Windows/NVDA listening acceptance.

## Accessibility Phase 2F — semantic language-menu focus (completed 2026-08-06)

- Extended `A11yFocusRule` with `RegisterRelative` and `Absolute` address
  modes. Absolute fields remain gated by an exact translated guest callback and
  can require a second absolute activity guard.
- Verified the European first-boot language menu through deterministic replay,
  EWRAM comparison and a generated-code write watchpoint: callback
  `0x08009E10`, selection halfword `0x02033FC0`, writer `0x08009E82`, activity
  byte `0x02033FC4 == 1`, values English/Italiano/Français/Español/Deutsch.
- Confirmed with a framebuffer capture that the guarded initial announcement at
  frame 40 coincides with the fully visible language menu; the unguarded field
  would otherwise be observable during the black/fade-in frames.
- Added `GBARECOMP_EWRAM_DUMP=<path>` as an opt-in final-state discovery dump.
  It writes 256 KiB at shutdown and does not affect guest execution.
- Expanded source-reader tests with inactive-guard silence, absolute initial
  focus, every language transition, stable-value suppression, scene re-entry,
  invalid values and unrelated-callback rejection.

Validation:

- full Linux `KHRecomp` target links;
- eight focused accessibility/widescreen/PPU/presentation tests pass;
- a fresh-cache 1,020-frame four-Down replay announces exactly English,
  Italiano, Français, Español and Deutsch at the verified transitions and exits
  with `failed=0`;
- screenshots prove frame 9 is black while frame 40 contains the complete
  language selector, matching the activity guard.

Not yet claimed: semantic focus for the confirmation/title, pause, deck, card or
combat menus, or audible Windows/NVDA acceptance.

## Accessibility Phase 2G — semantic title action (completed 2026-08-06)

- Added `A11yPresenceRule` for actionable scenes that do not expose a changing
  selection value. Rules remain gated by an exact translated guest callback,
  may use a verified activity guard, announce once on entry, and are silent
  while the callback continues every frame.
- Verified the European title-screen prompt with two cold-cache deterministic
  function-entry windows. Callback `0x080D312E` is continuously present while
  `PRESS START` is visible and absent after Start enters the New Game menu.
- Added the pinned KH rule `0x080D312E -> "Press Start."`.
- Added `GBARECOMP_A11Y_ENTRY_TRACE`, `_START`, and `_END`. The trace is an
  aggregate histogram containing calls, first/last frames and R0-R3 samples;
  it avoids unbounded per-call logs and does not turn on source-pointer scans.
- Expanded source-reader unit coverage with inactive-guard silence, one-shot
  presence announcement, stable-callback suppression and unrelated-callback
  rejection.

Validation:

- full Linux `KHRecomp` target links;
- the source-reader test passes with source, focus and presence rules together;
- a fresh-cache 6,000-frame replay selects English, announces `Press Start.`
  exactly once, accepts Start, reaches the New Game menu and exits with
  `failed=0`;
- no `Press Start.` line is emitted after the title menu transition.

Not yet claimed: semantic selection for the post-Start title menu, confirmation,
pause, deck/card or combat screens, or audible Windows/NVDA acceptance.

## Accessibility Phase 2H — indirect New Game focus (completed 2026-08-06)

- Extended `A11yFocusRule` with a callback-gated register-indirect address
  shape: load a pointer from `R[base] + offset`, then read the focus value at an
  optional displacement from that pointer.
- Added a register-relative activity guard for scene objects whose state and
  cursor ownership are verified together.
- Mapped the empty-save European title menu to callback `0x080D3574`, pointer
  field `R0 + 0x44`, 16-bit cursor value and activity state `R0 + 0x5C == 1`.
- Added only the proven label `0 = New Game`; unverified save-bearing values are
  ignored rather than guessed.
- Set a scene-specific 180-frame re-entry interval after a replay exposed a
  brief callback return on the black transition to file select. The transition
  is now silent, while the first visible menu entry still announces.
- Added `GBARECOMP_SAVE_STATE_AT_EXIT=<path>` to persist an existing runtime
  savestate at normal shutdown for reproducible deep-menu investigations.
- Expanded source-reader tests with pointer resolution, relative guards,
  out-of-range fail-closed behavior and foreign-callback rejection.

Validation:

- the focused source-reader test passes;
- the complete Linux target links;
- a state-resume run announces `New Game selected.` exactly once;
- an A-button replay reaches `Select a file to use.` and `File 1 selected.`
  without a second New Game announcement during the fade;
- both deterministic runs finish with `failed=0`.

Not yet claimed: labels/order for title options present with a valid save,
confirmation, pause, deck/card, combat or full dialogue coverage, or audible
Windows/NVDA acceptance.


## Accessibility Phase 2I — OAM dialogue reconstruction (completed 2026-08-06)

- Added `A11yObjTextReader` and game-owned `A11yObjTextRule` support for games
  that render text as one OAM sprite per glyph.
- Implemented display-oriented 4/8-bpp OBJ signatures with 1D/2D mapping,
  H/V-flip handling, VRAM bounds checks and geometry/palette/priority gates.
- Reconstructed proportional spaces from measured visible-pixel gaps and
  combined one-, two- and three-row dialogue into natural speech order.
- Added an exact completion-marker signature. Automatic speech waits for the
  dialogue advance arrow, eliminating typewriter fragments; `Shift+T` may
  still review a visible partial line.
- Seeded 39 verified European KH glyph shapes from eight consecutive opening
  dialogue boxes. Unknown matching-layout glyphs fail closed.
- Added bounded broad source discovery through
  `GBARECOMP_A11Y_SOURCE_DISCOVERY`, `_START_FRAME` and `_END_FRAME`; normal
  play retains exact source rules.
- Added `a11y_obj_text_reader_tests` covering spacing, completion gating,
  repeat suppression, partial review and unknown-glyph rejection.

Validation:

- full Linux `KHRecomp` target links;
- five focused accessibility tests pass;
- widescreen policy/profile, PPU smoke and presentation-layout tests pass;
- the first line is reconstructed as `Looks like nobody's home.` with
  `source=objects` and `failed=0`;
- a transition replay emits only the two completed lines, never partial text;
- a 1,800-frame replay emits the first eight opening dialogues exactly once and
  exits with `failed=0`.

Not yet claimed: complete KH glyph coverage, later dialogue styles, speaker
names, confirmation/pause/deck/card/combat semantics, or audible Windows/NVDA
acceptance.

## Accessibility Phase 2J — extensible OAM alphabet (completed 2026-08-06)

- Added `GBARECOMP_A11Y_OBJ_UNKNOWN_TRACE=<csv>`. Only complete OBJ-dialogue
  candidates containing unknown signatures are written; the normal reader
  remains fail-closed and never speaks a partial candidate.
- Added `GBARECOMP_A11Y_OBJ_GLYPH_MAP=<tsv>` for runtime-reviewed UTF-8 glyph
  additions and overrides. The file is reloaded with the rest of accessibility
  after Shift+A, supports comments and `\s`, rejects malformed/oversized values,
  and does not require recompiling the game.
- Extended the pinned European built-in map from 39 to 49 verified signatures:
  uppercase C/D/G/H/O/P/U, lowercase p, colon, and em dash.
- Added diagnostic context reconstruction with `{0xSIGNATURE}` placeholders.
  This preserves word/line geometry around an unknown shape while keeping the
  actual speech result empty.
- Added duplicate suppression for unknown candidates and reset it only after a
  genuine blank interval, so repeated callbacks do not flood the trace while a
  later re-entry can still be recorded.
- Expanded `a11y_obj_text_reader_tests` with unknown-trace verification and
  external-map loading without weakening the existing completion and
  fail-closed assertions.

Validation:

- full Linux `KHRecomp` target links without Prism;
- nine focused accessibility/widescreen/PPU/presentation tests pass;
- a 9,500-frame deterministic opening segment emits 24 complete OBJ dialogues,
  including `Look, there's no one—`, with zero unknown rows and `failed=0`;
- a resumed 7,000-frame segment emits six more complete lines, including
  `A promise. Use that card and press on. You will find your friend.` and the
  first Traverse Town line, again with zero unknown rows and `failed=0`;
- total verified coverage in this route is 30 dialogue boxes.

Not yet claimed: a complete full-game alphabet, speaker-name announcements,
other dialogue layouts, pause/deck/card/combat semantics, or audible
Windows/NVDA acceptance.

## Accessibility Phase 2K — mixed-palette tutorial panels (completed 2026-08-06)

- Extended `A11yObjTextRule` with an optional 16-bank palette mask. A zero mask
  retains exact historical matching; non-zero masks permit only explicitly
  reviewed banks.
- Added semantic prefixes that are applied only after a candidate is fully
  decoded, keeping unknown traces faithful to the pixels on screen.
- Made rule selection prefer complete decoded text over a larger fail-closed
  candidate, preventing unrelated unknown OBJ groups from masking valid text.
- Added verified `J` and `+` shapes, taking the built-in KH alphabet from 49 to
  51 signatures.
- Added the first battle-tutorial rule: top-screen 16x16 priority-0 OBJ text in
  palette banks 5 and 6.

Validation:

- `a11y_obj_text_reader_tests` covers mixed banks, semantic prefixing and
  rejection of a non-whitelisted bank;
- nine focused accessibility/widescreen/PPU/presentation tests pass;
- full Linux `KHRecomp` target links without Prism;
- a real savestate emits exactly
  `Tutorial: B Button: Jump Tap the +Control Pad Left or Right twice: Dodge Roll`
  once, with `failed=0`.

Not yet claimed: every tutorial layout, battle-state narration, enemy/target
positioning, HP/card numeric values, or audible Windows/NVDA acceptance.


## Accessibility Phase 2L — settled typewriter tutorial speech (completed 2026-08-08)

- Replayed the Phase 2K tutorial path over a longer window and found a real
  false-positive class: nearby top-screen text and the tutorial itself are
  typewriter-populated, so two unchanged frames can occur between glyph writes.
  The old rule could therefore speak partial strings such as `...this castl...`.
- Added `required_glyph_signature` to `A11yObjTextRule`. A rule can now require
  an exact reviewed visible glyph shape before it is eligible.
- Added `settle_frames` as a per-rule automatic-speech debounce. Zero preserves
  the global historical setting; explicit screen review remains immediate once
  the rule's semantic/display gate is satisfied.
- KH's first movement tutorial now requires the verified `+` control-pad glyph
  (`0x59937DE549DA5C70`) and 60 unchanged frames before automatic speech.
- Expanded `a11y_obj_text_reader_tests` with sentinel rejection, per-rule settle
  override, immediate explicit review, and repeat-suppression assertions.

Validation:

- full Linux `KHRecomp` target links without Prism;
- nine focused accessibility/widescreen/PPU/presentation tests pass;
- a deterministic replay from PPU frame 29420 through 35920 emits exactly one
  tutorial announcement, at frame 32946, with no partial tutorial/narrative
  fragments and `failed=0`;
- a direct 200-frame replay from the saved tutorial state emits the complete
  instruction once after the extended settle window.

Not yet claimed: HP/card numeric values, enemy/target positioning, later
tutorial layouts, or audible Windows/NVDA acceptance. HUD work resumes only
after each field has a similarly verified owner/value invariant.

## Accessibility Phase 2M — numeric HUD observer foundation (completed 2026-08-08)

- Added `A11yValueReader`, a generic read-only observer for exact game-owned
  numeric fields in EWRAM. Rules declare the address, width, accepted ranges,
  optional maximum field, consistency invariant and automatic-speech settle
  window; invalid or inconsistent states fail closed.
- Automatic numeric speech is separately opt-in through
  `GBARECOMP_A11Y_VALUE_AUTO=1`. Rapid transitions are coalesced and only the
  stable final value is announced, so a damage burst cannot create one spoken
  event per intermediate write.
- Added `GBARECOMP_A11Y_VALUE_TRACE=<path>` for transition-only CSV diagnostics.
  The trace operates even when automatic speech is off and records both valid
  and rejected states.
- Numeric speech is lower priority than source text, menu focus, dialogue and
  tutorial OBJ text. It cannot interrupt a higher-value text announcement on
  the same frame.
- `Shift+S` can include the currently valid installed numeric state without
  enabling automatic numeric speech.
- Added a KH European health rule at EWRAM `0x0203A1F2` (current HP) and
  `0x0203A2B8` (maximum HP). The current/max relation is now verified directly
  from guest code: routines at `0x080CE2B6` and `0x080F269E` add a healing
  amount to the first field and clamp it against the second; initialization /
  upgrade code near `0x0801384C` / `0x08013904` initializes and raises the
  second as the maximum. The rule is installed normally for manual review;
  automatic change speech still requires `GBARECOMP_A11Y_VALUE_AUTO=1` until
  a deterministic damage/heal replay validates the desired combat cadence.

## Accessibility Phase 2N — verified health + direct value review (completed 2026-08-08)

- Promoted the KH European health rule from discovery-only to normal
  accessibility installation after verifying the invariant in the game's own
  generated/raw instruction stream rather than relying on external metadata.
- Added `Shift+V` / `[KeyMap] AccessibilityValues` for immediate semantic game
  values. It speaks only the current verified numeric state and does not add a
  review-history entry or touch guest input/state.
- The dedicated value command is focus-free on Windows through the same
  rising-edge `GetAsyncKeyState` path used by the other accessibility chords.
- `Shift+S` remains the broad accessibility/backend/history report and still
  appends valid game values; `Shift+V` is the concise gameplay-oriented path.
- Automatic HP changes remain default-off (`GBARECOMP_A11Y_VALUE_AUTO=1`) even
  though the address semantics are now verified. The outstanding acceptance
  item is speech cadence during a real damage/heal replay, not field identity.

Validation:

- full Linux `KHRecomp` target links without Prism;
- ten focused accessibility/widescreen/PPU/presentation tests pass, including
  the new numeric observer test;
- the numeric unit test covers invalid-state rejection, manual review with auto
  disabled, stable initial speech, burst coalescing, zero HP, scene exit and
  re-entry;
- a 1,200-frame Phase 2N cold boot with the verified rule installed and
  automatic value speech explicitly enabled records only the invalid `0/0`
  boot state and emits no `source=values` announcement (`failed=0`).

Not yet claimed: accepted automatic combat damage/heal narration cadence,
enemy HP, card values, target information, or audible Windows/NVDA acceptance.
The current/max HP semantics are verified from guest code; the next acceptance
gate is a deterministic combat replay used to tune when those verified values
should interrupt or coalesce speech.


## Accessibility Phase 2O — combat health narration policy (completed 2026-08-08)

- Extended `A11yValueRule` with optional delta narration and a percentage-based
  critical threshold while preserving existing aggregate initializers/defaults.
- KH's verified health rule now accepts only the game-proven range 0..560 HP
  with maximum 1..560, waits eight unchanged frames, and silently establishes
  the first valid automatic baseline. `Shift+V` remains immediate.
- Stable decreases speak `Damage N`; increases speak `Healed N`; crossing into
  <=25% adds `Critical health`; recovery adds `Health no longer critical`; a
  transition to zero adds `Health depleted`; maximum changes are described too.
- Fixed cross-frame speech priority: `source=values` is non-interrupting. A
  numeric update that settles immediately after dialogue/tutorial speech can no
  longer cancel that higher-priority utterance.
- Automatic health narration remains independently opt-in through
  `GBARECOMP_A11Y_VALUE_AUTO=1`; invalid `0/0` boot state fails closed.

Validation:

- full Linux `KHRecomp` target links without Prism;
- ten focused accessibility/widescreen/PPU/presentation tests pass;
- the value-reader test covers silent initial baseline, burst coalescing, damage,
  healing, critical entry/recovery, zero-health depletion, maximum increase,
  invalidation/re-entry and immediate manual snapshot review;
- a 1,200-frame cold boot with automatic values enabled emits no false HP
  announcement and ends `failed=0`; its value trace contains only invalid `0/0`.

## Accessibility Phase 2P — paired focus values (completed 2026-08-09)

- Added the generic `A11yFocusValue` descriptor to `A11yFocusRule`. When a
  focus rule enables it (width 1/2/4), the paired value is read at the same
  callback entry as the focus, follows the focus rule's own address mode
  (register-relative, register-indirect via the already-resolved cursor
  pointer, or absolute), and shares the callback PC gate and activity guard.
- Values outside the reviewed `[min, max]` range, or unreadable fields, are
  omitted rather than guessed; the verified focus label still announces.
  Same-frame internal assignments still collapse to the final pair, and an
  announcement repeats only when the full pair changes — a changed count with
  an unchanged focus is still new information.
- The value sub-struct is appended last with a default member initializer, so
  all existing aggregate-initialized rules compile unchanged and warning-free.
- Expanded `a11y_source_reader_tests` with paired-value scenarios across all
  three address shapes: label+count announcement, identical-pair silence,
  count-change re-announce, out-of-range omission, pair restoration,
  transient-assignment collapse, unreadable-field fail-closed, and
  indirect-pointer pairing.

Validation:

- full Linux `KHRecomp` target links without Prism;
- `a11y_source_reader_tests` passes (all 24 test suites still green);
- no KH ROM rule enables a pairing yet — each candidate field (card counts,
  deck slot sizes) still requires the exact-owner evidence: verified callback,
  field offset/width, value range and deterministic replay.

Still open: an archived deterministic real-combat damage/heal replay as an
end-to-end cadence fixture, enemy/target HP, verified card/deck value
pairings, positional combat guidance, and audible Windows NVDA/SAPI
acceptance.

## A11y test-suite hardening — CHECK under NDEBUG (completed 2026-08-09)

- The MSYS2 build is Release (`-DNDEBUG`), which compiles out every
  `assert()`. The code reviewer flagged a real consequence during Phase 2P:
  `a11y_source_reader_tests` could pass with `assert` silently removed, and
  the other five a11y suites had the same latent problem.
- `source_reader_test`, `text_reader_test`, `obj_text_reader_test`,
  `review_history_test` and `value_reader_test` now use a failure-counting
  `CHECK()` macro that always runs, prints `FAIL expr (line N)` on mismatch,
  and returns exit code 1 when any check fails. `backend_config_test` already
  used an equivalent counter.
- The conversion immediately caught a real expectation error (a trailing
  period on a paired-value suffix) that the vacuous `assert` build had been
  hiding; it was fixed and the feature re-verified.
- A mutation test proved the mechanism: breaking one expected string in
  `review_history_test` now fails with `2 failure(s)` and exit 1, while the
  restored build passes with exit 0.
- Audited the whole tree (including the root-level widescreen tests, which
  already use always-on `fail()`/`exit(1)` checkers): no test suite under
  `tests/` uses `assert()`; the emulation suites run always-on failure
  counters.
- Code review then exposed a real gate bug in the paired-value feature: the
  change gate compared the pair against the last *spoken* state, so an
  `announce_initial=false` rule would announce its baseline on the second
  callback. The gate now compares against a last-*read* `have_seen_paired`/
  `seen_paired_value` (cleared on every invalid/unreadable/guard path),
  keeping baselines fully silent while `observe_focus()` still suppresses an
  identical re-announce of a spoken pair using the announced state.
- Added the two coverage tests the reviewer called for: silent-initial paired
  baseline (repeat stays silent, count-only change announces, re-entry
  re-baselines) and force-announce re-entry re-speaking an identical pair on
  an `announce_initial=true` rule.

Validation:

- all six a11y suites build clean and pass with the always-on checks;
- full 24/24 suite regression passes.
