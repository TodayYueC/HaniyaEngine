// M1-D standalone test extension (links ONLY haniya_ext_headers, zero Engine/ source changes).
#include <haniya/ext.hpp>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct SampleState {
    std::string markerPath;
    uint64_t echoWho{};
    int ticksRun = 0;
    std::vector<float> ramp;
};

int32_t fnScaleAdd(void*, const HaniyaValue* args, uint32_t argc, HaniyaValue* out, HaniyaExtError* err) {
    if (argc < 3 || args[1].kind != HANIYA_ARG_F64 || args[2].kind != HANIYA_ARG_F64)
        return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "expected (Float32Array, scale, bias)");
    std::span<float> buf;
    if (!haniya::ext::asMutSpan<float>(args[0], buf))
        return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "arg 0 must be Float32Array");
    const float scale = static_cast<float>(args[1].as.f64);
    const float bias = static_cast<float>(args[2].as.f64);
    double sum = 0.0;
    for (float& v : buf) {
        v = v * scale + bias;
        sum += static_cast<double>(v);
    }
    *out = haniya::ext::makeF64(sum);
    return HANIYA_EXT_OK;
}

int32_t fnSetMarker(void* user, const HaniyaValue* args, uint32_t argc, HaniyaValue* out, HaniyaExtError* err) {
    auto* st = static_cast<SampleState*>(user);
    if (!st || argc < 1 || args[0].kind != HANIYA_ARG_STRING || !args[0].as.str.ptr)
        return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "expected marker path string");
    st->markerPath.assign(args[0].as.str.ptr, args[0].as.str.len);
    *out = haniya::ext::makeBool(true);
    return HANIYA_EXT_OK;
}

// Returns a buffer that the extension owns.
int32_t fnRamp(void* user, const HaniyaValue* args, uint32_t argc, HaniyaValue* out, HaniyaExtError* err) {
    if (argc < 1 || args[0].kind != HANIYA_ARG_F64) return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "expected a count");
    auto& ramp = static_cast<SampleState*>(user)->ramp;
    ramp.resize(static_cast<size_t>(args[0].as.f64));
    for (size_t i = 0; i < ramp.size(); ++i) ramp[i] = static_cast<float>(i) * 0.5f;
    *out = haniya::ext::makeBuffer<float>(ramp);
    return HANIYA_EXT_OK;
}

// A picture instead of a model, with an option.
int32_t opStripes(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError*) {
    const bool vertical = haniya::ext::optionOf(req, "direction") == "vertical";
    std::vector<uint32_t> pixels(16);
    for (uint32_t i = 0; i < 16; ++i) pixels[i] = ((vertical ? i % 4 : i / 4) % 2) ? 0xffffffffu : 0xff0000ffu;
    const auto image = haniya::ext::image(4, 4, pixels.data());
    return out->image(out->ctx, &image, nullptr);
}

// ".tri": "TRI1", a material colour as 3 bytes, then the path of a file with 9 floats and, after a
// line break, optionally the path of a picture.
int32_t triMatches(void*, const void* bytes, size_t size) { return size > 7 && std::memcmp(bytes, "TRI1", 4) == 0; }
std::vector<std::string> triFiles(const void* bytes, size_t size) {
    std::string names(static_cast<const char*>(bytes) + 7, size - 7);
    const auto cut = names.find('\n');
    if (cut == std::string::npos) return {names};
    return {names.substr(0, cut), names.substr(cut + 1)};
}
int32_t triList(void*, const void* bytes, size_t size, void (*add)(void*, const char*), void* ctx, HaniyaExtError* err) {
    if (!triMatches(nullptr, bytes, size)) return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "not a TRI1 file");
    for (const auto& name : triFiles(bytes, size)) add(ctx, name.c_str());
    return HANIYA_EXT_OK;
}
int32_t triImport(void*, const HaniyaImportRequest* req, const HaniyaContentOutput* out, HaniyaExtError* err) {
    if (!triMatches(nullptr, req->bytes, req->size)) return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "not a TRI1 file");
    const auto files = triFiles(req->bytes, req->size);
    HaniyaBufferView points{};
    if (auto rc = req->read_file(req->ctx, files[0].c_str(), &points, err); rc != HANIYA_EXT_OK) return rc;
    if (points.count != 36) return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "expected 9 floats");
    float positions[9];
    std::memcpy(positions, points.data, sizeof(positions));
    auto material = haniya::ext::material("paint");
    const auto* color = static_cast<const uint8_t*>(req->bytes) + 4;
    for (int i = 0; i < 3; ++i) material.base_color[i] = static_cast<float>(color[i]) / 255.0f;
    if (files.size() > 1) {
        HaniyaBufferView picture{};
        if (auto rc = req->read_file(req->ctx, files[1].c_str(), &picture, err); rc != HANIYA_EXT_OK) return rc;
        uint32_t image = 0;
        if (auto rc = out->encoded_image(out->ctx, files[1].c_str(), picture.data, picture.count, HANIYA_IMAGE_COLOR, &image); rc != HANIYA_EXT_OK)
            return rc;
        material.base_color_image = static_cast<int32_t>(image);
    }
    uint32_t paint = 0;
    if (auto rc = out->material(out->ctx, &material, &paint); rc != HANIYA_EXT_OK) return rc;
    const uint32_t indices[3] = {0, 1, 2};
    auto mesh = haniya::ext::mesh(positions, indices);
    mesh.name = "triangle";
    mesh.material = static_cast<int32_t>(paint);
    out->loss(out->ctx, "header", "the author's name is not kept");
    return out->mesh(out->ctx, &mesh, nullptr);
}

int32_t opExtQuad(void*, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError* err) {
    const float hw = static_cast<float>(haniya::ext::paramOf(req, "width", 2.0)) * 0.5f;
    const float hh = static_cast<float>(haniya::ext::paramOf(req, "height", 2.0)) * 0.5f;
    if (!(hw > 0.0f && hh > 0.0f))
        return haniya::ext::fail(err, HANIYA_EXT_OUT_OF_RANGE, "width and height must be positive");
    const float pos[12] = {-hw, -hh, 0, hw, -hh, 0, hw, hh, 0, -hw, hh, 0};
    const float norm[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    const uint32_t idx[6] = {0, 1, 2, 0, 2, 3};
    auto mesh = haniya::ext::mesh(pos, idx);
    mesh.normals = norm;
    mesh.uvs = uv;
    return out->mesh(out->ctx, &mesh, nullptr);
}

int32_t sysTick(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err) {
    auto* st = static_cast<SampleState*>(user);
    if (!st || !ctx) return HANIYA_EXT_INVALID_VALUE;
    ++st->ticksRun;
    HaniyaMutBufferView col{};
    const int32_t rc = ctx->query_column(ctx->ctx, "demo.Val", "x", 1, &col, err);
    if (rc != HANIYA_EXT_OK) return rc;
    if (col.dtype == HANIYA_DTYPE_F32 && col.data) {
        auto* p = static_cast<float*>(col.data);
        for (size_t i = 0; i < col.count; ++i) p[i] += 10.0f;
    }
    // Two components of the same entities; the transform is built in.
    static constexpr const char* kBoth[] = {"core.Transform", "demo.Val"};
    if (auto rc2 = haniya::ext::query(ctx, kBoth, [&](const HaniyaBatch& batch) {
            auto position = haniya::ext::column<float>(batch, "core.Transform", "position", err);
            auto value = haniya::ext::column<float>(batch, "demo.Val", "x", err);
            if (position.size() != batch.count * 3u || value.size() != batch.count) return int32_t(HANIYA_EXT_ERROR);
            for (uint32_t i = 0; i < batch.count; ++i) position[i * 3] = value[i];
            return int32_t(HANIYA_EXT_OK);
        }, err); rc2 != HANIYA_EXT_OK)
        return rc2;
    // Each pulse comes back as an echo that TypeScript sends.
    const float at[3] = {1, 2, 3};
    if (auto rc3 = haniya::ext::emit(ctx, "demo.Pulse", {{"strength", haniya::ext::makeF64(ctx->tick + 0.5)}, {"n", haniya::ext::makeF64(-4)},
                                                         {"on", haniya::ext::makeBool(true)}, {"who", haniya::ext::makeU64(st->echoWho)},
                                                         {"label", haniya::ext::makeString("pulse")},
                                                         {"at", haniya::ext::makeBuffer(std::span<const float>(at))}}, err);
        rc3 != HANIYA_EXT_OK)
        return rc3;
    if (ctx->emit(ctx->ctx, "demo.Echo", nullptr, 0, nullptr) != HANIYA_EXT_UNDECLARED) return haniya::ext::fail(err, HANIYA_EXT_ERROR, "undeclared emit");
    if (auto rc4 = haniya::ext::events(ctx, "demo.Echo", [&](const haniya::ext::Event& event) {
            const auto text = event["text"];
            st->echoWho = event["who"].as.u64;
            if (std::string_view(text.as.str.ptr, text.as.str.len) == "pulse") ctx->set_metric(ctx->ctx, "ext.echo", event["strength"].as.f64);
            return int32_t(HANIYA_EXT_OK);
        }, err); rc4 != HANIYA_EXT_OK)
        return rc4;
    ctx->set_metric(ctx->ctx, "ext.ticks", static_cast<double>(st->ticksRun));
    return HANIYA_EXT_OK;
}

}  // namespace

extern "C" {

HANIYA_EXT_EXPORT int32_t haniya_extension_register(
    const HaniyaHostApi* hostApi, HaniyaExtensionDesc* outDesc, HaniyaExtError* err) {
    haniya::ext::Host host(hostApi);
    if (!host.valid() || !outDesc) return haniya::ext::fail(err, HANIYA_EXT_UNSUPPORTED, "incompatible host ABI");

    auto* st = new SampleState{};
    if (auto rc = host.registerFunction("scaleAdd", "(buf: Float32Array, scale: number, bias: number) => number",
                                        fnScaleAdd, st, err); rc != HANIYA_EXT_OK) {
        delete st;
        return rc;
    }
    if (auto rc = host.registerFunction("setMarker", "(path: string) => boolean", fnSetMarker, st, err);
        rc != HANIYA_EXT_OK) {
        delete st;
        return rc;
    }
    if (auto rc = host.registerFunction("ramp", "(count: number) => Float32Array", fnRamp, st, err); rc != HANIYA_EXT_OK) {
        delete st;
        return rc;
    }
    static constexpr const char* kDirections[] = {"horizontal", "vertical", nullptr};
    static constexpr HaniyaOpOptionDesc kOptions[] = {{"direction", "horizontal", kDirections}};
    if (auto rc = host.registerOperator("ext_stripes", 1u, {}, opStripes, st, err, kOptions, HANIYA_CONTENT_IMAGE, "A small striped picture.");
        rc != HANIYA_EXT_OK) {
        delete st;
        return rc;
    }
    static constexpr const char* kTri[] = {".tri", nullptr};
    HaniyaImporterDesc tri{};
    tri.name = "tri";
    tri.version = 1;
    tri.kind = HANIYA_CONTENT_MODEL;
    tri.extensions = kTri;
    tri.matches = triMatches;
    tri.list_files = triList;
    tri.import = triImport;
    if (auto rc = host.registerImporter(tri, err); rc != HANIYA_EXT_OK) {
        delete st;
        return rc;
    }
    static constexpr HaniyaGpuUniformDesc kUniforms[] = {{"scale", "float"}};
    static constexpr const char* kBuffers[] = {"values", nullptr};
    HaniyaGpuOperatorDesc fill{};
    fill.name = "ext_fill";
    fill.mode = "compute";
    fill.code = "[shader(\"compute\")] [numthreads(64, 1, 1)]\n"
                "void csMain(uint3 id : SV_DispatchThreadID) { buffer_values[id.x] = float4(float(id.x) * u.scale); }\n";
    fill.uniforms = kUniforms;
    fill.uniform_count = 1;
    fill.buffers = kBuffers;
    if (auto rc = host.registerGpuOperator(fill, err); rc != HANIYA_EXT_OK) {
        delete st;
        return rc;
    }
    static constexpr HaniyaOpParamDesc kDefaults[] = {{"width", 2.0}, {"height", 2.0}};
    if (auto rc = host.registerOperator("ext_quad", 1u, kDefaults, opExtQuad, st, err); rc != HANIYA_EXT_OK) {
        delete st;
        return rc;
    }
    static constexpr HaniyaEventField kPulse[] = {{"strength", HANIYA_FIELD_F64}, {"n", HANIYA_FIELD_I32}, {"on", HANIYA_FIELD_BOOL},
                                                  {"who", HANIYA_FIELD_ENTITY}, {"label", HANIYA_FIELD_STRING}, {"at", HANIYA_FIELD_VEC3}};
    static constexpr HaniyaEventField kEcho[] = {{"strength", HANIYA_FIELD_F64}, {"text", HANIYA_FIELD_STRING}, {"who", HANIYA_FIELD_ENTITY}};
    if (auto rc = host.registerEvent("demo.Pulse", kPulse, err); rc != HANIYA_EXT_OK) { delete st; return rc; }
    if (auto rc = host.registerEvent("demo.Echo", kEcho, err); rc != HANIYA_EXT_OK) { delete st; return rc; }
    static constexpr const char* kReads[] = {"demo.Val", "core.Transform", "demo.Echo"};
    static constexpr const char* kWrites[] = {"demo.Val", "core.Transform", "demo.Pulse"};
    if (auto rc = host.registerSystem("ext.tick", HANIYA_PHASE_POST_GAME, kReads, kWrites, sysTick, st, {}, {}, err);
        rc != HANIYA_EXT_OK) {
        delete st;
        return rc;
    }
    outDesc->struct_size = sizeof(HaniyaExtensionDesc);
    outDesc->name = "sample_ext";
    outDesc->version = "0.1.0";
    outDesc->license = "MIT";
    outDesc->state = st;
    return HANIYA_EXT_OK;
}

HANIYA_EXT_EXPORT void haniya_extension_unregister(void* state) {
    auto* st = static_cast<SampleState*>(state);
    if (!st) return;
    if (!st->markerPath.empty()) {
        if (FILE* f = std::fopen(st->markerPath.c_str(), "wb")) {
            std::fprintf(f, "unregistered:%d\n", st->ticksRun);
            std::fclose(f);
        }
    }
    delete st;
}

}  // extern "C"
