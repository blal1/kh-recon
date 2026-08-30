// runtime.h — STUB. Glue that game binaries link against.
//
// Owns lifecycle: ROM load + hash verify, BIOS load, CPU + bus + PPU
// init, scheduler start, debug server start, main loop. The generated
// C from gba_recompile expects this header to provide the dispatch
// entry points and host-platform helpers it calls into.

#pragma once

#include <cstddef>
#include <cstdint>

#include "a11y_source_rules.h"
#include "a11y_obj_text_reader.h"
#include "a11y_value_reader.h"

namespace gbarecomp {

// Snapshot of the display registers at the start of a rendered frame. Games
// that opt into an expanded horizontal view may use this to decide whether the
// current scene has genuinely authored content in the extra margins or must be
// pillarboxed. The callback is deliberately policy-only: it cannot resize the
// shared surface and it is never consulted by the native 240x160 path.
struct ExtendedViewFrameState {
    // Completed-frame counter sampled immediately before the next frame's
    // scanline 0 policy decision. This is observability only: native 240x160
    // rendering never constructs or consults this structure.
    std::uint64_t frame_index = 0;
    std::uint16_t dispcnt = 0;
    std::uint16_t bgcnt[4] = {};
    std::uint16_t bghofs[4] = {};
    std::uint16_t bgvofs[4] = {};
    std::uint16_t win0h = 0;
    std::uint16_t win1h = 0;
    std::uint16_t win0v = 0;
    std::uint16_t win1v = 0;
    std::uint16_t winin = 0;
    std::uint16_t winout = 0;
    std::uint16_t view_width = 240;
    std::uint16_t extra_left = 0;
    std::uint16_t extra_right = 0;
};

enum ExtendedViewMarginMask : std::uint8_t {
    ExtendedViewMarginNone  = 0,
    ExtendedViewMarginLeft  = 1u << 0,
    ExtendedViewMarginRight = 1u << 1,
    ExtendedViewMarginBoth  = ExtendedViewMarginLeft | ExtendedViewMarginRight,
};

// Per-game built-in defaults baked into a game runner at compile time.
// Lets a standalone release .exe (e.g. MinishCapRecomp.exe) ship
// without a sibling game.toml — the runtime falls back to these
// values when no TOML is found and no CLI override is supplied.
//
// All fields are optional. A null pointer / 0 means "no built-in" and
// the runtime keeps whatever it would have used otherwise (BIOS
// constants from GbaBios, empty ROM hash that forces the user to
// provide --config or --rom-sha1).
struct RunOptions {
    const char*   builtin_game_name = nullptr;
    const char*   builtin_rom_sha1  = nullptr;
    std::uint32_t builtin_rom_crc32 = 0;

    // Optional per-game function-entry PCs whose arguments carry source UI
    // strings. These are a conservative default for the accessibility reader;
    // GBARECOMP_A11Y_SOURCE_PCS overrides them for discovery/testing.
    const std::uint32_t* a11y_source_pcs = nullptr;
    std::size_t a11y_source_pc_count = 0;

    // Preferred game-owned source-text rules. Unlike the legacy PC-only list,
    // these identify the exact register, pointer shape and text encoding, so a
    // verified play-mode hook does not inspect unrelated arguments or accept
    // binary data that merely resembles text. Environment discovery settings
    // still override these rules.
    const A11ySourceRule* a11y_source_rules = nullptr;
    std::size_t a11y_source_rule_count = 0;

    // Exact game-owned semantic focus rules. These are evaluated only at the
    // configured translated function entry and read the selected value from
    // real guest memory. They never synthesize input or modify guest state.
    const A11yFocusRule* a11y_focus_rules = nullptr;
    std::size_t a11y_focus_rule_count = 0;

    // Exact game-owned prompt/scene announcements for interactive screens
    // that have no changing selection field, for example a title-screen
    // "Press Start" prompt. They are callback-gated and read-only.
    const A11yPresenceRule* a11y_presence_rules = nullptr;
    std::size_t a11y_presence_rule_count = 0;

    // Exact game-owned OAM-font layouts. These reconstruct text that is
    // genuinely visible as one non-affine OBJ per glyph. Unknown shapes fail
    // closed, and an optional completion marker prevents speech while a line
    // is still being typed.
    const A11yObjTextRule* a11y_obj_text_rules = nullptr;
    std::size_t a11y_obj_text_rule_count = 0;

    // Exact game-owned numeric state fields (for example health). Rules are
    // read-only and fail closed when their validity invariant is not met.
    // Automatic speech is separately opt-in during field acceptance; manual
    // accessibility status review may expose a valid value immediately.
    const A11yValueRule* a11y_value_rules = nullptr;
    std::size_t a11y_value_rule_count = 0;

    // Non-null opts this game into the data-only .gbamod package catalog.
    // Packages target this stable ID plus builtin_rom_sha1 and may activate
    // only trusted callbacks statically registered by the game executable.
    const char* mod_game_id = nullptr;
    // Make an adaptive-view feature authoritative over legacy TOML, CLI, and
    // environment inputs. Games with unrelated catalogs leave this false.
    bool mod_owns_adaptive_view = false;

    // Extended horizontal view is a game-owned enhancement capability, not a
    // generic emulator toggle. Values above the native 240 are the opt-in;
    // the default therefore makes stale config/environment settings inert.
    std::uint16_t max_view_width = 240;

    // A separate extended-view policy for games whose logical width follows
    // the live host-window aspect ratio. This ceiling is deliberately not
    // max_view_width: opting into resize-driven view does not also authorize
    // fixed --view-width modes. The launcher/CLI must explicitly opt in with
    // --resize-view; an accompanying --view-width may seed the initial
    // windowed aspect, while adaptive fullscreen follows the host display.
    std::uint16_t max_resize_view_width = 240;
    bool resize_driven_view = false;

    // Optional game-owned content initializer. Called exactly once, after the
    // first non-native view has been authorized and applied. For a fixed view
    // that is during startup; for resize-driven view it is deferred until the
    // host aspect first expands past 240. Keeping this null at 240 preserves
    // the generated function-entry fast path too.
    void (*extended_view_init)(std::uint32_t extra_left,
                               std::uint32_t extra_right) = nullptr;

    // Optional per-frame scene policy for the expanded surface. Return a mask
    // of ExtendedViewMarginLeft/Right for sides that are safe to render from
    // the live PPU state. Every unapproved side is painted black. This makes a
    // game's opt-in fail closed during menus, transitions, unsupported camera
    // modes and partially restored save states instead of exposing wrapped or
    // stale VRAM. Null preserves the existing renderer-owned behavior used by
    // games with their own margin providers.
    std::uint8_t (*extended_view_policy)(
        const ExtendedViewFrameState& state) = nullptr;

    // This cartridge carries a solar sensor. Unlike the RTC there is no ROM
    // signature to detect one from, so it has to be declared. Games that leave
    // this false are unaffected; GBARECOMP_SOLAR still forces it on for
    // experiments, and RECOMP_SOLAR_OFF forces it off regardless.
    bool has_solar_sensor = false;

    // Optional game-owned light source for the cartridge solar sensor
    // (gba_solar.h). Emulating the sensor is a runner CAPABILITY; deciding
    // where light comes from is game POLICY, so anything with I/O — a camera,
    // a weather service — belongs in the game binary behind this seam and not
    // in the engine. Returns host brightness, 0 = dark, 255 = full sun.
    //
    // Sampled once per ADC conversion on the guest's thread, so it MUST be
    // non-blocking: a network-backed provider polls on its own thread and
    // answers from cache. Null leaves the sensor dark until a configured solar
    // hotkey is pressed, which is the pre-existing behaviour.
    //
    // SolarBrighter/SolarDimmer override this while set; SolarLive releases
    // the override. All three are unbound by default.
    std::uint8_t (*solar_provider)() = nullptr;

    // ---- game-owned items appended to the in-game settings menu -------------
    // The runtime builds the common surface (display, audio, save states) from
    // recomp-ui's standard catalog, which necessarily knows nothing about any
    // one cartridge. A game with its own player-facing settings — Boktai's
    // light source, for instance — contributes them here instead of teaching
    // the engine about them, so the only alternative to a menu entry is not an
    // undocumented keystroke.
    //
    // ui_extra_items points at an array of recomp-ui `RecompRuntimeUiItem`,
    // deliberately typed as void* so runtime.h stays parseable (and RunOptions
    // stays one layout) in builds compiled without the runtime-UI headers. The
    // array and every string it references must outlive run_game().
    //
    // Keys the engine does not recognize fall through to these callbacks, which
    // return non-zero when they handled the key. Called on the main loop's
    // thread between frames, never mid-frame.
    const void* ui_extra_items      = nullptr;
    std::size_t ui_extra_item_count = 0;
    int (*ui_get)(const char* key, int* value_out) = nullptr;
    int (*ui_set)(const char* key, int value)      = nullptr;
    int (*ui_action)(const char* key)              = nullptr;
    // Greys an item out. Unlike the three above this is a positive answer
    // (non-zero = selectable), so a game that only wants to disable a couple
    // of keys returns 1 for everything else. Null = everything enabled.
    int (*ui_enabled)(const char* key)             = nullptr;
    // Text-valued settings (recomp-ui's RECOMP_RUNTIME_UI_TEXT). ui_get_text
    // fills buf NUL-terminated; ui_set_text returns non-zero if it accepted the
    // value. A postal code or a server address is neither a number nor a fixed
    // choice, and stepping one with -/+ is unusable.
    int (*ui_get_text)(const char* key, char* buf, std::size_t buf_len) = nullptr;
    int (*ui_set_text)(const char* key, const char* value) = nullptr;

    // ---- pre-boot launcher identity (launcher_seam.h, RECOMP_LAUNCHER builds) --
    // Consumed by the recomp-ui launcher seam a game's main() runs BEFORE
    // run_game(); the runtime itself never reads these. All optional.
    const char* launcher_region = nullptr;      // display region, e.g. "USA"
    // The game's default game.toml path (GBARECOMP_DEFAULT_GAME_CONFIG). The
    // seam reads its [rom].path / [bios].path to PREFILL the launcher when no
    // rom.cfg / bios.cfg sidecar exists yet, so a first run isn't blank.
    const char* launcher_game_config = nullptr;
    // Optional launcher state/cache filenames, relative to the executable dir.
    // Multi-variant repos can use these to keep side-by-side launchers from
    // sharing one config.ini / rom.cfg in the same build output directory.
    const char* launcher_config_filename = nullptr;
    const char* launcher_keybinds_filename = nullptr;
    const char* launcher_rom_cache_filename = nullptr;
    const char* launcher_bios_cache_filename = nullptr;
    const char* launcher_save_path = nullptr;   // explicit save file (game.toml
                                                // [save].path); null => <rom>.sav
                                                // derived from the seeded ROM
    // Keep an implemented extended-view mode out of the public launcher while
    // it is still being profiled. Explicit CLI/TOML opt-ins remain available.
    // Defaults true so existing games (including MMZ) retain today's UI.
    bool launcher_expose_widescreen = true;
    // Show recomp-ui's Adaptive view toggle for this game. Runtime support
    // (resize_driven_view + max_resize_view_width) is necessary but not
    // sufficient: every title must explicitly opt into the launcher surface
    // after its live-resize presentation has been validated.
    bool launcher_expose_adaptive_view = false;
    // Show recomp-ui's controller-motion sensitivity surface. The runtime
    // remains responsible for discovering a sensor and mapping its angular
    // rate onto the cartridge peripheral.
    bool launcher_expose_gyro = false;
    // Optional renderer enhancements exposed as independent recomp-ui Video
    // toggles. Defaults are explicit per game so an older config.ini that
    // lacks the new keys inherits the title's intended shipped behavior.
    bool launcher_expose_sharp_filter = false;
    bool launcher_default_sharp_filter = false;
    bool launcher_expose_affine_filter = false;
    bool launcher_default_affine_filter = false;
    // >240 offers the launcher's 16:9 widescreen toggle, mapped to
    // --view-width <this> when enabled. 0/240 = no widescreen surface shown.
    // Games with MULTIPLE extended widths use the aspect vocabulary below
    // instead (takes precedence when set).
    std::uint16_t widescreen_view_width = 0;
    // Game-supplied aspect vocabulary for the launcher's aspect cycle
    // (EXPERIMENTAL-tagged). labels/view_widths are parallel arrays of
    // num_aspects entries; index 0 must be the native 240 view. The
    // committed index maps to --view-width <view_widths[index]>.
    // e.g. Mega Man Zero: {"3:2 (Native)","9:5 (288 px)","12:5 (384 px)",
    // "6:2 (480 px)"} / {240, 288, 384, 480}.
    const char* const*   launcher_aspect_labels = nullptr;
    const std::uint16_t* launcher_aspect_view_widths = nullptr;
    int                  launcher_num_aspects = 0;
    // Box-art image path relative to the assets dir staged next to the exe;
    // null => the launcher's default "assets/img/boxart.tga". Multi-variant
    // repos stage one file per variant (e.g. "assets/img/boxart_firered.tga").
    const char* launcher_boxart = nullptr;
};

int run_game(int argc, char** argv, const RunOptions& opts = {});

}  // namespace gbarecomp
