#include <haniya/text/Text.hpp>

#include <ft2build.h>
#include <freetype/freetype.h>
#include <freetype/ftmodapi.h>
#include <hb.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>

namespace haniya::text {
namespace {
// Decodes one UTF-8 code point at `at`, advancing it; nullopt on malformed input.
std::optional<char32_t> decode(std::string_view s, std::size_t& at) {
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(s[i]); };
    const unsigned char lead = byte(at);
    std::size_t length = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 0;
    if (length == 0 || at + length > s.size())
        return std::nullopt;
    char32_t c = length == 1 ? lead : lead & (0x7f >> length);
    for (std::size_t i = 1; i < length; ++i) {
        if ((byte(at + i) >> 6) != 2)
            return std::nullopt;
        c = (c << 6) | (byte(at + i) & 0x3f);
    }
    static constexpr char32_t least[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (c < least[length] || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
        return std::nullopt;
    at += length;
    return c;
}

// Characters after which (or before which, for ideographs) a line may break.
bool ideograph(char32_t c) {
    return (c >= 0x2e80 && c <= 0x9fff) || (c >= 0xac00 && c <= 0xd7af) || (c >= 0xf900 && c <= 0xfaff) || (c >= 0xff00 && c <= 0xffef) ||
           (c >= 0x20000 && c <= 0x3ffff);
}
bool space(char32_t c) { return c == ' ' || c == '\t' || c == 0x3000; }
}

struct Library::Impl {
    struct Font {
        std::string name;
        std::vector<std::uint8_t> data;  // FreeType and HarfBuzz read from it
        FT_Face face = nullptr;
        hb_blob_t* blob = nullptr;
        hb_face_t* hbFace = nullptr;
        hb_font_t* hbFont = nullptr;
        std::vector<FontId> fallbacks;
        std::uint64_t fallbackVersion = 0;
        float ascender = 0, descender = 0;  // em
        ~Font() {
            if (hbFont)
                hb_font_destroy(hbFont);
            if (hbFace)
                hb_face_destroy(hbFace);
            if (blob)
                hb_blob_destroy(blob);
            if (face)
                FT_Done_Face(face);
        }
    };
    struct Glyph {
        std::uint16_t x = 0, y = 0, w = 0, h = 0;
        float left = 0, top = 0;  // bitmap offset from the pen, em
    };

    FT_Library library = nullptr;
    std::vector<std::unique_ptr<Font>> fonts;
    std::map<std::pair<FontId, std::uint32_t>, Glyph> glyphs;
    std::uint32_t size = 0;
    std::vector<std::uint8_t> pixels;
    std::uint32_t shelfX = 1, shelfY = 1, shelfHeight = 0;
    std::uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::uint64_t version = 0;

    ~Impl() {
        fonts.clear();
        if (library)
            FT_Done_FreeType(library);
    }

    Result<const Glyph*> glyph(FontId id, std::uint32_t index) {
        if (auto it = glyphs.find({id, index}); it != glyphs.end())
            return &it->second;
        auto& font = *fonts[id];
        Glyph g;
        if (FT_Load_Glyph(font.face, index, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0 && font.face->glyph->format == FT_GLYPH_FORMAT_OUTLINE &&
            font.face->glyph->outline.n_points > 0 && FT_Render_Glyph(font.face->glyph, FT_RENDER_MODE_SDF) == 0) {
            const auto& bitmap = font.face->glyph->bitmap;
            const std::uint32_t w = bitmap.width, h = bitmap.rows;
            if (w > 0 && h > 0) {
                if (w + 2 > size || h + 2 > size)
                    return Error{ErrorCode::Exhausted, "text.atlas", "a glyph is larger than the atlas"};
                if (shelfX + w + 1 > size) {
                    shelfX = 1;
                    shelfY += shelfHeight + 1;
                    shelfHeight = 0;
                }
                if (shelfY + h + 1 > size)
                    return Error{ErrorCode::Exhausted, "text.atlas",
                                 "the " + std::to_string(size) + " x " + std::to_string(size) + " glyph atlas is full"};
                for (std::uint32_t row = 0; row < h; ++row)
                    std::copy_n(bitmap.buffer + static_cast<std::ptrdiff_t>(row) * bitmap.pitch, w,
                                pixels.begin() + static_cast<std::ptrdiff_t>((shelfY + row) * size + shelfX));
                g = {static_cast<std::uint16_t>(shelfX), static_cast<std::uint16_t>(shelfY), static_cast<std::uint16_t>(w),
                     static_cast<std::uint16_t>(h), static_cast<float>(font.face->glyph->bitmap_left) / pixelsPerEm,
                     static_cast<float>(font.face->glyph->bitmap_top) / pixelsPerEm};
                if (x1 <= x0) {
                    x0 = shelfX, y0 = shelfY, x1 = shelfX + w, y1 = shelfY + h;
                } else {
                    x0 = std::min(x0, shelfX), y0 = std::min(y0, shelfY);
                    x1 = std::max(x1, shelfX + w), y1 = std::max(y1, shelfY + h);
                }
                ++version;
                shelfX += w + 1;
                shelfHeight = std::max(shelfHeight, h);
            }
        }
        return &glyphs.emplace(std::pair{id, index}, g).first->second;
    }

    // The font in the chain of `primary` that has `c`, or nullopt.
    std::optional<FontId> fontFor(FontId primary, char32_t c) const {
        if (FT_Get_Char_Index(fonts[primary]->face, c))
            return primary;
        for (auto f : fonts[primary]->fallbacks)
            if (FT_Get_Char_Index(fonts[f]->face, c))
                return f;
        return std::nullopt;
    }
};

Library::Library(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Library::~Library() = default;

Result<std::unique_ptr<Library>> Library::create(std::uint32_t atlasSize) {
    if (atlasSize < 64 || atlasSize > 8192)
        return Error{ErrorCode::OutOfRange, "text.atlas", "the atlas size must be between 64 and 8192"};
    auto impl = std::make_unique<Impl>();
    if (FT_Init_FreeType(&impl->library))
        return Error{ErrorCode::Unsupported, "text", "FreeType failed to initialise"};
    FT_UInt spreadValue = spread;
    FT_Property_Set(impl->library, "sdf", "spread", &spreadValue);
    impl->size = atlasSize;
    impl->pixels.assign(std::size_t{atlasSize} * atlasSize, 0);
    return std::unique_ptr<Library>(new Library(std::move(impl)));
}

Result<FontId> Library::load(std::vector<std::uint8_t> data, std::string name) {
    auto font = std::make_unique<Impl::Font>();
    font->name = std::move(name);
    font->data = std::move(data);
    if (font->data.empty() ||
        FT_New_Memory_Face(impl_->library, font->data.data(), static_cast<FT_Long>(font->data.size()), 0, &font->face) != 0)
        return Error{ErrorCode::Corrupt, "text.font", "'" + font->name + "' is not a font FreeType can read"};
    if (!FT_IS_SCALABLE(font->face))
        return Error{ErrorCode::Unsupported, "text.font", "'" + font->name + "' has no outlines"};
    FT_Set_Pixel_Sizes(font->face, 0, pixelsPerEm);
    font->blob = hb_blob_create(reinterpret_cast<const char*>(font->data.data()), static_cast<unsigned>(font->data.size()),
                                HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    font->hbFace = hb_face_create(font->blob, 0);
    font->hbFont = hb_font_create(font->hbFace);
    const int upem = static_cast<int>(font->face->units_per_EM);
    hb_font_set_scale(font->hbFont, upem, upem);
    font->ascender = static_cast<float>(font->face->ascender) / static_cast<float>(upem);
    font->descender = static_cast<float>(font->face->descender) / static_cast<float>(upem);
    impl_->fonts.push_back(std::move(font));
    return static_cast<FontId>(impl_->fonts.size() - 1);
}

Result<FontId> Library::loadFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return Error{ErrorCode::MissingInput, "text.font", "cannot read " + path};
    std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto slash = path.find_last_of("/\\");
    return load(std::move(data), slash == std::string::npos ? path : path.substr(slash + 1));
}

Status Library::fallbacks(FontId font, std::vector<FontId> chain) {
    const auto count = impl_->fonts.size();
    if (font >= count || std::any_of(chain.begin(), chain.end(), [&](FontId f) { return f >= count || f == font; }))
        return Error{ErrorCode::InvalidValue, "text.fallbacks", "unknown font, or a font falling back to itself"};
    auto& face = *impl_->fonts[font];
    if (face.fallbacks != chain) {
        face.fallbacks = std::move(chain);
        ++face.fallbackVersion;
    }
    return std::nullopt;
}

std::uint64_t Library::fallbackVersion(FontId font) const {
    return font < impl_->fonts.size() ? impl_->fonts[font]->fallbackVersion : 0;
}

std::string Library::name(FontId font) const {
    return font < impl_->fonts.size() ? impl_->fonts[font]->name : std::string();
}

std::size_t Library::fonts() const {
    return impl_->fonts.size();
}

Result<Layout> Library::layout(std::string_view text, FontId primary, const Style& style) {
    auto& d = *impl_;
    if (primary >= d.fonts.size())
        return Error{ErrorCode::InvalidValue, "text.layout", "unknown font " + std::to_string(primary)};
    if (!std::isfinite(style.size) || !std::isfinite(style.lineHeight) || !std::isfinite(style.maxWidth) ||
        !(style.size > 0) || !(style.lineHeight > 0) || !(style.maxWidth >= 0))
        return Error{ErrorCode::InvalidValue, "text.layout", "expected finite positive size and line height, and finite nonnegative maxWidth"};
    Layout out;
    const auto& main = *d.fonts[primary];
    const float wrap = style.maxWidth / style.size;  // em
    struct Placed {
        FontId font;
        std::uint32_t glyph;
        float x, y, advance;  // em
        std::size_t at;       // byte offset of the character it belongs to
    };
    std::vector<std::vector<Placed>> lines;
    std::vector<float> widths;

    std::size_t paragraphStart = 0;
    while (paragraphStart <= text.size()) {
        const auto newline = text.find('\n', paragraphStart);
        const auto paragraph = text.substr(paragraphStart, newline == std::string_view::npos ? std::string_view::npos : newline - paragraphStart);
        // Characters with their fonts, and runs of one font for shaping.
        struct Char {
            char32_t c;
            std::size_t at;
            FontId font;
        };
        std::vector<Char> chars;
        for (std::size_t at = 0; at < paragraph.size();) {
            const std::size_t start = at;
            auto c = decode(paragraph, at);
            if (!c)
                return Error{ErrorCode::InvalidValue, "text.layout", "malformed UTF-8 at byte " + std::to_string(paragraphStart + start)};
            auto font = d.fontFor(primary, *c);
            if (!font) {
                if (!space(*c) && *c >= 0x20)
                    ++out.missing;
                font = space(*c) && !chars.empty() ? chars.back().font : primary;
            }
            chars.push_back({*c, start, *font});
        }
        std::vector<Placed> placed;
        float pen = 0;
        hb_buffer_t* buffer = hb_buffer_create();
        for (std::size_t i = 0; i < chars.size();) {
            std::size_t j = i + 1;
            while (j < chars.size() && chars[j].font == chars[i].font)
                ++j;
            const std::size_t from = chars[i].at, to = j < chars.size() ? chars[j].at : paragraph.size();
            hb_buffer_clear_contents(buffer);
            hb_buffer_add_utf8(buffer, paragraph.data(), static_cast<int>(paragraph.size()), static_cast<unsigned>(from),
                               static_cast<int>(to - from));
            hb_buffer_guess_segment_properties(buffer);
            auto& font = *d.fonts[chars[i].font];
            hb_shape(font.hbFont, buffer, nullptr, 0);
            unsigned count = 0;
            const auto* infos = hb_buffer_get_glyph_infos(buffer, &count);
            const auto* positions = hb_buffer_get_glyph_positions(buffer, &count);
            const float upem = static_cast<float>(font.face->units_per_EM);
            for (unsigned g = 0; g < count; ++g) {
                placed.push_back({chars[i].font, infos[g].codepoint, pen + static_cast<float>(positions[g].x_offset) / upem,
                                  static_cast<float>(positions[g].y_offset) / upem, static_cast<float>(positions[g].x_advance) / upem,
                                  infos[g].cluster});
                pen += static_cast<float>(positions[g].x_advance) / upem;
            }
            i = j;
        }
        hb_buffer_destroy(buffer);

        // Greedy wrapping at spaces and around ideographs.
        auto charAt = [&](std::size_t at) {
            auto it = std::lower_bound(chars.begin(), chars.end(), at, [](const Char& c, std::size_t a) { return c.at < a; });
            return it != chars.end() && it->at == at ? it->c : U'\0';
        };
        auto breakBefore = [&](std::size_t g) {  // may a line start at glyph g?
            if (g == 0 || placed[g].at == placed[g - 1].at)
                return false;
            const char32_t c = charAt(placed[g].at), previous = charAt(placed[g - 1].at);
            return (space(previous) && !space(c)) || ideograph(c) || ideograph(previous);
        };
        std::size_t lineStart = 0;
        while (lineStart < placed.size() || (lineStart == 0 && placed.empty())) {
            std::size_t end = placed.size();
            // A wrapped line starts where its first glyph's pen was.
            const float origin = lineStart && lineStart < placed.size() ? placed[lineStart].x : 0.0f;
            if (wrap > 0) {
                std::size_t lastBreak = 0;
                for (std::size_t g = lineStart; g < placed.size(); ++g) {
                    if (g > lineStart && breakBefore(g))
                        lastBreak = g;
                    const float right = placed[g].x + placed[g].advance - origin;
                    if (right > wrap && !space(charAt(placed[g].at)) && lastBreak > lineStart) {
                        end = lastBreak;
                        break;
                    }
                }
            }
            std::vector<Placed> line(placed.begin() + static_cast<std::ptrdiff_t>(lineStart), placed.begin() + static_cast<std::ptrdiff_t>(end));
            for (auto& p : line)
                p.x -= origin;
            float width = 0;
            for (const auto& p : line)
                if (!space(charAt(p.at)))
                    width = std::max(width, p.x + p.advance);
            lines.push_back(std::move(line));
            widths.push_back(width);
            if (placed.empty())
                break;
            lineStart = end;
            while (lineStart < placed.size() && space(charAt(placed[lineStart].at)))
                ++lineStart;  // spaces at a wrap point are dropped
        }
        if (newline == std::string_view::npos)
            break;
        paragraphStart = newline + 1;
    }

    // Place lines: baselines go down by lineHeight, each line aligned on x = 0.
    out.lines = static_cast<std::uint32_t>(lines.size());
    float left = 0, right = 0;
    for (std::size_t l = 0; l < lines.size(); ++l) {
        const float width = widths[l];
        const float offset = style.align == Align::Left ? 0 : style.align == Align::Center ? -width / 2 : -width;
        left = l == 0 ? offset : std::min(left, offset);
        right = l == 0 ? offset + width : std::max(right, offset + width);
        const float baseline = -static_cast<float>(l) * style.lineHeight;
        for (const auto& p : lines[l]) {
            auto g = d.glyph(p.font, p.glyph);
            if (auto* error = std::get_if<Error>(&g))
                return *error;
            const auto* glyph = std::get<const Impl::Glyph*>(g);
            if (glyph->w == 0)
                continue;
            Quad q;
            q.x0 = (offset + p.x + glyph->left) * style.size;
            q.y1 = (baseline + p.y + glyph->top) * style.size;
            q.x1 = q.x0 + static_cast<float>(glyph->w) / pixelsPerEm * style.size;
            q.y0 = q.y1 - static_cast<float>(glyph->h) / pixelsPerEm * style.size;
            q.ax = glyph->x, q.ay = glyph->y, q.aw = glyph->w, q.ah = glyph->h;
            q.font = p.font;
            out.quads.push_back(q);
        }
    }
    out.left = left * style.size;
    out.right = right * style.size;
    out.top = main.ascender * style.size;
    out.bottom = (-static_cast<float>(lines.empty() ? 0 : lines.size() - 1) * style.lineHeight + main.descender) * style.size;
    return out;
}

AtlasView Library::atlas() const {
    const auto& d = *impl_;
    return {d.size, d.size, d.pixels, d.x0, d.y0, d.x1, d.y1, d.version};
}

void Library::clean() {
    impl_->x0 = impl_->y0 = impl_->x1 = impl_->y1 = 0;
}

std::size_t Library::glyphs() const {
    return impl_->glyphs.size();
}
}
