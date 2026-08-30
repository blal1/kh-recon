#include "a11y_value_reader.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using gbarecomp::A11yValueReader;
using gbarecomp::A11yValueRule;

namespace {

// CHECK() always runs; assert is a no-op under -DNDEBUG (Release builds).
int g_check_failures = 0;
#define CHECK(expr)                                                         \
    do {                                                                    \
        if (!(expr)) {                                                      \
            std::printf("FAIL %s (line %d)\n", #expr, __LINE__);           \
            ++g_check_failures;                                             \
        }                                                                   \
    } while (0)

void wr16(std::array<std::uint8_t, 256 * 1024>& ram, std::uint32_t address,
          std::uint16_t value) {
    const std::size_t off = address - 0x02000000u;
    ram[off] = static_cast<std::uint8_t>(value);
    ram[off + 1] = static_cast<std::uint8_t>(value >> 8);
}

}  // namespace

int main() {
    constexpr std::uint32_t kCurrent = 0x02001000u;
    constexpr std::uint32_t kMaximum = 0x02001002u;
    const A11yValueRule rules[] = {
        {"Health", kCurrent, kMaximum, 2, 0, 999, 1, 999, true, 3, true,
         true, 25},
    };
    std::array<std::uint8_t, 256 * 1024> ram{};

#if defined(_WIN32)
    _putenv_s("GBARECOMP_A11Y_VALUE_AUTO", "0");
#else
    setenv("GBARECOMP_A11Y_VALUE_AUTO", "0", 1);
#endif
    A11yValueReader reader;
    reader.set_default_rules(rules, 1);

    // Invalid until maximum is non-zero; impossible current>maximum also fails.
    wr16(ram, kCurrent, 80);
    CHECK(reader.read_current(ram.data()).empty());
    wr16(ram, kMaximum, 100);
    CHECK(reader.read_current(ram.data()) == "Health 80 of 100.");
    wr16(ram, kCurrent, 101);
    CHECK(reader.read_current(ram.data()).empty());
    wr16(ram, kCurrent, 80);

    // Automatic speech is deliberately opt-in during dynamic field acceptance.
    for (int f = 1; f <= 5; ++f)
        CHECK(reader.observe(ram.data(), f).empty());

    // A combat rule may suppress the initial automatic snapshot while keeping
    // Shift+V/read_current immediate. This is the KH health policy.
    const A11yValueRule silent_initial_rule[] = {
        {"Health", kCurrent, kMaximum, 2, 0, 999, 1, 999, true, 2, false,
         true, 25},
    };
#if defined(_WIN32)
    _putenv_s("GBARECOMP_A11Y_VALUE_AUTO", "1");
#else
    setenv("GBARECOMP_A11Y_VALUE_AUTO", "1", 1);
#endif
    A11yValueReader silent_initial_reader;
    silent_initial_reader.set_default_rules(silent_initial_rule, 1);
    CHECK(silent_initial_reader.read_current(ram.data()) ==
           "Health 80 of 100.");
    CHECK(silent_initial_reader.observe(ram.data(), 1).empty());
    CHECK(silent_initial_reader.observe(ram.data(), 2).empty());
    wr16(ram, kCurrent, 70);
    CHECK(silent_initial_reader.observe(ram.data(), 3).empty());
    CHECK(silent_initial_reader.observe(ram.data(), 4) ==
           "Health 70 of 100. Damage 10.");
    wr16(ram, kCurrent, 80);

#if defined(_WIN32)
    _putenv_s("GBARECOMP_A11Y_VALUE_AUTO", "0");
#else
    setenv("GBARECOMP_A11Y_VALUE_AUTO", "0", 1);
#endif

#if defined(_WIN32)
    _putenv_s("GBARECOMP_A11Y_VALUE_AUTO", "1");
#else
    setenv("GBARECOMP_A11Y_VALUE_AUTO", "1", 1);
#endif
    reader.reload_from_environment();
    reader.set_default_rules(rules, 1);
    CHECK(reader.observe(ram.data(), 10).empty());
    CHECK(reader.observe(ram.data(), 11).empty());
    CHECK(reader.observe(ram.data(), 12) == "Health 80 of 100.");
    CHECK(reader.observe(ram.data(), 13).empty());

    // A quick combo/coalesced change speaks only the final stable value.
    wr16(ram, kCurrent, 75);
    CHECK(reader.observe(ram.data(), 14).empty());
    wr16(ram, kCurrent, 70);
    CHECK(reader.observe(ram.data(), 15).empty());
    CHECK(reader.observe(ram.data(), 16).empty());
    CHECK(reader.observe(ram.data(), 17) ==
           "Health 70 of 100. Damage 10.");

    // Crossing the critical threshold is announced once.
    wr16(ram, kCurrent, 25);
    CHECK(reader.observe(ram.data(), 18).empty());
    CHECK(reader.observe(ram.data(), 19).empty());
    CHECK(reader.observe(ram.data(), 20) ==
           "Health 25 of 100. Damage 45. Critical health.");

    // Healing out of critical health announces both the heal and recovery.
    wr16(ram, kCurrent, 40);
    CHECK(reader.observe(ram.data(), 21).empty());
    CHECK(reader.observe(ram.data(), 22).empty());
    CHECK(reader.observe(ram.data(), 23) ==
           "Health 40 of 100. Healed 15. Health no longer critical.");

    // Zero HP is valid and gets an explicit depleted cue.
    wr16(ram, kCurrent, 0);
    CHECK(reader.observe(ram.data(), 24).empty());
    CHECK(reader.observe(ram.data(), 25).empty());
    CHECK(reader.observe(ram.data(), 26) ==
           "Health 0 of 100. Damage 40. Critical health. Health depleted.");

    // Maximum changes are semantic too. Keep current valid and stable.
    wr16(ram, kCurrent, 0);
    wr16(ram, kMaximum, 115);
    CHECK(reader.observe(ram.data(), 27).empty());
    CHECK(reader.observe(ram.data(), 28).empty());
    CHECK(reader.observe(ram.data(), 29) ==
           "Health 0 of 115. Maximum increased by 15.");

    // Scene exit/invalidation re-arms the initial announcement.
    wr16(ram, kMaximum, 0);
    CHECK(reader.observe(ram.data(), 30).empty());
    wr16(ram, kCurrent, 100);
    wr16(ram, kMaximum, 100);
    CHECK(reader.observe(ram.data(), 31).empty());
    CHECK(reader.observe(ram.data(), 32).empty());
    CHECK(reader.observe(ram.data(), 33) == "Health 100 of 100.");

    if (g_check_failures) {
        std::printf("a11y value reader: %d failure(s)\n", g_check_failures);
        return 1;
    }
    std::puts("a11y value reader: PASS");
    return 0;
}
