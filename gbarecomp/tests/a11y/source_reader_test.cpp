#include "a11y_source_reader.h"

#include "gba_bus.h"
#include "runtime_arm.h"
#include "runtime_bus_bridge.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <vector>

namespace {
// CHECK() is compiled out under -DNDEBUG (Release builds), which would make
// this whole suite pass vacuously. Use a failure counter that always runs so
// the reader behavior is actually verified in every build type.
int g_check_failures = 0;
#define CHECK(expr)                                                         \
    do {                                                                    \
        if (!(expr)) {                                                      \
            std::printf("FAIL %s (line %d)\n", #expr, __LINE__);           \
            ++g_check_failures;                                             \
        }                                                                   \
    } while (0)

int g_chain_calls = 0;
void prior_hook(uint32_t pc) {
    CHECK(pc == 0x0805E924u || pc == 0x08009E10u ||
          pc == 0x080D312Eu || pc == 0x080D3574u ||
          pc == 0x080E820Cu ||
          pc == 0x080F0000u || pc == 0x080F0010u ||
          pc == 0x080F0020u || pc == 0x080F0030u ||
          pc == 0x080E8300u);
    ++g_chain_calls;
}
}  // namespace

int main() {
    std::vector<uint8_t> rom(0x400, 0);
    const uint32_t text_address = 0x08000080u;
    rom[0x20] = static_cast<uint8_t>(text_address);
    rom[0x21] = static_cast<uint8_t>(text_address >> 8);
    rom[0x22] = static_cast<uint8_t>(text_address >> 16);
    rom[0x23] = static_cast<uint8_t>(text_address >> 24);

    // Real KH CoM-style controls: 0x1F is an embedded line boundary and
    // 0x92 is the Windows-1252 right apostrophe used in the European ROM.
    const uint8_t text[] = {
        'O','h',',',' ','b','u','t',' ','y','o','u',' ','d','o','.',0x1F,
        'Y','o','u',' ','d','o','n',0x92,'t',' ','m','e','a','n','.',0x19,
        'U','n',' ','c',0x9C,'u','r','.',0
    };
    std::memcpy(rom.data() + 0x80, text, sizeof(text));
    const char ignored[] = "This unrelated register must not be read.";
    std::memcpy(rom.data() + 0x180, ignored, sizeof(ignored));

    gba::GbaBus bus;
    bus.set_rom(rom.data(), rom.size());
    gbarecomp::set_active_bus(&bus);

    constexpr uint32_t pc = 0x0805E924u;
    constexpr gbarecomp::A11ySourceRule rule = {
        pc, 0, gbarecomp::A11yPointerMode::Indirect,
        gbarecomp::A11yTextEncoding::KhComEuropean};
    static constexpr const char* focus_labels[] = {"File 1", "File 2"};
    constexpr uint32_t focus_pc = 0x080E820Cu;
    constexpr uint32_t focus_object = 0x02000100u;
    constexpr gbarecomp::A11yFocusRule focus_rule = {
        focus_pc, 0, 0x20, 1, 0,
        focus_labels, sizeof(focus_labels) / sizeof(focus_labels[0]),
        nullptr, " selected.", 30, true};
    static constexpr const char* language_labels[] = {
        "English", "Italiano", "Français", "Español", "Deutsch"};
    constexpr uint32_t language_pc = 0x08009E10u;
    constexpr uint32_t language_address = 0x02000200u;
    constexpr uint32_t language_guard = 0x02000204u;
    constexpr gbarecomp::A11yFocusRule language_rule = {
        language_pc, 0, 0, 2, 0, language_labels,
        sizeof(language_labels) / sizeof(language_labels[0]),
        "Language: ", " selected.", 30, true,
        gbarecomp::A11yFocusAddressMode::Absolute, language_address,
        language_guard, 1, 0xFFu, 1u};
    static constexpr const char* title_labels[] = {"New Game"};
    constexpr uint32_t title_pc = 0x080D3574u;
    constexpr uint32_t title_object = 0x02000300u;
    constexpr uint32_t title_selection = 0x02000380u;
    constexpr gbarecomp::A11yFocusRule title_rule = {
        title_pc, 0, 0x44, 2, 0, title_labels,
        sizeof(title_labels) / sizeof(title_labels[0]),
        nullptr, " selected.", 30, true,
        gbarecomp::A11yFocusAddressMode::RegisterIndirect, 0,
        0, 4, 0xFFFFFFFFu, 1u,
        0, gbarecomp::A11yFocusGuardMode::RegisterRelative, 0x5C};
    // Paired focus values (Phase 2P): a focus announcement may include a
    // verified numeric field the same callback owns. These rules model a
    // deck/card menu across all three address shapes.
    static constexpr const char* deck_labels[] = {"Fire", "Blizzard"};
    constexpr uint32_t deck_pc = 0x080F0000u;
    constexpr uint32_t deck_object = 0x02000400u;
    constexpr gbarecomp::A11yFocusValue deck_value = {
        0x14, 0, 0, 2, 0, 99, nullptr, " remaining"};
    constexpr gbarecomp::A11yFocusRule deck_rule = {
        deck_pc, 0, 0x10, 1, 0, deck_labels,
        sizeof(deck_labels) / sizeof(deck_labels[0]),
        nullptr, " selected.", 30, true,
        gbarecomp::A11yFocusAddressMode::RegisterRelative, 0,
        0, 1, 0xFFFFFFFFu, 0, 0,
        gbarecomp::A11yFocusGuardMode::Absolute, 0,
        deck_value};
    constexpr uint32_t stock_pc = 0x080F0010u;
    constexpr uint32_t stock_focus = 0x02000500u;
    constexpr gbarecomp::A11yFocusValue stock_value = {
        0, 0, 0x02000504u, 1, 0, 9, nullptr, " in deck"};
    constexpr gbarecomp::A11yFocusRule stock_rule = {
        stock_pc, 0, 0, 1, 0, deck_labels,
        sizeof(deck_labels) / sizeof(deck_labels[0]),
        "Card: ", " selected.", 30, true,
        gbarecomp::A11yFocusAddressMode::Absolute, stock_focus,
        0, 1, 0xFFFFFFFFu, 0, 0,
        gbarecomp::A11yFocusGuardMode::Absolute, 0,
        stock_value};
    constexpr uint32_t slot_pc = 0x080F0020u;
    constexpr uint32_t slot_object = 0x02000600u;
    constexpr gbarecomp::A11yFocusValue slot_value = {
        0, 0x18, 0, 1, 0, 8, nullptr, " cards"};
    constexpr gbarecomp::A11yFocusRule slot_rule = {
        slot_pc, 0, 0x40, 1, 0, deck_labels,
        sizeof(deck_labels) / sizeof(deck_labels[0]),
        nullptr, " selected.", 30, true,
        gbarecomp::A11yFocusAddressMode::RegisterIndirect, 0,
        0, 4, 0xFFFFFFFFu, 1u, 0x50,
        gbarecomp::A11yFocusGuardMode::Absolute, 0,
        slot_value};
    // Silent-initial paired rule (announce_initial=false): the first valid
    // focus+count is established as a baseline without speech, and only a
    // later change (focus or count) announces. This is the composition a
    // combat/card-count rule will use.
    constexpr uint32_t baseline_pc = 0x080F0030u;
    constexpr uint32_t baseline_object = 0x02000700u;
    constexpr gbarecomp::A11yFocusValue baseline_value = {
        0x14, 0, 0, 2, 0, 99, nullptr, " remaining"};
    constexpr gbarecomp::A11yFocusRule baseline_rule = {
        baseline_pc, 0, 0x10, 1, 0, deck_labels,
        sizeof(deck_labels) / sizeof(deck_labels[0]),
        nullptr, " selected.", 30, false,
        gbarecomp::A11yFocusAddressMode::RegisterRelative, 0,
        0, 1, 0xFFFFFFFFu, 0, 0,
        gbarecomp::A11yFocusGuardMode::Absolute, 0,
        baseline_value};
    constexpr gbarecomp::A11yFocusRule focus_rules[] = {
        language_rule, title_rule, focus_rule,
        deck_rule, stock_rule, slot_rule, baseline_rule};
    constexpr uint32_t presence_pc = 0x080D312Eu;
    constexpr uint32_t presence_guard = 0x02000208u;
    constexpr gbarecomp::A11yPresenceRule presence_rule = {
        presence_pc, "Press Start.", 30, true,
        presence_guard, 1, 0xFFu, 1u};
    g_runtime_fn_entry_hook = &prior_hook;
    {
        gbarecomp::A11ySourceTextReader reader;
        reader.set_default_rules(&rule, 1);
        reader.set_default_focus_rules(
            focus_rules, sizeof(focus_rules) / sizeof(focus_rules[0]));
        reader.set_default_presence_rules(&presence_rule, 1);
        reader.set_enabled(true);
        reader.install();

        g_cpu.R[0] = 0x08000020u;  // pointer-table entry
        g_cpu.R[1] = 0x08000180u;  // valid text, deliberately not in the rule
        g_cpu.R[2] = g_cpu.R[3] = 0;
        CHECK(g_runtime_fn_entry_hook != nullptr);
        g_runtime_fn_entry_hook(pc);
        CHECK(g_chain_calls == 1);
        CHECK(reader.observe(0) == "Oh, but you do. You don't mean. Un cœur.");
        CHECK(reader.observe(0).empty());  // repeat suppression

        // Presence-only prompts are callback-gated just like focus fields, but
        // announce a fixed actionable label once on scene entry.
        bus.ewram_ptr()[0x208] = 0;
        g_runtime_fn_entry_hook(presence_pc);
        CHECK(reader.observe_focus(0).empty());
        bus.ewram_ptr()[0x208] = 1;
        g_runtime_fn_entry_hook(presence_pc);
        CHECK(reader.observe_focus(0) == "Press Start.");
        g_runtime_fn_entry_hook(presence_pc);
        CHECK(reader.observe_focus(0).empty());
        g_runtime_fn_entry_hook(0x080E8300u);
        CHECK(reader.observe_focus(0).empty());

        // Absolute focus rules support verified global menu state while still
        // requiring the exact owner callback. This models KH's language menu.
        bus.ewram_ptr()[0x200] = 0;
        bus.ewram_ptr()[0x201] = 0;
        bus.ewram_ptr()[0x204] = 0;
        g_runtime_fn_entry_hook(language_pc);
        CHECK(reader.observe_focus(0).empty());  // boot: guard inactive
        bus.ewram_ptr()[0x204] = 1;
        g_runtime_fn_entry_hook(language_pc);
        CHECK(reader.observe_focus(0) ==
               "Language: English selected.");
        g_runtime_fn_entry_hook(language_pc);
        CHECK(reader.observe_focus(0).empty());
        bus.ewram_ptr()[0x200] = 1;
        g_runtime_fn_entry_hook(language_pc);
        CHECK(reader.observe_focus(0) ==
               "Language: Italiano selected.");
        bus.ewram_ptr()[0x200] = 4;
        g_runtime_fn_entry_hook(language_pc);
        CHECK(reader.observe_focus(0) ==
               "Language: Deutsch selected.");
        bus.ewram_ptr()[0x204] = 0;
        g_runtime_fn_entry_hook(language_pc);
        CHECK(reader.observe_focus(0).empty());
        bus.ewram_ptr()[0x204] = 1;
        g_runtime_fn_entry_hook(language_pc);
        CHECK(reader.observe_focus(0) ==
               "Language: Deutsch selected.");
        // The same global value is silent at an unrelated function.
        bus.ewram_ptr()[0x200] = 2;
        g_runtime_fn_entry_hook(0x080E8300u);
        CHECK(reader.observe_focus(0).empty());

        // Register-indirect focus rules cover scene objects that own a pointer
        // to a separately allocated cursor structure. A register-relative
        // state guard prevents the pre-render/setup calls from announcing.
        g_cpu.R[0] = title_object;
        const uint32_t title_pointer_off = 0x344u;
        bus.ewram_ptr()[title_pointer_off + 0] =
            static_cast<uint8_t>(title_selection);
        bus.ewram_ptr()[title_pointer_off + 1] =
            static_cast<uint8_t>(title_selection >> 8);
        bus.ewram_ptr()[title_pointer_off + 2] =
            static_cast<uint8_t>(title_selection >> 16);
        bus.ewram_ptr()[title_pointer_off + 3] =
            static_cast<uint8_t>(title_selection >> 24);
        bus.ewram_ptr()[0x35C] = 0;
        bus.ewram_ptr()[0x35D] = 0;
        bus.ewram_ptr()[0x35E] = 0;
        bus.ewram_ptr()[0x35F] = 0;
        bus.ewram_ptr()[0x380] = 0;
        bus.ewram_ptr()[0x381] = 0;
        g_runtime_fn_entry_hook(title_pc);
        CHECK(reader.observe_focus(0).empty());

        bus.ewram_ptr()[0x35C] = 1;
        g_runtime_fn_entry_hook(title_pc);
        CHECK(reader.observe_focus(0) == "New Game selected.");
        g_runtime_fn_entry_hook(title_pc);
        CHECK(reader.observe_focus(0).empty());

        // Unverified save-bearing variants fail closed instead of receiving a
        // guessed label. Returning to the verified value is fresh focus.
        bus.ewram_ptr()[0x380] = 1;
        g_runtime_fn_entry_hook(title_pc);
        CHECK(reader.observe_focus(0).empty());
        bus.ewram_ptr()[0x380] = 0;
        g_runtime_fn_entry_hook(title_pc);
        CHECK(reader.observe_focus(0) == "New Game selected.");

        // The same object is never read from a foreign callback, and leaving
        // the menu state clears semantic focus.
        g_runtime_fn_entry_hook(0x080E8300u);
        CHECK(reader.observe_focus(0).empty());
        bus.ewram_ptr()[0x35C] = 3;
        g_runtime_fn_entry_hook(title_pc);
        CHECK(reader.observe_focus(0).empty());

        // Semantic focus is gated by the exact file-select callback and reads
        // the real guest selection byte. Returning to a previously selected
        // item must be announced immediately rather than suppressed as a text
        // duplicate.
        g_cpu.R[0] = focus_object;
        bus.ewram_ptr()[0x120] = 0;
        g_runtime_fn_entry_hook(focus_pc);
        CHECK(reader.observe_focus(0) == "File 1 selected.");
        g_runtime_fn_entry_hook(focus_pc);
        CHECK(reader.observe_focus(0).empty());

        bus.ewram_ptr()[0x120] = 1;
        g_runtime_fn_entry_hook(focus_pc);
        CHECK(reader.observe_focus(0) == "File 2 selected.");
        bus.ewram_ptr()[0x120] = 0;
        g_runtime_fn_entry_hook(focus_pc);
        CHECK(reader.observe_focus(0) == "File 1 selected.");

        // Out-of-range transition values are ignored and reset the semantic
        // state. The next valid value is therefore announced as fresh focus.
        bus.ewram_ptr()[0x120] = 3;
        g_runtime_fn_entry_hook(focus_pc);
        CHECK(reader.observe_focus(0).empty());
        bus.ewram_ptr()[0x120] = 1;
        g_runtime_fn_entry_hook(focus_pc);
        CHECK(reader.observe_focus(0) == "File 2 selected.");

        // The same address is not read at an unrelated function entry.
        bus.ewram_ptr()[0x120] = 0;
        g_runtime_fn_entry_hook(0x080E8300u);
        CHECK(reader.observe_focus(0).empty());

        // Multiple internal assignments in one frame collapse to the final
        // selection. Ending where speech already was must remain silent.
        bus.ewram_ptr()[0x120] = 0;
        g_runtime_fn_entry_hook(focus_pc);
        bus.ewram_ptr()[0x120] = 1;
        g_runtime_fn_entry_hook(focus_pc);
        CHECK(reader.observe_focus(0).empty());

        // Ending on a genuinely different item emits only that final item.
        bus.ewram_ptr()[0x120] = 0;
        g_runtime_fn_entry_hook(focus_pc);
        bus.ewram_ptr()[0x120] = 1;
        g_runtime_fn_entry_hook(focus_pc);
        bus.ewram_ptr()[0x120] = 0;
        g_runtime_fn_entry_hook(focus_pc);
        CHECK(reader.observe_focus(0) == "File 1 selected.");

        // ── Paired focus values ────────────────────────────────────
        // RegisterRelative: the scene object owns both the focus byte (+0x10)
        // and a u16 count (+0x14), so the announcement pairs label and count.
        g_cpu.R[0] = deck_object;
        bus.ewram_ptr()[0x410] = 0;
        bus.ewram_ptr()[0x414] = 5;
        bus.ewram_ptr()[0x415] = 0;        g_runtime_fn_entry_hook(deck_pc);
        // The paired suffix is author-controlled; " remaining" yields no
        // trailing period, which is fine for speech.
        CHECK(reader.observe_focus(0) ==
              "Fire selected. 5 remaining");
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0).empty());  // identical pair is silent

        bus.ewram_ptr()[0x410] = 1;
        bus.ewram_ptr()[0x414] = 3;
        bus.ewram_ptr()[0x415] = 0;
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0) ==
              "Blizzard selected. 3 remaining");

        // A changed count with an unchanged focus is still new information.
        bus.ewram_ptr()[0x414] = 2;
        bus.ewram_ptr()[0x415] = 0;
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0) ==
              "Blizzard selected. 2 remaining");

        // Out-of-range counts are omitted, never guessed; the label speaks.
        bus.ewram_ptr()[0x414] = 200;
        bus.ewram_ptr()[0x415] = 0;
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0) == "Blizzard selected.");
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0).empty());        // Returning the count to a spoken value re-announces the pair.
        bus.ewram_ptr()[0x414] = 2;
        bus.ewram_ptr()[0x415] = 0;
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0) ==
              "Blizzard selected. 2 remaining");

        // Multiple internal assignments in one frame collapse to the final
        // pair; the transient Fire/5 state is never spoken.
        bus.ewram_ptr()[0x410] = 0;
        bus.ewram_ptr()[0x414] = 5;
        bus.ewram_ptr()[0x415] = 0;
        g_runtime_fn_entry_hook(deck_pc);
        bus.ewram_ptr()[0x410] = 1;
        bus.ewram_ptr()[0x414] = 3;
        bus.ewram_ptr()[0x415] = 0;        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0) ==
              "Blizzard selected. 3 remaining");

        // An unreadable paired field (past EWRAM end) also fails closed on
        // the value while the verified focus label still announces.
        g_cpu.R[0] = 0x0203FFECu;
        bus.ewram_ptr()[0x3FFFC] = 1;  // focus at +0x10 = 0x0203FFFC
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0) == "Blizzard selected.");

        // Absolute pairing reads a verified global field next to the focus.
        bus.ewram_ptr()[0x500] = 0;
        bus.ewram_ptr()[0x504] = 7;        g_runtime_fn_entry_hook(stock_pc);
        CHECK(reader.observe_focus(0) ==
              "Card: Fire selected. 7 in deck");
        g_runtime_fn_entry_hook(stock_pc);
        CHECK(reader.observe_focus(0).empty());

        // RegisterIndirect pairing follows the same resolved cursor pointer
        // (focus at cursor + 0x50, count at cursor + 0x18).
        g_cpu.R[0] = slot_object;
        const uint32_t slot_pointer = 0x02000680u;
        bus.ewram_ptr()[0x640] = static_cast<uint8_t>(slot_pointer);
        bus.ewram_ptr()[0x641] =
            static_cast<uint8_t>(slot_pointer >> 8);
        bus.ewram_ptr()[0x642] =
            static_cast<uint8_t>(slot_pointer >> 16);
        bus.ewram_ptr()[0x643] =
            static_cast<uint8_t>(slot_pointer >> 24);
        bus.ewram_ptr()[0x6D0] = 0;   // cursor + 0x50 = Fire
        bus.ewram_ptr()[0x698] = 3;   // cursor + 0x18 = 3
        g_runtime_fn_entry_hook(slot_pc);
        CHECK(reader.observe_focus(0) == "Fire selected. 3 cards");
        g_runtime_fn_entry_hook(slot_pc);
        CHECK(reader.observe_focus(0).empty());

        // announce_initial=false keeps the first valid pair fully silent as a
        // baseline, even on a repeat callback, while a count-only change with
        // an unchanged focus still announces.
        g_cpu.R[0] = baseline_object;
        bus.ewram_ptr()[0x710] = 0;   // focus = Fire
        bus.ewram_ptr()[0x714] = 5;   // count = 5
        bus.ewram_ptr()[0x715] = 0;
        g_runtime_fn_entry_hook(baseline_pc);
        CHECK(reader.observe_focus(0).empty());  // silent baseline
        g_runtime_fn_entry_hook(baseline_pc);
        CHECK(reader.observe_focus(0).empty());  // repeated pair stays silent

        bus.ewram_ptr()[0x714] = 4;   // count-only change
        bus.ewram_ptr()[0x715] = 0;
        g_runtime_fn_entry_hook(baseline_pc);
        CHECK(reader.observe_focus(0) == "Fire selected. 4 remaining");
        g_runtime_fn_entry_hook(baseline_pc);
        CHECK(reader.observe_focus(0).empty());

        // Focus change after a silent baseline announces normally.
        bus.ewram_ptr()[0x710] = 1;   // Blizzard
        bus.ewram_ptr()[0x714] = 2;
        bus.ewram_ptr()[0x715] = 0;
        g_runtime_fn_entry_hook(baseline_pc);
        CHECK(reader.observe_focus(0) == "Blizzard selected. 2 remaining");

        // Scene re-entry with announce_initial=false re-establishes a silent
        // baseline rather than re-speaking: the first valid pair after the
        // menu state clears is again baselined quietly, and only a subsequent
        // change announces.
        bus.ewram_ptr()[0x710] = 9;   // invalid transition clears state
        bus.ewram_ptr()[0x714] = 0;
        g_runtime_fn_entry_hook(baseline_pc);
        CHECK(reader.observe_focus(0).empty());
        bus.ewram_ptr()[0x710] = 0;   // Fire again, same count as baseline
        bus.ewram_ptr()[0x714] = 4;
        bus.ewram_ptr()[0x715] = 0;
        g_runtime_fn_entry_hook(baseline_pc);
        CHECK(reader.observe_focus(0).empty());  // fresh silent baseline
        bus.ewram_ptr()[0x714] = 3;   // change after re-entry announces
        bus.ewram_ptr()[0x715] = 0;
        g_runtime_fn_entry_hook(baseline_pc);
        CHECK(reader.observe_focus(0) == "Fire selected. 3 remaining");

        // Scene re-entry (force announce) re-speaks an identical pair for
        // announce_initial=true rules: leaving the menu clears semantic state,
        // so returning to the same item and count is fresh focus.
        g_cpu.R[0] = deck_object;
        bus.ewram_ptr()[0x410] = 0;   // deck rule: Fire
        bus.ewram_ptr()[0x414] = 5;
        bus.ewram_ptr()[0x415] = 0;
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0) == "Fire selected. 5 remaining");
        bus.ewram_ptr()[0x410] = 9;   // invalid transition clears deck state
        bus.ewram_ptr()[0x414] = 0;
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0).empty());
        bus.ewram_ptr()[0x410] = 0;   // identical pair returns
        bus.ewram_ptr()[0x414] = 5;
        bus.ewram_ptr()[0x415] = 0;
        g_runtime_fn_entry_hook(deck_pc);
        CHECK(reader.observe_focus(0) == "Fire selected. 5 remaining");

        reader.uninstall();
        CHECK(g_runtime_fn_entry_hook == &prior_hook);
    }

    g_runtime_fn_entry_hook = nullptr;
    gbarecomp::set_active_bus(nullptr);
    if (g_check_failures) {
        std::cout << "a11y source reader tests: " << g_check_failures
                  << " failure(s)\n";
        return 1;
    }
    std::cout << "a11y source reader tests passed\n";
    return 0;
}
