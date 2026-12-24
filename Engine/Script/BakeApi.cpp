// What Lib/Bake.js needs: images that shaders draw while a game is built, as content nodes.
#include "Fields.hpp"
#include <haniya/content/Bake.hpp>
#include <ostream>

namespace haniya::script {
namespace {
using content::BakeJob;
using content::BakeKind;

template<class T, std::size_t N> std::optional<T> among(const std::pair<std::string_view, T> (&names)[N], std::string_view name) {
    for (const auto& [text, value] : names) if (text == name) return value;
    return {};
}
constexpr std::pair<std::string_view, BakeKind> kinds[]{{"texture", BakeKind::Texture}, {"surface", BakeKind::Surface}, {"sky", BakeKind::Sky},
                                                        {"irradiance", BakeKind::Irradiance}, {"reflections", BakeKind::Reflections}, {"grade", BakeKind::Grade}};
constexpr std::pair<std::string_view, content::SurfaceMap> maps[]{{"baseColor", content::SurfaceMap::BaseColor}, {"normal", content::SurfaceMap::Normal},
    {"occlusionRoughnessMetallic", content::SurfaceMap::OcclusionRoughnessMetallic}, {"emissive", content::SurfaceMap::Emissive},
    {"clearcoat", content::SurfaceMap::Clearcoat}, {"clearcoatNormal", content::SurfaceMap::ClearcoatNormal},
    {"sheen", content::SurfaceMap::Sheen}, {"anisotropy", content::SurfaceMap::Anisotropy}, {"iridescence", content::SurfaceMap::Iridescence}};
constexpr std::pair<std::string_view, content::Usage> usages[]{{"color", content::Usage::Color}, {"data", content::Usage::Data}, {"normal", content::Usage::Normal}};

Status readVector(JSContext* ctx, JSValueConst desc, const char* name, std::optional<base::Vec3>& out) {
    JSValue v = JS_GetPropertyStr(ctx, desc, name);
    float a[3]{};
    const bool given = !JS_IsUndefined(v) && !JS_IsNull(v), good = given && jsReadFloatArray(ctx, v, a, 3);
    JS_FreeValue(ctx, v);
    if (given && !good) return Error{ErrorCode::InvalidValue, name, "expected three numbers"};
    if (good) out = base::Vec3{a[0], a[1], a[2]};
    return {};
}

// The engine's own sky, as the parameters of its shader.
Status readSky(JSContext* ctx, JSValueConst desc, BakeJob& job) {
    render::SkySettings sky;
    if (auto e = jsOptName(ctx, desc, "mode", sky.mode, "mode")) return e;
    if (sky.mode == render::SkyMode::None) return Error{ErrorCode::InvalidValue, "mode", "none is no sky to bake"};
    std::optional<base::Vec3> zenith, horizon, ground;
    for (const auto& [name, to] : {std::pair{"zenith", &zenith}, {"horizon", &horizon}, {"ground", &ground}}) if (auto e = readVector(ctx, desc, name, *to)) return e;
    if (auto e = jsOptFloat(ctx, desc, "sunIntensity", sky.sunIntensity, "sunIntensity")) return e;
    const auto put = [&](const char* name, base::Vec3 v, float w) { job.uniforms[name] = render::UniformValue::fromVec4(v.x, v.y, v.z, w); };
    put("zenith", zenith.value_or(sky.zenith), sky.sunIntensity);
    put("horizon", horizon.value_or(sky.horizon), 1);
    put("ground", ground.value_or(sky.ground), sky.mode == render::SkyMode::Gradient ? 0.f : 1.f);
    put("sunDirection", job.sunDirection.value_or(base::Vec3{.4f, .65f, .64f}), 0);
    put("sunColor", job.sunColor.value_or(base::Vec3{1, .94f, .82f}), 0);
    return {};
}

Status readSurface(JSContext* ctx, JSValueConst desc, BakeJob& job) {
    std::string map;
    if (auto e = jsOptString(ctx, desc, "map", map, "map")) return e;
    job.map = among(maps, map).value();  // Lib/Bake.js names them.
    JSValue material = JS_GetPropertyStr(ctx, desc, "material");
    auto e = parseMaterialDesc(ctx, material, job.material, nullptr);
    JS_FreeValue(ctx, material);
    if (e) return e;
    std::uint32_t fields = 0;
    if (auto err = jsOptUint32(ctx, desc, "fields", fields, "maps")) return err;
    job.fields = std::uint8_t(fields);
    std::uint32_t uv = 0, slot = UINT32_MAX;
    if (auto err = jsOptUint32(ctx, desc, "uv", uv, "uv")) return err;
    if (uv > 1) return Error{ErrorCode::OutOfRange, "uv", "a mesh has texture coordinates 0 and 1"};
    job.secondUv = uv == 1;
    if (auto err = jsOptUint32(ctx, desc, "slot", slot, "slot")) return err;
    if (slot != UINT32_MAX) job.slot = slot;
    return jsOptBool(ctx, desc, "allowSharedUv", job.sharedUv, "allowSharedUv");
}

// bake(kind, description, [[name in the shader, key of the image]], key of a model)
JSValue jsBake(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering) return throwError(ctx, Error{ErrorCode::Locked, "bake", "images are baked at module load; in a step ctx.renderTexture draws them"});
    BakeJob job;
    content::Node node;
    const auto kindName = jsReadString(ctx, argv[0]);
    job.kind = among(kinds, kindName).value();
    const auto bad = [&](Error e) { return e.path = (kindName == "surface" ? "bake.material." : kindName == "sky" ? "defineSky." : "bake." + kindName + ".") + e.path, throwError(ctx, e); };
    JSValueConst desc = argv[1];
    if (auto e = jsOptString(ctx, desc, "shader", job.shader.name, "shader")) return bad(*e);
    if (job.shader.name.empty() && job.kind != BakeKind::Sky && job.kind != BakeKind::Irradiance && job.kind != BakeKind::Reflections)
        return bad({ErrorCode::MissingInput, "shader", "expected the name of a shader: a file in the shader folder, or what defineShader returned"});
    if (auto e = parseUniforms(ctx, desc, job.uniforms, "uniforms")) return bad(*e);
    auto& picture = job.picture;
    if (auto e = jsOptUint32(ctx, desc, "width", picture.width, "width")) return bad(*e);
    if (auto e = jsOptUint32(ctx, desc, "height", picture.height, "height")) return bad(*e);
    if (!picture.width || !picture.height) return bad({ErrorCode::OutOfRange, "width", "expected width and height of at least 1"});
    if (job.kind == BakeKind::Grade && picture.height < 2) return bad({ErrorCode::OutOfRange, "size", "a table needs at least 2 steps of every colour"});
    if (job.kind == BakeKind::Texture) {
        std::string usage = "color";
        if (auto e = jsOptString(ctx, desc, "usage", usage, "usage")) return bad(*e);
        const auto known = among(usages, usage);
        if (!known) return bad({ErrorCode::InvalidValue, "usage", "expected color, data or normal"});
        job.usage = *known;
        if (auto e = jsOptName(ctx, desc, "format", picture.format, "format")) return bad(*e);
        const auto traits = render::traits(picture.format);
        if (traits.integer() || traits.packed || traits.values == render::PixelValues::Depth) return bad({ErrorCode::Unsupported, "format", "expected a format of plain numbers, such as rgba8, r8, rgba16f or r32f"});
        picture.srgb = job.usage == content::Usage::Color && picture.format == render::PixelFormat::RGBA8;
    }
    if (auto e = jsOptName(ctx, desc, "filter", picture.filter, "filter")) return bad(*e);
    std::optional<render::Wrap> wrap;
    if (auto e = jsOptWrap(ctx, desc, wrap, picture.wrapV, "wrap")) return bad(*e);
    picture.wrap = wrap.value_or(picture.wrap);
    if (auto e = jsOptional<bool>(ctx, desc, "mipmaps", picture.mipmaps, "mipmaps", jsOptBool)) return bad(*e);

    if (auto e = eachElement(ctx, argv[2], [&](std::uint32_t, JSValueConst item) -> Status {
            JSValue name = JS_GetPropertyUint32(ctx, item, 0), key = JS_GetPropertyUint32(ctx, item, 1);
            job.textures.push_back(jsReadString(ctx, name));
            node.inputs.push_back(jsReadString(ctx, key));
            JS_FreeValue(ctx, name);
            JS_FreeValue(ctx, key);
            return {};
        }))
        return bad(*e);
    if (argc > 3 && !JS_IsUndefined(argv[3])) node.inputs.push_back(jsReadString(ctx, argv[3])), job.onMesh = true;
    if (job.kind == BakeKind::Surface)
        if (auto e = readSurface(ctx, desc, job)) return bad(*e);
    if (job.kind == BakeKind::Sky) {
        for (const auto& [name, to] : {std::pair{"sunDirection", &job.sunDirection}, {"sunColor", &job.sunColor}, {"ambient", &job.ambient}}) if (auto e = readVector(ctx, desc, name, *to)) return bad(*e);
        if (job.sunDirection) {
            const auto size = base::length(*job.sunDirection);
            if (!(size > 0)) return bad({ErrorCode::InvalidValue, "sunDirection", "expected the direction towards the sun"});
            job.sunDirection = *job.sunDirection * (1 / size);
            if (!job.shader.name.empty() && !job.sunColor) job.sunColor = base::Vec3{1, 1, 1};
        }
        if (job.shader.name.empty() && job.textures.empty())
            if (auto e = readSky(ctx, desc, job)) return bad(*e);
    }
    node.op = "bake.image";
    node.blobs["value"] = content::encode(job);
    return declareNode(ctx, *inst, std::move(node));
}
}  // namespace

void attachBakeNatives(JSContext* ctx, JSValue native) { JS_SetPropertyStr(ctx, native, "bake", JS_NewCFunction(ctx, jsBake, "bake", 4)); }

// Which code a name stands for is known once all modules have run.
Status findBakedShaders(Instance& inst) {
    const auto& folder = inst.host->services.shaderFolder;
    for (std::size_t i = inst.packedNodes; i < inst.contentNodes.size(); ++i) {
        auto& node = inst.contentNodes[i];
        if (node.op != "bake.image") continue;
        auto read = content::decodeBakeJob(node.blobs.at("value"), node.key);
        if (auto* e = std::get_if<Error>(&read)) return *e;
        auto& job = std::get<BakeJob>(read);
        if (job.shader.name.empty()) continue;
        const auto defined = std::ranges::find_if(inst.shaders, [&](const DefinedShader& s) { return s.source.name == job.shader.name; });
        if (defined == inst.shaders.end()) {
            node.declaredFiles = {folder + "/" + job.shader.name + ".slang"};
            continue;
        }
        job.shader = defined->source;
        node.declaredFiles = content::shaderFiles({}, job.shader.code, folder);
        node.blobs["value"] = content::encode(job);
    }
    return {};
}

void emitBakeDts(std::ostream& out) {
    out << R"(  /** Images by the names that the shader declares, as content: asset.texture, gen.image or another baked one. */
  export type BakedInputs = { uniforms?: Record<string, UniformValueInput>; textures?: Record<string, ContentNode>; };
  export interface BakedTextureDesc extends BakedInputs {
    /** With mode "pass": a file in Shaders by its name, or what defineShader returned. */
    shader: string; width: number; height: number;
    /** "color" is sRGB, "data" and "normal" keep the numbers. */
    usage?: "color" | "data" | "normal"; format?: "rgba8" | "r8" | "rg8" | "rgba16f" | "rg16f" | "r16f" | "rgba32f" | "r32f";
    filter?: FilterMode; wrap?: WrapInput; mipmaps?: boolean; compress?: TextureCompression;
  }
  export type BakedMap = "baseColor" | "normal" | "orm" | "emissive" | "clearcoat" | "clearcoatNormal" | "sheen" | "anisotropy" | "iridescence";
  export interface BakedMaterialDesc extends Omit<StaticMaterialDesc, "shader" | "uniforms" | "textures" | "params">, BakedInputs {
    /** With the hook "surface" alone. The other fields are what the surface is before it runs. */
    shader: string; width: number; height: number;
    /** What wears the material, for hooks that look at position or normal: its texture coordinates are the image, and it stands unturned at 0, 0, 0. */
    mesh?: ContentNode;
    /** Which texture coordinates; 1 are often made so that every triangle has a place of its own. */
    uv?: 0 | 1;
    /** Only the parts of the mesh with this material slot. */
    slot?: number;
    /** Several triangles may show the same part of the image, and the last one decides. */
    allowSharedUv?: boolean;
    /** By default the first four; the others give the hook their fields, such as s.clearcoat or s.sheen. What is the same everywhere takes one texel.
        orm: occlusion, roughness and metallic. iridescence reaches from the first to the second thickness of iridescenceThickness. */
    maps?: readonly BakedMap[];
    filter?: FilterMode; wrap?: WrapInput; mipmaps?: boolean; compress?: TextureCompression;
  }
  /**
   * Shaders whose results do not change while the game runs, drawn once by the build. What comes back is content like every other image: for
   * defineMaterial, defineScene, gen.paint, ctx.texture and glTF export. Using the time, the camera or the scene in them is an error at that line.
   */
  export const bake: {
    texture(desc: BakedTextureDesc): ContentNode;
    /** The images of a "surface" hook with the rest of the material, for defineMaterial and defineScene. */
    material(desc: BakedMaterialDesc): StaticMaterialDesc;
    /** What an "afterPost" pass makes of every colour, where it looks at nothing else: ctx.setAtmosphere({ lut: { baked: ctx.texture("dusk") } }). */
    grade(desc: BakedInputs & { shader: string; /** Steps of every colour, 32 by default. */ size?: number; }): ContentNode;
  };
  export interface BakedSkyDesc extends BakedInputs {
    /** With the hook "sky". It sees sunDir and sunColor when sunDirection is given here, and ambient when that is. */
    shader?: string;
    /** Instead of a shader: a picture of everything around, twice as wide as high, such as a .hdr file. Its middle is at -Z. */
    panorama?: ContentNode;
    /** Instead of both, the engine's sky as in SkyDesc. */
    mode?: "gradient" | "rayleighMie"; zenith?: [number, number, number]; horizon?: [number, number, number]; ground?: [number, number, number]; sunIntensity?: number;
    /** Towards the sun. */
    sunDirection?: [number, number, number]; sunColor?: [number, number, number]; ambient?: [number, number, number];
    /** Texels along an edge of the cubes: 512, 32 and 128 by default. */
    size?: number; irradianceSize?: number; reflectionsSize?: number;
    /** "auto" takes bc6h for the sky and its reflections, an eighth of the memory. */
    compress?: TextureCompression;
    /** As for defineAsset; ctx.assets.load takes what defineSky returned. */
    onDemand?: boolean;
  }
  export interface BakedSky { readonly key: string; }
  /** A sky that does not change, with the light it gives, drawn once by the build: ctx.setAtmosphere({ sky: { baked: dusk } }).
      Its parts are the content key/sky, key/irradiance and key/reflections. */
  export function defineSky(key: string, desc: BakedSkyDesc): BakedSky;
)";
}
}  // namespace haniya::script
