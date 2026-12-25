#pragma once
// Header-only C++20 thin wrapper over haniya/ext_abi.h. Zero engine library link dependencies.
#include <haniya/ext_abi.h>
#include <algorithm>
#include <concepts>
#include <cstring>
#include <initializer_list>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

// Emitted even though nothing here calls it: the engine looks it up by name.
#if defined(__GNUC__) || defined(__clang__)
extern "C" __attribute__((used)) HANIYA_EXT_EXPORT inline uint32_t haniya_extension_abi() { return HANIYA_EXT_ABI_VERSION; }
#else
extern "C" HANIYA_EXT_EXPORT inline uint32_t haniya_extension_abi() { return HANIYA_EXT_ABI_VERSION; }
#endif

namespace haniya::ext {

inline int32_t fail(HaniyaExtError* err, HaniyaExtStatus code, std::string_view msg) noexcept {
    if (err) {
        err->code = static_cast<int32_t>(code);
        if (err->message && err->capacity > 0) {
            const std::size_t n = std::min(msg.size(), static_cast<std::size_t>(err->capacity - 1));
            std::memcpy(err->message, msg.data(), n);
            err->message[n] = '\0';
        }
    }
    return static_cast<int32_t>(code);
}

inline double paramOf(const HaniyaOpRequest* req, std::string_view name, double fallback = 0.0) noexcept {
    if (!req || !req->params) return fallback;
    for (uint32_t i = 0; i < req->param_count; ++i) {
        if (req->params[i].name && name == req->params[i].name) return req->params[i].default_value;
    }
    return fallback;
}

inline std::string_view optionOf(const HaniyaOpRequest* req, std::string_view name) noexcept {
    for (uint32_t i = 0; req && i < req->option_count; ++i)
        if (name == req->option_names[i]) return req->option_values[i];
    return {};
}

// Descriptions with their size and defaults filled in.
inline HaniyaMaterialDesc material(const char* name = nullptr) noexcept {
    HaniyaMaterialDesc d{};
    d.struct_size = sizeof(d);
    d.name = name;
    for (float& c : d.base_color) c = 1;
    d.roughness = 1;
    d.cutoff = 0.5f;
    d.base_color_image = d.normal_image = d.metallic_roughness_image = d.occlusion_image = d.emissive_image = -1;
    return d;
}
inline HaniyaMeshDesc mesh(std::span<const float> positions, std::span<const uint32_t> indices) noexcept {
    HaniyaMeshDesc d{};
    d.struct_size = sizeof(d);
    d.positions = positions.data();
    d.vertex_count = static_cast<uint32_t>(positions.size() / 3);
    d.indices = indices.data();
    d.index_count = static_cast<uint32_t>(indices.size());
    d.material = d.node = -1;
    return d;
}
inline HaniyaImageDesc image(uint32_t width, uint32_t height, const void* pixels,
                             HaniyaPixelFormat format = HANIYA_PIXEL_RGBA8, HaniyaImageUsage usage = HANIYA_IMAGE_COLOR) noexcept {
    HaniyaImageDesc d{};
    d.struct_size = sizeof(d);
    d.width = width, d.height = height;
    d.format = static_cast<uint32_t>(format), d.usage = static_cast<uint32_t>(usage);
    d.pixels = pixels;
    return d;
}
// At the origin of its parent.
inline HaniyaNodeDesc node(const char* name = nullptr, int32_t parent = -1) noexcept {
    HaniyaNodeDesc d{};
    d.struct_size = sizeof(d);
    d.name = name;
    d.parent = parent;
    d.matrix[0] = d.matrix[5] = d.matrix[10] = d.matrix[15] = 1;
    return d;
}

// What an operator was given.
inline std::span<const HaniyaContentView> inputsOf(const HaniyaOpRequest* req) noexcept { return {req->inputs, req->input_count}; }
inline std::span<const HaniyaMeshDesc> meshesOf(const HaniyaContentView& v) noexcept { return {v.meshes, v.mesh_count}; }
inline std::span<const HaniyaMaterialDesc> materialsOf(const HaniyaContentView& v) noexcept { return {v.materials, v.material_count}; }
inline std::span<const HaniyaNodeDesc> nodesOf(const HaniyaContentView& v) noexcept { return {v.nodes, v.node_count}; }
inline std::span<const HaniyaImageDesc> imagesOf(const HaniyaContentView& v) noexcept { return {v.images, v.image_count}; }
// Red, green, blue and alpha of every texel, whatever the format; colours as they are stored.
inline std::vector<float> texelsOf(const HaniyaContentView& v, uint32_t index = 0) {
    if (index >= v.image_count) return {};
    const auto& image = v.images[index];
    std::vector<float> out(std::size_t(image.width) * image.height * image.layers * 4);
    v.texels(v.ctx, index, out.data());
    return out;
}

template<class T>
constexpr HaniyaDType dtypeOf() noexcept {
    if constexpr (std::is_same_v<T, float>) return HANIYA_DTYPE_F32;
    else if constexpr (std::is_same_v<T, double>) return HANIYA_DTYPE_F64;
    else if constexpr (std::is_same_v<T, int32_t>) return HANIYA_DTYPE_I32;
    else if constexpr (std::is_same_v<T, uint32_t>) return HANIYA_DTYPE_U32;
    else if constexpr (std::is_same_v<T, uint8_t>) return HANIYA_DTYPE_U8;
    else if constexpr (std::is_same_v<T, uint64_t>) return HANIYA_DTYPE_U64;
    else { static_assert(!sizeof(T), "unsupported HaniyaDType"); }
}

template<class T>
inline bool asMutSpan(const HaniyaValue& v, std::span<T>& out) noexcept {
    if (v.kind != HANIYA_ARG_MUT_BUFFER || v.as.mut_buf.dtype != static_cast<uint32_t>(dtypeOf<T>())) return false;
    out = std::span<T>(static_cast<T*>(v.as.mut_buf.data), v.as.mut_buf.count);
    return true;
}

template<class T>
inline bool asSpan(const HaniyaValue& v, std::span<const T>& out) noexcept {
    if (v.kind == HANIYA_ARG_BUFFER && v.as.buf.dtype == static_cast<uint32_t>(dtypeOf<T>())) {
        out = std::span<const T>(static_cast<const T*>(v.as.buf.data), v.as.buf.count);
        return true;
    }
    if (v.kind == HANIYA_ARG_MUT_BUFFER && v.as.mut_buf.dtype == static_cast<uint32_t>(dtypeOf<T>())) {
        out = std::span<const T>(static_cast<const T*>(v.as.mut_buf.data), v.as.mut_buf.count);
        return true;
    }
    return false;
}

inline HaniyaValue makeF64(double v) noexcept {
    HaniyaValue out{};
    out.kind = HANIYA_ARG_F64;
    out.as.f64 = v;
    return out;
}

inline HaniyaValue makeBool(bool v) noexcept {
    HaniyaValue out{};
    out.kind = HANIYA_ARG_BOOL;
    out.as.b = v ? 1u : 0u;
    return out;
}

inline HaniyaValue makeU64(uint64_t v) noexcept {
    HaniyaValue out{};
    out.kind = HANIYA_ARG_U64;
    out.as.u64 = v;
    return out;
}

inline HaniyaValue makeString(std::string_view v) noexcept {
    HaniyaValue out{};
    out.kind = HANIYA_ARG_STRING;
    out.as.str = {v.data(), v.size()};
    return out;
}

// For out: a TypedArray in TS. `data` must stay valid until the function is called again.
template<class T>
inline HaniyaValue makeBuffer(std::span<const T> data) noexcept {
    HaniyaValue out{};
    out.kind = HANIYA_ARG_BUFFER;
    out.as.buf = {data.data(), data.size(), static_cast<uint32_t>(dtypeOf<T>()), 0};
    return out;
}

// emit(ctx, "game.Hit", {{"points", makeF64(5)}, {"who", makeU64(entity)}}, err)
inline int32_t emit(const HaniyaSystemCtx* ctx, const char* event, std::initializer_list<HaniyaNamedValue> fields, HaniyaExtError* err) {
    return ctx->emit(ctx->ctx, event, fields.begin(), static_cast<uint32_t>(fields.size()), err);
}
// One received event: event["points"].as.f64
struct Event {
    std::span<const HaniyaNamedValue> fields;
    HaniyaValue operator[](std::string_view name) const noexcept {
        for (const auto& f : fields)
            if (name == f.name) return f.value;
        return {};
    }
};
// Runs run(event) for each event of the previous step.
template<class Run> requires std::invocable<Run&, const Event&>
int32_t events(const HaniyaSystemCtx* ctx, const char* event, Run&& run, HaniyaExtError* err) {
    return ctx->events(ctx->ctx, event,
                       [](void* user, const HaniyaNamedValue* fields, uint32_t count, HaniyaExtError*) -> int32_t {
                           return (*static_cast<std::remove_reference_t<Run>*>(user))(Event{{fields, count}});
                       }, &run, err);
}

// Runs run(batch) for the entities that have all components; see HaniyaBatch.
template<class Run> requires std::invocable<Run&, const HaniyaBatch&>
int32_t query(const HaniyaSystemCtx* ctx, std::span<const char* const> components, Run&& run, HaniyaExtError* err) {
    return ctx->query(ctx->ctx, components.data(), static_cast<uint32_t>(components.size()),
                      [](void* user, const HaniyaBatch* batch, HaniyaExtError*) -> int32_t {
                          return (*static_cast<std::remove_reference_t<Run>*>(user))(*batch);
                      }, &run, err);
}

// A column of a batch, or an empty span when it is missing or of another type.
template<class T>
std::span<T> column(const HaniyaBatch& batch, const char* component, const char* field, HaniyaExtError* err = nullptr) noexcept {
    HaniyaMutBufferView view{};
    if (batch.column(batch.ctx, component, field, &view, err) != HANIYA_EXT_OK || view.dtype != static_cast<uint32_t>(dtypeOf<T>()))
        return {};
    return {static_cast<T*>(view.data), view.count};
}

// Registers while haniya_extension_register runs; log may be called for as long as the library is loaded.
class Host {
public:
    explicit Host(const HaniyaHostApi* api) noexcept : api_(*api) {}

    bool valid() const noexcept {
        return api_.abi_version == HANIYA_EXT_ABI_VERSION && api_.struct_size >= sizeof(HaniyaHostApi);
    }

    int32_t registerFunction(const char* name, const char* dtsSig, HaniyaTsNativeFn fn,
                             void* user = nullptr, HaniyaExtError* err = nullptr) const noexcept {
        HaniyaTsFnDesc d{sizeof(HaniyaTsFnDesc), name, dtsSig, fn, user};
        return api_.register_ts_function(api_.host_ctx, &d, err);
    }

    int32_t registerOperator(const char* name, uint32_t version, std::span<const HaniyaOpParamDesc> params,
                             HaniyaOperatorFn fn, void* user = nullptr, HaniyaExtError* err = nullptr,
                             std::span<const HaniyaOpOptionDesc> options = {}, HaniyaContentKind output = HANIYA_CONTENT_MODEL,
                             const char* summary = nullptr) const noexcept {
        HaniyaOperatorDesc d{};
        d.name = name, d.summary = summary, d.version = version, d.output = static_cast<uint32_t>(output);
        d.params = params.data(), d.param_count = static_cast<uint32_t>(params.size());
        d.options = options.data(), d.option_count = static_cast<uint32_t>(options.size());
        d.evaluate = fn, d.user = user;
        return registerOperator(d, err);
    }
    // Fills in struct_size. For operators that take other content.
    int32_t registerOperator(HaniyaOperatorDesc desc, HaniyaExtError* err = nullptr) const noexcept {
        desc.struct_size = sizeof(desc);
        return api_.register_operator(api_.host_ctx, &desc, err);
    }

    int32_t registerEvent(const char* name, std::span<const HaniyaEventField> fields, HaniyaExtError* err = nullptr) const noexcept {
        HaniyaEventDesc d{sizeof(HaniyaEventDesc), name, fields.data(), static_cast<uint32_t>(fields.size())};
        return api_.register_event(api_.host_ctx, &d, err);
    }

    // Fills in struct_size.
    int32_t registerImporter(HaniyaImporterDesc desc, HaniyaExtError* err = nullptr) const noexcept {
        desc.struct_size = sizeof(desc);
        return api_.register_importer(api_.host_ctx, &desc, err);
    }
    int32_t registerGpuOperator(HaniyaGpuOperatorDesc desc, HaniyaExtError* err = nullptr) const noexcept {
        desc.struct_size = sizeof(desc);
        return api_.register_gpu_operator(api_.host_ctx, &desc, err);
    }

    int32_t registerMixer(const char* name, void (*mix)(void* user, const HaniyaMixBlock* block), void* user = nullptr, HaniyaExtError* err = nullptr) const noexcept {
        HaniyaMixerDesc d{sizeof(HaniyaMixerDesc), name, mix, user};
        return api_.register_mixer(api_.host_ctx, &d, err);
    }

    int32_t registerSystem(const char* name, HaniyaPhase phase,
                           std::span<const char* const> reads, std::span<const char* const> writes,
                           HaniyaSystemRunFn fn, void* user = nullptr,
                           std::span<const char* const> after = {}, std::span<const char* const> before = {},
                           HaniyaExtError* err = nullptr) const noexcept {
        HaniyaSystemDesc d{
            sizeof(HaniyaSystemDesc), name, static_cast<uint32_t>(phase),
            reads.empty() ? nullptr : reads.data(), static_cast<uint32_t>(reads.size()),
            writes.empty() ? nullptr : writes.data(), static_cast<uint32_t>(writes.size()),
            after.empty() ? nullptr : after.data(), static_cast<uint32_t>(after.size()),
            before.empty() ? nullptr : before.data(), static_cast<uint32_t>(before.size()),
            fn, user};
        return api_.register_system(api_.host_ctx, &d, err);
    }

    void log(int32_t level, const char* msg) const noexcept {
        api_.log(api_.host_ctx, level, msg);
    }

private:
    HaniyaHostApi api_;
};

}  // namespace haniya::ext
