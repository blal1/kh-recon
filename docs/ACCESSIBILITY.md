# Accessibility — native NVDA/SAPI, Prism, and automatic text reader

The long-term goal is keyboard-first, screen-reader-friendly play with NVDA,
Windows SAPI, or Prism. The implementation is now in **Phase 2P**: speech can run without
Prism through direct Windows backends, source UI strings can be intercepted, KH control-coded
text can be normalized, spoken game text has keyboard-review history, and the
first verified menus expose their real semantic focus. Presence-only actions
such as the title-screen `Press Start` prompt can also be announced once on
scene entry. Focus rules can additionally pair a verified numeric field with
the focused item (a card name and its remaining count, a deck slot and its
size), still fail-closed on transient values. Visible OAM dialogue now has an
extensible, fail-closed glyph map and thirty verified opening dialogue boxes.
The first mixed-color in-battle tutorial panel is also read from its visible
OBJ text. A generic VRAM tile decoder remains available as a fallback. Full
coverage of every menu, dialogue, card name and changing numeric field is
still ongoing. The in-game `Shift+S` status and `Shift+H` help intentionally
say that coverage is partial and verified screen by screen.

## Phase 1 — speech bridge (complete)

The historical public API remains in `a11y_prism.{h,cpp}`, but it is now a
backend coordinator. On Windows the default order is:

1. direct NVDA Controller Client DLL;
2. Prism, preserving its own NVDA/OneCore/SAPI selection when linked; and
3. Windows `SAPI.SpVoice` through the system `sapi.dll`.

The native implementation is in `a11y_windows_speech.{h,cpp}`. Both DLL paths
are resolved at runtime, so the project still builds and runs when NVDA,
Prism, or speech support is absent. Non-Windows/headless builds compile a
no-speech stub.

- **Shift+A** toggles accessibility without requiring mouse focus.
- Enabling and disabling the mode produces a spoken confirmation.
- `GBARECOMP_A11Y=1` starts the reader enabled, which is useful for headless
  validation and accessible launchers.
- Shutdown is explicit, so repeated `run_game()` calls do not leak a COM voice,
  DLL handle, Prism backend, or diagnostic file.
- The active backend is printed as `accessibility_backend=...`.

### Native backend files

For direct NVDA speech, place an architecture-matching client DLL next to
`KHRecomp.exe` or in an `accessibility` subdirectory. Recognized names are:

- `nvdaclient.dll`;
- `nvdaControllerClient.dll`;
- `nvdaControllerClient64.dll` on 64-bit builds; or
- `nvdaControllerClient32.dll` on 32-bit builds.

The DLL must export `nvdaController_testIfRunning`,
`nvdaController_speakText`, and `nvdaController_cancelSpeech`. The runtime does
not search the current working directory or copy a DLL into Windows system
folders.

SAPI uses the Windows-installed `%SystemRoot%\System32\sapi.dll` and creates
`SAPI.SpVoice` through COM Automation. Do not bundle or copy a local
`sapi.dll` beside the game.

### Backend settings

| Variable | Meaning |
|---|---|
| `GBARECOMP_A11Y_BACKEND=auto` | NVDA direct → Prism → SAPI direct; default |
| `GBARECOMP_A11Y_BACKEND=nvda` | require direct NVDA client; no fallback |
| `GBARECOMP_A11Y_BACKEND=sapi` | require Windows SAPI; no fallback |
| `GBARECOMP_A11Y_BACKEND=prism` | require the linked Prism backend |
| `GBARECOMP_A11Y_BACKEND=off` | disable speech while retaining traces |
| `GBARECOMP_NVDA_CLIENT_DLL=<path>` | explicit NVDA DLL path; relative paths are resolved beside the executable |

At configure time, `-DKHRECOMP_NVDA_CLIENT_DLL=C:/path/to/nvdaControllerClient.dll`
can copy the selected client next to the built executable. The DLL itself is
not included in this source package. `-DGBARECOMP_ENABLE_PRISM=OFF` produces a
native NVDA/SAPI build that has no `prism.dll` import dependency.

### Stand-alone speech probe

Windows builds also produce `KHRecompA11yProbe.exe`. It initializes the same
backend coordinator as the game, prints the selected backend, speaks one test
sentence, and remains alive long enough for asynchronous SAPI output.

```powershell
$env:GBARECOMP_A11Y_BACKEND = "nvda"
.\KHRecompA11yProbe.exe "Test direct NVDA"

$env:GBARECOMP_A11Y_BACKEND = "sapi"
.\KHRecompA11yProbe.exe "Test SAPI"
```

Exit code `0` means a backend initialized; exit code `2` means the requested
backend was unavailable.

This probe is the acceptance tool, not completed acceptance by itself. The
project remains open on real Windows NVDA/SAPI validation until both direct
NVDA and system SAPI have been heard on a native host.

## Phase 2K — mixed-palette tutorial panels (implemented)

KH uses the same 16x16 OBJ font for early battle tutorials, but a single panel
mixes palette bank 6 for control names with palette bank 5 for explanatory
text. `A11yObjTextRule` now supports a verified palette-bank bitmask while a
zero mask preserves the historical exact-bank behavior.

The first verified tutorial rule is restricted to the top panel rectangle,
priority 0, 16x16 glyphs and banks 5/6. It adds semantic context only after the
entire candidate has decoded successfully, producing:

```text
Tutorial: B Button: Jump Tap the +Control Pad Left or Right twice: Dodge Roll
```

Two newly verified shapes extend the built-in alphabet to 51 signatures:
uppercase `J` and `+`. The generic candidate chooser now prioritizes a fully
decoded rule over a larger fail-closed candidate, so diagnostic sprites with
unknown shapes cannot mask valid dialogue or tutorial text.

The panel has no typewriter animation or completion arrow. The ordinary
two-frame stability gate therefore suppresses transient construction without a
game-specific timer. A deterministic savestate validation announces the panel
once at frame 34951 and exits with `failed=0`.

## Phase 2J — extensible OAM alphabet and unknown-glyph diagnostics (implemented)

The Phase 2J KH dialogue alphabet contained 49 verified pixel signatures.
It covers thirty dialogue boxes along the deterministic opening route, from
the first Castle Oblivion exchange through the first Traverse Town line. New
verified forms in this phase include uppercase `C`, `D`, `G`, `H`, `O`, `P`,
`U`, lowercase `p`, colon, and em dash.

Unknown glyphs still **fail closed**: neither automatic speech nor `Shift+T`
returns a partial sentence. For iterative mapping, two opt-in variables expose
the missing shapes without weakening that rule:

| Variable | Meaning |
|---|---|
| `GBARECOMP_A11Y_OBJ_UNKNOWN_TRACE=<file.csv>` | record complete dialogue candidates containing unknown glyphs; signatures appear inline in context |
| `GBARECOMP_A11Y_OBJ_GLYPH_MAP=<file.tsv>` | merge a UTF-8 signature-to-text map at runtime, allowing verified glyph additions without rebuilding |

The TSV format is one mapping per line:

```text
# signature<TAB>text
0x7023B40290E4A83F	O
0x4A4DA46133A46D93	:
```

Blank lines and `#` comments are ignored. A value is limited to 32 UTF-8 bytes;
`\s` represents a literal space for fonts that render one as an OBJ. External
entries override the built-in signature with the same hash. Reloading
accessibility with `Shift+A` reloads the file and trace settings.

The unknown trace writes only candidates whose exact completion marker is
present. It therefore avoids the typewriter flood and produces context such as:

```text
15278,0,45,2,"{0x7023B40290E4A83F}ne look at this castle, and I just knew{0x4A4DA46133A46D93} They're here."
```

That sample was visually verified as `O` and `:` before those signatures were
promoted into the built-in table. This diagnostic never invents a character and
does not write guest memory.

## Phase 2H — indirect title-menu focus (implemented)

The post-Start title menu stores its cursor in a child structure rather than
directly in the callback's scene object. `A11yFocusRule` therefore supports a
third exact address shape: read a pointer from `R[base] + offset`, then read the
selection at `pointer + indirect_offset`. The optional activity guard can also
be relative to the same scene object. Both reads remain callback-gated and
read-only.

For the pinned European ROM, deterministic state comparison and generated-code
inspection established:

| Field | Verified value |
|---|---|
| owner callback | `0x080D3574` |
| scene object | `R0` |
| cursor pointer | `[R0 + 0x44]` |
| selection width | 16-bit |
| activity state | `[R0 + 0x5C] == 1` |
| verified selection | `0 = New Game` |

Only `0` is named. A title menu backed by an existing save may expose additional
values; those deliberately fail closed until their labels and ordering are
measured. A 180-frame re-entry threshold also suppresses the callback's brief
black-transition reappearance while still permitting a later genuine return to
the title scene.

Loading the deterministic New Game state produces:

```text
accessibility_text frame=6001 source=focus text="New Game selected."
```

Accepting it then proceeds to the already-covered file selector without a
second New Game announcement during the black fade.

For deep-menu discovery, `GBARECOMP_SAVE_STATE_AT_EXIT=<path>` writes the normal
runtime savestate at clean shutdown. It uses the existing savestate machinery,
does not alter guest memory, and allows the same menu to be resumed in a short
headless validation run.

## Phase 2G — semantic title prompt and bounded entry discovery (implemented)

Not every actionable screen has a selection field. The European title screen
displays one action, `PRESS START`, while its owner callback executes repeatedly.
`A11yPresenceRule` provides an exact game-owned seam for that shape: callback,
fixed spoken text, optional RAM activity guard, and an inactivity threshold for
true scene re-entry. It announces once, remains silent while the callback stays
active, and never writes guest state.

Cold-cache deterministic function-entry histograms established that translated
callback `0x080D312E` runs continuously while the title prompt is visible and is
absent from the following New Game menu after Start is accepted. The pinned EU
runner therefore announces:

```text
accessibility_text frame=1859 source=focus text="Press Start."
```

The exact frame depends on the chosen cold/warm self-heal experiment, but the
semantic trigger is the callback, not a timer. A 6,000-frame replay that selects
English and later presses Start contains one `Press Start.` line and no repeat
after the title menu appears.

For future exact-rule discovery, the source reader now offers a bounded,
aggregated function-entry histogram rather than unbounded per-call logging:

| Variable | Meaning |
|---|---|
| `GBARECOMP_A11Y_ENTRY_TRACE=<path>` | write one aggregate row per translated callback |
| `GBARECOMP_A11Y_ENTRY_TRACE_START=<frame>` | first frame included; default 0 |
| `GBARECOMP_A11Y_ENTRY_TRACE_END=<frame>` | last frame included; default unlimited |

Rows include call count, first/last frame, and first/last R0-R3 values. The
histogram is observational and does not enable broad source-pointer scanning
when automatic accessibility and the source trace are both disabled.

## Phase 2F — semantic language-menu focus (implemented)

Phase 2F extends `A11yFocusRule` with a second address shape for menus whose
selection lives in a verified global rather than inside a scene object. An
absolute rule is still evaluated only while its exact translated guest callback
is executing. It may also require an independent activity guard, so a global
that is initialized early or reused later cannot produce speech outside its
owning visible menu.

For the pinned European KH CoM ROM, deterministic replay, EWRAM snapshots and a
generated-code write watchpoint established the language-selector invariant:

- menu callback: `0x08009E10`;
- selection halfword: `0x02033FC0`;
- Down writer: `0x08009E82`;
- activity byte: `0x02033FC4 == 1`; and
- values: `0 = English`, `1 = Italiano`, `2 = Français`,
  `3 = Español`, `4 = Deutsch`.

The activity guard matters: the selection field exists before the selector is
ready. With the guard, the first announcement occurs at frame 40, which a
deterministic framebuffer capture confirms is the first fully visible language
menu in the HLE-boot path used by this runner. A four-Down replay produces:

```text
accessibility_text frame=40 source=focus text="Language: English selected."
accessibility_text frame=1002 source=focus text="Language: Italiano selected."
accessibility_text frame=1007 source=focus text="Language: Français selected."
accessibility_text frame=1012 source=focus text="Language: Español selected."
accessibility_text frame=1017 source=focus text="Language: Deutsch selected."
```

Stable callbacks are silent, invalid values clear semantic state, and an
unrelated callback cannot trigger the rule. The observer remains output-only: it
does not alter the chosen language, input state, frame timing or guest memory.

For reproducible menu discovery, `GBARECOMP_EWRAM_DUMP=<path>` writes the final
256 KiB EWRAM image at shutdown. It is a diagnostic only and does not change
execution. Use an isolated `GBARECOMP_HEAL_CACHE` for cold deterministic
discovery runs so a previous dynamic-code cache cannot change the experiment.

## Phase 2E — semantic menu focus (implemented for file selection)

Source strings describe what a screen says, but they do not identify the item
that currently owns the cursor. Phase 2E adds a generic, game-owned
`A11yFocusRule` observer. A rule is evaluated only at an exact translated guest
function entry and reads a field relative to a verified scene-object register.
It maps the real guest value to a spoken label, announces the initial focus once,
and speaks again only when the value changes or the scene is re-entered. It is a
host-only observer: it never writes guest RAM, `KEYINPUT`, timing, or PPU state.

For the pinned European KH CoM ROM, deterministic input replay plus a generated-
code write watchpoint established the file-selection invariant:

- update callback: `0x080E820C`;
- scene object: `R0`;
- selection byte: `R0 + 0x33E`;
- writer: `0x080E819A`; and
- values: `0 = File 1`, `1 = File 2`.

A 1,020-frame Down/Up replay now produces exactly the useful changes:

```text
accessibility_text frame=896 source=source text="Select a file to use."
accessibility_text frame=915 source=focus text="File 1 selected."
accessibility_text frame=962 source=focus text="File 2 selected."
accessibility_text frame=982 source=focus text="File 1 selected."
```

The callback gate is load-bearing: the EWRAM address may later be reused by a
different scene, but it cannot be interpreted as file focus unless the verified
file-selection function is executing. Invalid transition values clear the local
semantic state and are never spoken. Multiple callback executions in one frame
collapse to the final value, preventing transient assignments from being read.

This is deliberately not a global RAM scanner and does not claim that every KH
menu is accessible. Additional menus require the same evidence: exact owner
function, base register, field offset, value mapping, and deterministic replay.

## Phase 2D — keyboard review and KH text codec (implemented)

The host now keeps a bounded history of automatic **game-text** announcements.
On Windows every accessibility chord is also polled with `GetAsyncKeyState`, so
review remains available while NVDA or another application owns focus. Polling
is edge-triggered and does not repeat while a chord remains held.
Review speech never writes to GBA memory or KEYINPUT and does not enter the
history itself, so help/status messages cannot crowd out dialogue.

| Default key | Action | `config.ini` key |
|---|---|---|
| `Shift+A` | toggle automatic accessibility | `Accessibility` |
| `Shift+R` | repeat the newest game text | `AccessibilityRepeat` |
| `Shift+T` | read decoded text currently visible; fall back to newest source text | `AccessibilityScreen` |
| `Shift+S` | report on/off state, backend and history count | `AccessibilityStatus` |
| `Shift+V` | read verified numeric game values such as current / maximum health | `AccessibilityValues` |
| `Shift+H` | speak accessibility-key help | `AccessibilityHelp` |
| `Shift+PageUp` | move backward through spoken game text | `AccessibilityPrevious` |
| `Shift+PageDown` | move forward through spoken game text | `AccessibilityNext` |

The history stores 64 entries, collapses consecutive duplicates, and announces
the current history position while reviewing. `Shift+T` can read live tile text
when a glyph map is configured; before the complete KH font map exists it
honestly falls back to the newest intercepted source string.

Source observation now supports game-owned rules containing an exact function
PC, register, direct/indirect pointer shape and encoding. KH's verified file
prompt is therefore `0x0805E924, R0, indirect, KhComEuropean`, rather than a
broad scan of all four argument registers. Re-enabling accessibility reapplies
these rules after environment settings are reloaded.

The KH European codec currently normalizes embedded low-byte flow controls to
word boundaries and handles the ROM's Windows-1252 punctuation, including
`0x92` apostrophes and `0x9C` œ. This makes dialogue-shaped strings decodable,
but no additional dialogue call-site is enabled for normal play until its
register/pointer invariant is verified.

## Phase 2A — automatic source-text reader (implemented)

`a11y_source_reader.{h,cpp}` chains the recompiler function-entry hook and
examines the original R0–R3 arguments before a translated guest function runs.
When a game passes a ROM/RAM string pointer—or a pointer-table entry—to a text
routine, the reader:

1. safely resolves the pointer only inside ROM, EWRAM or IWRAM;
2. converts ASCII/Latin-1 text to UTF-8;
3. filters binary/code false positives;
4. suppresses repeats for a configurable number of frames; and
5. sends newly observed text to the active speech backend at the end of the guest frame.

The pinned European KH CoM runner supplies the verified function PC
`0x0805E924`. The deterministic campaign test reaches the file-selection
screen and produces:

```text
accessibility_text frame=896 source=source text="Select a file to use."
```

This is real text recovered from the ROM's localized string table, not a fixed
host-side phrase.

### Source-reader settings

| Variable | Meaning |
|---|---|
| `GBARECOMP_A11Y=1` | start accessibility enabled |
| `GBARECOMP_A11Y_SOURCE_PCS=0x...,0x...` | override the game's conservative function-PC list |
| `GBARECOMP_A11Y_SOURCE_TRACE=<path>` | log discovered PC/register/pointer/text candidates |
| `GBARECOMP_A11Y_SOURCE_AUTO=1` | scan all translated function entries for discovery; noisy, not recommended for play |
| `GBARECOMP_A11Y_SOURCE_INDIRECT=0/1` | disable/enable one pointer-table dereference |
| `GBARECOMP_A11Y_SOURCE_MIN_SCORE=<n>` | candidate acceptance threshold; default 90 |
| `GBARECOMP_A11Y_SOURCE_REPEAT_FRAMES=<n>` | repeat-suppression window; default 180 |
| `GBARECOMP_A11Y_SOURCE_ENCODING=latin1|kh` | codec for broad discovery mode; game-owned exact rules ignore this |
| `GBARECOMP_A11Y_SOURCE_DISCOVERY=1` | explicitly allow broad function-entry discovery instead of game defaults |
| `GBARECOMP_A11Y_SOURCE_START_FRAME=<n>` | first inclusive frame for broad source scanning |
| `GBARECOMP_A11Y_SOURCE_END_FRAME=<n>` | last inclusive frame for broad source scanning |

## Phase 2B — deterministic tile fallback (implemented infrastructure)

`a11y_text_reader.{h,cpp}` observes completed frames and decodes visible
text-mode backgrounds using hashes of the rendered 8×8 glyph shapes. It
supports:

- GBA text backgrounds in display modes 0 and 1;
- 32×32, 64×32, 32×64 and 64×64 screen maps;
- horizontal/vertical scrolling and tile flips;
- 4-bpp and 8-bpp tiles;
- stable-frame debounce and repeated-text suppression; and
- diagnostic traces containing tile indices and display-oriented hashes.

It requires a game/font glyph map. Source interception is preferred because it
preserves the selected language and avoids font-specific mapping; tile decoding
remains necessary for generated numbers, names assembled at runtime, and text
paths that do not receive a conventional source pointer.

### Tile-reader settings

| Variable | Meaning |
|---|---|
| `GBARECOMP_A11Y_GLYPHS=<path>` | hash-to-UTF-8 glyph map |
| `GBARECOMP_A11Y_TRACE=<path>` | periodic visible tile/hash trace |
| `GBARECOMP_A11Y_DUMP=<path>` | detailed video-register and visible tilemap dump |
| `GBARECOMP_A11Y_STABLE_FRAMES=<n>` | frames required before announcement; default 3 |
| `GBARECOMP_A11Y_MIN_KNOWN=<n>` | minimum decoded glyph count; default 2 |
| `GBARECOMP_A11Y_BG=-1..3` | automatic background choice or a forced BG |

Glyph-map lines use a 64-bit hexadecimal tile hash, a tab, then the decoded
value:

```text
0123456789ABCDEF	A
FEDCBA9876543210	<space>
```


## Phase 2I — visible OBJ dialogue reader (implemented for the opening scene)

KH CoM does not draw its Castle Oblivion dialogue in a text background. The
box is BG0, but every visible character is a separate non-affine OAM object.
`a11y_obj_text_reader.{h,cpp}` therefore reconstructs the **actually rendered**
line rather than guessing a source pointer:

1. a game-owned rule restricts observation to 16×16, palette-bank-0,
   priority-0 objects in the verified dialogue rectangle;
2. each object's display-oriented pixels are hashed independently of its live
   OBJ tile number;
3. objects are grouped by visual row and sorted by X;
4. measured gaps between visible glyph bounds restore spaces; and
5. automatic speech waits for the verified 8×16 bank-7 advance marker, so the
   typewriter animation never produces partial announcements.

Any object that matches the exact dialogue layout but has an unknown glyph
signature makes the candidate fail closed. Explicit `Shift+T` review may read a
currently visible partial line, but automatic speech requires the completion
marker.

The pinned European runner includes a 39-shape seed alphabet established by
aligning OAM objects against eight ROM strings in a deterministic savestate
chain. The validated output is:

```text
Looks like nobody's home.
You sure we should just barge in like this?
We have to if we're gonna find the king…
The king?! King Mickey's here?
Maybe, maybe not. Something told me he'd be here, that's all.
Really?!
But…now that you mention it, I was thinkin' the same thing.
Are you serious? So was I!
```

A single 1,800-frame replay speaks those eight completed boxes exactly once
and exits with `failed=0`. The first transition announces the first completed
line at frame 13751 and the second at frame 13919; no intermediate typewriter
fragment is emitted.

### OBJ-reader settings

| Variable | Meaning |
|---|---|
| `GBARECOMP_A11Y_OBJ_STABLE_FRAMES=<n>` | completed frames required before speech; default 2 |
| `GBARECOMP_A11Y_OBJ_TRACE=<path>` | bounded CSV snapshots of the selected OBJ-text candidate |
| `GBARECOMP_A11Y_OBJ_UNKNOWN_TRACE=<path>` | completed unknown-glyph candidates with contextual signatures |
| `GBARECOMP_A11Y_OBJ_GLYPH_MAP=<path>` | reviewed UTF-8 TSV additions/overrides loaded at runtime |

The alphabet is intentionally incomplete. A later dialogue containing a new
shape stays silent until that shape is proven and added; it is never read as a
guessed character. Phase 2J's trace/map pair makes that extension iterative
without changing this fail-closed behavior.

### Bounded source-call discovery

Source-pointer research can now be explicitly separated from normal play with
`GBARECOMP_A11Y_SOURCE_DISCOVERY=1`. In that mode the conservative game rules
are not installed and all translated function entries may be inspected, but
only inside the inclusive frame range selected by
`GBARECOMP_A11Y_SOURCE_START_FRAME` and
`GBARECOMP_A11Y_SOURCE_END_FRAME`. This is deliberately noisy diagnostic work,
not a correctness or normal-play path.

## Phase 2L — settled typewriter tutorial speech (implemented)

A longer replay exposed that the first tutorial layout is not actually static:
it is populated with the same typewriter cadence as nearby narrative panels.
The former two-frame global debounce could therefore accept a temporarily
unchanged fragment and announce it before the sentence was complete.

`A11yObjTextRule` now has two optional, game-owned completion constraints:

- `required_glyph_signature`: at least one exact reviewed display shape must be
  present inside the rule rectangle;
- `settle_frames`: a per-rule automatic-speech debounce that overrides the
  global `GBARECOMP_A11Y_OBJ_STABLE_FRAMES` value.

KH's jump/dodge-roll panel requires the verified `+` control-pad glyph and 60
unchanged frames (about one second) before automatic speech. This distinguishes
it from earlier narrative panels that share the same geometry/palette family
and lets the typewriter animation finish. Explicit `Shift+T` review does not
wait for the settle counter once the reviewed panel sentinel is present.

The rule remains fail-closed: a missing sentinel, an unknown glyph, an
unapproved palette or an unstable sentence produces no automatic speech. A
deterministic replay from frame 29420 through 35920 now emits only the final
tutorial instruction and no earlier `castl...`, `cards are...`, or similar
fragments.

## Phase 2P — paired focus values (implemented)

A focused menu item can now carry a verified numeric companion field. KH menus
often pair a named item with a count or slot number — a card and its remaining
copies, a deck slot and its size. `A11yFocusRule` therefore gains an optional
`value` descriptor (`A11yFocusValue`). When enabled (width 1/2/4), the paired
value is read at the same callback entry as the focus, follows the focus rule's
own address mode, and is gated by the same callback PC and activity guard:

- RegisterRelative: `g_cpu.R[base_reg] + value.offset`;
- RegisterIndirect: the already-resolved cursor pointer + `value.indirect_offset`;
- Absolute: `value.absolute_address`.

A count inside the reviewed `[min, max]` range is appended to the focus
announcement using the rule's own prefix/suffix strings, for example:

```text
Card: Fire selected. 7 in deck.
```

Fail-closed discipline is preserved on both halves:

- a transient, unreadable or out-of-range value is omitted rather than guessed,
  while the verified focus label still announces;
- multiple assignments in one frame still collapse to the final pair, so an
  internal cursor pass never produces a second announcement;
- an announcement repeats only when the full pair changes — a changed count
  with an unchanged focus is still new information and is spoken.

The rule metadata is generic and unit-tested across all three address shapes;
no KH ROM rule enables a pairing yet, because each candidate field needs the
same verified-owner evidence (exact callback, field offset/width, value range,
deterministic replay) as every other rule in this document.

`announce_initial=false` paired rules behave like the combat health policy:
the first valid pair is established silently as a baseline (even on a repeat
callback), a count-only change with an unchanged focus still announces, and a
scene re-entry re-baselines quietly. The change gate compares against the last
*read* pair rather than the last *spoken* one, so a baseline can never leak out
on a repeated callback; the final announcement is still suppressed against the
spoken pair, so a fully identical pair stays silent.

The a11y unit suites use always-on failure-counting checks rather than
`assert()`: the Release build defines `-DNDEBUG`, which would otherwise
compile the assertions out and let the suites pass vacuously. Breaking an
expectation now fails the suite with a non-zero exit code (mutation-verified).

## What remains

Automatic text reading is **not complete across the entire game**. Current
verified automatic coverage includes the language/title/file menus, the
file-selection help prompt, thirty verified opening-route dialogue boxes, and
the first jump/dodge-roll tutorial panel
through the first Traverse Town exchange.
Remaining work includes expanding the OBJ glyph alphabet, mapping confirmation,
pause, deck/card and combat interfaces, and verifying the numeric companion
fields of those menus against the ROM (the generic focus+value pairing seam is
in place; each candidate field still needs exact-owner evidence). Keyboard
history and the verified rules are foundations, not a claim of full-game
accessibility.

The same caveat is surfaced in-game: `Shift+S` status and `Shift+H` help say
coverage is partial and verified screen by screen, even when the speech backend
is working.

## Reproducible checks

```bash
cmake -S . -B build-linux -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DGBARECOMP_COMPILER_CACHE=OFF \
  -DGBARECOMP_BUILD_RECOMPILER=OFF
cmake --build build-linux --target KHRecomp \
  a11y_backend_config_tests a11y_text_reader_tests a11y_obj_text_reader_tests \
  a11y_source_reader_tests a11y_review_history_tests
ctest --test-dir build-linux -R 'a11y_(backend_config|review_history|text_reader|obj_text_reader|source_reader)_tests' \
  --output-on-failure

GBARECOMP_DEMO_INPUT=campaign GBARECOMP_A11Y=1 \
  ./build-linux/KHRecomp \
  --bios gbarecomp/gba_bios.bin \
  --rom roms/khcom_eur.gba \
  --frames 1000 --no-window game.toml
```

## Phase 2M — numeric HUD observer foundation (implemented)

`A11yValueReader` provides a game-owned, read-only path for semantic numeric
state such as health or counters. A rule names exact EWRAM fields and rejects
values outside reviewed ranges or inconsistent current/maximum pairs. Rapid
writes are coalesced until the value is stable, and numeric announcements have
lower priority than dialogue, menu focus and tutorial text.

Automatic numeric speech is off independently of the main accessibility mode:

```powershell
$env:GBARECOMP_A11Y_VALUE_AUTO = "1"
```

Transition-only diagnostics are available without enabling speech:

```powershell
$env:GBARECOMP_A11Y_VALUE_TRACE = ".\hud-values.csv"
```

For the pinned European ROM the health pair is now accepted as game-owned
semantic state. Guest code at `0x080CE2B6` and `0x080F269E` adds a healing
amount to `0x0203A1F2`, then compares and clamps it against `0x0203A2B8`.
Initialization / upgrade code near `0x0801384C` and `0x08013904` establishes
the latter as the health maximum (initial value 80, +15 upgrades with a cap).
The installed rule is therefore:

```text
current HP = 0x0203A1F2 (u16)
maximum HP = 0x0203A2B8 (u16)
```

Manual review is available immediately through the dedicated game-value key:

```text
Shift+V  ->  Health 80 of 80.
```

`Shift+S` still reports the broader accessibility/backend status and appends
the same numeric state when valid. No candidate/discovery environment gate is
required anymore.

Automatic combat narration remains separately opt-in:

```powershell
$env:GBARECOMP_A11Y_VALUE_AUTO = "1"
$env:GBARECOMP_A11Y_VALUE_TRACE = ".\health.csv"
```

The Phase 2O policy is now explicit and regression-tested: the initial valid
snapshot is baselined silently; stable decreases announce `Damage N`; stable
increases announce `Healed N`; crossing to <=25% announces `Critical health`;
healing above that threshold announces `Health no longer critical`; and zero
adds `Health depleted`. The KH rule waits eight unchanged frames before an
automatic event and rejects values outside the verified 0..560 / 1..560 range.
Numeric speech is non-interrupting so a late-settling HP event cannot cut off a
dialogue, menu-focus or tutorial utterance. Invalid boot-time states such as
`0/0` continue to fail closed.

A deterministic *real combat* damage/heal replay remains desirable as an
end-to-end acceptance fixture, but field identity and the narration policy are
no longer unspecified.


## Phase 2O — combat health narration policy (implemented)

The verified KH health rule now uses combat-oriented change narration rather
than repeating only raw snapshots. `A11yValueRule` adds two optional fields:
`describe_change` and `critical_percent`. They are game-policy metadata and do
not alter the generic bus or guest RAM.

For KH Europe:

```text
current HP       0x0203A1F2, u16, accepted 0..560
maximum HP       0x0203A2B8, u16, accepted 1..560
settle window    8 unchanged frames
auto initial     silent
critical         <= 25%
change narration enabled
```

Examples after a stable baseline:

```text
Health 70 of 100. Damage 10.
Health 25 of 100. Damage 45. Critical health.
Health 40 of 100. Healed 15. Health no longer critical.
Health 0 of 100. Damage 40. Critical health. Health depleted.
```

Changes to the maximum are also described (`Maximum increased by 15.`). Manual
`Shift+V` remains immediate and always uses the concise snapshot form such as
`Health 80 of 80.`. Automatic narration still requires
`GBARECOMP_A11Y_VALUE_AUTO=1`.

Runtime arbitration treats `source=values` as non-interrupting speech. This is
important because an HP change can settle a frame after a higher-priority text
utterance began; same-frame source priority alone was not sufficient to prevent
that late numeric event from cutting off NVDA/SAPI output.
