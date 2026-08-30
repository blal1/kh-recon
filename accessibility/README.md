# Optional Windows speech DLLs

KHRecomp does not require a speech DLL to compile or run.

For direct NVDA announcements, place an architecture-matching NVDA Controller
Client library in one of these locations:

- beside `KHRecomp.exe`; or
- `accessibility\` beside `KHRecomp.exe`.

Recognized filenames:

- `nvdaclient.dll`;
- `nvdaControllerClient.dll`;
- `nvdaControllerClient64.dll`; and
- `nvdaControllerClient32.dll`.

The current official unsuffixed file is preferred. `nvdaclient.dll` is accepted
as a compatibility name. Do not download DLLs from anonymous DLL sites; obtain
the Controller Client package from an NVDA release and match the executable
architecture.

The build can copy a selected DLL automatically:

```powershell
cmake -S . -B build -G "MinGW Makefiles" `
  -DKHRECOMP_NVDA_CLIENT_DLL="C:/path/to/nvdaControllerClient.dll"
```

Windows SAPI does not need a bundled file. KHRecomp loads the system
`%SystemRoot%\System32\sapi.dll` and creates `SAPI.SpVoice`. A local `sapi.dll`
is intentionally ignored.

Backend override examples:

```powershell
$env:GBARECOMP_A11Y_BACKEND = "nvda"
$env:GBARECOMP_NVDA_CLIENT_DLL = "C:\Tools\nvdaControllerClient.dll"
.\KHRecomp.exe

$env:GBARECOMP_A11Y_BACKEND = "sapi"
.\KHRecomp.exe
```

The Windows target `KHRecompA11yProbe.exe` can test either backend without a
ROM:

```powershell
$env:GBARECOMP_A11Y_BACKEND = "nvda"
.\KHRecompA11yProbe.exe
```

## Keyboard review controls

The default screen-reader controls are:

- `Shift+A`: toggle automatic accessibility;
- `Shift+R`: repeat the newest game text;
- `Shift+T`: read currently decoded screen text, then fall back to the newest
  intercepted source text;
- `Shift+S`: report accessibility/backend status;
- `Shift+H`: speak the accessibility-key help;
- `Shift+PageUp` / `Shift+PageDown`: review older/newer spoken game text.

On Windows these chords are focus-free: they continue to work while NVDA or
another application owns keyboard focus. They are rebindable under
`config.ini` `[KeyMap]`. See
`docs/ACCESSIBILITY.md` for the exact setting names and current limitations.

## Extending the KH dialogue alphabet

Automatic OAM-dialogue reading fails closed when a matching text sprite has an
unknown pixel signature. To capture only completed unknown sentences:

```powershell
$env:GBARECOMP_A11Y_OBJ_UNKNOWN_TRACE = ".\unknown-glyphs.csv"
```

After visually verifying a signature, copy `obj-glyphs.example.tsv`, add the
mapping, and load it without rebuilding:

```powershell
$env:GBARECOMP_A11Y_OBJ_GLYPH_MAP = ".\my-kh-glyphs.tsv"
```

Toggle accessibility off and on with `Shift+A` to reload the map. Unknown text
remains silent until every matching-layout glyph in the sentence is mapped.

## Tutorial panels

The first battle tutorial is read from the same visible OBJ font as dialogue.
Its blue control labels and white instructions use different verified palette
banks. Because this panel is built with a typewriter effect and has no dialogue
advance arrow, automatic speech additionally requires the verified `+`
control-pad glyph and waits for 60 unchanged frames before announcing the item
with the `Tutorial:` prefix. This prevents earlier top-screen narrative text or
partially typed instructions from being spoken. `Shift+T` can still review the
current verified panel immediately. Later tutorial layouts remain silent until
their geometry, palettes and completion invariant are verified.

## Numeric HUD diagnostics

Phase 2M adds a read-only numeric observer for game-owned EWRAM fields. Numeric
automatic speech has its own default-off switch:

```powershell
$env:GBARECOMP_A11Y_VALUE_AUTO = "1"
```

For the pinned KH European ROM, guest code now verifies the installed health
mapping as current HP `0x0203A1F2` and maximum HP `0x0203A2B8`. `Shift+V`
speaks the currently valid numeric state immediately. Transition tracing is
available without enabling automatic speech:

```powershell
$env:GBARECOMP_A11Y_VALUE_TRACE = ".\health.csv"
```

Automatic health narration remains separately default-off:

```powershell
$env:GBARECOMP_A11Y_VALUE_AUTO = "1"
```

When enabled, stable decreases are spoken as `Damage N`, increases as
`Healed N`, crossing at or below 25% announces `Critical health`, recovery
announces `Health no longer critical`, and zero adds `Health depleted`. The
initial valid HP snapshot is intentionally silent in automatic mode; `Shift+V`
reads it immediately. Numeric combat announcements are queued non-interrupting
so they cannot cut off dialogue, focus, or tutorial speech. Invalid or
inconsistent values are never spoken. See `docs/ACCESSIBILITY.md`.

## Paired focus values

Focus rules can announce a verified numeric companion field together with the
focused item — for example a card name and its remaining count, or a deck slot
and its size. The paired value follows the focus rule's own address shape
(scene object, absolute field, or the same resolved cursor pointer), shares its
callback gate and activity guard, and is spoken only when it passes the
reviewed range:

```text
Card: Fire selected. 7 in deck.
```

Transient, unreadable or out-of-range counts are omitted rather than guessed,
same-frame internal assignments collapse to the final pair, and a changed
count with an unchanged focus is still announced. No KH ROM rule enables a
pairing yet — each candidate field requires the same verified-owner evidence
as every other rule. See `docs/ACCESSIBILITY.md` (Phase 2P).
