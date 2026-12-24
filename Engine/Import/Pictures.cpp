// PNG, BMP, TGA, GIF and very large JPEG files through Wuffs. Whatever is wrong with a file, down to a checksum, is an error.
#include "ImageParts.hpp"
#include <wuffs-v0.4.c>
#include <algorithm>
#include <cstring>
#include <string>

namespace haniya::importers {
namespace {
void good(const wuffs_base__status& status, const std::string& where) {
    if (status.is_ok()) return;
    const std::string_view what = status.message();
    if (what.find("truncated input") != what.npos) fail(ErrorCode::Corrupt, where, "the file ends before the image does");
    fail(what.find("unsupported") != what.npos ? ErrorCode::Unsupported : ErrorCode::Corrupt, where, "cannot decode the image: " + std::string(what.substr(what.find_first_not_of('#'))));
}

struct Picture {
    wuffs_base__image_decoder::unique_ptr decoder;
    wuffs_base__image_config config{};
    wuffs_base__io_buffer source;
    std::vector<std::uint8_t> work;

    Picture(std::string_view bytes, std::string_view format)
        : decoder(format == "png" ? wuffs_png__decoder::alloc_as__wuffs_base__image_decoder() : format == "bmp" ? wuffs_bmp__decoder::alloc_as__wuffs_base__image_decoder()
                : format == "tga" ? wuffs_targa__decoder::alloc_as__wuffs_base__image_decoder() : format == "gif" ? wuffs_gif__decoder::alloc_as__wuffs_base__image_decoder()
                                  : wuffs_jpeg__decoder::alloc_as__wuffs_base__image_decoder()),
          source(wuffs_base__ptr_u8__reader(reinterpret_cast<std::uint8_t*>(const_cast<char*>(bytes.data())), bytes.size(), true)) {  // It is only read.
        if (!decoder) throw std::bad_alloc();
        good(decoder->decode_image_config(&config, &source), "header");
    }
    // The next frame, over what is in `pixels` already.
    void draw(std::vector<std::uint8_t>& pixels, std::uint32_t format, wuffs_base__pixel_blend blend, const std::string& where) {
        config.pixcfg.set(format, 0, config.pixcfg.width(), config.pixcfg.height());
        pixels.resize(std::size_t(config.pixcfg.pixbuf_len()));
        work.resize(std::size_t(decoder->workbuf_len().max_incl));
        wuffs_base__pixel_buffer to{};
        good(to.set_from_slice(&config.pixcfg, wuffs_base__make_slice_u8(pixels.data(), pixels.size())), where);
        good(decoder->decode_frame(&to, &source, blend, wuffs_base__make_slice_u8(work.data(), work.size()), nullptr), where);
    }
};

void readFrames(ImageAsset& image, Picture& picture, const Settings& settings, std::vector<Loss>& losses) {
    const std::size_t width = image.texture.width, frame = width * image.texture.height * 4;
    std::vector<std::uint8_t> canvas(frame), before, all;
    std::vector<float> seconds;
    const auto over = [&](std::vector<std::uint8_t>& pixels, const wuffs_base__rect_ie_u32& at, const std::vector<std::uint8_t>* from) {
        for (std::size_t y = at.min_incl_y; y < at.max_excl_y; ++y) {
            const auto start = (y * width + at.min_incl_x) * 4, bytes = std::size_t(at.max_excl_x - at.min_incl_x) * 4;
            if (from) std::memcpy(&pixels[start], &(*from)[start], bytes);
            else std::memset(&pixels[start], 0, bytes);
        }
    };
    for (;;) {
        const auto where = "frames/" + std::to_string(seconds.size());
        wuffs_base__frame_config shown{};
        const auto status = picture.decoder->decode_frame_config(&shown, &picture.source);
        if (status.repr == wuffs_base__note__end_of_data) break;
        good(status, where);
        const auto area = shown.bounds();
        const auto after = shown.disposal();
        if (after == WUFFS_BASE__ANIMATION_DISPOSAL__RESTORE_PREVIOUS) before = canvas;
        picture.draw(canvas, WUFFS_BASE__PIXEL_FORMAT__RGBA_NONPREMUL, WUFFS_BASE__PIXEL_BLEND__SRC_OVER, where);
        afford(settings, where, double(all.size() + frame));
        all.insert(all.end(), canvas.begin(), canvas.end());
        const double time = double(shown.duration()) / WUFFS_BASE__FLICKS_PER_SECOND;
        seconds.push_back(time > .0101 ? float(time) : .1f);  // As browsers show frames with no usable time.
        if (after == WUFFS_BASE__ANIMATION_DISPOSAL__RESTORE_BACKGROUND) over(canvas, area, nullptr);
        else if (after == WUFFS_BASE__ANIMATION_DISPOSAL__RESTORE_PREVIOUS) over(canvas, area, &before);
    }
    require(!seconds.empty(), "frames", "the file has no picture");
    storeFrames(image, all.data(), seconds, settings, losses);
}
}

void readPicture(ImageAsset& image, std::string_view bytes, std::string_view format, const Settings& settings, std::vector<Loss>& losses) {
    Picture picture(bytes, format);
    const auto stored = picture.config.pixcfg.pixel_format();
    const bool deep = format == "png" && bytes[24] == 16;
    image.usage = settings.usage;
    sized(image, settings, picture.config.pixcfg.width(), picture.config.pixcfg.height(), !deep ? 4 : settings.usage == Usage::Data ? 16 : 8);
    const bool color = stored.coloration() != WUFFS_BASE__PIXEL_COLORATION__GRAY, clear = format != "jpeg" && stored.transparency() != WUFFS_BASE__PIXEL_ALPHA_TRANSPARENCY__OPAQUE;
    image.bitDepth = 8;
    image.sourceChannels = (color ? 3u : 1u) + (clear ? 1u : 0u);
    if (format == "png") {  // The decoder has widened some of them.
        const auto type = bytes[25];
        image.bitDepth = static_cast<unsigned char>(bytes[24]);
        image.sourceChannels = type == 3 ? 1 : (type & 2 ? 3u : 1u) + (type & 4 ? 1u : 0u);
    }
    static constexpr const char* names[] = {"", "gray", "grayAlpha", "rgb", "rgba"};
    image.sourceFormat = std::string(format == "png" && bytes[25] == 3 ? "palette" : names[image.sourceChannels]) + std::to_string(image.bitDepth);

    if (format == "gif") return readFrames(image, picture, settings, losses);
    std::vector<std::uint8_t> pixels;
    picture.draw(pixels, deep ? WUFFS_BASE__PIXEL_FORMAT__BGRA_NONPREMUL_4X16LE : WUFFS_BASE__PIXEL_FORMAT__RGBA_NONPREMUL, WUFFS_BASE__PIXEL_BLEND__SRC, "pixels");
    if (!deep) return store8(image, std::move(pixels));
    std::vector<std::uint16_t> values(pixels.size() / 2);
    std::memcpy(values.data(), pixels.data(), pixels.size());
    pixels = {};
    for (std::size_t i = 0; i < values.size(); i += 4) std::swap(values[i], values[i + 2]);
    store16(image, values.data());
}
}
