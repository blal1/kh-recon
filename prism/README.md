# prism/ — optional accessibility compatibility backend

This folder contains prebuilt artifacts of
[Prism](https://github.com/ethindp/prism) (MPL-2.0). Prism is now an optional
compatibility fallback, not the only speech path.

- `include/prism.h` — Prism C API
- `lib/libprism.a` / `lib/prism.lib` — MinGW-w64 / MSVC import libraries
- `bin/prism.dll` — Prism runtime DLL

## Backend order

With `GBARECOMP_A11Y_BACKEND=auto`, KHRecomp tries:

1. direct NVDA Controller Client (`nvdaclient.dll` or an official
   `nvdaControllerClient*.dll` name);
2. Prism, when built with `GBARECOMP_ENABLE_PRISM=ON`;
3. the Windows system SAPI voice.

Explicit values `nvda`, `prism`, `sapi`, and `off` disable fallback and are
useful for testing. Direct NVDA and SAPI remain available in builds configured
with `-DGBARECOMP_ENABLE_PRISM=OFF`.

## Project phase

The Shift+A global hotkey, source-string observer, tilemap fallback reader,
change detection, and repeat suppression are implemented. Coverage is still
partial: more KH dialogue/menu call sites, generated numeric fields, and focus
semantics remain to be mapped. See `docs/ACCESSIBILITY.md`.

## License and origin

Prism is MPL-2.0 third-party software redistributed for build convenience. See
`docs/NOTICE.md` and `gbarecomp/THIRD_PARTY_ATTRIBUTION.md`. Its complete source
is maintained by the upstream project.
