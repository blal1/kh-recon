# TESTING — How to run and how to validate

This guide shows how to run the game and how to reproduce the headless
validation matrix this build uses to prove (and honestly reveal) the state of
the port.

---

## Interactive run

```powershell
.\build\KHRecomp.exe --rom "C:\roms\khcom_eur.gba" --bios "C:\bios\gba_bios.bin"
```

- Arguments: `--bios <path>`, `--rom <path>`, and optionally a `game.toml`.
  Omitted values are pulled from the TOML or the built-in defaults.
- The runtime **validates the ROM hashes** (SHA-1 `8db73586...` and CRC32
  `0x772D97FB` of the European version) before executing any code and aborts
  on mismatch.

**Controls (default):** A=X, B=Z, L=C, R=V, Start=Return, Select=RShift,
D-pad=arrow keys. Remappable via `keybinds.ini`. Hotkeys: `Alt+Return`
fullscreen, `Shift+P` pause, `Tab` turbo, `F` perf overlay, `Shift+A`
accessibility.

**Save-states:** `F1..F12` (plain key = load, Shift = save). Game saves go to
the Flash 1M (128 KB) chip.

---

## Headless / deterministic flags

The executable has a headless mode used by the tests:

```bash
KH\KHRecomp.exe --rom "...\khcom_eur.gba" --bios "...\gba_bios.bin" \
                --no-window --frames 20000 [--tcp 0] [--dump-bmp out]
```

- `--frames <N>` — runs N PPU frames and exits.
- `--steps <N>` — runs N CPU steps (alternative to frames).
- `--no-window` — no window (CI / soaks).
- `--tcp <port>` — TCP debug server (`0` = off).
- `--dump-bmp <prefix>` — writes frames as BMP (pixel-by-pixel comparison).
- `--view-width 240|284` — faithful view or KH's opt-in 16:9 surface.

---

## Diagnostic env vars (fine control)

| Env var | Effect |
|---|---|
| `GBARECOMP_BIOS_HLE` | turns on the optional HLE BIOS (instead of recompiled LLE) |
| `GBARECOMP_SELFHEAL_VERBOSE` | detailed log of every heal/cache |
| `GBARECOMP_SELFHEAL_RECOMPILE` | force on-the-fly recompile instead of cache |
| `GBARECOMP_STRICT_STATIC` | aborts (instead of self-heal) on any unmapped PC — the "purity" test |
| `GBARECOMP_ENABLE_MODS` | enables module overlays (opt-in, off by default) |
| `GBARECOMP_NO_LAUNCHER` | skips the launcher |
| `GBARECOMP_DEFAULT_GAME_CONFIG` | points to a specific `game.toml` |
| `GBARECOMP_SCREEN` / `GBARECOMP_SOLAR` | screen profile (raw/unlit/frontlit/backlit/classic) / solar filters |
| `GBARECOMP_A11Y=1` | starts the automatic reader enabled |
| `GBARECOMP_A11Y_SOURCE_TRACE=<path>` | source-string candidate trace with function PC/register |
| `GBARECOMP_A11Y_SOURCE_PCS=<list>` | overrides the game-specific text call-site list |
| `GBARECOMP_A11Y_DUMP=<path>` | detailed visible VRAM text-background dump |
| `GBARECOMP_A11Y_TRACE=<path>` | compact tile-index/hash trace for glyph-map work |
| `GBARECOMP_A11Y_OBJ_TRACE=<path>` | completed/partial OBJ-font candidate trace |
| `GBARECOMP_A11Y_SOURCE_DISCOVERY=1` | opt into noisy broad source-pointer discovery |
| `GBARECOMP_A11Y_SOURCE_START_FRAME` / `_END_FRAME` | inclusive bounds for broad source discovery |
| `GBARECOMP_VIEW_WIDTH=284` | selects the opt-in 284×160 logical surface |
| `GBARECOMP_KH_WS_TRACE=1` | logs KH expanded-view policy transitions only |
| `GBARECOMP_SAVE_TYPE` | save chip type override (e.g. `flash1m`) |
| `GBARECOMP_FP_SAVE` | fingerprint-ring save dump to a file |

---

## Validation matrix (test-bench soaks)

The tests run with `--no-window --frames <N>` and the result is inspected via
the `final_pc`, `ppu_frames` and `self_heal_coverage` lines in the log.
Expected values of the final build:

| Test | Target frames | Expectation |
|---|---|---|
| Cold boot | up to screen | `exit=0`, recompiled BIOS runs to the ROM |
| Headless soak | 6,000–30,000 | `failed=0`, `final_pc` = thread idle, no crash |
| Combat prewarm | 30,000 | 3,651 heals, `failed=0` — validates AIs/effects |
| RAM heal | 3,000 | `failed=0` |
| Warm cache | 20,000 | `failed=0`, indispensable |
| Boot frame | 1 | `unmapped=0 io_unhandled=0` |
| Expanded-view center | 1,000 | crop x=22..261 equals native 240×160 byte-for-byte; unsupported margins black |
| Expanded-view campaign | 3,000 | native and 284×160 finish at the same PC/cycle count with `failed=0` |

Line of interest (real example, 20,000-frame warm soak):

```
summary: final_pc=0x00000348 unmapped=0 io_unhandled=0 steps=59713
  cycles=5347265721 ppu_vcount=168 ppu_frames=20000 frames_presented=20000
self_heal_coverage=NOT_STATIC dispatch_misses=13 interpreted_insns=4842
  healed_native=3257 native_calls=1222334 inflight=0 failed=0
```

---

## How to read (and be honest about) the self-heal line

- `self_heal_coverage=NOT_STATIC` is the **state reported when any PC was
  interpreted or served from cache** in this session. It is by design
  (`PRINCIPLES.md`), not a defect.
- `dispatch_misses` = how many new functions were found at runtime.
- `healed_native` = how many were recompiled on the fly and now run natively.
- `interpreted_insns` = total instructions that went through the discovery
  bridge (the fraction of the total is tiny in a hot soak: 4,842 out of
  ~1.22M = 0.4%).
- `failed=0` = no heal failed (integrity cache). Values 3–8 appear in partial
  cache (cold client) and are benign: the runtime re-heals.

For accessibility field discovery, `GBARECOMP_EWRAM_DUMP=<path>` writes the
final 256 KiB EWRAM image at normal shutdown. Compare only runs made with
isolated `GBARECOMP_HEAL_CACHE` directories and identical replay/save inputs.
The dump is observational and is never needed for normal play.

For callback ownership discovery, set `GBARECOMP_A11Y_ENTRY_TRACE=<path>` and
bound the experiment with `GBARECOMP_A11Y_ENTRY_TRACE_START` / `_END`. The
result is a call-count-sorted histogram with first/last frame and R0-R3 samples;
it does not log every call and does not activate source-pointer scanning by
itself.

For a deterministic resume point after a long scripted path, set
`GBARECOMP_SAVE_STATE_AT_EXIT=<path>`. At normal shutdown the runtime writes the
same complete state format consumed by `--load-state`. This is a discovery and
regression helper only; it does not modify guest state during the run.

For a **strict purity check** (must **fail** if anything is interpreted), use
`GBARECOMP_STRICT_STATIC=1`. The flag makes the runtime abort instead of
self-healing — it is the test that denies the "100% literal static" label if
any piece is not covered.

---

## What is not tested yet / limits

- **Audio** is delivered to the host as stereo S16 at 65,536 Hz. The current
  mixer expands the verified mono stream to dual-mono at the host boundary, so
  true left/right hardware routing still needs separate accuracy coverage.
- **Accessibility Phase 2 is partial:** source interception is validated on
  the file-selection prompt; semantic focus is validated on the five-language
  selector, the empty-save `New Game` item and File 1/File 2; the title-screen
  `Press Start` action is also callback-gated and announced once. The visible
  OAM reader reconstructs thirty verified opening-route dialogue boxes, waits
  for their completion marker, and fails closed on unknown signatures. An
  opt-in unknown CSV plus reviewed runtime TSV supports further alphabet work.
  The same reader also covers the first mixed-palette jump/dodge-roll tutorial
  panel through a geometry- and palette-gated rule.
  `Shift+S` and `Shift+H` deliberately announce that coverage is partial and
  verified screen by screen.
  Other title options present with a valid save, later/alternate dialogue
  layouts, confirmation, pause,
  deck/card, combat and numeric-field coverage remain open.
- **Windows NVDA/SAPI acceptance** remains a native host validation item:
  `KHRecompA11yProbe.exe` exists for this, but parser/syntax tests do not prove
  audible output through a user's installed assistive technology.
- **Shared GBA accuracy burndown** remains open for dynamic WAITCNT/prefetch
  timing, hardware test-ROM harness coverage, absolute event ordering,
  sub-scanline PPU/mosaic/bitmap work and PSG/audio follow-ups.
- **Window-close terminate is tracked as fixed by KN-001.** If
  `terminate called without an active exception` appears again on close, treat
  it as a regression and capture the shutdown log.
- **Stack overflow crashes** were observed in early cold soaks (rare,
  `generated call-return stack overflow`), already mitigated with the larger
  call-return stack; not reproduced in the current Release build.

Local validation note: some historical logs show focused tests passing
(`decoder_smoke`, `audio_drc`, a11y backend/review), but `ctest` can hang in
this shell and several direct test binaries may exit with `-1073741511`.
Do not present this environment as a fresh complete validation matrix unless
those runner failures are resolved and the full suite is rerun.

See `docs/KNOWN_ISSUES.md` for the complete catalog and the state of each bug.
