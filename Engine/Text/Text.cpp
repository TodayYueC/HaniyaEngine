#include "Library.hpp"
#include <haniya/base/Paths.hpp>

#include <freetype/ftmodapi.h>
#include <freetype/ftoutln.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

namespace haniya::text {
Result<const Library::Impl::Glyph*> Library::Impl::glyph(FontId id, std::uint32_t index) {
    if (auto it = glyphs.find({id, index}); it != glyphs.end())
        return &it->second;
    auto& font = *fonts[id];
    Glyph g;
    if (FT_Load_Glyph(font.face, index, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) == 0 && font.face->glyph->format == FT_GLYPH_FORMAT_OUTLINE &&
        font.face->glyph->outline.n_points > 0 && FT_Render_Glyph(font.face->glyph, FT_RENDER_MODE_SDF) == 0) {
        const auto& bitmap = font.face->glyph->bitmap;
        const std::uint32_t w = bitmap.width, h = bitmap.rows;
        if (w > 0 && h > 0) {
            while (w + 2 > size || h + 2 > size)
                if (!grow())
                    return Error{ErrorCode::Exhausted, "text.atlas",
                                 "a glyph of " + std::to_string(w) + " x " + std::to_string(h) + " pixels does not fit the " + std::to_string(size) +
                                     " x " + std::to_string(size) + " glyph atlas; draw it with CanvasTexture, which does not use the atlas"};
            if (shelfX + w + 1 > size) {
                shelfX = 1;
                shelfY += shelfHeight + 1;
                shelfHeight = 0;
            }
            while (shelfY + h + 1 > size)
                if (!grow())
                    return Error{ErrorCode::Exhausted, "text.atlas",
                                 "the " + std::to_string(size) + " x " + std::to_string(size) + " glyph atlas is full after " + std::to_string(glyphs.size()) +
                                     " glyphs; each character of each font takes one place at any text size, so use fewer fonts or"
                                     " different characters, or draw the text with CanvasTexture, which does not use the atlas"};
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

bool Library::Impl::grow() {
    if (size * 2 > largest)
        return false;
    std::vector<std::uint8_t> wider(std::size_t{size} * size * 4, 0);
    for (std::size_t row = 0; row < size; ++row)
        std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(row * size), size, wider.begin() + static_cast<std::ptrdiff_t>(row * size * 2));
    pixels = std::move(wider);
    size *= 2;
    x0 = y0 = 0, x1 = y1 = size;  // A device needs a new, larger texture.
    return true;
}

Library::Library(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Library::~Library() = default;

Result<std::unique_ptr<Library>> Library::create(std::uint32_t atlasSize, std::uint32_t largest) {
    // Glyph positions are stored with 16 bits.
    if (atlasSize < 64 || std::max(atlasSize, largest) > 65536)
        return Error{ErrorCode::OutOfRange, "text.atlas", "the atlas size must be between 64 and 65536"};
    auto impl = std::make_unique<Impl>();
    if (FT_Init_FreeType(&impl->library))
        return Error{ErrorCode::Unsupported, "text", "FreeType failed to initialise"};
    FT_UInt spreadValue = spread;
    FT_Property_Set(impl->library, "sdf", "spread", &spreadValue);
    impl->size = atlasSize;
    impl->largest = std::max(atlasSize, largest);
    impl->pixels.assign(std::size_t{atlasSize} * atlasSize, 0);
    return std::unique_ptr<Library>(new Library(std::move(impl)));
}

Result<FontId> Library::load(std::vector<std::uint8_t> data, std::string name, std::uint32_t face) {
    auto font = std::make_unique<Impl::Font>();
    font->name = std::move(name);
    font->data = std::move(data);
    if (font->data.empty() ||
        FT_New_Memory_Face(impl_->library, font->data.data(), static_cast<FT_Long>(font->data.size()), static_cast<FT_Long>(face), &font->face) != 0)
        return Error{ErrorCode::Corrupt, "text.font", "'" + font->name + "' is not a font FreeType can read"};
    if (!FT_IS_SCALABLE(font->face))
        return Error{ErrorCode::Unsupported, "text.font", "'" + font->name + "' has no outlines"};
    FT_Set_Pixel_Sizes(font->face, 0, pixelsPerEm);
    font->blob = hb_blob_create(reinterpret_cast<const char*>(font->data.data()), static_cast<unsigned>(font->data.size()),
                                HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    font->hbFace = hb_face_create(font->blob, face);
    font->hbFont = hb_font_create(font->hbFace);
    const int upem = static_cast<int>(font->face->units_per_EM);
    hb_font_set_scale(font->hbFont, upem, upem);
    font->ascender = static_cast<float>(font->face->ascender) / static_cast<float>(upem);
    font->descender = static_cast<float>(font->face->descender) / static_cast<float>(upem);
    impl_->fonts.push_back(std::move(font));
    return static_cast<FontId>(impl_->fonts.size() - 1);
}

Result<FontId> Library::loadFile(const std::string& path) {
    std::ifstream in(base::pathOf(path), std::ios::binary);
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
    auto placed = d.place(text, primary, style);
    if (auto* error = std::get_if<Error>(&placed))
        return *error;
    const auto& p = std::get<Placement>(placed);
    Layout out;
    for (const auto& at : p.glyphs) {
        auto g = d.glyph(at.font, at.glyph);
        if (auto* error = std::get_if<Error>(&g))
            return *error;
        const auto* glyph = std::get<const Impl::Glyph*>(g);
        if (glyph->w == 0)
            continue;
        Quad q;
        q.x0 = (at.x + glyph->left) * style.size;
        q.y1 = (at.y + glyph->top) * style.size;
        q.x1 = q.x0 + static_cast<float>(glyph->w) / pixelsPerEm * style.size;
        q.y0 = q.y1 - static_cast<float>(glyph->h) / pixelsPerEm * style.size;
        q.ax = glyph->x, q.ay = glyph->y, q.aw = glyph->w, q.ah = glyph->h;
        q.font = at.font;
        out.quads.push_back(q);
    }
    out.left = p.left * style.size;
    out.right = p.right * style.size;
    out.top = p.top * style.size;
    out.bottom = p.bottom * style.size;
    out.lines = p.lines;
    out.missing = p.missing;
    return out;
}

Result<Outline> Library::outline(std::string_view text, FontId primary, const Style& style) const {
    const auto& d = *impl_;
    auto placed = d.place(text, primary, style);
    if (auto* error = std::get_if<Error>(&placed))
        return *error;
    const auto& p = std::get<Placement>(placed);
    Outline out;
    struct Pen {
        std::vector<double>& commands;
        double x, y, scale;
        void add(double op, std::initializer_list<const FT_Vector*> points) {
            commands.push_back(op);
            for (const auto* v : points) {
                commands.push_back(x + static_cast<double>(v->x) * scale);
                commands.push_back(y + static_cast<double>(v->y) * scale);
            }
        }
    };
    FT_Outline_Funcs pen{};
    pen.move_to = [](const FT_Vector* a, void* user) {
        auto& out = *static_cast<Pen*>(user);
        if (out.commands.size() > 0)
            out.commands.push_back(4);
        out.add(0, {a});
        return 0;
    };
    pen.line_to = [](const FT_Vector* a, void* user) { return static_cast<Pen*>(user)->add(1, {a}), 0; };
    pen.conic_to = [](const FT_Vector* a, const FT_Vector* b, void* user) { return static_cast<Pen*>(user)->add(2, {a, b}), 0; };
    pen.cubic_to = [](const FT_Vector* a, const FT_Vector* b, const FT_Vector* c, void* user) {
        return static_cast<Pen*>(user)->add(3, {a, b, c}), 0;
    };
    for (const auto& at : p.glyphs) {
        const auto face = d.fonts[at.font]->face;
        if (FT_Load_Glyph(face, at.glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) != 0 || face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
            return Error{ErrorCode::Corrupt, "text.outline", "'" + d.fonts[at.font]->name + "' has a damaged glyph " + std::to_string(at.glyph)};
        Pen user{out.commands, static_cast<double>(at.x) * style.size, static_cast<double>(at.y) * style.size,
                 static_cast<double>(style.size) / face->units_per_EM};
        if (FT_Outline_Decompose(&face->glyph->outline, &pen, &user) != 0)
            return Error{ErrorCode::Corrupt, "text.outline", "'" + d.fonts[at.font]->name + "' has a damaged glyph " + std::to_string(at.glyph)};
    }
    if (!out.commands.empty())
        out.commands.push_back(4);
    out.left = p.left * style.size;
    out.right = p.right * style.size;
    out.top = p.top * style.size;
    out.bottom = p.bottom * style.size;
    out.lines = p.lines;
    out.missing = p.missing;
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
