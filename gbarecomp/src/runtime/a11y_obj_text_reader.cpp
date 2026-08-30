#include "a11y_obj_text_reader.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cinttypes>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace gbarecomp {
namespace {

constexpr std::uint32_t kVramSize = 96u * 1024u;
constexpr std::uint64_t kFnvOffset = UINT64_C(14695981039346656037);
constexpr std::uint64_t kFnvPrime = UINT64_C(1099511628211);

constexpr int kSpriteWh[3][4][2] = {
    {{8, 8}, {16, 16}, {32, 32}, {64, 64}},
    {{16, 8}, {32, 8}, {32, 16}, {64, 32}},
    {{8, 16}, {8, 32}, {16, 32}, {32, 64}},
};

std::uint16_t rd16(const std::uint8_t* p, std::uint32_t off) {
    return static_cast<std::uint16_t>(p[off]) |
           (static_cast<std::uint16_t>(p[off + 1]) << 8);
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
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

std::string csv_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (char c : text) {
        if (c == '"') out.push_back('"');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string unknown_token(std::uint64_t signature) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "{0x%016" PRIX64 "}", signature);
    return buf;
}

bool palette_matches(const A11yObjTextRule& rule, int palette_bank) {
    if (palette_bank < 0 || palette_bank > 15) return false;
    if (rule.palette_bank_mask != 0)
        return (rule.palette_bank_mask & (1u << palette_bank)) != 0;
    return palette_bank == rule.palette_bank;
}

bool parse_signature(std::string_view token, std::uint64_t* out) {
    if (!out || token.empty()) return false;
    std::string owned(token);
    char* end = nullptr;
    errno = 0;
    const unsigned long long value = std::strtoull(owned.c_str(), &end, 0);
    if (errno != 0 || !end || *end != '\0') return false;
    *out = static_cast<std::uint64_t>(value);
    return true;
}

struct ObjDecoded {
    bool valid = false;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int palette_bank = 0;
    int priority = 0;
    int visible_left = 0;
    int visible_right = -1;
    std::uint64_t signature = 0;
};

ObjDecoded decode_obj(const std::uint8_t* io, const std::uint8_t* vram,
                      const std::uint8_t* oam, int object_index) {
    ObjDecoded out;
    if (!io || !vram || !oam || object_index < 0 || object_index >= 128)
        return out;

    const std::uint16_t dispcnt = rd16(io, 0x000);
    if ((dispcnt & 0x1000u) == 0) return out;

    const std::uint32_t oam_off = static_cast<std::uint32_t>(object_index) * 8u;
    const std::uint16_t attr0 = rd16(oam, oam_off + 0);
    const std::uint16_t attr1 = rd16(oam, oam_off + 2);
    const std::uint16_t attr2 = rd16(oam, oam_off + 4);

    const bool affine = (attr0 & 0x0100u) != 0;
    const bool disabled = (attr0 & 0x0200u) != 0;
    const unsigned obj_mode = (attr0 >> 10) & 3u;
    if (affine || disabled || obj_mode >= 2u) return out;

    const unsigned shape = (attr0 >> 14) & 3u;
    const unsigned size = (attr1 >> 14) & 3u;
    if (shape >= 3u) return out;
    out.width = kSpriteWh[shape][size][0];
    out.height = kSpriteWh[shape][size][1];

    out.y = attr0 & 0x00FFu;
    out.x = attr1 & 0x01FFu;
    if (out.y >= 160) out.y -= 256;
    if (out.x & 0x100) out.x -= 512;
    out.palette_bank = (attr2 >> 12) & 0x0Fu;
    out.priority = (attr2 >> 10) & 3u;

    const bool color256 = (attr0 & 0x2000u) != 0;
    const bool hflip = (attr1 & 0x1000u) != 0;
    const bool vflip = (attr1 & 0x2000u) != 0;
    const bool one_d = (dispcnt & 0x0040u) != 0;
    const std::uint32_t bg_mode = dispcnt & 7u;
    const std::uint32_t obj_tile_base = bg_mode >= 3u ? 0x14000u : 0x10000u;
    const std::uint32_t tile_num = attr2 & 0x03FFu;
    const int tiles_w = out.width / 8;

    std::uint64_t hash = kFnvOffset;
    auto hash_byte = [&](std::uint8_t value) {
        hash ^= value;
        hash *= kFnvPrime;
    };
    hash_byte(static_cast<std::uint8_t>(out.width));
    hash_byte(static_cast<std::uint8_t>(out.height));
    hash_byte(color256 ? 8u : 4u);

    int first_nonzero = out.width;
    int last_nonzero = -1;
    for (int display_y = 0; display_y < out.height; ++display_y) {
        const int src_y = vflip ? out.height - 1 - display_y : display_y;
        const int tile_y = src_y >> 3;
        const int pixel_y = src_y & 7;
        for (int display_x = 0; display_x < out.width; ++display_x) {
            const int src_x = hflip ? out.width - 1 - display_x : display_x;
            const int tile_x = src_x >> 3;
            const int pixel_x = src_x & 7;
            std::uint32_t slot = 0;
            if (one_d) {
                slot = tile_num +
                       static_cast<std::uint32_t>(tile_y * tiles_w + tile_x) *
                           (color256 ? 2u : 1u);
            } else {
                slot = tile_num + static_cast<std::uint32_t>(tile_y * 32) +
                       static_cast<std::uint32_t>(tile_x) *
                           (color256 ? 2u : 1u);
            }
            const std::uint32_t tile_off = obj_tile_base + slot * 32u;
            std::uint8_t pixel = 0;
            if (color256) {
                const std::uint32_t off = tile_off +
                    static_cast<std::uint32_t>(pixel_y * 8 + pixel_x);
                if (off >= kVramSize) return ObjDecoded{};
                pixel = vram[off];
            } else {
                const std::uint32_t off = tile_off +
                    static_cast<std::uint32_t>(pixel_y * 4 + pixel_x / 2);
                if (off >= kVramSize) return ObjDecoded{};
                const std::uint8_t packed = vram[off];
                pixel = (pixel_x & 1) ? static_cast<std::uint8_t>(packed >> 4)
                                     : static_cast<std::uint8_t>(packed & 0x0F);
            }
            hash_byte(pixel);
            if (pixel != 0) {
                first_nonzero = std::min(first_nonzero, display_x);
                last_nonzero = std::max(last_nonzero, display_x);
            }
        }
    }
    if (last_nonzero < first_nonzero) return out;
    out.visible_left = first_nonzero;
    out.visible_right = last_nonzero;
    out.signature = hash;
    out.valid = true;
    return out;
}

}  // namespace

std::uint64_t a11y_obj_signature(const std::uint8_t* io,
                                  const std::uint8_t* vram,
                                  const std::uint8_t* oam,
                                  int object_index,
                                  int* visible_left,
                                  int* visible_right) {
    ObjDecoded obj = decode_obj(io, vram, oam, object_index);
    if (!obj.valid) return 0;
    if (visible_left) *visible_left = obj.visible_left;
    if (visible_right) *visible_right = obj.visible_right;
    return obj.signature;
}

A11yObjTextReader::A11yObjTextReader() {
    reload_from_environment();
}

A11yObjTextReader::~A11yObjTextReader() {
    if (trace_) std::fclose(trace_);
    if (unknown_trace_) std::fclose(unknown_trace_);
}

void A11yObjTextReader::set_default_rules(const A11yObjTextRule* rules,
                                          std::size_t count) {
    rules_.clear();
    if (rules && count) rules_.assign(rules, rules + count);
    reset();
}

void A11yObjTextReader::open_trace(const char* path) {
    if (trace_) {
        std::fclose(trace_);
        trace_ = nullptr;
    }
    if (!path || !*path) return;
    trace_ = std::fopen(path, "wb");
    if (!trace_) {
        std::fprintf(stderr, "[a11y-obj] cannot open trace %s: %s\n",
                     path, std::strerror(errno));
        return;
    }
    std::fprintf(trace_,
        "# KHRecomp accessibility OBJ-font trace\n"
        "# frame,rule,complete,glyphs,text\n");
}

void A11yObjTextReader::open_unknown_trace(const char* path) {
    if (unknown_trace_) {
        std::fclose(unknown_trace_);
        unknown_trace_ = nullptr;
    }
    if (!path || !*path) return;
    unknown_trace_ = std::fopen(path, "wb");
    if (!unknown_trace_) {
        std::fprintf(stderr, "[a11y-obj] cannot open unknown trace %s: %s\n",
                     path, std::strerror(errno));
        return;
    }
    std::fprintf(unknown_trace_,
        "# KHRecomp accessibility unknown OBJ-glyph trace\n"
        "# Only complete dialogue candidates are recorded. Normal speech "
        "continues to fail closed.\n"
        "# frame,rule,glyphs,unknowns,pattern\n");
    std::fflush(unknown_trace_);
}

void A11yObjTextReader::load_external_glyph_map(const char* path) {
    external_glyphs_.clear();
    if (!path || !*path) return;

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "[a11y-obj] cannot open glyph map %s\n", path);
        return;
    }

    std::string line;
    std::size_t line_number = 0;
    while (std::getline(in, line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#') continue;
        const std::size_t sep = line.find_first_of(" \t", first);
        if (sep == std::string::npos) {
            std::fprintf(stderr,
                         "[a11y-obj] glyph map %s:%zu has no text value\n",
                         path, line_number);
            continue;
        }
        const std::size_t value_start = line.find_first_not_of(" \t", sep);
        if (value_start == std::string::npos) {
            std::fprintf(stderr,
                         "[a11y-obj] glyph map %s:%zu has an empty value\n",
                         path, line_number);
            continue;
        }
        std::uint64_t signature = 0;
        if (!parse_signature(std::string_view(line).substr(first, sep - first),
                             &signature) || signature == 0) {
            std::fprintf(stderr,
                         "[a11y-obj] glyph map %s:%zu has an invalid signature\n",
                         path, line_number);
            continue;
        }
        std::string value = line.substr(value_start);
        if (value.size() > 32) {
            std::fprintf(stderr,
                         "[a11y-obj] glyph map %s:%zu value is too long\n",
                         path, line_number);
            continue;
        }
        // A literal "\\s" is convenient for rare fonts that draw a space
        // sprite instead of expressing spacing through x coordinates.
        if (value == "\\s") value = " ";
        external_glyphs_[signature] = std::move(value);
    }
    std::fprintf(stderr, "[a11y-obj] loaded %zu external glyph(s) from %s\n",
                 external_glyphs_.size(), path);
}

void A11yObjTextReader::reload_from_environment() {
    stable_frames_ = env_int("GBARECOMP_A11Y_OBJ_STABLE_FRAMES", 2, 1, 60);
    open_trace(std::getenv("GBARECOMP_A11Y_OBJ_TRACE"));
    open_unknown_trace(std::getenv("GBARECOMP_A11Y_OBJ_UNKNOWN_TRACE"));
    load_external_glyph_map(std::getenv("GBARECOMP_A11Y_OBJ_GLYPH_MAP"));
    reset();
}

void A11yObjTextReader::reset() {
    pending_text_.clear();
    last_emitted_text_.clear();
    pending_frames_ = 0;
    blank_frames_ = 0;
    last_trace_frame_ = 0;
    last_unknown_debug_text_.clear();
}

std::size_t A11yObjTextReader::glyph_count() const {
    std::unordered_set<std::uint64_t> signatures;
    for (const A11yObjTextRule& rule : rules_) {
        for (std::size_t i = 0; i < rule.glyph_count; ++i)
            signatures.insert(rule.glyphs[i].signature);
    }
    for (const auto& item : external_glyphs_) signatures.insert(item.first);
    return signatures.size();
}

A11yObjTextReader::Candidate A11yObjTextReader::decode_rule(
    const A11yObjTextRule& rule, int rule_index,
    const std::uint8_t* io, const std::uint8_t* vram,
    const std::uint8_t* oam, bool require_complete) const {
    Candidate result;
    result.rule_index = rule_index;
    if (!io || !vram || !oam || !rule.glyphs || rule.glyph_count == 0)
        return result;

    std::unordered_map<std::uint64_t, const char*> glyphs;
    glyphs.reserve(rule.glyph_count);
    for (std::size_t i = 0; i < rule.glyph_count; ++i)
        glyphs[rule.glyphs[i].signature] = rule.glyphs[i].text;

    struct VisibleGlyph {
        int x = 0;
        int y = 0;
        int left = 0;
        int right = 0;
        std::string text;
        std::uint64_t signature = 0;
        bool known = false;
    };
    std::vector<VisibleGlyph> visible;
    bool marker_found = rule.completion_marker_signature == 0;
    bool required_glyph_found = rule.required_glyph_signature == 0;

    for (int index = 0; index < 128; ++index) {
        ObjDecoded obj = decode_obj(io, vram, oam, index);
        if (!obj.valid) continue;

        if (rule.completion_marker_signature != 0 &&
            obj.width == rule.marker_width &&
            obj.height == rule.marker_height &&
            obj.palette_bank == rule.marker_palette_bank &&
            obj.priority == rule.marker_priority &&
            obj.signature == rule.completion_marker_signature) {
            marker_found = true;
        }

        if (obj.width != rule.obj_width || obj.height != rule.obj_height ||
            !palette_matches(rule, obj.palette_bank) ||
            obj.priority != rule.priority ||
            obj.x < rule.min_x || obj.x > rule.max_x ||
            obj.y < rule.min_y || obj.y > rule.max_y)
            continue;

        if (obj.signature == rule.required_glyph_signature)
            required_glyph_found = true;

        VisibleGlyph glyph;
        glyph.x = obj.x;
        glyph.y = obj.y;
        glyph.left = obj.visible_left;
        glyph.right = obj.visible_right;
        glyph.signature = obj.signature;
        if (const auto ext = external_glyphs_.find(obj.signature);
            ext != external_glyphs_.end()) {
            glyph.text = ext->second;
            glyph.known = true;
        } else if (const auto it = glyphs.find(obj.signature);
                   it != glyphs.end()) {
            glyph.text = it->second ? it->second : "";
            glyph.known = true;
        } else {
            glyph.text = unknown_token(obj.signature);
            ++result.unknown_glyphs;
        }
        visible.push_back(std::move(glyph));
    }

    result.complete = marker_found;
    if (require_complete && !marker_found) return result;
    if (!required_glyph_found) return result;
    if (visible.size() < rule.min_glyphs) return result;

    std::sort(visible.begin(), visible.end(), [](const VisibleGlyph& a,
                                                 const VisibleGlyph& b) {
        if (a.y != b.y) return a.y < b.y;
        return a.x < b.x;
    });

    std::vector<std::vector<VisibleGlyph>> lines;
    for (const VisibleGlyph& glyph : visible) {
        if (lines.empty() ||
            std::abs(lines.back().front().y - glyph.y) >
                rule.line_tolerance_pixels) {
            lines.push_back({glyph});
        } else {
            lines.back().push_back(glyph);
        }
    }

    for (std::vector<VisibleGlyph>& line : lines) {
        std::sort(line.begin(), line.end(), [](const VisibleGlyph& a,
                                               const VisibleGlyph& b) {
            return a.x < b.x;
        });
        std::string line_text;
        std::string line_debug_text;
        int previous_right = 0;
        bool have_previous = false;
        for (const VisibleGlyph& glyph : line) {
            const int left = glyph.x + glyph.left;
            if (have_previous && left - previous_right >=
                                     rule.space_gap_pixels) {
                if (!line_text.empty() && line_text.back() != ' ')
                    line_text.push_back(' ');
                if (!line_debug_text.empty() && line_debug_text.back() != ' ')
                    line_debug_text.push_back(' ');
            }
            line_debug_text += glyph.text;
            if (glyph.known) line_text += glyph.text;
            previous_right = glyph.x + glyph.right + 1;
            have_previous = true;
        }
        line_text = trim(std::move(line_text));
        line_debug_text = trim(std::move(line_debug_text));
        if (!line_debug_text.empty()) {
            if (!result.debug_text.empty()) result.debug_text.push_back(' ');
            result.debug_text += line_debug_text;
        }
        if (!line_text.empty()) {
            if (!result.text.empty()) result.text.push_back(' ');
            result.text += line_text;
        }
    }
    result.glyphs = static_cast<int>(visible.size());
    // Preserve the original safety invariant: if even one matching-layout
    // glyph is unknown, automatic and explicit speech both return no text.
    if (result.unknown_glyphs != 0) result.text.clear();
    if (!result.text.empty() && rule.spoken_prefix)
        result.text.insert(0, rule.spoken_prefix);
    return result;
}

A11yObjTextReader::Candidate A11yObjTextReader::decode_best(
    const std::uint8_t* io, const std::uint8_t* vram,
    const std::uint8_t* oam, bool require_complete) const {
    Candidate best;
    for (std::size_t i = 0; i < rules_.size(); ++i) {
        Candidate c = decode_rule(rules_[i], static_cast<int>(i),
                                  io, vram, oam, require_complete);
        // A fail-closed candidate with many unknown sprites must never mask a
        // smaller rule that decoded completely.  If neither rule is valid we
        // still retain the most informative unknown candidate for diagnostics.
        const bool c_valid = !c.text.empty();
        const bool best_valid = !best.text.empty();
        if ((c_valid && !best_valid) ||
            (c_valid == best_valid &&
             (c.glyphs > best.glyphs ||
              (c.glyphs == best.glyphs &&
               c.text.size() > best.text.size()))))
            best = std::move(c);
    }
    return best;
}

void A11yObjTextReader::trace_frame(const std::uint8_t*, const std::uint8_t*,
                                    const std::uint8_t*,
                                    std::uint64_t frame_number,
                                    const Candidate& candidate) {
    if (!trace_) return;
    if (frame_number < last_trace_frame_ + 30 &&
        candidate.text == pending_text_) return;
    last_trace_frame_ = frame_number;
    std::fprintf(trace_, "%llu,%d,%d,%d,\"%s\"\n",
                 static_cast<unsigned long long>(frame_number),
                 candidate.rule_index, candidate.complete ? 1 : 0,
                 candidate.glyphs, candidate.text.c_str());
    std::fflush(trace_);
}

void A11yObjTextReader::trace_unknown(std::uint64_t frame_number,
                                      const Candidate& candidate) {
    if (!unknown_trace_ || !candidate.complete ||
        candidate.unknown_glyphs == 0 || candidate.debug_text.empty())
        return;
    if (candidate.debug_text == last_unknown_debug_text_) return;
    last_unknown_debug_text_ = candidate.debug_text;
    const std::string escaped = csv_escape(candidate.debug_text);
    std::fprintf(unknown_trace_, "%llu,%d,%d,%d,%s\n",
                 static_cast<unsigned long long>(frame_number),
                 candidate.rule_index, candidate.glyphs,
                 candidate.unknown_glyphs, escaped.c_str());
    std::fflush(unknown_trace_);
}

std::string A11yObjTextReader::observe(const std::uint8_t* io,
                                       const std::uint8_t* vram,
                                       const std::uint8_t* oam,
                                       std::uint64_t frame_number) {
    Candidate c = decode_best(io, vram, oam, true);
    trace_frame(io, vram, oam, frame_number, c);
    trace_unknown(frame_number, c);
    if (c.text.empty()) {
        pending_text_.clear();
        pending_frames_ = 0;
        if (++blank_frames_ >= stable_frames_ * 2) {
            last_emitted_text_.clear();
            if (c.debug_text.empty()) last_unknown_debug_text_.clear();
        }
        return {};
    }
    blank_frames_ = 0;
    int required_stable_frames = stable_frames_;
    if (c.rule_index >= 0 &&
        static_cast<std::size_t>(c.rule_index) < rules_.size() &&
        rules_[static_cast<std::size_t>(c.rule_index)].settle_frames != 0) {
        required_stable_frames =
            rules_[static_cast<std::size_t>(c.rule_index)].settle_frames;
    }
    if (required_stable_frames < 1) required_stable_frames = 1;

    if (c.text != pending_text_) {
        pending_text_ = c.text;
        pending_frames_ = 1;
        if (required_stable_frames > 1) return {};
    } else if (pending_frames_ < required_stable_frames) {
        ++pending_frames_;
    }
    if (pending_frames_ < required_stable_frames ||
        c.text == last_emitted_text_)
        return {};
    last_emitted_text_ = c.text;
    return c.text;
}

std::string A11yObjTextReader::read_current(const std::uint8_t* io,
                                            const std::uint8_t* vram,
                                            const std::uint8_t* oam) const {
    return decode_best(io, vram, oam, false).text;
}

}  // namespace gbarecomp
