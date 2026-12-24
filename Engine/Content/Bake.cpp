#include <haniya/content/Bake.hpp>
#include <haniya/base/Digest.hpp>

namespace haniya::content {
std::vector<std::string> shaderFiles(std::string_view path, std::string_view text, std::string_view folder) {
    std::vector<std::string> out;
    constexpr std::string_view slang = ".slang", include = "include";
    if (path.ends_with(slang) && path.substr(0, path.rfind('/')) == folder) out.push_back(std::string(path.substr(0, path.size() - slang.size())) + ".shader.json");
    for (std::size_t line = 0; line < text.size();) {
        const auto end = std::min(text.find('\n', line), text.size());
        auto rest = text.substr(line, end - line);
        line = end + 1;
        const auto skip = [&] { rest.remove_prefix(std::min(rest.find_first_not_of(" \t"), rest.size())); };
        skip();
        if (!rest.starts_with('#')) continue;
        rest.remove_prefix(1);
        skip();
        if (!rest.starts_with(include)) continue;
        const auto open = rest.find('"'), close = open == rest.npos ? open : rest.find('"', open + 1);
        if (close == rest.npos) continue;
        const auto name = rest.substr(open + 1, close - open - 1);
        if (!name.starts_with("haniya/")) out.push_back(std::string(folder) + "/" + std::string(name));
    }
    return out;
}

Result<ImageAsset> blankImage(const BakeJob& job) {
    ImageAsset out;
    out.texture = job.picture;
    auto& t = out.texture;
    if (job.kind == BakeKind::Sky || job.kind == BakeKind::Irradiance || job.kind == BakeKind::Reflections) t.dimension = render::TextureDimension::Cube, t.layers = 6, t.srgb = false;
    if (job.kind == BakeKind::Grade) t.width = t.height * t.height, t.srgb = false;
    out.usage = t.srgb ? Usage::Color : Usage::Data;
    out.sourceFormat = "blank";
    out.sourceChannels = render::channels(t.format);
    out.bitDepth = 8;
    t.pixels.resize(t.bytes());
    return out;
}

Status addBakeContent(Registry& registry, Painter painter) {
    Operator op;
    op.version = std::uint32_t(base::Hasher{}.text(painter.version).value()) | 1u;
    op.category = "scene";  // Has functions of its own, none in gen.
    op.summary = "An image that a shader draws while the game is built.";
    op.maxInputs = SIZE_MAX;
    op.outputKind = "image";
    op.blobs["value"] = Element::Bytes;
    op.references = [folder = std::move(painter.folder)](std::string_view path, std::string_view text) { return shaderFiles(path, text, folder); };
    op.evaluate = [paint = std::move(painter.paint)](const Request& request) -> Result<Value> {
        const auto* bytes = request.blob("value");
        if (!bytes) return Error{ErrorCode::InvalidValue, {}, "is made by bake and defineSky"};
        auto job = decodeBakeJob(*bytes, std::string(request.key));
        if (auto* error = std::get_if<Error>(&job)) return *error;
        if (!paint) return Error{ErrorCode::Unsupported, {}, "shaders draw this image, and this program has no graphics; haniya build puts it into the game"};
        if (request.lifetime != Lifetime::Static) return Error{ErrorCode::InvalidValue, "lifetime", "baked images are static; in a running game ctx.renderTexture draws them"};
        auto made = paint(std::get<BakeJob>(job), request);
        if (auto* error = std::get_if<Error>(&made)) return *error;
        return Value{std::get<ImageAsset>(std::move(made))};
    };
    op.anyThread = false;  // It draws.
    return registry.add("bake.image", std::move(op));
}
}
