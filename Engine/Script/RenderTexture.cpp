// ctx.renderTexture: a shader drawn once into a texture that then holds ordinary pixels.
#include "Internal.hpp"

namespace haniya::script {

JSValue jsRenderTexture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto* tx = requireResourceTx(ctx, inst, "renderTexture");
    if (!tx) return JS_EXCEPTION;
    if (!inst->host->services.renderTextures)
        return throwError(ctx, Error{ErrorCode::Unsupported, "renderTexture",
                                     "needs the shader compiler of the development tools; packed players get prebuilt shaders with M3-D. "
                                     "CanvasTexture, DataTexture and packed images work in both"});
    if (argc < 1) return throwError(ctx, Error{ErrorCode::InvalidValue, "renderTexture", "expected { width, height, shader }"});
    TextureJob job;
    std::string name;
    if (auto e = parseTextureDesc(ctx, argv[0], job.data, name)) return throwError(ctx, *e);
    if (job.data.dimension != render::TextureDimension::Tex2D || job.data.layers != 1 || !job.data.pixels.empty() ||
        job.data.format == render::PixelFormat::D32F)
        return throwError(ctx, Error{ErrorCode::InvalidValue, "renderTexture", "expected a 2D colour texture without pixels or layers"});
    if (auto e = jsOptString(ctx, argv[0], "shader", job.pass.shader, "renderTexture.shader")) return throwError(ctx, *e);
    if (job.pass.shader.empty())
        return throwError(ctx, Error{ErrorCode::InvalidValue, "renderTexture.shader", "expected the name of a shader compiled with mode \"pass\""});
    if (auto e = parsePassBindings(ctx, argv[0], job.pass, "renderTexture")) return throwError(ctx, *e);
    for (const auto& [key, texture] : job.pass.textures)
        if (!texture.target.empty())
            return throwError(ctx, Error{ErrorCode::InvalidValue, "renderTexture.textures." + key,
                                         "expected a TextureHandle; '" + texture.target + "' only exists while a frame is drawn"});
    job.pass.name = name.empty() ? "renderTexture" : name;
    job.location = callerLocation(ctx);

    // Until the pixels arrive the texture is an empty target of the right size.
    auto shell = job.data;
    shell.srgb = false;
    shell.usage = render::TextureUsage::RenderTarget | render::TextureUsage::Sampled;
    job.data.usage = render::TextureUsage::Sampled;
    JSValue into = JS_GetPropertyStr(ctx, argv[0], "into");
    if (JS_IsUndefined(into)) {
        auto made = tx->texture(std::move(shell), std::move(name));
        if (auto* e = std::get_if<Error>(&made)) return throwError(ctx, *e);
        job.texture = std::get<render::TextureHandle>(made);
    } else {
        auto handle = unpackHandle<render::TextureTag>(ctx, into, "renderTexture.into");
        JS_FreeValue(ctx, into);
        if (auto* e = std::get_if<Error>(&handle)) return throwError(ctx, *e);
        job.texture = std::get<render::TextureHandle>(handle);
        if (!inst->host->services.resources->usable(job.texture))
            return throwError(ctx, Error{ErrorCode::StaleHandle, "renderTexture.into", "the texture was released"});
    }
    inst->host->stepTextureJobs.push_back(std::move(job));
    return packHandle(ctx, inst->host->stepTextureJobs.back().texture);
}

}  // namespace haniya::script
