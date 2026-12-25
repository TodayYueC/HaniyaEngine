#include "Library.hpp"
#include <haniya/base/Paths.hpp>

#include <freetype/ftoutln.h>
#include <hb-ot.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <utility>

namespace haniya::text {
Font::~Font() {
    if (hbFont)
        hb_font_destroy(hbFont);
    if (hbFace)
        hb_face_destroy(hbFace);
    if (blob)
        hb_blob_destroy(blob);
    if (face)
        FT_Done_Face(face);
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
    impl->first = atlasSize;
    impl->largest = std::max(atlasSize, largest);
    impl->pages.emplace_back(false, atlasSize);
    return std::unique_ptr<Library>(new Library(std::move(impl)));
}

Result<FontId> Library::load(std::vector<std::uint8_t> data, std::string name, std::uint32_t face) {
    auto font = std::make_unique<Font>();
    font->name = std::move(name);
    font->data = std::move(data);
    if (font->data.empty() ||
        FT_New_Memory_Face(impl_->library, font->data.data(), static_cast<FT_Long>(font->data.size()), static_cast<FT_Long>(face), &font->face) != 0)
        return Error{ErrorCode::Corrupt, "text.font", "'" + font->name + "' is not a font FreeType can read"};
    if (FT_IS_SCALABLE(font->face)) FT_Set_Pixel_Sizes(font->face, 0, pixelsPerEm);
    font->blob = hb_blob_create(reinterpret_cast<const char*>(font->data.data()), static_cast<unsigned>(font->data.size()),
                                HB_MEMORY_MODE_READONLY, nullptr, nullptr);
    font->hbFace = hb_face_create(font->blob, face);
    font->hbFont = hb_font_create(font->hbFace);
    font->layers = hb_ot_color_has_layers(font->hbFace) || hb_ot_color_has_paint(font->hbFace);
    font->bitmaps = hb_ot_color_has_png(font->hbFace);
    if (!FT_IS_SCALABLE(font->face) && !font->bitmaps)
        return Error{ErrorCode::Unsupported, "text.font", "'" + font->name + "' has no outlines"};
    const int upem = static_cast<int>(hb_face_get_upem(font->hbFace));
    hb_font_set_scale(font->hbFont, upem, upem);
    hb_position_t up = font->face->ascender, down = font->face->descender;
    if (!FT_IS_SCALABLE(font->face)) {
        hb_ot_metrics_get_position(font->hbFont, HB_OT_METRICS_TAG_HORIZONTAL_ASCENDER, &up);
        hb_ot_metrics_get_position(font->hbFont, HB_OT_METRICS_TAG_HORIZONTAL_DESCENDER, &down);
    }
    font->ascender = static_cast<float>(up) / static_cast<float>(upem);
    font->descender = static_cast<float>(down) / static_cast<float>(upem);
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

namespace {
void scale(std::vector<Placed>& objects, float size) {
    for (auto& o : objects) o.x0 *= size, o.x1 *= size, o.y0 *= size, o.y1 *= size;
}
template<class T> void box(T& out, const Placement& p, float size) {
    out.left = p.left * size, out.right = p.right * size, out.top = p.top * size, out.bottom = p.bottom * size;
    out.missing = p.missing;
}
}

Result<Layout> Library::layout(std::string_view text, FontId primary, const Style& style) {
    const Span one{std::string(text)};
    return layout(std::span(&one, 1), primary, style);
}

Result<Layout> Library::layout(std::span<const Span> spans, FontId primary, const Style& style) {
    auto& d = *impl_;
    auto placed = d.place(spans, primary, style);
    if (auto* error = std::get_if<Error>(&placed))
        return *error;
    auto& p = std::get<Placement>(placed);
    Layout out;
    out.quads.reserve(p.glyphs.size());
    for (const auto& at : p.glyphs) {
        auto g = d.glyph(at.font, at.glyph);
        if (auto* error = std::get_if<Error>(&g))
            return *error;
        const auto& glyph = *std::get<const Impl::Glyph*>(g);
        if (glyph.w == 0)
            continue;
        Quad q;
        q.x0 = (at.x + glyph.left * at.scale) * style.size;
        q.y1 = (at.y + glyph.top * at.scale) * style.size;
        q.x1 = q.x0 + glyph.width * at.scale * style.size;
        q.y0 = q.y1 - glyph.height * at.scale * style.size;
        q.ax = glyph.x, q.ay = glyph.y, q.aw = glyph.w, q.ah = glyph.h;
        q.font = at.font, q.page = glyph.page, q.span = at.span;
        q.coloured = d.pages[glyph.page].coloured;
        out.quads.push_back(q);
    }
    box(out, p, style.size);
    out.lines = static_cast<std::uint32_t>(p.lines.size());
    out.objects = std::move(p.objects);
    scale(out.objects, style.size);
    return out;
}

Result<Details> Library::details(std::span<const Span> spans, FontId primary, const Style& style) const {
    auto placed = impl_->place(spans, primary, style);
    if (auto* error = std::get_if<Error>(&placed))
        return *error;
    auto& p = std::get<Placement>(placed);
    Details out;
    box(out, p, style.size);
    out.lines = std::move(p.lines), out.letters = std::move(p.letters), out.objects = std::move(p.objects);
    for (auto& l : out.lines) l.left *= style.size, l.right *= style.size, l.baseline *= style.size, l.top *= style.size, l.bottom *= style.size;
    for (auto& l : out.letters) l.left *= style.size, l.right *= style.size;
    scale(out.objects, style.size);
    return out;
}

namespace {
struct Pen {
    std::vector<double>& commands;
    double x, y, scale;
    bool open = false;
    int add(double op, std::initializer_list<const FT_Vector*> points) {
        commands.push_back(op);
        for (const auto* v : points) {
            commands.push_back(x + static_cast<double>(v->x) * scale);
            commands.push_back(y + static_cast<double>(v->y) * scale);
        }
        return 0;
    }
};
}

Result<Outline> Library::outline(std::span<const Span> spans, FontId primary, const Style& style, float pixels) const {
    const auto& d = *impl_;
    auto placed = d.place(spans, primary, style);
    if (auto* error = std::get_if<Error>(&placed))
        return *error;
    const auto& p = std::get<Placement>(placed);
    Outline out;
    FT_Outline_Funcs pen{};
    pen.move_to = [](const FT_Vector* a, void* user) {
        auto& to = *static_cast<Pen*>(user);
        if (std::exchange(to.open, true))
            to.commands.push_back(4);
        return to.add(0, {a});
    };
    pen.line_to = [](const FT_Vector* a, void* user) { return static_cast<Pen*>(user)->add(1, {a}); };
    pen.conic_to = [](const FT_Vector* a, const FT_Vector* b, void* user) { return static_cast<Pen*>(user)->add(2, {a, b}); };
    pen.cubic_to = [](const FT_Vector* a, const FT_Vector* b, const FT_Vector* c, void* user) { return static_cast<Pen*>(user)->add(3, {a, b, c}); };
    for (const auto& at : p.glyphs) {
        const auto& font = *d.fonts[at.font];
        const float em = style.size * at.scale;
        if (auto picture = font.picture(at.glyph, std::max(pixels * at.scale, 1.f))) {
            const float unit = em / std::max(pixels * at.scale, 1.f);
            Outline::Picture one{at.x * style.size + picture->left * em, 0, 0, at.y * style.size + picture->top * em, picture->width, picture->height, at.span, std::move(picture->pixels)};
            one.x1 = one.x0 + static_cast<float>(one.width) * unit, one.y0 = one.y1 - static_cast<float>(one.height) * unit;
            if (one.width) out.pictures.push_back(std::move(one));
            continue;
        }
        if (FT_Load_Glyph(font.face, at.glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) != 0 || font.face->glyph->format != FT_GLYPH_FORMAT_OUTLINE) {
            if (font.coloured()) continue;  // One without a picture.
            return Error{ErrorCode::Corrupt, "text.outline", "'" + font.name + "' has a damaged glyph " + std::to_string(at.glyph)};
        }
        if (out.parts.empty() || out.parts.back().span != at.span) out.parts.push_back({at.span, {}});
        Pen user{out.parts.back().commands, static_cast<double>(at.x) * style.size, static_cast<double>(at.y) * style.size, static_cast<double>(em) / font.face->units_per_EM};
        if (FT_Outline_Decompose(&font.face->glyph->outline, &pen, &user) != 0)
            return Error{ErrorCode::Corrupt, "text.outline", "'" + font.name + "' has a damaged glyph " + std::to_string(at.glyph)};
        if (user.open)
            user.commands.push_back(4);
    }
    box(out, p, style.size);
    out.lines = static_cast<std::uint32_t>(p.lines.size());
    return out;
}

std::size_t Library::pages() const { return impl_->pages.size(); }
std::uint64_t Library::growth() const { return impl_->growth; }

AtlasView Library::atlas(std::size_t page) const {
    const auto& p = impl_->pages[page];
    return {p.coloured, p.size, p.size, p.pixels, p.x0, p.y0, p.x1, p.y1, p.version};
}

void Library::clean() {
    for (auto& p : impl_->pages) p.x0 = p.y0 = p.x1 = p.y1 = 0;
}

std::size_t Library::glyphs() const {
    return impl_->glyphs.size();
}
}
