// WebP, still and animated.
#include "../Import/ImageParts.hpp"
#include "Module.hpp"
#include <memory>
#include <webp/decode.h>
#include <webp/demux.h>

namespace haniya::formats {
namespace {
struct FreeAnimation { void operator()(WebPAnimDecoder* d) const { WebPAnimDecoderDelete(d); } };

Value read(const Source& source, const Settings& settings, std::vector<Loss>& losses) {
    const auto* data = reinterpret_cast<const std::uint8_t*>(source.bytes.data());
    const auto size = source.bytes.size();
    WebPBitstreamFeatures features{};
    require(WebPGetFeatures(data, size, &features) == VP8_STATUS_OK, "header", "invalid WebP header");
    ImageAsset image;
    sized(image, settings, features.width, features.height, 4);
    image.bitDepth = 8;
    image.sourceChannels = features.has_alpha ? 4 : 3;
    image.sourceFormat = features.has_alpha ? "rgba8" : "rgb8";
    const std::size_t frame = std::size_t(features.width) * std::size_t(features.height) * 4;
    if (!features.has_animation) {
        std::vector<std::uint8_t> pixels(frame);
        require(WebPDecodeRGBAInto(data, size, pixels.data(), frame, features.width * 4) != nullptr, "pixels", "the image is damaged or not all there");
        store8(image, std::move(pixels));
        return image;
    }
    WebPAnimDecoderOptions options;
    WebPAnimDecoderOptionsInit(&options);
    const WebPData file{data, size};
    const std::unique_ptr<WebPAnimDecoder, FreeAnimation> decoder(WebPAnimDecoderNew(&file, &options));
    WebPAnimInfo info{};
    require(decoder && WebPAnimDecoderGetInfo(decoder.get(), &info) && info.frame_count, "frames", "the animation is damaged");
    const std::size_t count = settings.frames == Frames::First ? 1 : info.frame_count;
    afford(settings, "frames", double(frame) * double(count));
    std::vector<std::uint8_t> pixels;
    std::vector<float> seconds;
    int before = 0;
    while (WebPAnimDecoderHasMoreFrames(decoder.get())) {
        std::uint8_t* canvas = nullptr;
        int until = 0;
        require(WebPAnimDecoderGetNext(decoder.get(), &canvas, &until) != 0, "frames/" + std::to_string(seconds.size()), "the frame is damaged or not all there");
        if (seconds.size() < count) pixels.insert(pixels.end(), canvas, canvas + frame);
        seconds.push_back(until - before > 10 ? float(until - before) / 1000 : .1f);  // As browsers show frames with no usable time.
        before = until;
    }
    require(seconds.size() == info.frame_count, "frames", "the file ends before its frames do");
    storeFrames(image, pixels.data(), seconds, settings, losses);
    return image;
}
constexpr Reader all[]{{"webp", read}};
}
const std::span<const Reader> readers = all;
}
