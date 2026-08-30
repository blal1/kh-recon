// main.cpp — KHRecomp entry point.
//
// Every gbarecomp game binary takes BOTH a BIOS and a ROM at launch.
// The CLI accepts:
//
//   KHRecomp [--bios <path>] [--rom <path>] [game.toml]
//
// All three are optional on the command line; missing values are
// pulled from game.toml. Hashes are verified before any code runs.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "kh_widescreen.h"
#include "runtime.h"

namespace {

void enable_accessibility_by_default() {
    if (std::getenv("GBARECOMP_A11Y")) return;
#ifdef _WIN32
    _putenv_s("GBARECOMP_A11Y", "1");
#else
    setenv("GBARECOMP_A11Y", "1", 0);
#endif
}

// Verified on the pinned European ROM: this function receives R0 as a
// pointer-table entry for the currently selected localized help/prompt string.
// The exact rule avoids scanning unrelated registers and enables KH's embedded
// dialogue control-code decoder without weakening generic discovery filters.
constexpr gbarecomp::A11ySourceRule kA11ySourceRules[] = {
    {0x0805E924u, 0, gbarecomp::A11yPointerMode::Indirect,
     gbarecomp::A11yTextEncoding::KhComEuropean},
};

// Verified semantic focus rules for the pinned European ROM. The language
// selector stores its selection in a global halfword and therefore needs both
// an exact callback gate and a separately verified activity flag. The file
// selector keeps its value inside an R0-relative scene object. Neither rule
// scans arbitrary RAM and both remain read-only host observers.
constexpr const char* kLanguageLabels[] = {
    "English",
    "Italiano",
    "Français",
    "Español",
    "Deutsch",
};

constexpr const char* kFileSlotLabels[] = {
    "File 1",
    "File 2",
};

// Empty-save title menu. Only the value observed and verified on the pinned
// European ROM is named. Save-bearing variants may expose additional values;
// those remain intentionally silent until their order and semantics are
// proven rather than guessed.
constexpr const char* kTitleMenuLabels[] = {
    "New Game",
};

constexpr gbarecomp::A11yFocusRule kA11yFocusRules[] = {
    // European first-boot language menu. The menu update callback at
    // 0x08009E10 owns the global selection halfword at 0x02033FC0. A
    // generated-code watchpoint proved the Down writer at 0x08009E82 and a
    // four-press replay proved the complete 0..4 label order.
    {0x08009E10u, 0, 0, 2, 0,
     kLanguageLabels, sizeof(kLanguageLabels) / sizeof(kLanguageLabels[0]),
     "Language: ", " selected.", 30, true,
     gbarecomp::A11yFocusAddressMode::Absolute, 0x02033FC0u,
     0x02033FC4u, 1, 0xFFu, 1u},
    // Empty-save title menu. The callback owns an R0 scene object whose +0x44
    // field points to the live selection halfword. The same object's +0x5C
    // state must equal 1 while the menu is accepting input. A cold-state
    // replay verified value 0 as NEW GAME; all other values fail closed.
    {0x080D3574u, 0, 0x44, 2, 0,
     kTitleMenuLabels, sizeof(kTitleMenuLabels) / sizeof(kTitleMenuLabels[0]),
     nullptr, " selected.", 180, true,
     gbarecomp::A11yFocusAddressMode::RegisterIndirect, 0,
     0, 4, 0xFFFFFFFFu, 1u,
     0, gbarecomp::A11yFocusGuardMode::RegisterRelative, 0x5C},
    {0x080E820Cu, 0, 0x33E, 1, 0,
     kFileSlotLabels, sizeof(kFileSlotLabels) / sizeof(kFileSlotLabels[0]),
     nullptr, " selected.", 30, true},
};

// Presence-only screens have an actionable prompt but no changing cursor
// value. A cold-cache deterministic trace proved that 0x080D312E executes
// continuously while the European title screen displays "PRESS START" and is
// absent from the following New Game menu after Start is accepted.
constexpr gbarecomp::A11yPresenceRule kA11yPresenceRules[] = {
    {0x080D312Eu, "Press Start.", 30, true},
};


// KH CoM draws dialogue as one 16x16 OBJ per visible glyph.  These hashes are
// display-oriented pixel signatures captured from the pinned European ROM;
// tile numbers are deliberately absent because the game reuses and relocates
// glyph slots between lines.  The first eight Castle Oblivion dialogue boxes
// provide a deterministic, conflict-checked seed alphabet.  Straight and
// typographic apostrophes render with the same shape and are normalized to the
// screen-reader-friendly ASCII apostrophe.
constexpr gbarecomp::A11yObjGlyph kDialogueGlyphs[] = {
    {UINT64_C(0x6E4D25D0F65C6A70), "!"},
    {UINT64_C(0x8047A6C98A5916BE), "'"},
    {UINT64_C(0x456C7105D5B0DD7E), ","},
    {UINT64_C(0xF589ACE4618EEED9), "."},
    {UINT64_C(0x4A4DA46133A46D93), ":"},
    {UINT64_C(0x45389FEF4E28BCBE), "?"},
    {UINT64_C(0x10DBCEF3ACD6E6D2), "—"},
    {UINT64_C(0xE866A239D6806C33), "A"},
    {UINT64_C(0xFF5C7906D3B8738F), "B"},
    {UINT64_C(0xD532E2EC3CE23B48), "C"},
    {UINT64_C(0xE5DDD0D5CE6BBBDB), "D"},
    {UINT64_C(0x0656AE7440B6D2A5), "G"},
    {UINT64_C(0x3F1913C9D8D818A0), "H"},
    {UINT64_C(0xAFC31F91CC4D8F8A), "I"},
    {UINT64_C(0x81A098B3DBA009CF), "J"},
    {UINT64_C(0x5C8D0DD094D60961), "K"},
    {UINT64_C(0x52F7F7DA6BFC9588), "L"},
    {UINT64_C(0x6C7836881329F78F), "M"},
    {UINT64_C(0x7023B40290E4A83F), "O"},
    {UINT64_C(0xBD1084A10AA2E71C), "P"},
    {UINT64_C(0x2D339B645F450AF7), "R"},
    {UINT64_C(0x2EFE02B413112340), "S"},
    {UINT64_C(0xD8A68D6B0BFE4264), "T"},
    {UINT64_C(0x89860427BC89E7D0), "U"},
    {UINT64_C(0x572E9CA48DC5796F), "W"},
    {UINT64_C(0x485F63AA155DD94C), "Y"},
    {UINT64_C(0xC693C13D79063395), "a"},
    {UINT64_C(0x775740126E771537), "b"},
    {UINT64_C(0x98D01D37B6F9B0E4), "c"},
    {UINT64_C(0x76A2426874789B27), "d"},
    {UINT64_C(0xF4C2A4CA3DDCEA46), "e"},
    {UINT64_C(0xD3F16E6E8EBA29DF), "f"},
    {UINT64_C(0x776C2828FEA47791), "g"},
    {UINT64_C(0x4ECBE99F19E7DD35), "h"},
    {UINT64_C(0xC3CE5A13D4DCF437), "i"},
    {UINT64_C(0x985EDF2D2C54964C), "j"},
    {UINT64_C(0x2358DBC2A8C10FD9), "k"},
    {UINT64_C(0x9DC02041A5F79E29), "l"},
    {UINT64_C(0x496517AC1B954D7A), "m"},
    {UINT64_C(0x8FE06F97E0F7D1E1), "n"},
    {UINT64_C(0x4843495DD52B6EB7), "o"},
    {UINT64_C(0xF313465DC5D4110B), "p"},
    {UINT64_C(0xECD035CC6EB8CC5D), "r"},
    {UINT64_C(0x3F19EFB7E1C8EA18), "s"},
    {UINT64_C(0x4F1BA5B9C5CECA16), "t"},
    {UINT64_C(0x722CD5371500E755), "u"},
    {UINT64_C(0xB5F22534D3744E18), "v"},
    {UINT64_C(0x2404D9EEE8EF0D7A), "w"},
    {UINT64_C(0x70A2F54C5D026C1B), "y"},
    {UINT64_C(0xB498641CE3F135A9), "…"},
    {UINT64_C(0x59937DE549DA5C70), "+"},
};

constexpr gbarecomp::A11yObjTextRule kA11yObjTextRules[] = {
    // Castle Oblivion dialogue text. Visible characters are 16x16, palette
    // bank 0, priority 0, and occupy up to three rows at y=102/114/126 or
    // one/two rows at y=108/120. A stable 8x16 bank-7 advance marker appears
    // only after typewriter animation completes, so automatic reading never
    // announces partial lines. A 2-pixel inter-glyph hole is the verified word
    // boundary (ordinary adjacent glyphs have no hole).
    {0, 239, 96, 136, 16, 16, 0, 0, 2, 3, 2,
     UINT64_C(0x7A8B9D8D998CF914), 8, 16, 7, 0,
     kDialogueGlyphs,
     sizeof(kDialogueGlyphs) / sizeof(kDialogueGlyphs[0])},

    // Early-game tutorial panel. The title/action names use palette bank 6
    // while explanatory text uses bank 5, but both share the same verified
    // 16x16 glyph shapes. This family has no completion-arrow sprite and is
    // built with a typewriter effect, so automatic speech additionally requires
    // the verified '+' control-pad glyph and one second of unchanged text.
    // Coordinates exclude the battle HUD and character sprites below the panel.
    {40, 200, 8, 44, 16, 16, 0, 0, 2, 3, 8,
     0, 0, 0, 0, 0,
     kDialogueGlyphs,
     sizeof(kDialogueGlyphs) / sizeof(kDialogueGlyphs[0]),
     static_cast<std::uint16_t>((1u << 5) | (1u << 6)),
     "Tutorial: ",
     UINT64_C(0x59937DE549DA5C70),  // verified '+' control-pad glyph
     60},                         // ~1 s unchanged before auto-speech
};


// Verified battle-HUD health mapping for the pinned European ROM. These fields
// remain game-owned rather than entering the generic GBA core. Guest code at
// 0x080CE2B6 and 0x080F269E adds a heal amount to 0x0203A1F2 and clamps the
// result against 0x0203A2B8. Guest code near 0x0801384C initializes the latter
// to 80, while 0x08013904 raises it in +15 steps with an explicit cap. This is
// sufficient to identify current HP vs maximum HP without relying on a cheat
// table or decompilation as execution truth. Automatic combat narration remains
// opt-in through GBARECOMP_A11Y_VALUE_AUTO=1: stable decreases are spoken as
// damage, increases as healing, and <=25% HP is marked critical. Manual Shift+V
// remains immediate regardless of the automatic-speech setting.
constexpr gbarecomp::A11yValueRule kA11yValueRules[] = {
    {"Health", 0x0203A1F2u, 0x0203A2B8u, 2,
     0, 560, 1, 560, true, 8, false,
     true, 25},  // delta narration; critical at <=25%
};

void print_usage() {
    std::printf(
        "KHRecomp [--bios <path>] [--rom <path>] [game.toml]\n"
        "\n"
        "Both BIOS and ROM are required (either via flags or via the\n"
        "[bios] / [rom] sections of game.toml). The runtime refuses\n"
        "to start unless both hash-verify.\n"
        "\n"
        "Headless/deterministic flags: --steps <N>, --frames <N>,\n"
        "--no-window, --tcp <port>, --dump-bmp <prefix>.\n"
        "\n"
        "Expanded view: --view-width 284 enables KH's opt-in 16:9\n"
        "surface; --view-width 240 keeps the faithful GBA view.\n"
        "Discovery: GBARECOMP_KH_WS_PROFILE=<file.csv> records\n"
        "scene-policy spans and scroll ranges without changing output.\n");
}

}  // namespace

int main(int argc, char** argv) {
    std::printf("KHRecomp (Kingdom Hearts: Chain of Memories static recomp)\n");
    enable_accessibility_by_default();

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 ||
            std::strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
    }

    // Built-in defaults so a standalone KHRecomp.exe ships without a
    // sibling game.toml. The runtime falls back to these values when
    // no TOML is found and no CLI override is supplied.
    gbarecomp::RunOptions opts;
    opts.builtin_game_name  = "Kingdom Hearts: Chain of Memories";
    opts.builtin_rom_sha1   = "8db73586cdb11b3795907edebf43228dbcd3e6b2";
    // CRC32 of the pinned EU ROM (same dump the SHA-1 above gates on).
    opts.builtin_rom_crc32  = 0x772D97FBu;
    opts.a11y_source_rules = kA11ySourceRules;
    opts.a11y_source_rule_count =
        sizeof(kA11ySourceRules) / sizeof(kA11ySourceRules[0]);
    opts.a11y_focus_rules = kA11yFocusRules;
    opts.a11y_focus_rule_count =
        sizeof(kA11yFocusRules) / sizeof(kA11yFocusRules[0]);
    opts.a11y_presence_rules = kA11yPresenceRules;
    opts.a11y_presence_rule_count =
        sizeof(kA11yPresenceRules) / sizeof(kA11yPresenceRules[0]);
    opts.a11y_obj_text_rules = kA11yObjTextRules;
    opts.a11y_obj_text_rule_count =
        sizeof(kA11yObjTextRules) / sizeof(kA11yObjTextRules[0]);
    // Verified numeric HUD fields are always available for manual review.
    // Automatic change speech remains a separate environment opt-in.
    opts.a11y_value_rules = kA11yValueRules;
    opts.a11y_value_rule_count =
        sizeof(kA11yValueRules) / sizeof(kA11yValueRules[0]);
    // Opt-in mechanical 16:9 surface. The KH-owned policy renders margins only
    // when every enabled text BG is backed by a genuine 512px tilemap and no
    // native window mask or OBJ layer is active; all other scenes pillarbox.
    opts.max_view_width = 284;
    opts.widescreen_view_width = 284;
    opts.extended_view_policy = khrecomp::extended_view_policy;
    opts.launcher_region    = "Europe";
    opts.launcher_game_config = "game.toml";

    return gbarecomp::run_game(argc, argv, opts);
}
