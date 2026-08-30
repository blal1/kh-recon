# BUILDING — Building KHRecomp on Windows

This guide describes the **exact** toolchain with which the project is built
and tested, the minimum requirements and the steps from zero to `.exe`.

---

## Toolchain (what we actually use)

- **MSYS2** with **MinGW-w64 (mingw64)** toolchain — GCC 14.x (`g++.exe`).
- **CMake** ≥ 3.20 (`MinGW Makefiles` generator).
- **SDL2** (static, from MSYS2's mingw64 — `libSDL2.a`).
- **NVDA Controller Client DLL** — optional at runtime. Place
  `nvdaclient.dll` or `nvdaControllerClient.dll` beside the executable, or use
  `-DKHRECOMP_NVDA_CLIENT_DLL=<path>` to copy it after building.
- **Windows SAPI** — available through the system `sapi.dll`; no local DLL is
  required or loaded.
- **Prism** — optional compatibility fallback when its prebuilt artifacts are
  present in `<repo>/prism/`.
- **Ninja** (optional; `MinGW Makefiles` is the validated generator).

The game and C++ runtime link statically: the final `.exe` embeds SDL2,
libstdc++, libgcc and libwinpthread. Optional accessibility components remain
runtime DLLs: `prism.dll` when Prism is enabled and an NVDA Controller Client
DLL when the user supplies one. Windows SAPI is a system component. Static
runtime linking is controlled by `GBARECOMP_STATIC_MINGW` (default ON in
Release; see `gbarecomp/CMakeLists.txt`).

---

## Prerequisites

1. **MSYS2** — install from https://www.msys2.org (64-bit). In the MSYS2 shell
   (`MSYS2 MINGW64`), install:

   ```bash
   pacman -Syu --noconfirm
   pacman -S --noconfirm mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake \
              mingw-w64-x86_64-ninja mingw-w64-x86_64-SDL2 \
              mingw-w64-x86_64-pkgconf
   ```

   Alternative to the CMake package: use the Windows CMake and point
   `CMAKE_CXX_COMPILER` at `C:/msys64/mingw64/bin/g++.exe` (see below).

2. **Game ROM** — *Kingdom Hearts: Chain of Memories* (European version).
   **Not versioned** (copyright). Put your dump in `roms/khcom_eur.gba`.
   Without the ROM, the build produces the executable but without the game
   corpus (see `docs/NOTICE.md`).

3. **GBA BIOS** — 16 KiB dump. **Not versioned**. Put your dump in
   `gbarecomp/bios/gba_bios.bin`. The project default is the **recompiled real
   BIOS** (not HLE); HLE is an optional tier documented in
   `gbarecomp/ENHANCEMENTS.md`.

4. **`prism.dll`** — already versioned and **copied automatically** next to the
   executable during the build (post-build step in `CMakeLists.txt`). Nothing
   to do manually.

> **Note on the `generated/` corpus:** it is versioned in the repo and the
> build uses it directly. If you remove it, regenerate with
> `gba_recompile --rom roms/khcom_eur.gba --config game_static.toml --out generated`.

---

## Steps

From the **repository root** (`KHRecomp/`), in the MSYS2 MINGW64 shell:

```bash
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --target KHRecomp -j$(nproc)
```

If the Windows CMake is used (outside MSYS2), tell it the compiler:

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_CXX_COMPILER=C:/msys64/mingw64/bin/g++.exe
cmake --build build --target KHRecomp
```

The final artifact is `build/KHRecomp.exe` (~30 MB, static).

### Run (play the game)

The build **assembles the playable package by itself** next to the exe: it
copies the `prism.dll`, the self-contained `game.toml` (`game.build.toml`) and
the save `khcom_eur.sav`. All that's left is for you to provide the **ROM** and
the **BIOS** (not versioned for copyright reasons), in the names expected by
`game.toml`:

```powershell
# from the root, after build (copy the ROM and BIOS next to the exe):
copy roms\khcom_eur.gba build\khcom_eur.gba
copy gbarecomp\bios\gba_bios.bin build\gba_bios.bin
cd build
.\KHRecomp.exe            # opens the game (uses local game.toml)
```

Or run with explicit paths from anywhere:

```powershell
.\KHRecomp.exe --rom ".\roms\khcom_eur.gba" --bios ".\gbarecomp\bios\gba_bios.bin"
```

---

## Recompiling the corpus (generating `generated/`)

The `generated/` directory contains the recompiled C++ code of your ROM. The
full recompilation flow uses the `gbarecomp` generator (`gbarecomp/tools/`):

1. Run the generator with the game config and your ROM:
   `gbarecomp/tools/gba_recompile --rom <your ROM> --config game_static.toml
   --out generated`. It discovers functions reachable from the config's entry
   and `extra_func` seeds and writes the `recompiled_NNN.cpp` shards +
   `dispatch_table.cpp` + `symbol_map.cpp`.
2. Optionally seed real symbol names: produce a symbol TSV
   (`addr<TAB>mode<TAB>name`) with a disassembler and pass
   `--symbols <your.tsv>`. A dedicated importer that normalizes Ghidra /
   zeldaret-tmc output into that TSV (`gbarecomp/tools/symbol_import`) is
   planned but not yet implemented.
3. Validate the hashes: the expected ROM is registered in `game_static.toml`
   and the runtime aborts on hash mismatch before executing any code.

**Important:** the `generated/` in this checkout is **versioned** and is the
corpus used by the build; if you regenerate it, do so from **your own ROM** to
keep the hashes consistent (see `docs/NOTICE.md`).

---

## Relevant CMake options

| Option | Default | Effect |
|---|---|---|
| `-DCMAKE_BUILD_TYPE=Release` | — | Optimization + static link |
| `-DGBARECOMP_STATIC_MINGW=ON` | ON (Release) | Embeds SDL2 + C++ runtime in the exe |
| `-DGBARECOMP_SDL2_OK` | auto | Detects SDL2 in mingw64 |
| `-DGBARECOMP_MINGW_PREFIX_UNIX` | `/c/msys64/mingw64` | mingw64 root (SDL2/include) |
| `-DGBARECOMP_SELFHEAL_MC_DIR` | off | Self-heal shared with MinishCapRecomp (opt-in) |
| `-DGBARECOMP_ENABLE_PRISM=ON/OFF` | ON | Include or remove the optional Prism fallback/import dependency |
| `-DKHRECOMP_NVDA_CLIENT_DLL=<path>` | empty | Copy an NVDA client DLL beside `KHRecomp.exe` after build |

Native NVDA/SAPI support is compiled on Windows without any NVDA import
library. The client DLL is discovered at runtime. To copy one automatically:

```powershell
cmake -S . -B build -G "MinGW Makefiles" `
  -DKHRECOMP_NVDA_CLIENT_DLL="C:/path/to/nvdaControllerClient.dll"
```

Prism remains automatic when `GBARECOMP_ENABLE_PRISM=ON`: CMake detects
`<repo>/prism/include/prism.h` and links `libprism.a` (Windows) or `prism.lib`
(MSVC). Set `-DGBARECOMP_ENABLE_PRISM=OFF` for a native-only build with no
`prism.dll` dependency; direct NVDA and system SAPI remain available.

The Windows build also creates `KHRecompA11yProbe.exe`, which tests the chosen
backend without loading a BIOS or ROM.

---

## Common troubleshooting

- **`fatal error: SDL.h: No such file`** — install `mingw-w64-x86_64-SDL2` in
  MSYS2 and confirm `GBARECOMP_MINGW_PREFIX_UNIX`.
- **`cannot find -lstdc++` / wrong toolchain** — make sure the `g++` at the
  front of PATH is the mingw64 one (`C:/msys64/mingw64/bin`), not the old
  (32-bit) MinGW.
- **Divergent corpus (hash mismatch at boot)** — the runtime validates the ROM
  against the hash expected in `game_static.toml`. Use the exact cartridge
  version that generated your `generated/`.
- **Shift+A hotkey says nothing** — run with
  `GBARECOMP_A11Y_BACKEND=nvda` or `sapi` to isolate the failure. For NVDA,
  start NVDA first and put an architecture-matching `nvdaclient.dll` or
  `nvdaControllerClient.dll` beside `KHRecomp.exe`. SAPI uses the system
  `sapi.dll`; do not copy one into the game directory. The startup log prints
  the selected `accessibility_backend`.
- **Slow build** — the corpus has 16 shards and ~26k functions; `-j$(nproc)`
  and an NVMe disk help. The first `generated/` compilation takes minutes.

---

## Tests

See `docs/TESTING.md` for the headless validation matrix (soaks, self-heal,
audio, PPU) and how to reproduce each test with the diagnostic env vars.