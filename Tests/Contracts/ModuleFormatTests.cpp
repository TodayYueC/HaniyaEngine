// The formats that libraries in "formats" read: files of real tools and files made here, compared with what they
// were made from; files cut short, damaged or misnamed; block compression in both directions.
//   ModuleFormatTests <fixtures>              runs the tests
//   ModuleFormatTests show <file> <out.pam> [option=value...]  decodes one file, for looking at it
#include "FormatSupport.hpp"
#include <haniya/content/Codec.hpp>
#include <haniya/render/Half.hpp>
#include <haniya/render/Names.hpp>
#include <haniya/render/Shading.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <utility>

namespace {
using namespace formattest;
using F = render::PixelFormat;

// What a shader would read, whatever the format, in linear light for colours of 8 bits only when asked.
std::array<float, 4> at(const ImageAsset& image, std::size_t x, std::size_t y, std::size_t layer = 0) {
    const auto& t = image.texture;
    const auto kind = render::traits(t.format);
    const auto* p = &t.pixels[((layer * t.height + y) * t.width + x) * kind.bytes];
    std::array<float, 4> out{0, 0, 0, 1};
    for (std::size_t c = 0; c < kind.channels; ++c) {
        const std::size_t size = kind.bytes / kind.channels;
        if (size == 1) out[c] = float(p[c]) / 255;
        else if (size == 4) std::memcpy(&out[c], p + c * 4, 4);
        else {
            std::uint16_t v;
            std::memcpy(&v, p + c * 2, 2);
            out[c] = kind.values == render::PixelValues::Unorm ? float(v) / 65535 : render::fromHalf(v);
        }
    }
    return out;
}
ImageAsset plain(const ImageAsset& image) {
    auto out = importers::uncompress(image);
    if (auto* error = std::get_if<base::Error>(&out)) throw std::runtime_error(error->message);
    return std::get<ImageAsset>(std::move(out));
}

void near(const std::array<float, 4>& have, const std::array<float, 4>& want, float slack, const std::string& what) {
    for (int c = 0; c < 4; ++c)
        if (!(std::abs(have[c] - want[c]) <= slack)) {
            std::ostringstream out;
            out << what << ": channel " << c << " is " << have[c] << ", not " << want[c];
            throw std::runtime_error(out.str());
        }
}
const ImageAsset& good(const Loaded& loaded) {
    check(bool(loaded.value), loaded.error.path + ": " + loaded.error.message);
    return loaded.image();
}
// The picture that most fixtures hold: ramps in red and green, squares in blue, less alpha below the diagonal.
constexpr int W = 48, H = 32;
std::array<float, 4> ramps(int x, int y) {
    const auto byte = [](float v) { return std::round(v) / 255; };
    return {byte(float(x) * 255 / (W - 1)), byte(float(y) * 255 / (H - 1)), (x / 8 + y / 8) % 2 ? 1.f : 0.f, x >= y ? 1.f : byte(128)};
}
// The same with bright light. The file has colours multiplied with alpha, which the engine takes out again.
std::array<float, 4> light(int x, int y) {
    const float a = x >= y ? 1.f : .5f;
    return {float(x) / 8 / a, float(y) / 64 / a, (x / 8 + y / 8) % 2 ? 100 / a : 0.f, a};
}
template<class Want> void everywhere(const ImageAsset& image, Want&& want, float slack, const std::string& what, bool alpha = true) {
    check(image.texture.width == W && image.texture.height == H, what + " has another size");
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            auto expected = want(x, y);
            if (!alpha) expected[3] = 1;
            near(at(image, std::size_t(x), std::size_t(y)), expected, slack, what + " at " + std::to_string(x) + "," + std::to_string(y));
        }
}

template<class T> void put(std::string& to, T v) { to.append(reinterpret_cast<const char*>(&v), sizeof v); }
// A surface of Direct3D 10 whose texels count up.
std::string dds(std::uint32_t format, std::uint32_t w, std::uint32_t h, std::uint32_t depth, std::uint32_t layers, std::uint32_t levels, bool cube, std::size_t bytes) {
    std::string out = "DDS ";
    for (const std::uint32_t v : {124u, 0x20000u | 0x1007u, h, w, 0u, depth, levels}) put(out, v);
    out.append(44, '\0');
    for (const std::uint32_t v : {32u, 4u, 0x30315844u, 0u, 0u, 0u, 0u, 0u, 0x1000u, depth > 1 ? 0x200000u : 0u, 0u, 0u, 0u}) put(out, v);
    for (const std::uint32_t v : {format, depth > 1 ? 4u : 3u, cube ? 4u : 0u, layers, 0u}) put(out, v);
    for (std::size_t i = 0; i < bytes; ++i) out += char(i);
    return out;
}

void run(const fs::path& folder) {
    std::map<std::string, std::string> files;
    for (const auto& each : fs::directory_iterator(folder)) if (each.is_regular_file()) files[each.path().filename().string()] = slurp(each.path());
    const auto open = [&](const std::string& name, const Options& options = {}) { return load(files, name, options); };

    // Every tool wrote the same picture, so every format gives the same values.
    everywhere(good(open("ramps.webp")), ramps, 0, "lossless WebP");
    everywhere(good(open("ramps-lossy.webp")), ramps, .35f, "lossy WebP", false);  // Colour has half the resolution.
    everywhere(good(open("ramps-bgr.dds")), ramps, 0, "DDS without compression", false);
    everywhere(plain(good(open("ramps-bc3.dds"))), ramps, .12f, "DDS in BC3");
    for (const auto& [name, slack] : std::map<std::string, float>{{"zip32", 0.f}, {"piz", 0.f}, {"dwab", 1.2f}, {"b44a", 3.2f}}) {
        const auto image = good(open("ramps-" + name + ".exr"));
        check(image.texture.format == (name == "zip32" ? F::RGBA32F : F::RGBA16F) && !image.texture.srgb && image.alpha, name + " keeps its precision");
        everywhere(image, light, slack, "OpenEXR with " + name);
    }
    check(plain(good(open("testcard_bc2.dds"))).texture.width == 256, "a file of another tool");

    // Animations: one frame, a sheet and an array, from both formats.
    for (const std::string name : {"five.webp", "five.gif"}) {
        const auto first = open(name);
        check(good(first).texture.width == 20 && first.losses.size() == 1 && first.losses[0].what.find("5 frames") != std::string::npos, name + " says that there are more frames");
        bad(open(name, {{"strict", "1"}}), ErrorCode::Unsupported, "5 frames", name + " in strict mode");
        const auto sheet = good(open(name, {{"frames", "sheet"}}));
        check(sheet.frameSeconds == std::vector{.1f, .2f, .3f, .4f, .5f} && sheet.frameColumns == 2 && sheet.texture.width == 40 && sheet.texture.height == 36, name + " as a sheet");
        near(at(sheet, 20 + 5, 0), {0, 1, 0, 1}, .01f, name + ", second frame");
        near(at(sheet, 17, 24), {1, 0, 1, 1}, .01f, name + ", last frame");
        near(at(sheet, 30, 30), {0, 0, 0, 0}, 0, name + ", the place left over");
        const auto array = good(open(name, {{"frames", "array"}}));
        check(array.texture.dimension == render::TextureDimension::Tex2DArray && array.texture.layers == 5 && array.frameSeconds.size() == 5, name + " as an array");
        near(at(array, 9, 3, 2), {0, 0, 1, 1}, .01f, name + ", third layer");
    }
    check(good(open("ramps.webp", {{"frames", "sheet"}})).frameSeconds.empty(), "a still picture has no frames");

    // Drawings at any size, with pictures from beside them and from nowhere else.
    const auto emblem = good(open("emblem.svg")), large = good(open("emblem.svg", {{"size", "640"}}));
    check(emblem.texture.width == 64 && large.texture.width == 640 && large.texture.height == 320 && large.alpha, "a drawing has the size that was asked for");
    near(at(large, 320 + 160, 60), {0, 170.f / 255, 0, 1}, .01f, "the ring");
    near(at(large, 320 + 160, 160), {0, 0, 0, 0}, 0, "its middle");
    near(at(large, 160, 100), {.5f, 0, .5f, 1}, .01f, "the ramp");
    files["with.svg"] = "<svg xmlns='http://www.w3.org/2000/svg' width='48' height='32'><image href='ramps.png' width='48' height='32'/><text>x</text></svg>";
    const auto with = open("with.svg");
    near(at(good(with), 46, 30), {46.f / 47, 30.f / 31, 0, 1}, .05f, "a picture in a drawing");
    check(with.losses.size() == 1 && with.losses[0].where == "with.svg#text", "text that is left out is told");
    for (const std::string type : {"<!DOCTYPE svg PUBLIC \"-//W3C//DTD SVG 1.1//EN\" \"svg11.dtd\">", "<!DOCTYPE svg [ <!ENTITY red \"#f00\"> <!ENTITY b \"<g/>\"> ]>"}) {
        files["typed.svg"] = "<?xml version='1.0'?>\n<!-- <not> -->\n" + type + "\n<svg xmlns='http://www.w3.org/2000/svg' width='8' height='8'><style><![CDATA[.a{fill:#f00}]]></style><rect class='a' width='8' height='8'/></svg>";
        near(at(good(open("typed.svg")), 4, 4), {1, 0, 0, 1}, 0, type);
    }
    files["gone.svg"] = "<svg xmlns='http://www.w3.org/2000/svg' width='8' height='8'><image href='none.png' width='8' height='8'/></svg>";
    bad(open("gone.svg"), ErrorCode::MissingInput, "none.png", "a drawing whose picture is missing");
    files["out.svg"] = "<svg xmlns='http://www.w3.org/2000/svg' width='8' height='8'><image href='../../secret.png' width='8' height='8'/></svg>";
    bad(open("out.svg"), ErrorCode::OutsideRoot, "", "a drawing that reaches out of the project");

    // Photoshop: the same picture in two sizes of file and three depths.
    check(good(open("transparentbg-gimp.psd")).texture == good(open("transparentbg-gimp.psb")).texture, "PSD and PSB agree");
    check(good(open("cactus_top.psd")).alpha, "a transparent PSD");
    const auto deep = good(open("16bit5x5.psd")), full = good(open("32bit5x5.psb"));
    check(deep.texture.format == F::RGBA16F && full.texture.format == F::RGBA32F, "deep PSD files keep their precision");
    near(at(deep, 0, 0), at(full, 0, 0), .002f, "16 and 32 bits");
    const auto ink = open("solidcolorfill_cmyk.psd");
    near(at(good(ink), 0, 0), {55.f / 255, 165.f / 255, 217.f / 255, 1}, .3f, "CMYK");
    check(ink.losses.size() == 1, "colours without a profile are told");

    // Textures for a GPU as Khronos' tools write them.
    const auto blz = good(open("r8g8b8a8_srgb_mip_blze.ktx2"));
    check(blz.texture.format == F::BC7 && blz.texture.srgb && render::preparedLevels(blz.texture) == 6, "Basis Universal becomes BC7 with its levels");
    near(at(plain(blz), 3, 3), {1, 0, 0, 1}, .02f, "its colour");
    const auto array = good(open("r8g8b8a8_srgb_array_7_mip.ktx2")), volume = good(open("r8g8b8a8_srgb_3d_7.ktx2"));
    check(array.texture.dimension == render::TextureDimension::Tex2DArray && array.texture.layers == 7 && render::preparedLevels(array.texture) == 4, "an array with levels");
    check(volume.texture.dimension == render::TextureDimension::Tex3D && volume.texture.layers == 7 && volume.texture.pixels == array.texture.pixels, "a volume of the same slices");
    near(at(array, 0, 0, 3), {0, 128.f / 255, 0, 1}, .01f, "the green slice");
    near(at(good(open("r8g8b8a8_srgb_mip_astc.ktx2")), 9, 9), {1, 0, 0, 1}, .01f, "ASTC");
    near(at(good(open("r8g8b8_srgb_mip.ktx")), 9, 9), {1, 0, 0, 1}, 0, "KTX of the first version");
    check(good(open("conftestimage_SIGNED_RG11_EAC.ktx")).texture.format == F::RG16F, "EAC keeps more than 8 bits");
    bad(open("invalid_zstd_level0_padding.ktx2"), ErrorCode::Corrupt, "levels/0", "a damaged KTX2");

    // Shapes that tools seldom write.
    files["cube.dds"] = dds(28, 4, 4, 1, 1, 3, true, 6 * (16 + 4 + 1) * 4);
    const auto cube = good(open("cube.dds"));
    check(cube.texture.dimension == render::TextureDimension::Cube && cube.texture.layers == 6 && render::preparedLevels(cube.texture) == 2, "a cube with levels");
    check(cube.texture.pixels[64] == 84 && cube.texture.mipPixels[20] == std::uint8_t(84 + 64), "every face has levels of its own");
    files["volume.dds"] = dds(61, 4, 4, 4, 1, 2, false, 64 + 8);
    const auto stack = good(open("volume.dds", {{"usage", "data"}}));
    check(stack.texture.dimension == render::TextureDimension::Tex3D && stack.texture.layers == 4 && stack.texture.mipPixels.size() == 8, "a volume with levels");
    files["signed.dds"] = dds(84, 4, 4, 1, 1, 1, false, 0) + std::string("\x81\x7F\0\0\0\0\0\0\x7F\x81\0\0\0\0\0\0", 16);
    check(good(open("signed.dds", {{"usage", "data"}})).texture.format == F::BC5S, "signed values stay signed");
    near(at(plain(good(open("signed.dds", {{"usage", "normal"}}))), 1, 1), {0, 1, 0, 1}, .001f, "but a normal map has them from 0 to 1");
    files["counts.dds"] = dds(30, 2, 2, 1, 1, 1, false, 16);
    check(good(open("counts.dds", {{"usage", "data"}})).texture.filter == render::Filter::Nearest, "whole numbers are not blended");
    files["old.dds"] = dds(2000, 4, 4, 1, 1, 1, false, 64);
    bad(open("old.dds"), ErrorCode::Unsupported, "format 2000", "an unknown format");

    // Layers of OpenEXR, and options that a format does not have.
    bad(open("ramps-piz.exr", {{"layer", "depth"}}), ErrorCode::MissingInput, "no layer \"depth\"", "a layer that is not there");
    bad(open("ramps.png", {{"layer", "depth"}}), ErrorCode::InvalidValue, "no layers", "a layer of a PNG");
    bad(open("ramps.webp", {{"size", "64"}}), ErrorCode::InvalidValue, "size of its own", "a size for pixels");
    const auto turned = good(open("turned.jpg"));
    check(turned.texture.width == 16 && turned.texture.height == 32, "a photograph is turned upright");
    near(at(turned, 12, 4), {1, 0, 0, 1}, .02f, "its first corner is at the right");
    near(at(turned, 4, 4), {0, 0, 1, 1}, .02f, "its lower left corner is at the top");

    // Block compression. The levels come before it, so they are as good as those of the plain image.
    for (const auto& [as, slack] : std::map<std::string, float>{{"bc7", .06f}, {"bc3", .12f}}) {
        const auto packed = good(open("ramps.webp", {{"compress", as}}));
        check(render::nameOf(packed.texture.format) == as && packed.texture.srgb && render::preparedLevels(packed.texture) == 5, as + " has all levels");
        everywhere(plain(packed), ramps, slack, as);
    }
    const auto cut = plain(good(open("ramps.webp", {{"compress", "bc1"}})));
    check(at(cut, 40, 2)[3] == 1, "bc1 keeps what is there");
    const auto normal = good(open("ramps.png", {{"compress", "auto"}, {"usage", "normal"}}));
    check(normal.texture.format == F::BC5, "a normal map becomes bc5");
    for (int i = 0; i < W * H; ++i) {
        const auto have = at(plain(normal), std::size_t(i % W), std::size_t(i / W)), want = ramps(i % W, i / W);
        check(std::abs(have[0] - want[0]) < .02f && std::abs(have[1] - want[1]) < .02f, "bc5 keeps both channels");
        if (i > W) break;
    }
    const auto sky = good(open("ramps-zip32.exr", {{"compress", "bc6h"}}));
    everywhere(plain(sky), light, 4.f, "bc6h", false);
    check(!good(open("ramps-zip32.exr", {{"compress", "auto"}})).texture.mipPixels.size(), "HDR with alpha has no compressed format and stays as it is");
    check(render::preparedLevels(good(open("ramps-bc3.dds", {{"compress", "auto"}})).texture) == 5, "a compressed file without levels gets them");
    check(good(open("ramps-bc3.dds", {{"mipmaps", "0"}, {"compress", "auto"}})).texture == good(open("ramps-bc3.dds", {{"mipmaps", "0"}})).texture, "or stays as it is");
    bad(open("ramps.png", {{"compress", "bc5"}}), ErrorCode::InvalidValue, "not colours", "colours in bc5");
    bad(open("counts.dds", {{"compress", "bc7"}, {"usage", "data"}}), ErrorCode::Unsupported, "no compressed format", "whole numbers in bc7");

    // Cut short anywhere, a file is an error that says where, and never a picture.
    for (const auto& [name, bytes] : files) {
        if (name.ends_with(".svg") || name.ends_with(".md") || name.ends_with(".jpg") || name.starts_with("invalid") || name == "old.dds") continue;
        for (const double part : {.04, .3, .6, .9}) {
            const auto whole = bytes;
            files[name] = whole.substr(0, std::size_t(double(whole.size()) * part));
            const auto loaded = open(name);
            if (loaded.value) check(false, name + " cut to " + std::to_string(part) + " should not load");
            check(loaded.error.path.find(name) != std::string::npos && !loaded.error.message.empty(), name + " is not named in " + loaded.error.path);
            files[name] = whole;
        }
        // Damaged, it may give a picture, but not end the program.
        auto broken = bytes;
        for (std::size_t i = 24; i < broken.size(); i += 1 + broken.size() / 40) broken[i] = char(broken[i] ^ 0x5A);
        const auto whole = std::exchange(files[name], broken);
        (void)open(name);
        files[name] = whole;
    }
    files["photo.png"] = files["ramps.webp"];
    bad(open("photo.png"), ErrorCode::InvalidValue, "rename the file to .webp", "a WebP file that is called PNG");
}
}

int main(int argc, char** argv) try {
    if (argc >= 4 && std::string_view(argv[1]) == "show") {
        const fs::path file(argv[2]);
        std::map<std::string, std::string> files;
        for (const auto& each : fs::directory_iterator(file.parent_path())) if (each.is_regular_file() && each.file_size() < (64u << 20)) files[each.path().filename().string()] = slurp(each.path());
        Options options;
        for (int i = 4; i < argc; ++i) {
            const std::string arg = argv[i];
            options[arg.substr(0, arg.find('='))] = arg.substr(arg.find('=') + 1);
        }
        const auto start = std::chrono::steady_clock::now();
        const auto loaded = load(files, file.filename().string(), options);
        const auto took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (!loaded.value) {
            std::cout << loaded.error.path << ": " << loaded.error.message << '\n';
            return 1;
        }
        auto image = loaded.image();
        const auto& t = image.texture;
        std::cout << t.width << 'x' << t.height << 'x' << t.layers << ' ' << render::describe(t.format, t.dimension) << (t.srgb ? " srgb" : "") << " from " << image.sourceFormat
                  << " alpha " << image.alpha << " levels " << render::preparedLevels(t) << ' ' << int(took) << " ms\n";
        for (const auto& loss : loaded.losses) std::cout << "  lost " << loss.where << ": " << loss.what << '\n';
        if (render::traits(t.format).compressed()) image = plain(image);
        std::ofstream out(argv[3], std::ios::binary);
        out << "P7\nWIDTH " << t.width << "\nHEIGHT " << t.height * t.layers << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
        for (std::size_t y = 0; y < std::size_t(t.height) * t.layers; ++y)
            for (std::size_t x = 0; x < t.width; ++x) {
                auto c = at(image, x, y);
                const bool linear = render::traits(image.texture.format).values == render::PixelValues::Float;
                for (int k = 0; k < 4; ++k) {
                    float v = std::clamp(c[k], 0.f, 1.f);
                    if (linear && k < 3) v = v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f;
                    out.put(char(std::lround(v * 255)));
                }
            }
        return 0;
    }
    check(argc == 2, "usage: ModuleFormatTests <fixtures>");
    run(argv[1]);
    std::cout << "all formats of modules passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "failed: " << e.what() << '\n';
    return 1;
}
