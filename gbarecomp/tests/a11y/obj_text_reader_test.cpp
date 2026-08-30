#include "a11y_obj_text_reader.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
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

void wr16(std::vector<std::uint8_t>& p, std::size_t off, std::uint16_t value) {
    p[off] = static_cast<std::uint8_t>(value);
    p[off + 1] = static_cast<std::uint8_t>(value >> 8);
}

void set_env(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

void clear_env(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

void disable_all(std::vector<std::uint8_t>& oam) {
    for (int i = 0; i < 128; ++i)
        wr16(oam, static_cast<std::size_t>(i) * 8u, 0x0200u);
}

void set_obj(std::vector<std::uint8_t>& oam, int index, int x, int y,
             int shape, int size, int tile, int bank, int priority = 0) {
    const std::size_t off = static_cast<std::size_t>(index) * 8u;
    wr16(oam, off + 0, static_cast<std::uint16_t>((y & 0xFF) |
                                                  (shape << 14)));
    wr16(oam, off + 2, static_cast<std::uint16_t>((x & 0x1FF) |
                                                  (size << 14)));
    wr16(oam, off + 4, static_cast<std::uint16_t>((tile & 0x3FF) |
                                                  (priority << 10) |
                                                  (bank << 12)));
}

void set_4bpp_obj_pixel(std::vector<std::uint8_t>& vram, int base_tile,
                        int sprite_width, int x, int y, std::uint8_t value) {
    const int tiles_w = sprite_width / 8;
    const int tile = base_tile + (y / 8) * tiles_w + x / 8;
    const std::size_t off = 0x10000u + static_cast<std::size_t>(tile) * 32u +
                            static_cast<std::size_t>(y & 7) * 4u +
                            static_cast<std::size_t>((x & 7) / 2);
    if (x & 1)
        vram[off] = static_cast<std::uint8_t>((vram[off] & 0x0F) | (value << 4));
    else
        vram[off] = static_cast<std::uint8_t>((vram[off] & 0xF0) | (value & 0x0F));
}

void draw_a(std::vector<std::uint8_t>& vram, int tile) {
    for (int y = 4; y <= 11; ++y) {
        set_4bpp_obj_pixel(vram, tile, 16, 0, y, 1);
        set_4bpp_obj_pixel(vram, tile, 16, 5, y, 1);
    }
    for (int x = 0; x <= 5; ++x) {
        set_4bpp_obj_pixel(vram, tile, 16, x, 4, 1);
        set_4bpp_obj_pixel(vram, tile, 16, x, 8, 1);
    }
}

void draw_b(std::vector<std::uint8_t>& vram, int tile) {
    for (int y = 4; y <= 11; ++y)
        set_4bpp_obj_pixel(vram, tile, 16, 0, y, 2);
    for (int x = 0; x <= 4; ++x) {
        set_4bpp_obj_pixel(vram, tile, 16, x, 4, 2);
        set_4bpp_obj_pixel(vram, tile, 16, x, 7, 2);
        set_4bpp_obj_pixel(vram, tile, 16, x, 11, 2);
    }
}

void draw_marker(std::vector<std::uint8_t>& vram, int tile) {
    for (int y = 2; y < 14; ++y)
        set_4bpp_obj_pixel(vram, tile, 8, 3, y, 3);
    for (int x = 1; x < 7; ++x)
        set_4bpp_obj_pixel(vram, tile, 8, x, 13, 3);
}

void test_obj_dialogue_and_completion_marker() {
    std::vector<std::uint8_t> io(0x400, 0);
    std::vector<std::uint8_t> vram(96 * 1024, 0);
    std::vector<std::uint8_t> oam(1024, 0);
    disable_all(oam);
    // Mode 0, OBJ enabled, 1D OBJ tile mapping.
    wr16(io, 0x000, 0x1040u);

    draw_a(vram, 0);
    draw_b(vram, 4);
    draw_marker(vram, 8);
    set_obj(oam, 0, 10, 108, 0, 1, 0, 0);
    set_obj(oam, 1, 20, 108, 0, 1, 4, 0);
    set_obj(oam, 2, 140, 142, 2, 0, 8, 7);

    const std::uint64_t sig_a =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 0);
    const std::uint64_t sig_b =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 1);
    const std::uint64_t marker =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 2);
    CHECK(sig_a != 0 && sig_b != 0 && marker != 0);

    const gbarecomp::A11yObjGlyph glyphs[] = {{sig_a, "A"}, {sig_b, "B"}};
    const gbarecomp::A11yObjTextRule rule = {
        0, 239, 96, 136, 16, 16, 0, 0, 2, 3, 2,
        marker, 8, 16, 7, 0,
        glyphs, 2,
    };

    set_env("GBARECOMP_A11Y_OBJ_STABLE_FRAMES", "1");
    gbarecomp::A11yObjTextReader reader;
    reader.set_default_rules(&rule, 1);
    CHECK(reader.installed());
    CHECK(reader.glyph_count() == 2);
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()) == "A B");
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 1) == "A B");
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 2).empty());

    // While the game is typing, the completion marker is absent. Explicit
    // review still reads the visible line, but automatic speech stays quiet.
    wr16(oam, 2 * 8, 0x0200u);
    reader.reset();
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()) == "A B");
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 3).empty());

    // A matching-layout but unknown glyph makes the whole candidate fail
    // closed instead of speaking a misleading partial string.
    set_obj(oam, 2, 140, 142, 2, 0, 8, 7);
    set_obj(oam, 3, 30, 108, 0, 1, 12, 0);
    set_4bpp_obj_pixel(vram, 12, 16, 2, 5, 1);
    const std::uint64_t sig_unknown =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 3);
    CHECK(sig_unknown != 0);

    const char* unknown_trace = "a11y_obj_unknown_test.csv";
    std::remove(unknown_trace);
    set_env("GBARECOMP_A11Y_OBJ_UNKNOWN_TRACE", unknown_trace);
    reader.reload_from_environment();
    reader.set_default_rules(&rule, 1);
    reader.reset();
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()).empty());
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 4).empty());
    {
        std::ifstream in(unknown_trace);
        const std::string content((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
        char token[32];
        std::snprintf(token, sizeof(token), "0x%016llX",
                      static_cast<unsigned long long>(sig_unknown));
        CHECK(content.find(token) != std::string::npos);
    }

    // Iterative mapping does not require rebuilding the game. A UTF-8 text
    // value in the external TSV map supplements (or overrides) the built-in
    // signatures, while the default path remains fail-closed without it.
    const char* glyph_map = "a11y_obj_glyph_map_test.tsv";
    {
        std::ofstream out(glyph_map, std::ios::binary);
        out << "# signature<TAB>text\n0x" << std::hex << std::uppercase
            << sig_unknown << "\tC\n";
    }
    set_env("GBARECOMP_A11Y_OBJ_GLYPH_MAP", glyph_map);
    reader.reload_from_environment();
    reader.set_default_rules(&rule, 1);
    CHECK(reader.glyph_count() == 3);
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()) == "A B C");
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 5) == "A B C");

    clear_env("GBARECOMP_A11Y_OBJ_STABLE_FRAMES");
    clear_env("GBARECOMP_A11Y_OBJ_UNKNOWN_TRACE");
    clear_env("GBARECOMP_A11Y_OBJ_GLYPH_MAP");
    std::remove(unknown_trace);
    std::remove(glyph_map);
}

void test_multi_palette_rule_and_prefix() {
    std::vector<std::uint8_t> io(0x400, 0);
    std::vector<std::uint8_t> vram(96 * 1024, 0);
    std::vector<std::uint8_t> oam(1024, 0);
    disable_all(oam);
    wr16(io, 0x000, 0x1040u);

    draw_a(vram, 0);
    draw_b(vram, 4);
    set_obj(oam, 0, 10, 20, 0, 1, 0, 5);
    set_obj(oam, 1, 20, 20, 0, 1, 4, 6);

    const std::uint64_t sig_a =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 0);
    const std::uint64_t sig_b =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 1);
    const gbarecomp::A11yObjGlyph glyphs[] = {{sig_a, "A"}, {sig_b, "B"}};
    const gbarecomp::A11yObjTextRule rule = {
        0, 239, 0, 60, 16, 16, 0, 0, 2, 3, 2,
        0, 0, 0, 0, 0,
        glyphs, 2,
        static_cast<std::uint16_t>((1u << 5) | (1u << 6)),
        "Tutorial: ",
    };

    set_env("GBARECOMP_A11Y_OBJ_STABLE_FRAMES", "1");
    gbarecomp::A11yObjTextReader reader;
    reader.set_default_rules(&rule, 1);
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()) ==
           "Tutorial: A B");
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 1) ==
           "Tutorial: A B");

    // Bank 4 is outside the verified mask, so the second object is ignored
    // and the minimum glyph count keeps the candidate silent.
    set_obj(oam, 1, 20, 20, 0, 1, 4, 4);
    reader.reset();
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()).empty());

    clear_env("GBARECOMP_A11Y_OBJ_STABLE_FRAMES");
}

void test_required_glyph_and_per_rule_settle() {
    std::vector<std::uint8_t> io(0x400, 0);
    std::vector<std::uint8_t> vram(96 * 1024, 0);
    std::vector<std::uint8_t> oam(1024, 0);
    disable_all(oam);
    wr16(io, 0x000, 0x1040u);

    draw_a(vram, 0);
    draw_b(vram, 4);
    set_obj(oam, 0, 10, 20, 0, 1, 0, 5);
    set_obj(oam, 1, 20, 20, 0, 1, 4, 6);

    const std::uint64_t sig_a =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 0);
    const std::uint64_t sig_b =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 1);
    CHECK(sig_a != 0 && sig_b != 0 && sig_a != sig_b);

    const gbarecomp::A11yObjGlyph glyphs[] = {{sig_a, "A"}, {sig_b, "B"}};
    const gbarecomp::A11yObjTextRule rule = {
        0, 239, 0, 60, 16, 16, 0, 0, 2, 3, 2,
        0, 0, 0, 0, 0,
        glyphs, 2,
        static_cast<std::uint16_t>((1u << 5) | (1u << 6)),
        "Tutorial: ",
        sig_b,
        3,
    };

    // The global debounce is deliberately shorter than the rule override.
    set_env("GBARECOMP_A11Y_OBJ_STABLE_FRAMES", "1");
    gbarecomp::A11yObjTextReader reader;
    reader.set_default_rules(&rule, 1);

    // Explicit review is immediate once the reviewed panel-family sentinel is
    // present, but automatic speech must wait for the per-rule settle window.
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()) ==
           "Tutorial: A B");
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 1).empty());
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 2).empty());
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 3) ==
           "Tutorial: A B");
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 4).empty());

    // Removing the required B shape makes the entire rule ineligible even
    // though A is otherwise a valid, known glyph in the same geometry.
    wr16(oam, 1 * 8, 0x0200u);
    reader.reset();
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()).empty());
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 5).empty());

    clear_env("GBARECOMP_A11Y_OBJ_STABLE_FRAMES");
}

void test_valid_rule_beats_larger_unknown_candidate() {
    std::vector<std::uint8_t> io(0x400, 0);
    std::vector<std::uint8_t> vram(96 * 1024, 0);
    std::vector<std::uint8_t> oam(1024, 0);
    disable_all(oam);
    wr16(io, 0x000, 0x1040u);

    draw_a(vram, 0);
    draw_b(vram, 4);
    set_4bpp_obj_pixel(vram, 8, 16, 2, 5, 3);
    set_obj(oam, 0, 10, 20, 0, 1, 0, 5);
    set_obj(oam, 1, 20, 20, 0, 1, 4, 6);
    set_obj(oam, 2, 30, 20, 0, 1, 8, 6);

    const std::uint64_t sig_a =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 0);
    const std::uint64_t sig_b =
        gbarecomp::a11y_obj_signature(io.data(), vram.data(), oam.data(), 1);
    const gbarecomp::A11yObjGlyph broad_glyphs[] = {
        {sig_a, "A"}, {sig_b, "B"},
    };
    const gbarecomp::A11yObjGlyph narrow_glyphs[] = {{sig_a, "A"}};
    const gbarecomp::A11yObjTextRule rules[] = {
        {0, 239, 0, 60, 16, 16, 0, 0, 2, 3, 3,
         0, 0, 0, 0, 0,
         broad_glyphs, 2,
         static_cast<std::uint16_t>((1u << 5) | (1u << 6)), nullptr},
        {0, 239, 0, 60, 16, 16, 5, 0, 2, 3, 1,
         0, 0, 0, 0, 0,
         narrow_glyphs, 1, 0, "Known: "},
    };

    set_env("GBARECOMP_A11Y_OBJ_STABLE_FRAMES", "1");
    gbarecomp::A11yObjTextReader reader;
    reader.set_default_rules(rules, 2);
    CHECK(reader.read_current(io.data(), vram.data(), oam.data()) ==
           "Known: A");
    CHECK(reader.observe(io.data(), vram.data(), oam.data(), 1) ==
           "Known: A");
    clear_env("GBARECOMP_A11Y_OBJ_STABLE_FRAMES");
}

}  // namespace

int main() {
    test_obj_dialogue_and_completion_marker();
    test_multi_palette_rule_and_prefix();
    test_required_glyph_and_per_rule_settle();
    test_valid_rule_beats_larger_unknown_candidate();
    if (g_check_failures) {
        std::printf("a11y_obj_text_reader_tests: %d failure(s)\n",
                    g_check_failures);
        return 1;
    }
    std::puts("a11y_obj_text_reader_tests: ok");
    return 0;
}
