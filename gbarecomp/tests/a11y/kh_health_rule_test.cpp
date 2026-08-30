// kh_health_rule_test.cpp — regression lock for the pinned European KH CoM
// health rule (docs/ACCESSIBILITY.md, Phase 2M/2O) against the generic
// value reader.
//
// The rule constants below MUST mirror src/main.cpp's kA11yValueRules and the
// verified evidence in ACCESSIBILITY.md:
//
//   current HP   0x0203A1F2, u16, accepted 0..560
//   maximum HP   0x0203A2B8, u16, accepted 1..560
//   settle       8 unchanged frames
//   auto initial silent
//   critical     <= 25%
//   change narration enabled
//
// Guest code at 0x080CE2B6 / 0x080F269E adds a heal amount to 0x0203A1F2 and
// clamps against 0x0203A2B8; initialization near 0x0801384C sets the maximum
// to 80 and 0x08013904 raises it in +15 steps with a cap. A live EWRAM dump
// from the deterministic campaign opening confirmed the 80-of-80 init.
//
// CHECK() always runs so the suite still fails under -DNDEBUG (Release).
#include "a11y_value_reader.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

using gbarecomp::A11yValueReader;
using gbarecomp::A11yValueRule;

namespace {

int g_check_failures = 0;
#define CHECK(expr)                                                         \
    do {                                                                    \
        if (!(expr)) {                                                      \
            std::printf("FAIL %s (line %d)\n", #expr, __LINE__);           \
            ++g_check_failures;                                             \
        }                                                                   \
    } while (0)

// The pinned European ROM's verified battle-HUD health fields. 0x0203A1F2 is
// the current HP and 0x0203A2B8 the maximum, both little-endian u16.
constexpr std::uint32_t kCurrentHp = 0x0203A1F2u;
constexpr std::uint32_t kMaximumHp = 0x0203A2B8u;

// The exact rule installed by src/main.cpp for the European ROM. Changing any
// of these fields (addresses, ranges, settle, policy) without updating this
// test or ACCESSIBILITY.md is a regression.
constexpr A11yValueRule kKhHealthRule = {
    "Health", kCurrentHp, kMaximumHp, 2,
    0, 560, 1, 560,
    /*require_current_le_maximum=*/true,
    /*settle_frames=*/8,
    /*announce_initial=*/false,   // silent baseline: 80 of 80 is never spoken
    /*describe_change=*/true,     // Damage/Healed/Maximum change narration
    /*critical_percent=*/25,      // <= 25% of maximum is critical
};

void wr16(std::array<std::uint8_t, 256 * 1024>& ram, std::uint32_t address,
          std::uint16_t value) {
    const std::size_t off = address - 0x02000000u;
    ram[off] = static_cast<std::uint8_t>(value);
    ram[off + 1] = static_cast<std::uint8_t>(value >> 8);
}

}  // namespace

int main() {
    std::array<std::uint8_t, 256 * 1024> ram{};

#if defined(_WIN32)
    _putenv_s("GBARECOMP_A11Y_VALUE_AUTO", "1");
#else
    setenv("GBARECOMP_A11Y_VALUE_AUTO", "1", 1);
#endif
    A11yValueReader reader;
    reader.set_default_rules(&kKhHealthRule, 1);

    // Invalid until the maximum is non-zero; a 0/0 boot state fails closed.
    CHECK(reader.read_current(ram.data()).empty());
    CHECK(reader.observe(ram.data(), 1).empty());

    // Verified deterministic-campaign init: 80 of 80. Manual Shift+V (and
    // Shift+S) is immediate; the automatic baseline is silent by policy.
    wr16(ram, kCurrentHp, 80);
    wr16(ram, kMaximumHp, 80);
    CHECK(reader.read_current(ram.data()) == "Health 80 of 80.");
    for (std::uint64_t f = 2; f <= 9; ++f)
        CHECK(reader.observe(ram.data(), f).empty());  // silent baseline

    // Stable decrease after the 8-frame settle window narrates damage.
    wr16(ram, kCurrentHp, 60);
    for (std::uint64_t f = 10; f <= 16; ++f)
        CHECK(reader.observe(ram.data(), f).empty());
    CHECK(reader.observe(ram.data(), 17) == "Health 60 of 80. Damage 20.");
    CHECK(reader.observe(ram.data(), 18).empty());  // identical snapshot silent

    // Crossing to <= 25% of maximum (20 of 80) marks critical health once.
    wr16(ram, kCurrentHp, 20);
    for (std::uint64_t f = 19; f <= 25; ++f)
        CHECK(reader.observe(ram.data(), f).empty());
    CHECK(reader.observe(ram.data(), 26) ==
           "Health 20 of 80. Damage 40. Critical health.");

    // Healing above the threshold announces both the heal and recovery.
    wr16(ram, kCurrentHp, 40);
    for (std::uint64_t f = 27; f <= 33; ++f)
        CHECK(reader.observe(ram.data(), f).empty());
    CHECK(reader.observe(ram.data(), 34) ==
           "Health 40 of 80. Healed 20. Health no longer critical.");

    // Zero HP is valid and gets the explicit depleted cue.
    wr16(ram, kCurrentHp, 0);
    for (std::uint64_t f = 35; f <= 41; ++f)
        CHECK(reader.observe(ram.data(), f).empty());
    CHECK(reader.observe(ram.data(), 42) ==
           "Health 0 of 80. Damage 40. Critical health. Health depleted.");

    // Maximum changes are semantic: the +15 upgrade step (80 -> 95) is
    // described rather than re-announced as a snapshot.
    wr16(ram, kCurrentHp, 0);
    wr16(ram, kMaximumHp, 95);
    for (std::uint64_t f = 43; f <= 49; ++f)
        CHECK(reader.observe(ram.data(), f).empty());
    CHECK(reader.observe(ram.data(), 50) ==
           "Health 0 of 95. Maximum increased by 15.");
    CHECK(reader.read_current(ram.data()) == "Health 0 of 95.");

    // Reviewed-range discipline: a current above the maximum fails closed
    // (never guessed), while the reader keeps operating.
    wr16(ram, kCurrentHp, 700);   // above the 560 cap too
    CHECK(reader.observe(ram.data(), 51).empty());
    CHECK(reader.read_current(ram.data()).empty());
    wr16(ram, kCurrentHp, 96);    // current > maximum (95) rejected
    CHECK(reader.read_current(ram.data()).empty());
    wr16(ram, kCurrentHp, 95);    // current == maximum accepted
    CHECK(reader.read_current(ram.data()) == "Health 95 of 95.");
    // The reviewed 560 cap: 560 is accepted, 561 is not.
    wr16(ram, kMaximumHp, 560);
    wr16(ram, kCurrentHp, 560);
    CHECK(reader.read_current(ram.data()) == "Health 560 of 560.");
    wr16(ram, kCurrentHp, 561);
    CHECK(reader.read_current(ram.data()).empty());

    // Invalidating the maximum (0) clears semantic state. A later valid pair
    // re-establishes a SILENT baseline after the full 8-frame settle window
    // (announce_initial=false policy), and only a subsequent change narrates.
    wr16(ram, kMaximumHp, 0);
    CHECK(reader.observe(ram.data(), 52).empty());
    wr16(ram, kCurrentHp, 80);
    wr16(ram, kMaximumHp, 80);
    for (std::uint64_t f = 53; f <= 60; ++f)
        CHECK(reader.observe(ram.data(), f).empty());  // silent re-baseline
    wr16(ram, kCurrentHp, 60);
    for (std::uint64_t f = 61; f <= 67; ++f)
        CHECK(reader.observe(ram.data(), f).empty());
    CHECK(reader.observe(ram.data(), 68) == "Health 60 of 80. Damage 20.");

    if (g_check_failures) {
        std::printf("a11y KH health rule: %d failure(s)\n", g_check_failures);
        return 1;
    }
    std::puts("a11y KH health rule: PASS");
    return 0;
}
