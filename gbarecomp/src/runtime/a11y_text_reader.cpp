#include "a11y_text_reader.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

namespace gbarecomp {
namespace {

constexpr uint32_t kVramSize = 96u * 1024u;
constexpr uint64_t kFnvOffset = UINT64_C(14695981039346656037);
constexpr uint64_t kFnvPrime = UINT64_C(1099511628211);

uint16_t rd16(const uint8_t* p, uint32_t off) {
    return static_cast<uint16_t>(p[off]) |
           (static_cast<uint16_t>(p[off + 1]) << 8);
}

int env_int(const char* name, int fallback, int lo, int hi) {
    const char* s = std::getenv(name);
    if (!s || !*s) return fallback;
    char* end = nullptr;
    long value = std::strtol(s, &end, 0);
    if (!end || *end != '\0') return fallback;
    return std::clamp(static_cast<int>(value), lo, hi);
}

std::string trim(std::string s) {
    auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && is_space(static_cast<unsigned char>(s.front())))
        s.erase(s.begin());
    while (!s.empty() && is_space(static_cast<unsigned char>(s.back())))
        s.pop_back();
    return s;
}

void append_space(std::string& out) {
    if (!out.empty() && out.back() != ' ') out.push_back(' ');
}

bool parse_hash(std::string_view token, uint64_t* out) {
    while (!token.empty() && std::isspace(static_cast<unsigned char>(token.front())))
        token.remove_prefix(1);
    while (!token.empty() && std::isspace(static_cast<unsigned char>(token.back())))
        token.remove_suffix(1);
    if (token.rfind("hash:", 0) == 0) token.remove_prefix(5);
    if (token.rfind("0x", 0) == 0 || token.rfind("0X", 0) == 0)
        token.remove_prefix(2);
    if (token.empty() || token.size() > 16) return false;
    uint64_t value = 0;
    for (char c : token) {
        value <<= 4;
        if (c >= '0' && c <= '9') value |= static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') value |= static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') value |= static_cast<uint64_t>(c - 'A' + 10);
        else return false;
    }
    *out = value;
    return true;
}

std::string unescape_value(std::string value) {
    if (!value.empty() && value.back() == '\r') value.pop_back();
    value = trim(value);
    if (value == "<space>") return " ";
    if (value == "<empty>") return "";
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] != '\\' || i + 1 >= value.size()) {
            out.push_back(value[i]);
            continue;
        }
        char n = value[++i];
        if (n == 'n') out.push_back('\n');
        else if (n == 't') out.push_back('\t');
        else if (n == 's') out.push_back(' ');
        else out.push_back(n);
    }
    return out;
}

bool text_bg_available(int mode, int bg) {
    if (mode == 0) return bg >= 0 && bg < 4;
    if (mode == 1) return bg == 0 || bg == 1;
    return false;
}

void map_dimensions(int size, int* width, int* height) {
    *width = (size == 1 || size == 3) ? 64 : 32;
    *height = (size == 2 || size == 3) ? 64 : 32;
}

uint32_t screen_entry_offset(uint32_t map_base, int map_width,
                             int tile_x, int tile_y) {
    tile_x %= map_width;
    if (tile_x < 0) tile_x += map_width;
    const int map_height = map_width == 64 ? 64 : 32; // caller wraps y precisely later
    (void)map_height;
    const int block_x = tile_x / 32;
    const int block_y = tile_y / 32;
    const int blocks_per_row = map_width / 32;
    const int screen_block = block_y * blocks_per_row + block_x;
    const int local_x = tile_x & 31;
    const int local_y = tile_y & 31;
    return map_base + static_cast<uint32_t>(screen_block * 0x800 +
                                            (local_y * 32 + local_x) * 2);
}

bool tile_is_blank(const uint8_t* vram, uint32_t char_base,
                   uint16_t screen_entry, bool eight_bpp) {
    const uint32_t tile_index = screen_entry & 0x03FFu;
    const uint32_t bytes = eight_bpp ? 64u : 32u;
    const uint32_t off = char_base + tile_index * bytes;
    if (off + bytes > kVramSize) return true;
    for (uint32_t i = 0; i < bytes; ++i) {
        if (vram[off + i] != 0) return false;
    }
    return true;
}

}  // namespace

uint64_t a11y_tile_signature(const uint8_t* vram, uint32_t char_base,
                             uint16_t screen_entry, bool eight_bpp) {
    if (!vram) return 0;
    const uint32_t tile_index = screen_entry & 0x03FFu;
    const bool hflip = (screen_entry & 0x0400u) != 0;
    const bool vflip = (screen_entry & 0x0800u) != 0;
    const uint32_t bytes = eight_bpp ? 64u : 32u;
    const uint32_t off = char_base + tile_index * bytes;
    if (off + bytes > kVramSize) return 0;

    uint64_t hash = kFnvOffset;
    // Include the pixel depth so a 4-bpp shape cannot collide trivially with
    // an 8-bpp tile whose low nibbles happen to match.
    hash ^= eight_bpp ? 8u : 4u;
    hash *= kFnvPrime;
    for (int display_y = 0; display_y < 8; ++display_y) {
        const int src_y = vflip ? 7 - display_y : display_y;
        for (int display_x = 0; display_x < 8; ++display_x) {
            const int src_x = hflip ? 7 - display_x : display_x;
            uint8_t pixel = 0;
            if (eight_bpp) {
                pixel = vram[off + static_cast<uint32_t>(src_y * 8 + src_x)];
            } else {
                const uint8_t packed =
                    vram[off + static_cast<uint32_t>(src_y * 4 + src_x / 2)];
                pixel = (src_x & 1) ? static_cast<uint8_t>(packed >> 4)
                                    : static_cast<uint8_t>(packed & 0x0F);
            }
            hash ^= pixel;
            hash *= kFnvPrime;
        }
    }
    return hash;
}

A11yTextReader::A11yTextReader() {
    reload_from_environment();
}

A11yTextReader::~A11yTextReader() {
    if (trace_) std::fclose(trace_);
}

void A11yTextReader::open_trace(const char* path) {
    if (trace_) {
        std::fclose(trace_);
        trace_ = nullptr;
    }
    if (!path || !*path) return;
    trace_ = std::fopen(path, "wb");
    if (!trace_) {
        std::fprintf(stderr, "[a11y-reader] cannot open trace %s: %s\n",
                     path, std::strerror(errno));
        return;
    }
    std::fprintf(trace_,
        "# KHRecomp a11y tile trace\n"
        "# Each cell is tile_index/hash. Add a hash to the glyph map as:\n"
        "# 0123456789ABCDEF<TAB>A\n");
}

bool A11yTextReader::load_mapping(const char* path) {
    glyphs_.clear();
    mapping_path_.clear();
    if (!path || !*path) return false;
    std::FILE* f = std::fopen(path, "rb");
    if (!f) {
        std::fprintf(stderr, "[a11y-reader] glyph map not found: %s\n", path);
        mapping_path_ = path;
        return false;
    }
    mapping_path_ = path;
    char line[2048];
    int line_no = 0;
    while (std::fgets(line, sizeof(line), f)) {
        ++line_no;
        std::string s(line);
        if (!s.empty() && s.back() == '\n') s.pop_back();
        std::string stripped = trim(s);
        if (stripped.empty() || stripped[0] == '#') continue;
        std::size_t sep = s.find('\t');
        if (sep == std::string::npos) sep = s.find('=');
        if (sep == std::string::npos) {
            std::fprintf(stderr, "[a11y-reader] %s:%d: expected hash<TAB>text\n",
                         path, line_no);
            continue;
        }
        uint64_t hash = 0;
        if (!parse_hash(std::string_view(s).substr(0, sep), &hash)) {
            std::fprintf(stderr, "[a11y-reader] %s:%d: invalid hash\n",
                         path, line_no);
            continue;
        }
        glyphs_[hash] = unescape_value(s.substr(sep + 1));
    }
    std::fclose(f);
    std::fprintf(stderr, "[a11y-reader] loaded %zu glyphs from %s\n",
                 glyphs_.size(), path);
    return !glyphs_.empty();
}

void A11yTextReader::reload_from_environment() {
    const char* mapping = std::getenv("GBARECOMP_A11Y_GLYPHS");
    load_mapping(mapping);
    stable_frames_ = env_int("GBARECOMP_A11Y_STABLE_FRAMES", 3, 1, 60);
    min_known_tiles_ = env_int("GBARECOMP_A11Y_MIN_KNOWN", 2, 1, 1000);
    forced_bg_ = env_int("GBARECOMP_A11Y_BG", -1, -1, 3);
    open_trace(std::getenv("GBARECOMP_A11Y_TRACE"));
    reset();
}

void A11yTextReader::reset() {
    pending_text_.clear();
    last_emitted_text_.clear();
    pending_frames_ = 0;
    blank_frames_ = 0;
    last_trace_frame_ = 0;
}

A11yTextReader::Candidate A11yTextReader::decode_background(
    const uint8_t* io, const uint8_t* vram, int bg) const {
    Candidate result;
    result.bg = bg;
    if (!io || !vram || bg < 0 || bg > 3) return result;

    const uint16_t disp = rd16(io, 0x000);
    const int mode = disp & 0x7;
    if (!text_bg_available(mode, bg) || (disp & (1u << (8 + bg))) == 0)
        return result;

    const uint16_t cnt = rd16(io, 0x008u + static_cast<uint32_t>(bg * 2));
    const bool eight_bpp = (cnt & 0x0080u) != 0;
    const uint32_t char_base = static_cast<uint32_t>((cnt >> 2) & 0x3) * 0x4000u;
    const uint32_t map_base = static_cast<uint32_t>((cnt >> 8) & 0x1F) * 0x800u;
    const int size = (cnt >> 14) & 0x3;
    int map_width = 32;
    int map_height = 32;
    map_dimensions(size, &map_width, &map_height);

    const uint16_t hofs = rd16(io, 0x010u + static_cast<uint32_t>(bg * 4)) & 0x01FFu;
    const uint16_t vofs = rd16(io, 0x012u + static_cast<uint32_t>(bg * 4)) & 0x01FFu;
    const int first_tile_x = hofs / 8;
    const int first_tile_y = vofs / 8;

    std::vector<std::string> rows;
    rows.reserve(21);
    // 31x21 covers the partially visible tile at a non-zero pixel scroll.
    for (int sy = 0; sy < 21; ++sy) {
        std::string row;
        int gap = 0;
        bool have_text = false;
        for (int sx = 0; sx < 31; ++sx) {
            int tx = (first_tile_x + sx) % map_width;
            int ty = (first_tile_y + sy) % map_height;
            if (tx < 0) tx += map_width;
            if (ty < 0) ty += map_height;
            const uint32_t entry_off = screen_entry_offset(map_base, map_width, tx, ty);
            if (entry_off + 1 >= kVramSize) continue;
            const uint16_t entry = rd16(vram, entry_off);
            if (tile_is_blank(vram, char_base, entry, eight_bpp)) {
                if (have_text) ++gap;
                continue;
            }
            ++result.nonblank_tiles;
            const uint64_t sig = a11y_tile_signature(vram, char_base, entry, eight_bpp);
            auto it = glyphs_.find(sig);
            if (it == glyphs_.end()) {
                if (have_text) ++gap;
                continue;
            }
            ++result.known_tiles;
            if (have_text && gap > 0) append_space(row);
            gap = 0;
            row += it->second;
            have_text = true;
        }
        row = trim(row);
        if (!row.empty() && std::find(rows.begin(), rows.end(), row) == rows.end())
            rows.push_back(std::move(row));
    }

    for (const std::string& row : rows) {
        if (!result.text.empty()) result.text += ". ";
        result.text += row;
    }
    return result;
}

A11yTextReader::Candidate A11yTextReader::decode_best_background(
    const uint8_t* io, const uint8_t* vram) const {
    if (forced_bg_ >= 0) return decode_background(io, vram, forced_bg_);
    Candidate best;
    for (int bg = 0; bg < 4; ++bg) {
        Candidate c = decode_background(io, vram, bg);
        if (c.known_tiles > best.known_tiles ||
            (c.known_tiles == best.known_tiles && c.text.size() > best.text.size()))
            best = std::move(c);
    }
    return best;
}

void A11yTextReader::trace_frame(const uint8_t* io, const uint8_t* vram,
                                 uint64_t frame_number,
                                 const Candidate& candidate) {
    if (!trace_ || !io || !vram) return;
    // One snapshot per second, plus immediate snapshots when decoded text
    // changes. This stays useful without producing a multi-gigabyte log.
    if (frame_number < last_trace_frame_ + 30 &&
        candidate.text == pending_text_) return;
    last_trace_frame_ = frame_number;

    const uint16_t disp = rd16(io, 0x000);
    std::fprintf(trace_, "\n--- frame=%llu DISPCNT=%04X best_bg=%d known=%d text=%s\n",
                 static_cast<unsigned long long>(frame_number), disp,
                 candidate.bg, candidate.known_tiles, candidate.text.c_str());
    const int mode = disp & 7;
    for (int bg = 0; bg < 4; ++bg) {
        if (!text_bg_available(mode, bg) || (disp & (1u << (8 + bg))) == 0)
            continue;
        const uint16_t cnt = rd16(io, 0x008u + static_cast<uint32_t>(bg * 2));
        const bool eight_bpp = (cnt & 0x0080u) != 0;
        const uint32_t char_base = static_cast<uint32_t>((cnt >> 2) & 3) * 0x4000u;
        const uint32_t map_base = static_cast<uint32_t>((cnt >> 8) & 0x1F) * 0x800u;
        int map_width = 32, map_height = 32;
        map_dimensions((cnt >> 14) & 3, &map_width, &map_height);
        const int first_x = (rd16(io, 0x010u + static_cast<uint32_t>(bg * 4)) & 0x1FFu) / 8;
        const int first_y = (rd16(io, 0x012u + static_cast<uint32_t>(bg * 4)) & 0x1FFu) / 8;
        std::fprintf(trace_, "BG%d bpp=%d char=%04X map=%04X size=%dx%d\n",
                     bg, eight_bpp ? 8 : 4, char_base, map_base,
                     map_width, map_height);
        for (int sy = 0; sy < 21; ++sy) {
            for (int sx = 0; sx < 31; ++sx) {
                const int tx = (first_x + sx) % map_width;
                const int ty = (first_y + sy) % map_height;
                const uint32_t off = screen_entry_offset(map_base, map_width, tx, ty);
                if (off + 1 >= kVramSize) {
                    std::fprintf(trace_, " ----/--------");
                    continue;
                }
                const uint16_t entry = rd16(vram, off);
                if (tile_is_blank(vram, char_base, entry, eight_bpp)) {
                    std::fprintf(trace_, " .... /........");
                    continue;
                }
                const uint64_t sig = a11y_tile_signature(vram, char_base, entry, eight_bpp);
                std::fprintf(trace_, " %04X/%08llX", entry & 0x03FFu,
                             static_cast<unsigned long long>(sig & 0xFFFFFFFFu));
            }
            std::fputc('\n', trace_);
        }
    }
    std::fflush(trace_);
}

std::string A11yTextReader::observe(const uint8_t* io, const uint8_t* vram,
                                    uint64_t frame_number) {
    Candidate c = decode_best_background(io, vram);
    trace_frame(io, vram, frame_number, c);

    if (c.known_tiles < min_known_tiles_ || c.text.empty()) {
        pending_text_.clear();
        pending_frames_ = 0;
        if (++blank_frames_ >= stable_frames_ * 2) last_emitted_text_.clear();
        return {};
    }
    blank_frames_ = 0;
    if (c.text != pending_text_) {
        pending_text_ = c.text;
        pending_frames_ = 1;
        if (stable_frames_ > 1) return {};
    } else if (pending_frames_ < stable_frames_) {
        ++pending_frames_;
    }
    if (pending_frames_ < stable_frames_ || c.text == last_emitted_text_)
        return {};
    last_emitted_text_ = c.text;
    return c.text;
}

std::string A11yTextReader::read_current(const uint8_t* io,
                                         const uint8_t* vram) const {
    Candidate c = decode_best_background(io, vram);
    if (c.known_tiles < min_known_tiles_) return {};
    return c.text;
}

}  // namespace gbarecomp
