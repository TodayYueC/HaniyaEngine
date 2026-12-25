// Many pictures on few pages. Two operators do the same work: one gives the pages, the other where everything is on them.
#include "Kit.hpp"
#include <algorithm>
#include <bit>
#include <cstring>

namespace kit {
namespace {
using Pixels = std::vector<std::uint8_t>;  // RGBA, rows from the top.
struct Picture {
    std::uint32_t width = 0, height = 0;
    Pixels rgba;
};
struct Cut {
    std::string name;
    std::uint32_t input = 0;
    int x = 0, y = 0, width = 0, height = 0;    // In the picture that was given.
    int offsetX = 0, offsetY = 0;               // Of that in the whole frame, when its edges had been cut away before.
    int wholeWidth = 0, wholeHeight = 0;
    float pivotX = 0.5f, pivotY = 0.5f;         // Of the whole frame, from its lower left corner.
    float border[4]{};                          // Left, top, right, bottom.
    bool tile = false;                          // Goes on beyond its edges; others end there.
    // On the page, without what is around it.
    int page = 0, atX = 0, atY = 0;
    int same = -1;                              // An earlier one with the same pixels.
};
struct Spec {
    std::vector<Cut> cuts;
    Json clips = Json::array();
    float unit = 1;
    int around = 2, largest = 4096;
    std::uint32_t pictures = 0, normals = 0;    // How many inputs of each kind.
    int width = 0, height = 0, pages = 0;
};

Picture pictureOf(const HaniyaContentView& v) {
    if (!v.image_count) wrong("an input is no picture");
    Picture out{v.images[0].width, v.images[0].height, {}};
    const auto texels = haniya::ext::texelsOf(v);
    out.rgba.resize(std::size_t(out.width) * out.height * 4);  // The first layer of those that have more.
    for (std::size_t i = 0; i < out.rgba.size(); ++i) out.rgba[i] = std::uint8_t(std::lround(std::clamp(texels[i], 0.f, 1.f) * 255));
    return out;
}

Spec specOf(const std::string& text, const std::vector<Picture>& pictures) {
    const auto j = Json::parse(text);
    Spec spec;
    spec.unit = j.at("unit"), spec.around = j.at("around"), spec.largest = j.at("largest"), spec.pictures = j.at("inputs");
    const bool trims = j.at("trim");
    for (const auto& p : j.at("pictures")) {
        const std::string name = p.at("name");
        const auto input = p.at("input").get<std::uint32_t>();
        const auto& from = pictures.at(input);
        Cut base;
        base.input = input, base.tile = p.value("tile", false);
        if (p.contains("pivot")) base.pivotX = p["pivot"][0], base.pivotY = p["pivot"][1];
        if (p.contains("border")) for (int i = 0; i < 4; ++i) base.border[i] = p["border"][i];
        const auto add = [&](Cut c) {
            if (c.width < 1 || c.height < 1 || c.x < 0 || c.y < 0 || c.x + c.width > int(from.width) || c.y + c.height > int(from.height))
                wrong(c.name + " is " + std::to_string(c.width) + " x " + std::to_string(c.height) + " pixels from " + std::to_string(c.x) + ", " + std::to_string(c.y) +
                      ", which are not all inside of its picture of " + std::to_string(from.width) + " x " + std::to_string(from.height), HANIYA_EXT_OUT_OF_RANGE);
            if (!c.wholeWidth) c.wholeWidth = c.width, c.wholeHeight = c.height;
            if (trims && !c.tile && !(c.border[0] || c.border[1] || c.border[2] || c.border[3])) {
                const auto empty = [&](int x0, int y0, int x1, int y1) {
                    for (int y = y0; y < y1; ++y)
                        for (int x = x0; x < x1; ++x) if (from.rgba[(std::size_t(y) * from.width + std::size_t(x)) * 4 + 3]) return false;
                    return true;
                };
                while (c.height > 1 && empty(c.x, c.y, c.x + c.width, c.y + 1)) ++c.y, ++c.offsetY, --c.height;
                while (c.height > 1 && empty(c.x, c.y + c.height - 1, c.x + c.width, c.y + c.height)) --c.height;
                while (c.width > 1 && empty(c.x, c.y, c.x + 1, c.y + c.height)) ++c.x, ++c.offsetX, --c.width;
                while (c.width > 1 && empty(c.x + c.width - 1, c.y, c.x + c.width, c.y + c.height)) --c.width;
            }
            spec.cuts.push_back(std::move(c));
        };
        if (p.contains("frames")) {
            for (const auto& f : p["frames"]) {
                auto c = base;
                c.name = f.at("name"), c.x = f.at("x"), c.y = f.at("y"), c.width = f.at("w"), c.height = f.at("h");
                c.offsetX = f.value("ox", 0), c.offsetY = f.value("oy", 0), c.wholeWidth = f.value("fw", 0), c.wholeHeight = f.value("fh", 0);
                if (f.contains("pivot")) c.pivotX = f["pivot"][0], c.pivotY = f["pivot"][1];
                add(std::move(c));
            }
        } else if (p.contains("grid")) {
            const int w = p["grid"][0], h = p["grid"][1], margin = p.value("margin", 0), spacing = p.value("spacing", 0), most = p.value("count", 0);
            if (w < 1 || h < 1) wrong(name + ": the cells of a grid are at least 1 x 1 pixels");
            const int columns = (int(from.width) - 2 * margin + spacing) / (w + spacing), rows = (int(from.height) - 2 * margin + spacing) / (h + spacing);
            if (columns < 1 || rows < 1) wrong(name + ": its picture of " + std::to_string(from.width) + " x " + std::to_string(from.height) + " has no room for a cell of " + std::to_string(w) + " x " + std::to_string(h));
            for (int i = 0; i < columns * rows && (!most || i < most); ++i) {
                auto c = base;
                c.name = name + "/" + std::to_string(i), c.x = margin + i % columns * (w + spacing), c.y = margin + i / columns * (h + spacing), c.width = w, c.height = h;
                add(std::move(c));
            }
        } else {
            auto c = base;
            c.name = name, c.width = int(from.width), c.height = int(from.height);
            add(std::move(c));
        }
    }
    if (j.contains("clips")) spec.clips = j["clips"];
    return spec;
}

// Rows of pixels of a cut, to find those that are there twice.
std::string bytesOf(const Cut& c, const Picture& from) {
    std::string out;
    for (const int n : {c.width, c.height, int(c.tile)}) out.append(reinterpret_cast<const char*>(&n), sizeof(n));
    for (int y = 0; y < c.height; ++y) out.append(reinterpret_cast<const char*>(from.rgba.data()) + (std::size_t(c.y + y) * from.width + std::size_t(c.x)) * 4, std::size_t(c.width) * 4);
    return out;
}

// Places boxes, the tallest first, each as low as it can lie. False when one has no room.
class Skyline {
public:
    Skyline(int width, int height) : width_(width), height_(height), line_{{0, 0, width}} {}
    bool place(int w, int h, int& x, int& y) {
        std::size_t best = line_.size();
        int low = height_ + 1;
        for (std::size_t i = 0; i < line_.size(); ++i) {
            const int at = fits(i, w, h);
            if (at >= 0 && at + h < low) low = at + h, best = i;
        }
        if (best == line_.size()) return false;
        x = line_[best].x, y = low - h;
        line_.insert(line_.begin() + std::ptrdiff_t(best), {x, low, w});
        for (auto i = best + 1; i < line_.size();) {
            const int over = x + w - line_[i].x;
            if (over <= 0) break;
            if (over < line_[i].width) {
                line_[i].x += over, line_[i].width -= over;
                break;
            }
            line_.erase(line_.begin() + std::ptrdiff_t(i));
        }
        for (std::size_t i = 0; i + 1 < line_.size();)
            if (line_[i].y == line_[i + 1].y) line_[i].width += line_[i + 1].width, line_.erase(line_.begin() + std::ptrdiff_t(i) + 1);
            else ++i;
        return true;
    }

private:
    struct Step { int x, y, width; };
    int fits(std::size_t i, int w, int h) const {
        if (line_[i].x + w > width_) return -1;
        int y = 0;
        for (int left = w; left > 0; left -= line_[i++].width) y = std::max(y, line_[i].y);
        return y + h <= height_ ? y : -1;
    }
    int width_, height_;
    std::vector<Step> line_;
};

void pack(Spec& spec, const std::vector<Picture>& pictures) {
    std::map<std::string, int> known;
    std::vector<int> order;
    std::int64_t area = 0;
    int widest = 1;
    const int edge = spec.around * 2;
    for (int i = 0; i < int(spec.cuts.size()); ++i) {
        auto& c = spec.cuts[std::size_t(i)];
        if (!spec.normals)  // Else two that look alike may have different normals.
            if (const auto [it, fresh] = known.emplace(bytesOf(c, pictures[c.input]), i); !fresh) {
                c.same = it->second;
                continue;
            }
        order.push_back(i);
        area += std::int64_t(c.width + edge) * (c.height + edge), widest = std::max({widest, c.width + edge, c.height + edge});
    }
    std::ranges::sort(order, [&](int a, int b) {
        const auto &x = spec.cuts[std::size_t(a)], &y = spec.cuts[std::size_t(b)];
        return std::tuple{-x.height, -x.width, a} < std::tuple{-y.height, -y.width, b};
    });
    const int largest = std::max(spec.largest, int(std::bit_ceil(unsigned(widest))));
    const auto attempt = [&](int w, int h, bool more) {
        std::vector<Skyline> pages;
        for (const int i : order) {
            auto& c = spec.cuts[std::size_t(i)];
            std::size_t page = 0;
            while (page < pages.size() && !pages[page].place(c.width + edge, c.height + edge, c.atX, c.atY)) ++page;
            if (page == pages.size()) {
                if (page && !more) return false;
                if (!pages.emplace_back(w, h).place(c.width + edge, c.height + edge, c.atX, c.atY)) return false;
            }
            c.page = int(page), c.atX += spec.around, c.atY += spec.around;
        }
        spec.width = w, spec.height = h, spec.pages = std::max(1, int(pages.size()));
        return true;
    };
    for (int w = std::max(16, int(std::bit_ceil(unsigned(std::sqrt(double(area)) / 1.5)))); ; w *= 2) {
        const bool last = w >= largest;
        if (last) w = largest;
        if (attempt(w, std::max(1, w / 2), false) || attempt(w, w, last)) break;
    }
    for (auto& c : spec.cuts) if (c.same >= 0) {
        const auto& s = spec.cuts[std::size_t(c.same)];
        c.page = s.page, c.atX = s.atX, c.atY = s.atY;
    }
}

Pixels paint(const Spec& spec, const std::vector<Picture>& pictures, std::uint32_t shift, bool normals) {
    const std::size_t w = std::size_t(spec.width), h = std::size_t(spec.height), pageBytes = w * h * 4;
    Pixels out(pageBytes * std::size_t(spec.pages));
    if (normals)
        for (std::size_t i = 0; i < out.size(); i += 4) out[i] = out[i + 1] = 128, out[i + 2] = 255;
    for (const auto& c : spec.cuts) {
        if (c.same >= 0) continue;
        const auto& from = pictures[c.input + shift];
        if (normals && !from.width) continue;
        // What is around it has the colours of its edge, so that nothing dark or foreign shines through when it is smoothed. That of a tile is as solid as the
        // edge; around a sprite nothing is seen.
        const int a = spec.around;
        Pixels own(std::size_t(c.width + 2 * a) * std::size_t(c.height + 2 * a) * 4);
        const auto at = [&](int x, int y) { return own.data() + (std::size_t(y + a) * std::size_t(c.width + 2 * a) + std::size_t(x + a)) * 4; };
        for (int y = -a; y < c.height + a; ++y)
            for (int x = -a; x < c.width + a; ++x) {
                const int fx = c.x + std::clamp(x, 0, c.width - 1), fy = c.y + std::clamp(y, 0, c.height - 1);
                std::memcpy(at(x, y), from.rgba.data() + (std::size_t(fy) * from.width + std::size_t(fx)) * 4, 4);
                if (!c.tile && !normals && (x < 0 || y < 0 || x >= c.width || y >= c.height)) at(x, y)[3] = 0;
            }
        if (!normals) {
            // Pixels that are not seen take the mean of those beside them that have a colour, a few times over.
            std::vector<std::uint8_t> known(own.size() / 4);
            for (std::size_t i = 0; i < known.size(); ++i) known[i] = own[i * 4 + 3] != 0;
            const int fw = c.width + 2 * a, fh = c.height + 2 * a;
            for (int turn = 0; turn < std::max(2, a); ++turn) {
                auto next = known;
                for (int y = 0; y < fh; ++y)
                    for (int x = 0; x < fw; ++x) {
                        const auto i = std::size_t(y) * std::size_t(fw) + std::size_t(x);
                        if (known[i]) continue;
                        int sum[3]{}, n = 0;
                        for (int dy = -1; dy <= 1; ++dy)
                            for (int dx = -1; dx <= 1; ++dx) {
                                if (x + dx < 0 || y + dy < 0 || x + dx >= fw || y + dy >= fh) continue;
                                const auto k = std::size_t(y + dy) * std::size_t(fw) + std::size_t(x + dx);
                                if (!known[k]) continue;
                                for (int channel = 0; channel < 3; ++channel) sum[channel] += own[k * 4 + std::size_t(channel)];
                                ++n;
                            }
                        if (!n) continue;
                        for (int channel = 0; channel < 3; ++channel) own[i * 4 + std::size_t(channel)] = std::uint8_t(sum[channel] / n);
                        next[i] = 1;
                    }
                known = std::move(next);
            }
        }
        for (int y = -a; y < c.height + a; ++y)
            std::memcpy(out.data() + pageBytes * std::size_t(c.page) + (std::size_t(c.atY + y) * w + std::size_t(c.atX - a)) * 4, at(-a, y), std::size_t(c.width + 2 * a) * 4);
    }
    return out;
}

Json framesOf(const Spec& spec) {
    Json names = Json::array(), frames = Json::array();
    for (const auto& c : spec.cuts) {
        // A sprite ends one pixel later, in what is not seen, so that its edge is as smooth as its inside.
        const int more = c.tile || c.border[0] || c.border[1] || c.border[2] || c.border[3] ? 0 : 1;
        const float x = float(c.offsetX) - c.pivotX * float(c.wholeWidth), top = float(c.wholeHeight - c.offsetY) - c.pivotY * float(c.wholeHeight);
        names.push_back(c.name);
        frames.push_back({c.atX - more, c.atY - more, c.atX + c.width + more, c.atY + c.height + more, x - float(more), top - float(c.height + more), x + float(c.width + more), top + float(more),
                          c.page, spec.unit, c.wholeWidth, c.wholeHeight, c.border[0], c.border[1], c.border[2], c.border[3],
                          c.pivotX * float(c.wholeWidth), c.pivotY * float(c.wholeHeight), int(c.tile), 0});
    }
    return {{"width", spec.width}, {"height", spec.height}, {"pages", spec.pages}, {"names", std::move(names)}, {"frames", std::move(frames)}, {"clips", spec.clips}};
}

template<int kind> std::int32_t make(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError* err) {
    return safely(err, [&] {
        std::string text;
        for (std::uint32_t i = 0; i < req->option_count; ++i) if (std::string_view(req->option_names[i]) == "spec") text = req->option_values[i];
        const auto inputs = haniya::ext::inputsOf(req);
        std::vector<Picture> pictures;
        for (const auto& v : inputs) pictures.push_back(pictureOf(v));
        const auto j = Json::parse(text);
        auto spec = specOf(text, pictures);
        spec.normals = std::uint32_t(j.at("normals").size());
        pack(spec, pictures);
        if constexpr (kind == 1) {
            const auto bytes = framesOf(spec).dump();
            return void(out->data(out->ctx, "2d-kit frames", bytes.data(), bytes.size()));
        }
        if constexpr (kind == 2) {  // In the order of the pictures, with nothing for those that are flat.
            std::vector<Picture> bumps(spec.pictures);
            for (const auto& [input, at] : j["normals"].items()) {
                auto& to = bumps[std::stoul(input)];
                to = pictures.at(at.get<std::size_t>());
                const auto& base = pictures[std::stoul(input)];
                if (to.width != base.width || to.height != base.height) wrong("a picture of normals has another size than its picture");
            }
            pictures = std::move(bumps);
        }
        const auto pixels = paint(spec, pictures, 0, kind == 2);
        auto image = haniya::ext::image(std::uint32_t(spec.width), std::uint32_t(spec.height), pixels.data(), HANIYA_PIXEL_RGBA8, kind == 2 ? HANIYA_IMAGE_DATA : HANIYA_IMAGE_COLOR);
        image.dimension = HANIYA_IMAGE_ARRAY, image.layers = std::uint32_t(spec.pages), image.wrap_u = image.wrap_v = HANIYA_WRAP_CLAMP, image.mipmaps = HANIYA_MIPMAPS_ALWAYS;
        call([&](HaniyaExtError*) { return out->image(out->ctx, &image, nullptr); });
    });
}
}

std::int32_t registerAtlas(const haniya::ext::Host& host, HaniyaExtError* err) {
    static const HaniyaOpInputDesc inputs[]{{"pictures", HANIYA_CONTENT_IMAGE, 0}};
    static const HaniyaOpOptionDesc options[]{{"spec", "", nullptr}};
    const auto add = [&](const char* name, const char* summary, HaniyaContentKind output, HaniyaOperatorFn fn) {
        HaniyaOperatorDesc d{};
        d.name = name, d.summary = summary, d.version = 1, d.output = std::uint32_t(output), d.options = options, d.option_count = 1;
        d.inputs = inputs, d.input_count = 1, d.more_inputs = 1, d.evaluate = fn;
        return host.registerOperator(d, err);
    };
    if (const auto code = add("sprite_pages", "What sprites.atlas and tiles.set of @haniya/2d-kit put their pictures on.", HANIYA_CONTENT_IMAGE, make<0>)) return code;
    if (const auto code = add("sprite_frames", "Where they are on it.", HANIYA_CONTENT_DATA, make<1>)) return code;
    return add("sprite_normals", "Their normals, in the same places.", HANIYA_CONTENT_IMAGE, make<2>);
}
}
