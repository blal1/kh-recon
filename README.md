# KHRecomp — Kingdom Hearts: Chain of Memories (GBA) → native PC

Static recompilation of *Kingdom Hearts: Chain of Memories* (Game Boy Advance,
European version) to Windows. Not conventional emulation: **the ROM code is
translated to C++ and runs as native x86-64 code** — with no interpreter on the
hot path.

**The question everyone asks first — "is it 100% native?" — is answered by
tests, not by assertion.** Summary: **the ROM is 100% AOT precompiled** (zero
ROM interpretation, proven with `GBARECOMP_STRICT_STATIC`); the dynamic RAM
code the game generates at runtime is recompiled on the fly with `failed=0`.
Details and numbers in `docs/README.md`.

## Honesty
I used AI for the most part to statically recompile this, so bugs are to be expected and problems too.
Also: I'm not sure how good it turned out, as I'm a person with total blindness.
I hope the community likes it

## Documentation

Start with the index: **`docs/INDEX.md`**.

- `docs/README.md` — overview + the "100% native" proof (real numbers)
- `docs/BUILDING.md` — how to build on Windows (MSYS2/MinGW-w64, SDL2, NVDA/SAPI, optional Prism)
- `docs/TESTING.md` — how to run and how to validate (soaks, env vars, STRICT_STATIC)
- `docs/KNOWN_ISSUES.md` — known bugs and limitations + honest roadmap
- `docs/ACCESSIBILITY.md` — direct NVDA/SAPI, Prism fallback, and the Phase 2 reader
- `docs/WIDESCREEN.md` — optional 284×160 view, safety policy and remaining KH work
- `docs/NOTICE.md` — **READ BEFORE DISTRIBUTING**: ROM/BIOS, credits, disclaimer

## Quick status

- **Execution:** ROM 100% native (AOT); dynamic RAM code self-healed (`failed=0`)
- **Platform:** Windows (D3D11, WASAPI); headless for testing
- **Audio:** stereo S16 output at 65,536 Hz; internal GBA mix currently expands
  to dual-mono at the host boundary
- **Accessibility:** Shift+A speaks through direct NVDA Controller Client,
  Windows SAPI, or Prism fallback. Phase 2A automatically recovers the verified
  file-selection prompt from the ROM and now announces the real five-language
  selector, the title-screen `Press Start` action, the verified empty-save
  `New Game` focus, the File 1/File 2 cursor, thirty verified opening
  dialogue boxes, and the first in-battle movement tutorial reconstructed
  directly from their visible OAM glyphs. Typewriter tutorial panels wait for
  a reviewed visual sentinel plus a per-rule settle window before auto-speech. The
  OAM alphabet can be extended at runtime through a reviewed TSV map, while
  unknown glyphs remain silent and can be captured in a bounded CSV trace. A
  generic source-string probe and VRAM tile fallback remain available. Shift+R
  repeats the newest game text, Shift+T reviews the
  current screen, Shift+H speaks help, Shift+S reports accessibility status,
  Shift+V reads verified numeric game values such as current/max health, and
  Shift+PageUp/PageDown review speech history. Verified health changes can also
  be narrated opt-in as settled damage/heal events with a 25% critical-health
  threshold; numeric combat speech is non-interrupting so it cannot cut off
  dialogue/tutorial speech. Full-game coverage remains open, and the in-game
  help/status speech says coverage is partial
- **Expanded view:** `--view-width 284` enables an opt-in 16:9 surface. KH's
  policy renders only proven 512px tilemap scenes with no native windows or
  active OBJ layer and pillarboxes everything else; authentic gameplay
  widescreen remains an accepted limitation. The faithful 240×160 view remains
  the default
- **Accuracy:** the KH path is validated, but the shared GBA engine still has
  open burndown gaps such as dynamic WAITCNT/prefetch timing, test-ROM
  coverage, event ordering, bitmap/mosaic PPU work and PSG/stereo follow-ups
- **Repository:** source, `generated/`, save, configs and the `prism.dll`
  (with automatic copy at build time) are versioned. The **ROM and BIOS stay
  out** for copyright reasons — you provide your own dumps in the expected
  paths (see `docs/NOTICE.md` and `docs/BUILDING.md`)

## License

MIT (see `LICENSE`). The core derives from `JRickey/gba-recomp` and
`mstan/gbarecomp`; attribution and legal texts in `docs/NOTICE.md` and
`gbarecomp/THIRD_PARTY_ATTRIBUTION.md`. The project is not affiliated with
Nintendo, Square Enix or Disney.
"# kh-recon" 
