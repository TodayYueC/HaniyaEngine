#include "BakePainter.hpp"
#include "BakeMesh.hpp"
#include "TextureBaker.hpp"
#include "V2Pipeline.hpp"
#include "V2Shaders.hpp"
#include "RendererDigest.inc"
#include <haniya/render/Half.hpp>
#include <haniya/render/Mipmaps.hpp>
#include <haniya/renderer/Bake.hpp>
#include <haniya/renderer/Baked.hpp>
#include <haniya/renderer/Library.hpp>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <regex>
#include <sstream>

#define HANIYA_TRY(name, expression)                                                   \
    auto name##Result = (expression);                                                  \
    if (auto* name##Error = std::get_if<base::Error>(&name##Result)) return std::move(*name##Error); \
    auto name = std::get<0>(std::move(name##Result))

namespace haniya {
namespace {
using namespace content;
using render::PixelFormat;
using render::UniformValue;
using Pixels = std::vector<std::uint8_t>;

Error wrong(std::string path, std::string message) { return {ErrorCode::InvalidValue, std::move(path), std::move(message)}; }

// What a compile error does not say: which names a baked image has.
std::string hint(BakeKind kind) {
    switch (kind) {
    case BakeKind::Surface:
        return "\nA baked surface is the same at any time and from everywhere: Surface has position, normal, uv, uv1, albedo, emissive, material, metallic, roughness and occlusion, "
               "with maps including \"clearcoat\" also clearcoat, clearcoatRoughness and clearcoatNormal, with \"sheen\" sheen and sheenRoughness, with \"anisotropy\" anisotropy and anisotropyDirection, "
               "with \"iridescence\" iridescence and iridescenceThickness; SurfaceContext has material and frontFace";
    case BakeKind::Sky: return "\nA baked sky is the same at any time and from everywhere: EnvContext has sunDir and sunColor when sunDirection and sunColor are given, and ambient when that is given";
    case BakeKind::Grade: return "\nA baked grade makes a colour from a colour: source(uv) with the uv that effect(uv) was given is all it can look at";
    default: return "\nA baked image is drawn once, before there is a scene or a time";
    }
}

// Names without a meaning in a baked image are macros for the reason, and the compiler points at those. This finds who used one.
std::string misused(const std::string& message, const std::string& code, const std::string& written) {
    std::smatch reason;
    if (!std::regex_search(message, reason, std::regex("undefined identifier '(a_(?:baked_image|table_of_colours)_\\w+)'"))) return {};
    const std::regex defined("#define (\\w+)(?:\\([^)]*\\))? " + reason[1].str() + "\\b");
    auto why = reason[1].str();
    std::ranges::replace(why, '_', ' ');
    std::string names;
    for (std::sregex_iterator it(code.begin(), code.end(), defined), end; it != end; ++it) {
        const auto name = (*it)[1].str();
        std::istringstream lines(written);
        std::string line;
        for (int n = 1; std::getline(lines, line); ++n)
            if (std::regex_search(line.substr(0, line.find("//")), std::regex("\\b" + name + "\\b"))) return "line " + std::to_string(n) + ": " + name + ": " + why;
        names += (names.empty() ? "" : " or ") + name;
    }
    return "an included file uses " + names + ": " + why;
}

Pixels sameTexel(const Pixels& pixels, std::size_t bytes) {
    for (std::size_t i = bytes; i < pixels.size(); i += bytes)
        if (std::memcmp(pixels.data(), pixels.data() + i, bytes) != 0) return {};
    return Pixels(pixels.begin(), pixels.begin() + std::ptrdiff_t(bytes));
}
bool alike(const Pixels& a, const Pixels& b) {
    return std::equal(a.begin(), a.end(), b.begin(), [](int x, int y) { return std::abs(x - y) <= 2; });
}
float halfAt(const Pixels& pixels, std::size_t i) {
    std::uint16_t half = 0;
    std::memcpy(&half, pixels.data() + i * 2, 2);
    return render::fromHalf(half);
}
// Linear half floats as 8 bits, colours for sRGB. Returns the largest colour there was.
float narrow(Pixels& pixels, bool srgb) {
    float most = 0;
    std::vector<std::uint8_t> code(65536);
    for (std::uint32_t h = 0; h < code.size(); ++h) {
        const float v = std::clamp(render::fromHalf(std::uint16_t(h)), 0.f, 1.f);  // Not a number becomes 0 or 1.
        code[h] = std::uint8_t((v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f) * 255 + .5f);
    }
    Pixels out(pixels.size() / 2);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const float v = halfAt(pixels, i);
        if (i % 4 != 3) most = std::max(most, v);
        std::uint16_t half = 0;
        std::memcpy(&half, pixels.data() + i * 2, 2);
        out[i] = srgb && i % 4 != 3 ? code[half] : std::uint8_t(std::clamp(v, 0.f, 1.f) * 255 + .5f);
    }
    pixels = std::move(out);
    return most;
}

ImageAsset imageOf(render::TextureData texture, Usage usage) {
    ImageAsset out;
    const auto traits = render::traits(texture.format);
    out.usage = usage;
    out.sourceFormat = "baked";
    out.sourceChannels = traits.channels;
    out.bitDepth = traits.bytes * 8u / traits.channels;
    if (texture.format == PixelFormat::RGBA8)
        for (std::size_t i = 3; i < texture.pixels.size() && !out.alpha; i += 4) out.alpha = texture.pixels[i] != 255;
    out.texture = std::move(texture);
    return out;
}
}  // namespace

struct BakePainter::Impl {
    std::mutex mutex;
    std::string adapter;
    std::unique_ptr<gpu::Instance> instance;
    std::unique_ptr<gpu::Device> own;
    gpu::Device* device{};
    std::unique_ptr<gpu::ShaderCompiler> compiler;
    std::unique_ptr<renderer::Materials> materials;
    std::map<std::string, renderer::ShaderSource> compiled;

    Status open() {
        if (!device) {
            HANIYA_TRY(made, gpu::Instance::create({}));
            instance = std::move(made);
            gpu::DeviceOptions options;
            options.adapter = v2pipeline::adapterNamed(*instance, adapter);
            HANIYA_TRY(opened, instance->createDevice(options));
            own = std::move(opened);
            device = own.get();
        }
        if (compiler) return {};
        HANIYA_TRY(slang, gpu::ShaderCompiler::create());
        HANIYA_TRY(all, renderer::bakedMaterials());
        renderer::attachCompiler(*all, slang.get());
        compiler = std::move(slang);
        materials = std::move(all);
        return {};
    }

    Status compile(const renderer::ShaderSource& source, const std::string& written, const BakeJob& job, const std::string& file, const std::string& folder, const v2shaders::FileText& files) {
        // The files it includes may have changed too.
        const bool includes = source.code.find("#include") != std::string::npos;
        if (const auto known = compiled.find(source.name); !includes && known != compiled.end() && known->second == source) return {};
        compiled.erase(source.name);
        compiler->setFiles(v2shaders::includes(folder, files));
        auto error = materials->compile(source);
        compiler->setFiles({});
        if (!error) {
            compiled.emplace(source.name, source);
            return {};
        }
        if (auto found = misused(error->message, source.code, written); !found.empty()) error->message = std::move(found);
        if (!file.empty()) *error = v2shaders::placed(std::move(*error), file);
        error->message += hint(job.kind);
        return error;
    }

    struct Drawing {
        render::Resources resources;
        renderer::RenderPassDesc pass;
        render::TextureData shape;
        Drawing() : resources({std::uint64_t(8) << 30}) {}
        Status image(const std::string& name, const render::TextureData& data, bool plain = false) {
            auto tx = resources.begin();
            HANIYA_TRY(handle, tx.texture(data, name));
            if (auto error = tx.commit()) return error;
            pass.textures[name].texture = handle;
            if (plain) pass.textures[name].filter = render::Filter::Nearest;
            return {};
        }
    };
    Result<Pixels> draw(const Drawing& d) { return bakeTexture(*device, *materials, d.resources, d.shape, d.pass); }

    Result<ImageAsset> paint(const BakeJob& job, const Request& request, const std::string& folder);
    Result<ImageAsset> surface(const BakeJob& job, const Request& request, Drawing& d, const std::optional<MeshTexels>& mesh);
    Result<ImageAsset> cube(const BakeJob& job, Drawing& d);
    Result<ImageAsset> grade(const BakeJob& job, Drawing& d);
};

Result<ImageAsset> BakePainter::Impl::surface(const BakeJob& job, const Request& request, Drawing& d, const std::optional<MeshTexels>& mesh) {
    const bool film = job.map == SurfaceMap::Iridescence, colour = job.map == SurfaceMap::BaseColor || job.map == SurfaceMap::Emissive || job.map == SurfaceMap::Sheen;
    d.shape.srgb = false;
    d.shape.format = colour || film ? PixelFormat::RGBA16F : PixelFormat::RGBA8;
    d.pass.uniforms[renderer::bake::map] = UniformValue::fromUint(std::uint32_t(job.map));
    d.pass.uniforms[renderer::bake::turned] = UniformValue::fromBool(false);
    HANIYA_TRY(pixels, draw(d));
    if (film)
        for (std::size_t i = 1; i < pixels.size() / 2; i += 4)
            if (const float at = halfAt(pixels, i); at < -.001f || at > 1.001f) {
                const auto range = job.material.iridescenceThickness;
                return wrong("shader." + job.shader.name, "makes a film of " + std::to_string(int(std::lround(range.x + at * (range.y - range.x)))) + " nanometres; iridescenceThickness: [" + std::to_string(int(range.x)) + ", " +
                                                              std::to_string(int(range.y)) + "] of the material says from where to where the image reaches");
            }
    const auto finish = [&](Pixels& p) { return colour || film ? narrow(p, colour) : 0.f; };
    Pixels wide = job.map == SurfaceMap::Emissive ? pixels : Pixels{};
    const float most = finish(pixels);
    if (!mesh) {
        d.pass.uniforms[renderer::bake::turned] = UniformValue::fromBool(true);
        HANIYA_TRY(other, draw(d));
        finish(other);
        if (!alike(pixels, other))
            return wrong("shader." + job.shader.name, "looks different where the surface lies elsewhere or faces another way, so an image needs to know on what it is: give mesh, such as gen.plane({ width: 10, depth: 10 })");
    }
    auto texture = job.picture;
    texture.format = PixelFormat::RGBA8;
    texture.srgb = colour;
    // Light that is brighter than white keeps its strength.
    if (job.map == SurfaceMap::Emissive && most > 1) {
        pixels = std::move(wide);
        texture.format = PixelFormat::RGBA16F;
        texture.srgb = false;
        texture.mipmaps = texture.mipmaps.value_or(texture.filter != render::Filter::Nearest);
    } else if (most > 1.001f && request.losses)
        request.losses->push_back({job.map == SurfaceMap::Sheen ? "sheen" : "baseColor", "is brighter than white in places, which a texture cuts off"});
    const auto bytes = render::bytesPerTexel(texture.format);
    if (mesh) spread(*mesh, pixels, bytes);
    // What is the same everywhere needs a single texel.
    if (auto one = sameTexel(pixels, bytes); !one.empty()) pixels = std::move(one), texture.width = texture.height = 1;
    texture.pixels = std::move(pixels);
    return imageOf(std::move(texture), colour ? Usage::Color : job.map == SurfaceMap::Normal || job.map == SurfaceMap::ClearcoatNormal ? Usage::Normal : Usage::Data);
}

Result<ImageAsset> BakePainter::Impl::cube(const BakeJob& job, Drawing& d) {
    auto texture = job.picture;
    texture.dimension = render::TextureDimension::Cube, texture.layers = 6;
    texture.format = PixelFormat::RGBA16F, texture.srgb = false, texture.filter = render::Filter::Linear, texture.wrap = render::Wrap::Clamp;
    texture.mipmaps = job.kind != BakeKind::Irradiance;
    const auto size = texture.width;
    d.shape.format = texture.format, d.shape.srgb = false;
    const auto level = [&](std::uint32_t edge, float roughness) {
        d.shape.width = edge, d.shape.height = edge * 6;
        if (job.kind != BakeKind::Sky) d.pass.uniforms[renderer::bake::roughness] = UniformValue::fromFloat(roughness);
        return draw(d);
    };
    HANIYA_TRY(pixels, level(size, 0));
    texture.pixels = std::move(pixels);
    if (job.kind == BakeKind::Sky) {
        if (auto error = render::prepareMipmaps(texture)) return *error;
    } else if (job.kind == BakeKind::Reflections) {
        // Rougher by the level, and from the last that the renderer looks at on all the same.
        const auto last = std::min(5u, std::uint32_t(std::bit_width(size))) - 1;
        std::vector<Pixels> levels;
        for (std::uint32_t m = 1; (size >> m) > 0; ++m) {
            HANIYA_TRY(rough, level(size >> m, std::min(1.f, float(m) / float(std::max(last, 1u)))));
            levels.push_back(std::move(rough));
        }
        for (std::size_t face = 0; face < 6; ++face)
            for (const auto& each : levels) texture.mipPixels.insert(texture.mipPixels.end(), each.begin() + std::ptrdiff_t(each.size() / 6 * face), each.begin() + std::ptrdiff_t(each.size() / 6 * (face + 1)));
    }
    return imageOf(std::move(texture), Usage::Data);
}

Result<ImageAsset> BakePainter::Impl::grade(const BakeJob& job, Drawing& d) {
    const auto size = job.picture.height;
    d.shape.width = size * size;
    d.shape.format = PixelFormat::RGBA16F, d.shape.srgb = false;
    d.pass.uniforms[renderer::bake::somewhere] = UniformValue::fromVec2(.5f, .5f);
    HANIYA_TRY(pixels, draw(d));
    d.pass.uniforms[renderer::bake::somewhere] = UniformValue::fromVec2(.125f, .875f);
    HANIYA_TRY(other, draw(d));
    for (std::size_t i = 0; i < pixels.size() / 2; ++i) {
        if (i % 4 == 3 && halfAt(pixels, i) < 0)
            return wrong("shader." + job.shader.name, "looks at other places of the picture than its own, and a table of colours has none; leave it a pass");
        if (std::abs(halfAt(pixels, i) - halfAt(other, i)) > .004f)
            return wrong("shader." + job.shader.name, "makes another colour in another place of the picture, and a table of colours has none; leave it a pass");
    }
    auto texture = job.picture;
    texture.width = d.shape.width, texture.format = d.shape.format, texture.srgb = false, texture.mipmaps = false, texture.filter = render::Filter::Linear, texture.wrap = render::Wrap::Clamp;
    texture.pixels = std::move(pixels);
    return imageOf(std::move(texture), Usage::Data);
}

Result<ImageAsset> BakePainter::Impl::paint(const BakeJob& job, const Request& request, const std::string& folder) {
    std::scoped_lock guard(mutex);
    if (auto error = open()) return *error;
    const v2shaders::FileText files = [&](const std::string& path) -> Result<std::string> {
        if (!request.viewFileFn) return Error{ErrorCode::MissingInput, path, "no files"};
        HANIYA_TRY(text, (*request.viewFileFn)(path));
        return std::string(text);
    };
    auto source = job.shader;
    std::string file;
    if (!source.name.empty() && source.code.empty()) {
        file = folder + "/" + source.name + ".slang";
        HANIYA_TRY(read, v2shaders::projectShader(file, files));
        source = std::move(read);
    }

    Drawing d;
    d.shape = job.picture;
    d.shape.usage = render::TextureUsage::Sampled;
    d.pass.uniforms = job.uniforms;
    renderer::SurfaceStart start;
    bool* const given[] = {&start.baseColor, &start.normal, &start.metallicRoughness, &start.occlusion, &start.emissive};
    for (std::size_t i = 0; i < job.textures.size(); ++i) {
        const auto* image = std::get_if<ImageAsset>(request.inputs[i]);
        if (!image) return wrong("textures." + job.textures[i], "is " + std::string(valueKind(*request.inputs[i])) + " content, not an image");
        if (auto error = d.image(job.textures[i], image->texture)) return *error;
        for (std::size_t k = 0; k < std::size(given); ++k) *given[k] |= job.textures[i] == renderer::startTextures[k];
    }

    std::optional<MeshTexels> mesh;
    if (job.onMesh) {
        const auto* model = std::get_if<ModelAsset>(request.inputs.back());
        if (!model) return wrong("mesh", "is " + std::string(valueKind(*request.inputs.back())) + " content, not a model");
        HANIYA_TRY(texels, texelsOf(*model, job.picture.width, job.picture.height, job.secondUv, job.slot));
        if (texels.shared && !job.sharedUv)
            return wrong("mesh", "several triangles show the same part of the image, which can hold only one of them. Give every part of the mesh texture coordinates of its own, or allowSharedUv: true where they are meant to look the same");
        mesh = std::move(texels);
        for (const auto& [name, data] : {std::pair{renderer::bake::places, &mesh->places}, {renderer::bake::normals, &mesh->normals}, {renderer::bake::tangents, &mesh->tangents}, {renderer::bake::coordinates, &mesh->coordinates}})
            if (auto error = d.image(name, *data, true)) return *error;
        start.mesh = true;
    }

    const auto vector = [&](const char* name, const std::optional<base::Vec3>& v) { if (v) d.pass.uniforms[name] = UniformValue::fromVec3(v->x, v->y, v->z); };
    Result<renderer::ShaderSource> made = renderer::ShaderSource{};
    switch (job.kind) {
    case BakeKind::Texture: made = renderer::bakedTexture(source); break;
    case BakeKind::Grade: made = renderer::bakedGrade(source); break;
    case BakeKind::Irradiance: made = renderer::bakedIrradiance(); break;
    case BakeKind::Reflections: made = renderer::bakedReflections(); break;
    case BakeKind::Sky:
        made = renderer::bakedSky(source.name.empty() ? nullptr : &source, source.name.empty() && !job.textures.empty(), job.sunDirection.has_value(), job.ambient.has_value());
        if (!source.name.empty()) vector(renderer::bake::sunDirection, job.sunDirection), vector(renderer::bake::sunColor, job.sunDirection ? job.sunColor : std::nullopt), vector(renderer::bake::ambient, job.ambient);
        break;
    case BakeKind::Surface: {
        start.coat = job.fields & coatFields, start.sheen = job.fields & sheenFields, start.anisotropy = job.fields & anisotropyFields, start.iridescence = job.fields & iridescenceFields;
        made = renderer::bakedSurface(source, start);
        const auto& m = job.material;
        d.pass.uniforms[renderer::bake::start] = UniformValue::fromMat4({m.baseColor.r, m.baseColor.g, m.baseColor.b, m.baseColor.a, m.metallic, m.roughness, m.occlusionStrength, m.normalScale,
                                                                         m.emissive.x, m.emissive.y, m.emissive.z, 0, m.params[0], m.params[1], m.params[2], m.params[3]});
        d.pass.uniforms[renderer::bake::more] = UniformValue::fromMat4({m.clearcoat, m.clearcoatRoughness, 0, 0, m.sheenColor.x, m.sheenColor.y, m.sheenColor.z, m.sheenRoughness,
                                                                        m.anisotropy, std::cos(m.anisotropyRotation), std::sin(m.anisotropyRotation), 0,
                                                                        m.iridescence, m.iridescenceThickness.x, m.iridescenceThickness.y, 0});
        break;
    }
    }
    if (auto* error = std::get_if<Error>(&made)) return *error;
    const auto& pass = std::get<0>(made);
    if (auto error = compile(pass, source.code, job, file, folder, files)) return *error;
    d.pass.shader = d.pass.name = pass.name;

    switch (job.kind) {
    case BakeKind::Surface: return surface(job, request, d, mesh);
    case BakeKind::Grade: return grade(job, d);
    case BakeKind::Texture: {
        auto texture = job.picture;
        HANIYA_TRY(pixels, draw(d));
        texture.pixels = std::move(pixels);
        return imageOf(std::move(texture), job.usage);
    }
    default: return cube(job, d);
    }
}

BakePainter::BakePainter(gpu::Device* device, std::string adapter) : impl_(std::make_unique<Impl>()) {
    impl_->device = device;
    impl_->adapter = std::move(adapter);
}
BakePainter::~BakePainter() = default;

content::Painter BakePainter::painter(std::string folder) {
    return {std::string("1, renderer ") + rendererDigest,
            [impl = impl_.get(), folder](const BakeJob& job, const Request& request) { return impl->paint(job, request, folder); }, folder};
}
}  // namespace haniya
