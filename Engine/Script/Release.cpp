// Giving render resources back from scripts. A release takes effect with the step's commit and
// frees memory once no entity, material or pass uses the resource any more.
#include "Internal.hpp"
#include <haniya/render/Components.hpp>

namespace haniya::script {
namespace {

template<class Tag>
const std::string* owningAsset(const Instance& inst, render::Handle<Tag> handle) {
    for (const auto& [key, asset] : inst.uploadedAssets) {
        const auto owns = [&](const auto& list) { return std::find(list.begin(), list.end(), handle) != list.end(); };
        if constexpr (std::is_same_v<Tag, render::MeshTag>) { if (owns(asset.meshes)) return &key; }
        else if constexpr (std::is_same_v<Tag, render::TextureTag>) { if (owns(asset.textures)) return &key; }
        else if constexpr (std::is_same_v<Tag, render::MaterialTag>) { if (owns(asset.materials)) return &key; }
    }
    return nullptr;
}

template<class Tag>
JSValue jsRelease(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv, int) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "release");
    if (!tx) return JS_EXCEPTION;
    if (argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, "release", "expected a resource handle"});
    auto unpacked = unpackHandle<Tag>(ctx, argv[0], "release.handle");
    if (auto* err = std::get_if<Error>(&unpacked)) return throwError(ctx, *err);
    const auto handle = std::get<render::Handle<Tag>>(unpacked);
    if (const auto* key = owningAsset(*inst, handle))
        return throwError(ctx, Error{ErrorCode::Conflict, *key,
                                     "belongs to defineAsset(\"" + *key + "\") and is freed when the script stops defining it"});
    if (auto err = tx->release(handle)) return throwError(ctx, *err);
    return JS_UNDEFINED;
}

JSValue jsResourceStats(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto* resources = inst && inst->host ? inst->host->services.resources : nullptr;
    if (!resources) return throwError(ctx, Error{ErrorCode::Unsupported, "resourceStats", "render resources not enabled"});
    const auto stats = resources->stats();
    JSValue out = JS_NewObject(ctx);
    const auto put = [&](const char* name, std::size_t value) { JS_SetPropertyStr(ctx, out, name, JS_NewFloat64(ctx, double(value))); };
    put("meshes", stats.meshes);
    put("textures", stats.textures);
    put("materials", stats.materials);
    put("buffers", stats.buffers);
    put("releasing", stats.releasing);
    put("bytes", stats.bytes);
    put("limitBytes", resources->limits().bytes);
    return out;
}

}  // namespace

void Host::Impl::sweepResources() {
    auto* resources = services.resources;
    if (!resources || !resources->releasing()) return;
    resources->sweep([&](render::Resources::Marker& marker) {
        auto& world = simulation->world();
        if (world.hasComponentName("core.MeshInstance"))
            (void)world.each<const render::MeshInstance>([&](EntityHandle, const render::MeshInstance& instance) {
                marker.use(instance.mesh);
                for (std::size_t i = 0; i < instance.materials.size(); ++i) marker.use(instance.materials[i]);
            });
        if (atmosphere) marker.use(atmosphere->lut.texture);
        const auto usePass = [&](const RenderPassDesc& pass) {
            marker.use(pass.outputTexture);
            marker.use(pass.draw.indirectBuffer);
            for (const auto& [name, texture] : pass.textures) marker.use(texture.texture);
            for (const auto& [name, texture] : pass.storageTextures) marker.use(texture.texture);
            for (const auto& [name, buffer] : pass.buffers) marker.use(buffer.buffer);
        };
        for (const auto& pass : pipeline.passes) usePass(pass);
        for (const auto& job : textureJobs) usePass(job.pass);
    });
}

void attachReleaseMethods(JSContext* ctx, JSValue obj) {
    const auto put = [&](const char* name, JSCFunctionMagic* fn) {
        JS_SetPropertyStr(ctx, obj, name, JS_NewCFunctionMagic(ctx, fn, name, 1, JS_CFUNC_generic_magic, 0));
    };
    put("releaseMesh", jsRelease<render::MeshTag>);
    put("releaseTexture", jsRelease<render::TextureTag>);
    put("releaseMaterial", jsRelease<render::MaterialTag>);
    put("releaseBuffer", jsRelease<render::BufferTag>);
    JS_SetPropertyStr(ctx, obj, "resourceStats", JS_NewCFunction(ctx, jsResourceStats, "resourceStats", 0));
}

}  // namespace haniya::script
