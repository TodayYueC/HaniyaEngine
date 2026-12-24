// OpenEXR: scan lines and tiles, one or many parts, every compression. Colours come out linear with the
// primaries of sRGB and straight alpha, as every other image does.
#include "../Import/ImageParts.hpp"
#include "Module.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <openexr.h>
#include <thread>

namespace haniya::formats {
namespace {
void check(exr_result_t code, const char* where) {
    if (code != EXR_ERR_SUCCESS) fail(code == EXR_ERR_OUT_OF_MEMORY ? ErrorCode::Exhausted : ErrorCode::Corrupt, where, exr_get_default_error_message(code));
}

struct File {
    exr_context_t context{};
    explicit File(std::string_view bytes) : bytes_(bytes) {
        exr_context_initializer_t init = EXR_DEFAULT_CONTEXT_INITIALIZER;
        init.user_data = this;
        init.error_handler_fn = [](exr_const_context_t, exr_result_t, const char*) {};
        init.size_fn = [](exr_const_context_t, void* self) { return std::int64_t(static_cast<File*>(self)->bytes_.size()); };
        init.read_fn = [](exr_const_context_t, void* self, void* to, std::uint64_t size, std::uint64_t at, exr_stream_error_func_ptr_t) -> std::int64_t {
            const auto b = static_cast<File*>(self)->bytes_;
            if (at >= b.size()) return size ? -1 : 0;
            const auto n = std::min<std::uint64_t>(size, b.size() - at);
            std::memcpy(to, b.data() + at, std::size_t(n));
            return std::int64_t(n);
        };
        check(exr_start_read(&context, "image", &init), "header");
    }
    ~File() { exr_finish(&context); }
    File(const File&) = delete;

private:
    std::string_view bytes_;
};

struct Plane {
    std::string channel;
    int xStep = 1, yStep = 1;
    std::size_t width = 0;
    std::vector<float> values;
};

struct Part {
    int index;
    std::string name;
    std::vector<std::string> channels;
};

// The channels of a layer ("" for those without one) that make a picture: colour, luminance with chroma, or one alone.
std::vector<std::string> pictureOf(const Part& part, const std::string& layer) {
    const auto has = [&](const std::string& name) { return std::find(part.channels.begin(), part.channels.end(), name) != part.channels.end(); };
    const auto dot = layer.empty() ? "" : layer + ".";
    std::vector<std::string> out;
    for (const char* set : {"RGBA", "YA", "XYZ"}) {
        out.clear();
        for (const char* c = set; *c; ++c)
            if (has(dot + *c)) out.push_back(dot + *c);
        const auto colours = std::count_if(out.begin(), out.end(), [](const auto& n) { return n.back() != 'A'; });
        if (set[0] == 'Y' && colours) {
            if (has(dot + "RY") && has(dot + "BY")) out.insert(out.end(), {dot + "RY", dot + "BY"});
            return out;
        }
        if (set[0] == 'X' ? colours == 3 : colours > 0) return out;
    }
    out.clear();
    for (const auto& name : part.channels)
        if (name.starts_with(dot) && name.find('.', dot.size()) == name.npos) return {name};
    return out;
}

std::vector<std::string> layersOf(const Part& part) {
    std::vector<std::string> out{""};
    for (const auto& name : part.channels)
        if (const auto dot = name.rfind('.'); dot != name.npos && std::find(out.begin(), out.end(), name.substr(0, dot)) == out.end()) out.push_back(name.substr(0, dot));
    return out;
}

// Every chunk writes to rows of its own, so they are decoded side by side.
void decode(const File& file, int part, const exr_attr_box2i_t& window, std::vector<Plane>& planes) {
    exr_storage_t storage{};
    check(exr_get_storage(file.context, part, &storage), "header");
    struct Place { int x, y; };
    std::vector<Place> chunks;
    int rows = 0;
    if (storage == EXR_STORAGE_TILED) {
        std::int32_t across = 0, down = 0;
        check(exr_get_tile_counts(file.context, part, 0, 0, &across, &down), "header");
        for (int y = 0; y < down; ++y) for (int x = 0; x < across; ++x) chunks.push_back({x, y});
    } else {
        check(exr_get_scanlines_per_chunk(file.context, part, &rows), "header");
        for (std::int64_t y = window.min.y; y <= window.max.y; y += rows) chunks.push_back({0, int(y)});
    }
    std::int32_t tileWidth = 0, tileHeight = 0;
    if (storage == EXR_STORAGE_TILED) check(exr_get_tile_sizes(file.context, part, 0, 0, &tileWidth, &tileHeight), "header");

    std::atomic<std::size_t> next = 0;
    std::atomic<exr_result_t> failed = EXR_ERR_SUCCESS;
    const auto work = [&] {
        exr_decode_pipeline_t pipe = EXR_DECODE_PIPELINE_INITIALIZER;
        bool first = true;
        for (std::size_t i; failed == EXR_ERR_SUCCESS && (i = next++) < chunks.size();) {
            const auto step = [&](exr_result_t code) {
                if (code != EXR_ERR_SUCCESS) failed = code;
                return code == EXR_ERR_SUCCESS;
            };
            exr_chunk_info_t info{};
            if (!step(storage == EXR_STORAGE_TILED ? exr_read_tile_chunk_info(file.context, part, chunks[i].x, chunks[i].y, 0, 0, &info)
                                                   : exr_read_scanline_chunk_info(file.context, part, chunks[i].y, &info))) break;
            if (!step(first ? exr_decoding_initialize(file.context, part, &info, &pipe) : exr_decoding_update(file.context, part, &info, &pipe))) break;
            // Tiles count from the corner of the window, and scan lines from its own origin.
            const int left = storage == EXR_STORAGE_TILED ? chunks[i].x * tileWidth : 0;
            const int top = storage == EXR_STORAGE_TILED ? chunks[i].y * tileHeight : chunks[i].y - window.min.y;
            for (int c = 0; c < pipe.channel_count; ++c) {
                auto& channel = pipe.channels[c];
                channel.decode_to_ptr = nullptr;
                for (auto& plane : planes) {
                    if (plane.channel != channel.channel_name) continue;
                    channel.user_bytes_per_element = 4;
                    channel.user_data_type = EXR_PIXEL_FLOAT;
                    channel.user_pixel_stride = 4;
                    channel.user_line_stride = std::int32_t(plane.width * 4);
                    if (channel.height > 0 && channel.width > 0)
                        channel.decode_to_ptr = reinterpret_cast<std::uint8_t*>(&plane.values[std::size_t((top + plane.yStep - 1) / plane.yStep) * plane.width + std::size_t(left / plane.xStep)]);
                }
            }
            if (first && !step(exr_decoding_choose_default_routines(file.context, part, &pipe))) break;
            first = false;
            if (!step(exr_decoding_run(file.context, part, &pipe))) break;
        }
        exr_decoding_destroy(file.context, &pipe);
    };
    std::vector<std::thread> helpers;
    for (std::size_t i = 1; i < std::min<std::size_t>(std::max(1u, std::thread::hardware_concurrency()), chunks.size()); ++i) helpers.emplace_back(work);
    work();
    for (auto& helper : helpers) helper.join();
    check(failed, "pixels");
}

using Matrix = std::array<double, 9>;
Matrix product(const Matrix& a, const Matrix& b) {
    Matrix out{};
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) for (int k = 0; k < 3; ++k) out[r * 3 + c] += a[r * 3 + k] * b[k * 3 + c];
    return out;
}
Matrix inverse(const Matrix& m) {
    const auto minor = [&](int a, int b, int c, int d) { return m[a] * m[b] - m[c] * m[d]; };
    const double det = m[0] * minor(4, 8, 5, 7) - m[1] * minor(3, 8, 5, 6) + m[2] * minor(3, 7, 4, 6);
    require(std::abs(det) > 1e-9, "header/chromaticities", "the primaries do not span a colour space");
    Matrix out{minor(4, 8, 5, 7), minor(2, 7, 1, 8), minor(1, 5, 2, 4), minor(5, 6, 3, 8), minor(0, 8, 2, 6),
               minor(2, 3, 0, 5), minor(3, 7, 4, 6), minor(1, 6, 0, 7), minor(0, 4, 1, 3)};
    for (auto& v : out) v /= det;
    return out;
}
Matrix toXyz(const exr_attr_chromaticities_t& c) {
    const auto column = [](double x, double y) { return std::array{x, y, 1 - x - y}; };
    const auto r = column(c.red_x, c.red_y), g = column(c.green_x, c.green_y), b = column(c.blue_x, c.blue_y);
    auto w = column(c.white_x, c.white_y);
    require(w[1] > 0, "header/chromaticities", "white has no light");
    w = {w[0] / w[1], 1, w[2] / w[1]};
    Matrix m{r[0], g[0], b[0], r[1], g[1], b[1], r[2], g[2], b[2]};
    const auto inv = inverse(m);
    for (int k = 0; k < 3; ++k) {
        const double s = inv[k * 3] * w[0] + inv[k * 3 + 1] * w[1] + inv[k * 3 + 2] * w[2];
        for (int row = 0; row < 3; ++row) m[row * 3 + k] *= s;
    }
    return m;
}
// To the white of sRGB the way of Bradford.
Matrix adapt(double x, double y) {
    const Matrix cone{0.8951, 0.2664, -0.1614, -0.7502, 1.7135, 0.0367, 0.0389, -0.0685, 1.0296};
    const auto see = [&](double wx, double wy) {
        const double w[3]{wx / wy, 1, (1 - wx - wy) / wy};
        std::array<double, 3> out{};
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) out[r] += cone[r * 3 + c] * w[c];
        return out;
    };
    const auto from = see(x, y), to = see(0.3127, 0.3290);
    Matrix scale{};
    for (int i = 0; i < 3; ++i) scale[i * 4] = to[i] / from[i];
    return product(inverse(cone), product(scale, cone));
}

constexpr exr_attr_chromaticities_t srgb{0.64f, 0.33f, 0.30f, 0.60f, 0.15f, 0.06f, 0.3127f, 0.3290f};

Value read(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    const File file(source.bytes);
    int count = 0;
    check(exr_get_count(file.context, &count), "header");
    std::vector<Part> parts;
    for (int i = 0; i < count; ++i) {
        exr_storage_t storage{};
        check(exr_get_storage(file.context, i, &storage), "header");
        if (storage == EXR_STORAGE_DEEP_SCANLINE || storage == EXR_STORAGE_DEEP_TILED) {
            losses.push_back({"parts/" + std::to_string(i), "deep samples are left out; flatten them"});
            continue;
        }
        Part part{i, {}, {}};
        const char* name = nullptr;
        if (exr_get_name(file.context, i, &name) == EXR_ERR_SUCCESS && name) part.name = name;
        const exr_attr_chlist_t* channels = nullptr;
        check(exr_get_channels(file.context, i, &channels), "header/channels");
        for (int c = 0; c < channels->num_channels; ++c) part.channels.emplace_back(channels->entries[c].name.str, std::size_t(channels->entries[c].name.length));
        parts.push_back(std::move(part));
    }
    require(!parts.empty(), "header", "the file holds deep samples only; flatten them", ErrorCode::Unsupported);

    // A layer is named by its channels ("diffuse"), by its part, or by both ("part/diffuse"). Channels that are in
    // no picture, such as the depth "Z", can be asked for by name.
    const Part* part = nullptr;
    std::vector<std::string> chosen;
    std::string offered;
    for (const auto& p : parts)
        for (const auto& layer : layersOf(p)) {
            auto channels = pictureOf(p, layer);
            if (channels.empty()) continue;
            const auto full = p.name.empty() || layer.empty() ? p.name + layer : p.name + "/" + layer;
            offered += (offered.empty() ? "" : ", ") + (full.empty() ? std::string("the unnamed one") : full);
            const bool wanted = settings.layer.empty() || settings.layer == full || settings.layer == layer || (layer.empty() && settings.layer == p.name);
            if (part || !wanted) continue;
            part = &p;
            chosen = std::move(channels);
        }
    for (const auto& p : parts)
        for (const auto& channel : p.channels) {
            const auto dot = channel.rfind('.');
            const auto picture = pictureOf(p, dot == channel.npos ? "" : channel.substr(0, dot));
            if (std::find(picture.begin(), picture.end(), channel) != picture.end()) continue;
            offered += (offered.empty() ? "" : ", ") + channel;
            if (!part && channel == settings.layer) part = &p, chosen = {channel};
        }
    require(part != nullptr, "layer", ("no layer \"" + settings.layer + "\"; there are: " + offered).c_str(), ErrorCode::MissingInput);
    std::size_t others = 0;
    for (const auto& p : parts) others += p.channels.size();
    if (settings.layer.empty() && others > chosen.size())
        losses.push_back({"channels", "only one picture is used; { layer } chooses another: " + offered});

    exr_attr_box2i_t data{}, display{};
    check(exr_get_data_window(file.context, part->index, &data), "header/dataWindow");
    check(exr_get_display_window(file.context, part->index, &display), "header/displayWindow");
    const auto extent = [](std::int32_t low, std::int32_t high) { return double(high) - low + 1; };
    ImageAsset image;
    sized(image, settings, extent(display.min.x, display.max.x), extent(display.min.y, display.max.y), 16);
    const double dataWidth = extent(data.min.x, data.max.x), dataHeight = extent(data.min.y, data.max.y);
    require(dataWidth >= 1 && dataHeight >= 1, "header/dataWindow", "is empty");
    afford(settings, "header/dataWindow", dataWidth * dataHeight * 4 * double(chosen.size()));

    const exr_attr_chlist_t* list = nullptr;
    check(exr_get_channels(file.context, part->index, &list), "header/channels");
    bool half = true;
    std::vector<Plane> planes;
    for (const auto& name : chosen)
        for (int c = 0; c < list->num_channels; ++c) {
            const auto& entry = list->entries[c];
            if (std::string_view(entry.name.str, std::size_t(entry.name.length)) != name) continue;
            Plane plane{name, entry.x_sampling, entry.y_sampling, 0, {}};
            require(plane.xStep >= 1 && plane.yStep >= 1, "header/channels", "invalid sampling");
            plane.width = (std::size_t(dataWidth) + std::size_t(plane.xStep) - 1) / std::size_t(plane.xStep);
            plane.values.resize(plane.width * ((std::size_t(dataHeight) + std::size_t(plane.yStep) - 1) / std::size_t(plane.yStep)));
            half &= entry.pixel_type == EXR_PIXEL_HALF;
            planes.push_back(std::move(plane));
        }
    decode(file, part->index, data, planes);

    const bool colour = settings.usage == Usage::Color;
    exr_attr_chromaticities_t primaries = srgb;
    (void)exr_attr_get_chromaticities(file.context, part->index, "chromaticities", &primaries);
    std::optional<Matrix> convert;
    const auto kindOf = [&](const Plane& p) { return p.channel.substr(p.channel.rfind('.') + 1); };
    const bool xyz = kindOf(planes[0]) == "X";
    if (colour && (xyz || std::memcmp(&primaries, &srgb, sizeof srgb) != 0)) {
        const auto from = xyz ? Matrix{1, 0, 0, 0, 1, 0, 0, 0, 1} : product(adapt(primaries.white_x, primaries.white_y), toXyz(primaries));
        convert = product(inverse(toXyz(srgb)), from);
    }
    // Where each channel goes; one alone is gray.
    std::array<const Plane*, 3> rgb{};
    const Plane *alpha = nullptr, *ry = nullptr, *by = nullptr;
    for (const auto& p : planes) {
        const auto kind = kindOf(p);
        if (kind == "A" && planes.size() > 1) alpha = &p;
        else if (kind == "RY") ry = &p;
        else if (kind == "BY") by = &p;
        else if (kind == "R" || kind == "X") rgb[0] = &p;
        else if (kind == "G" || (xyz && kind == "Y")) rgb[1] = &p;
        else if (kind == "B" || (xyz && kind == "Z")) rgb[2] = &p;
        else rgb = {&p, &p, &p};
    }
    const std::size_t w = image.texture.width, h = image.texture.height;
    std::vector<float> out(w * h * 4);
    const auto luma = toXyz(primaries);
    for (std::size_t y = 0; y < h; ++y) {
        const auto sy = std::int64_t(y) + display.min.y - data.min.y;
        for (std::size_t x = 0; x < w; ++x) {
            const auto sx = std::int64_t(x) + display.min.x - data.min.x;
            auto* to = &out[(y * w + x) * 4];
            if (sx < 0 || sy < 0 || sx >= std::int64_t(dataWidth) || sy >= std::int64_t(dataHeight)) {
                to[3] = alpha ? 0.f : 1.f;
                continue;
            }
            const auto at = [&](const Plane* p) {
                if (!p) return 0.f;
                const auto x0 = std::size_t(sx / p->xStep), y0 = std::size_t(sy / p->yStep);
                if (p->xStep == 1 && p->yStep == 1) return p->values[y0 * p->width + x0];
                // Chroma is stored for every other texel; between them it changes evenly.
                const auto x1 = std::min(x0 + 1, p->width - 1), y1 = std::min(y0 + 1, p->values.size() / p->width - 1);
                const float fx = float(sx % p->xStep) / float(p->xStep), fy = float(sy % p->yStep) / float(p->yStep);
                const auto row = [&](std::size_t r) { return std::lerp(p->values[r * p->width + x0], p->values[r * p->width + x1], fx); };
                return std::lerp(row(y0), row(y1), fy);
            };
            double c[3]{at(rgb[0]), at(rgb[1]), at(rgb[2])};
            to[3] = alpha ? at(alpha) : 1.f;
            if (ry && by) {
                const double l = c[0], r = (at(ry) + 1) * l, b = (at(by) + 1) * l;
                c[0] = r, c[2] = b, c[1] = (l - r * luma[3] - b * luma[5]) / luma[4];
            }
            if (convert) {
                const double in[3]{c[0], c[1], c[2]};
                for (int k = 0; k < 3; ++k) c[k] = (*convert)[k * 3] * in[0] + (*convert)[k * 3 + 1] * in[1] + (*convert)[k * 3 + 2] * in[2];
            }
            const double straight = colour && to[3] > 0 && to[3] < 1 ? 1.0 / to[3] : 1.0;
            for (int k = 0; k < 3; ++k) to[k] = float(c[k] * straight);
        }
    }
    image.bitDepth = half ? 16 : 32;
    image.sourceChannels = std::uint32_t(planes.size());
    image.sourceFormat = (planes.size() == 1 ? "gray" : alpha ? "rgba" : "rgb") + std::string(half ? "16f" : "32f");
    storeFloat(image, std::move(out), !half);
    return image;
}
constexpr Reader all[]{{"exr", read}};
}
const std::span<const Reader> readers = all;
}
