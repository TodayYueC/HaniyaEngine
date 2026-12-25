#include <haniya/render/Names.hpp>
#include "Raw.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace haniya::content {
namespace {
Error invalid(std::string field, std::string text) {
    return {ErrorCode::InvalidValue, std::move(field), std::move(text)};
}

// Values given either as a plain array or as a TypedArray.
template<class T> std::vector<T> values(const Request& r, std::string_view name) {
    if (const auto* bytes = r.blob(name)) {
        std::vector<T> out(bytes->size() / sizeof(T));
        if (!out.empty()) std::memcpy(out.data(), bytes->data(), out.size() * sizeof(T));
        return out;
    }
    const auto source = r.array(name);
    std::vector<T> out(source.size());
    std::transform(source.begin(), source.end(), out.begin(), [](double v) { return T(v); });
    return out;
}

// One attribute of `count` vertices; T is made of floats. An absent attribute stays empty.
template<class T> Status attribute(const Request& r, const char* name, std::size_t count, std::vector<T>& out) {
    constexpr std::size_t width = sizeof(T) / sizeof(float);
    const auto flat = values<float>(r, name);
    if (flat.empty()) return {};
    if (flat.size() != count * width)
        return invalid(name, "expected " + std::to_string(width) + " numbers per vertex");
    out.resize(count);
    std::memcpy(static_cast<void*>(out.data()), flat.data(), flat.size() * sizeof(float));
    return {};
}

Result<Value> rawMesh(const Request& r) {
    render::MeshData m;
    const auto* packed = r.blob("positions");
    const auto numbers = packed ? packed->size() / sizeof(float) : r.array("positions").size();
    if (!numbers || numbers % 3 != 0) return invalid("positions", "expected x, y, z for every vertex");
    const auto count = numbers / 3;
    for (auto& error : {attribute(r, "positions", count, m.positions), attribute(r, "normals", count, m.normals),
                        attribute(r, "uvs", count, m.uvs), attribute(r, "uvs1", count, m.uvs1), attribute(r, "colors", count, m.colors),
                        attribute(r, "tangents", count, m.tangents)})
        if (error) return *error;
    m.topology = r.option("topology") == "lines" ? render::Topology::Lines : r.option("topology") == "points" ? render::Topology::Points : render::Topology::Triangles;
    const auto per = render::indicesPer(m.topology);
    const auto plain = r.array("indices");
    for (std::size_t i = 0; i < plain.size(); ++i)
        if (plain[i] < 0 || plain[i] >= double(count) || plain[i] != std::floor(plain[i]))
            return Error{ErrorCode::OutOfRange, "indices[" + std::to_string(i) + "]", "index out of range"};
    m.indices = values<std::uint32_t>(r, "indices");
    if (m.indices.empty() || m.indices.size() % per != 0)
        return invalid("indices", "expected " + std::to_string(per) + (per == 1 ? " index per point" : per == 2 ? " indices per line" : " indices per triangle"));
    for (std::size_t i = 0; i < m.indices.size(); ++i)
        if (m.indices[i] >= count)
            return Error{ErrorCode::OutOfRange, "indices[" + std::to_string(i) + "]", "index out of range"};
    const auto submeshes = r.array("submeshes");
    std::uint32_t maxSlot = 0;
    if (!submeshes.empty()) {
        if (submeshes.size() % 3 != 0) return invalid("submeshes", "expected triples of first, count, slot");
        // Slots get a placeholder material each; more slots than primitives can never be drawn.
        const double slotLimit = double(std::max<std::size_t>(8, m.indices.size() / per));
        for (std::size_t i = 0; i < submeshes.size(); i += 3) {
            const double f = submeshes[i], c = submeshes[i+1], s = submeshes[i+2];
            if (f < 0 || c <= 0 || s < 0 || s >= slotLimit ||
                f != std::floor(f) || c != std::floor(c) || s != std::floor(s))
                return invalid("submeshes", "invalid submesh triple");
            m.submeshes.push_back({std::uint32_t(f), std::uint32_t(c), std::uint32_t(s)});
            maxSlot = std::max(maxSlot, std::uint32_t(s));
        }
    }
    if (m.normals.empty()) {
        if (auto err = render::computeNormals(m)) return *err;
    }
    ModelAsset model;
    MeshAsset part;
    part.key = "mesh/body";
    part.name = "body";
    part.data = std::move(m);
    for (std::uint32_t s = 0; s <= maxSlot; ++s) {
        part.materials.push_back(s);
        model.materials.push_back({"material/slot" + std::to_string(s), "slot" + std::to_string(s), {}, {}});
    }
    model.meshes.push_back(std::move(part));
    model.nodes.push_back({"node/body", "body", -1, {}, {0}});
    if (auto err = addBendsTo(model, r)) return *err;
    if (auto err = normalize(model)) return *err;
    return Value{std::move(model)};
}

Result<Value> rawImage(const Request& r) {
    const double w = r.params.at("width"), h = r.params.at("height");
    const auto dimension = *render::named<render::TextureDimension>(r.option("dimension"));
    const double layers = dimension == render::TextureDimension::Cube ? 6 : r.params.at("layers");
    for (const double side : {w, h, layers})
        if (side < 1 || side > UINT32_MAX || side != std::floor(side)) return invalid("size", "width, height and layers must be positive integers");
    const auto usageText = r.option("usage");
    ImageAsset image;
    image.usage = usageText == "data" ? Usage::Data : usageText == "normal" ? Usage::Normal : Usage::Color;
    if (image.usage == Usage::Color && r.params.at("srgb") == 0) image.usage = Usage::Data;
    const auto format = *render::named<render::PixelFormat>(r.option("format"));
    const auto traits = render::traits(format);
    image.sourceFormat = r.option("format");
    image.sourceChannels = traits.channels;
    image.bitDepth = traits.compressed() ? 0 : traits.packed ? 10 : traits.bytes * 8u / traits.channels;
    auto& t = image.texture;
    t.width = std::uint32_t(w);
    t.height = std::uint32_t(h);
    t.format = format;
    t.dimension = dimension;
    t.layers = std::uint32_t(layers);
    t.filter = *render::named<render::Filter>(r.option("filter"));
    const auto wrap = [](std::string_view s) {
        return s == "clamp" ? render::Wrap::Clamp : s == "mirror" ? render::Wrap::Mirror : render::Wrap::Repeat;
    };
    t.wrap = wrap(r.option("wrap"));
    if (!r.option("wrapV").empty() && r.option("wrapV") != r.option("wrap")) t.wrapV = wrap(r.option("wrapV"));
    t.srgb = image.usage == Usage::Color && render::supportsSrgb(t);
    const double expected = double(render::imageBytes(format, t.width, t.height)) * layers;
    if (const auto* bytes = r.blob("pixels")) {
        t.pixels = *bytes;
    } else {
        const auto pixels = r.array("pixels");
        if (traits.bytes != traits.channels && !pixels.empty()) return invalid("pixels", "give " + image.sourceFormat + " pixels as a TypedArray");
        t.pixels.resize(pixels.size());
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            if (pixels[i] < 0 || pixels[i] > 255 || pixels[i] != std::floor(pixels[i]))
                return invalid("pixels[" + std::to_string(i) + "]", "expected integer in [0,255]");
            t.pixels[i] = std::uint8_t(pixels[i]);
        }
    }
    if (double(t.pixels.size()) != expected)
        return invalid("pixels", "expected " + std::to_string(std::uint64_t(expected)) + " bytes, got " + std::to_string(t.pixels.size()));
    if (t.format == render::PixelFormat::RGBA8)
        for (std::size_t i = 3; i < t.pixels.size() && !image.alpha; i += 4) image.alpha = t.pixels[i] < 255;
    return Value{std::move(image)};
}

Result<Value> rawSound(const Request& r) {
    SoundAsset sound;
    sound.sampleRate = std::uint32_t(r.params.at("rate"));
    sound.channels = std::uint32_t(r.params.at("channels"));
    sound.samples = values<float>(r, "samples");
    if (sound.samples.empty() || sound.samples.size() % sound.channels) return invalid("samples", "expected one number for each channel of every moment, in turn");
    sound.frames = sound.samples.size() / sound.channels;
    sound.seconds = double(sound.frames) / sound.sampleRate;
    sound.sourceFormat = "float32";
    if (auto err = validate(sound)) return *err;
    return Value{std::move(sound)};
}

Result<Value> rawData(const Request& r) {
    DataAsset data;
    if (const auto* bytes = r.blob("bytes")) data.bytes = *bytes;
    else if (!r.array("bytes").empty()) return invalid("bytes", "give a TypedArray, such as new Float32Array([1, 2])");
    data.type = r.option("type");
    return Value{std::move(data)};
}

Result<Value> rawProfile(const Request& r) {
    ContourSet out;
    out.rings.assign(r.rings.begin(), r.rings.end());
    out.closed = r.params.at("closed") != 0.0;
    if (auto err = validate(out)) return *err;
    return Value{std::move(out)};
}
}

void addRawOperators(Registry& registry) {
    addRigOperator(registry);
    auto add = [&](const char* name, Operator op) {
        if (auto error = registry.add(name, std::move(op))) throw std::logic_error(error->message);
    };
    {
        Operator op{1, {}, 0, rawMesh};
        op.outputKind = "model"; op.category = "raw";
        op.arrayDefaults = {{"positions",{}},{"indices",{}},{"normals",{}},{"uvs",{}},{"uvs1",{}},{"colors",{}},{"tangents",{}},{"submeshes",{}}};
        for (const auto& [name, unused] : op.arrayDefaults) {
            (void)unused;
            op.blobs[name] = name == "indices" || name == "submeshes" ? Element::Uint32 : Element::Float32;
        }
        op.blobs["bends"] = Element::Bytes;
        op.stringDefaults = {{"topology","triangles"}};
        op.paramMeta["topology"] = {"What the indices describe", {}, {}, false, false, {"triangles","lines","points"}};
        op.summary = "Build a model directly from vertex and index arrays, such as the result of geometry.*.";
        op.example = "api.gen.mesh{positions={0,0,0, 1,0,0, 0,1,0}, indices={0,1,2}}";
        add("mesh", std::move(op));
    }
    {
        Operator op{1, {{"width",1},{"height",1},{"layers",1},{"srgb",1}}, 0, rawImage};
        op.outputKind = "image"; op.category = "raw";
        op.stringDefaults = {{"usage","color"},{"format","rgba8"},{"filter","linear"},{"wrap","repeat"},{"wrapV",""},{"dimension","2d"}};
        op.paramMeta["usage"] = {"What the channels mean", {}, {}, false, false, {"color","data","normal"}};
        op.paramMeta["format"] = {"Channel layout of pixels", {}, {}, false, false, {}};
        for (const auto& [name, format] : render::names<render::PixelFormat>())
            if (format != render::PixelFormat::D32F) op.paramMeta["format"].choices.emplace_back(name);
        op.paramMeta["dimension"] = {"One picture, several of the same size, the six sides of a cube, or a volume", {}, {}, false, false, {}};
        for (const auto& [name, unused] : render::names<render::TextureDimension>()) op.paramMeta["dimension"].choices.emplace_back(name);
        op.paramMeta["layers"] = {"Pictures of a 2dArray, or the depth of a 3d image", 1, UINT32_MAX, true, false, {}};
        op.paramMeta["filter"].choices = {"linear","nearest","crisp"};
        op.paramMeta["wrap"].choices = {"repeat","clamp","mirror"};
        op.paramMeta["wrapV"] = {"Vertical addressing, when it differs from wrap", {}, {}, false, false, {"","repeat","clamp","mirror"}};
        op.paramMeta["srgb"] = {"False for linear data, like usage data", {}, {}, false, true, {}};
        op.arrayDefaults = {{"pixels",{}}};
        op.blobs["pixels"] = Element::Bytes;
        op.summary = "Build an image directly from pixels, such as a CanvasTexture or DataTexture.";
        op.example = "api.gen.image{width=1, height=1, pixels={255,255,255,255}}";
        add("image", std::move(op));
    }
    {
        Operator op{1, {{"rate",48000},{"channels",1}}, 0, rawSound};
        op.outputKind = "sound"; op.category = "raw";
        op.paramMeta["rate"] = {"Samples per second", 1, UINT32_MAX, true, false, {}};
        op.paramMeta["channels"] = {"2 for left and right, which take turns in samples", 1, UINT32_MAX, true, false, {}};
        op.arrayDefaults = {{"samples",{}}};
        op.blobs["samples"] = Element::Float32;
        op.summary = "Build a sound directly from samples between -1 and 1. Play it with ctx.playSound.";
        op.example = "api.gen.sound{rate=8000, samples={0, 0.5, 0, -0.5}}";
        add("sound", std::move(op));
    }
    {
        Operator op{1, {}, 0, rawData};
        op.outputKind = "data"; op.category = "raw";
        op.arrayDefaults = {{"bytes",{}}};
        op.blobs["bytes"] = Element::Bytes;
        op.stringDefaults = {{"type",""}};
        op.paramMeta["type"] = {"What the bytes are, for messages", {}, {}, false, false, {}};
        op.summary = "Keep the bytes of a TypedArray, such as a table that takes long to compute. ctx.readData gives them back.";
        op.example = "api.gen.data{bytes=table}";
        add("data", std::move(op));
    }
    {
        Operator op{1, {{"closed",1}}, 0, rawProfile, true};
        op.outputKind = "profile"; op.category = "profile"; op.paramMeta["closed"].boolean = true;
        op.summary = "Create a reusable 2D ContourSet from rings.";
        op.example = "api.gen.profile{rings={{-1,-1,1,-1,1,1,-1,1}}}";
        add("profile", std::move(op));
    }
}
}
