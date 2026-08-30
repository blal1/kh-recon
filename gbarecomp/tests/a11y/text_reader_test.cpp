#include "a11y_text_reader.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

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

void wr16(std::vector<uint8_t>& p, std::size_t off, uint16_t value) {
    p[off] = static_cast<uint8_t>(value);
    p[off + 1] = static_cast<uint8_t>(value >> 8);
}

void set_env(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

void clear_env(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

void set_4bpp_pixel(std::vector<uint8_t>& vram, int tile, int x, int y,
                    uint8_t value) {
    const std::size_t off = static_cast<std::size_t>(tile) * 32u +
                            static_cast<std::size_t>(y) * 4u + x / 2;
    if (x & 1)
        vram[off] = static_cast<uint8_t>((vram[off] & 0x0F) | (value << 4));
    else
        vram[off] = static_cast<uint8_t>((vram[off] & 0xF0) | (value & 0x0F));
}

std::filesystem::path write_map(uint64_t a, uint64_t b) {
    const auto path = std::filesystem::temp_directory_path() /
                      "gbarecomp_a11y_text_reader_test.tsv";
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    char line[128];
    std::snprintf(line, sizeof(line), "%016llX\tA\n",
                  static_cast<unsigned long long>(a));
    out << line;
    std::snprintf(line, sizeof(line), "%016llX\tB\n",
                  static_cast<unsigned long long>(b));
    out << line;
    return path;
}

void configure_bg0(std::vector<uint8_t>& io, uint16_t bgcnt) {
    wr16(io, 0x000, 1u << 8);  // mode 0 + BG0 enabled
    wr16(io, 0x008, bgcnt);
    wr16(io, 0x010, 0);
    wr16(io, 0x012, 0);
}

void test_debounce_and_repeat_reset() {
    std::vector<uint8_t> io(0x400, 0);
    std::vector<uint8_t> vram(96 * 1024, 0);

    // Two visibly distinct glyph shapes in character block 0.
    for (int y = 1; y < 7; ++y) {
        set_4bpp_pixel(vram, 1, 1, y, 1);
        set_4bpp_pixel(vram, 1, 6, y, 1);
    }
    for (int x = 1; x < 7; ++x) {
        set_4bpp_pixel(vram, 1, x, 1, 1);
        set_4bpp_pixel(vram, 1, x, 4, 1);
        set_4bpp_pixel(vram, 2, x, 1, 2);
        set_4bpp_pixel(vram, 2, x, 6, 2);
    }
    for (int y = 1; y < 7; ++y)
        set_4bpp_pixel(vram, 2, 1, y, 2);

    constexpr uint32_t map_base = 16u * 0x800u;
    configure_bg0(io, 16u << 8);
    wr16(vram, map_base + 0, 1);
    wr16(vram, map_base + 2, 2);

    const uint64_t sig_a = gbarecomp::a11y_tile_signature(vram.data(), 0, 1, false);
    const uint64_t sig_b = gbarecomp::a11y_tile_signature(vram.data(), 0, 2, false);
    const auto map = write_map(sig_a, sig_b);
    set_env("GBARECOMP_A11Y_GLYPHS", map.string());
    set_env("GBARECOMP_A11Y_STABLE_FRAMES", "2");
    set_env("GBARECOMP_A11Y_MIN_KNOWN", "2");
    set_env("GBARECOMP_A11Y_BG", "0");

    gbarecomp::A11yTextReader reader;
    CHECK(reader.glyph_count() == 2);
    CHECK(reader.read_current(io.data(), vram.data()) == "AB");
    CHECK(reader.observe(io.data(), vram.data(), 1).empty());
    CHECK(reader.observe(io.data(), vram.data(), 2) == "AB");
    CHECK(reader.observe(io.data(), vram.data(), 3).empty());

    wr16(vram, map_base + 2, 1);
    CHECK(reader.observe(io.data(), vram.data(), 4).empty());
    CHECK(reader.observe(io.data(), vram.data(), 5) == "AA");

    // Stable absence clears repetition suppression, so the same dialog can be
    // announced again after it closes and reopens.
    wr16(vram, map_base + 0, 0);
    wr16(vram, map_base + 2, 0);
    for (uint64_t f = 6; f <= 9; ++f)
        CHECK(reader.observe(io.data(), vram.data(), f).empty());
    wr16(vram, map_base + 0, 1);
    wr16(vram, map_base + 2, 1);
    CHECK(reader.observe(io.data(), vram.data(), 10).empty());
    CHECK(reader.observe(io.data(), vram.data(), 11) == "AA");

    std::filesystem::remove(map);
}

void test_64x32_second_screenblock() {
    std::vector<uint8_t> io(0x400, 0);
    std::vector<uint8_t> vram(96 * 1024, 0);
    set_4bpp_pixel(vram, 1, 2, 2, 1);
    set_4bpp_pixel(vram, 2, 5, 5, 2);
    const uint64_t sig_a = gbarecomp::a11y_tile_signature(vram.data(), 0, 1, false);
    const uint64_t sig_b = gbarecomp::a11y_tile_signature(vram.data(), 0, 2, false);
    const auto map = write_map(sig_a, sig_b);
    set_env("GBARECOMP_A11Y_GLYPHS", map.string());
    set_env("GBARECOMP_A11Y_STABLE_FRAMES", "1");
    set_env("GBARECOMP_A11Y_MIN_KNOWN", "2");
    set_env("GBARECOMP_A11Y_BG", "0");

    constexpr uint32_t map_base = 12u * 0x800u;
    // size=1 => 64x32, with the right half in the next screenblock.
    configure_bg0(io, static_cast<uint16_t>((12u << 8) | (1u << 14)));
    wr16(io, 0x010, 32u * 8u);  // visible area begins at tile x=32
    wr16(vram, map_base + 0x800u + 0, 1);
    wr16(vram, map_base + 0x800u + 2, 2);

    gbarecomp::A11yTextReader reader;
    CHECK(reader.observe(io.data(), vram.data(), 1) == "AB");
    std::filesystem::remove(map);
}

void test_display_flip_is_part_of_signature() {
    std::vector<uint8_t> vram(96 * 1024, 0);
    set_4bpp_pixel(vram, 1, 0, 0, 3);
    set_4bpp_pixel(vram, 2, 7, 0, 3);
    const uint64_t flipped =
        gbarecomp::a11y_tile_signature(vram.data(), 0, 1u | 0x0400u, false);
    const uint64_t mirrored =
        gbarecomp::a11y_tile_signature(vram.data(), 0, 2u, false);
    CHECK(flipped == mirrored);
}

}  // namespace

int main() {
    test_debounce_and_repeat_reset();
    test_64x32_second_screenblock();
    test_display_flip_is_part_of_signature();
    clear_env("GBARECOMP_A11Y_GLYPHS");
    clear_env("GBARECOMP_A11Y_STABLE_FRAMES");
    clear_env("GBARECOMP_A11Y_MIN_KNOWN");
    clear_env("GBARECOMP_A11Y_BG");
    if (g_check_failures) {
        std::printf("a11y_text_reader_tests: %d failure(s)\n",
                    g_check_failures);
        return 1;
    }
    std::puts("a11y_text_reader_tests: ok");
    return 0;
}
