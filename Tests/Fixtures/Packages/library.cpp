// The libraries of the packages "score" (RUNTIME_PACKAGE) and "blob", for Tests/Packages.py.
#include <haniya/ext.hpp>
#include <map>

namespace {
using namespace haniya::ext;
#ifdef RUNTIME_PACKAGE
std::map<uint64_t, double> scores;

int32_t add(void*, const HaniyaValue* args, uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    if (count != 2 || args[0].kind != HANIYA_ARG_U64 || args[1].kind != HANIYA_ARG_F64) return fail(err, HANIYA_EXT_INVALID_VALUE, "expected an entity and points");
    *out = makeF64(scores[args[0].as.u64] += args[1].as.f64);
    return HANIYA_EXT_OK;
}
int32_t clear(void*, const HaniyaValue*, uint32_t, HaniyaValue*, HaniyaExtError*) { return scores.clear(), HANIYA_EXT_OK; }
#else
int32_t blob(void*, const HaniyaOpRequest* request, const HaniyaContentOutput* out, HaniyaExtError*) {
    const float s = float(paramOf(request, "size", 1));
    const float positions[]{0, 0, 0, s, 0, 0, 0, s, 0, 0, 0, s};
    const uint32_t indices[]{0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    const auto desc = mesh(positions, indices);
    return out->mesh(out->ctx, &desc, nullptr);
}
#endif
}

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(const HaniyaHostApi* api, HaniyaExtensionDesc* desc, HaniyaExtError* err) {
    const Host host(api);
#ifdef RUNTIME_PACKAGE
    *desc = {sizeof(HaniyaExtensionDesc), "test_score", "1.4.0", "MIT", nullptr};
    if (const auto code = host.registerFunction("score_add", "(entity: bigint, points: number) => number", add, nullptr, err)) return code;
    return host.registerFunction("score_clear", "() => void", clear, nullptr, err);
#else
    *desc = {sizeof(HaniyaExtensionDesc), "test_blob", "0.3.0", "MIT", nullptr};
    const HaniyaOpParamDesc params[]{{"size", 1}};
    return host.registerOperator("test_blob", 1, params, blob, nullptr, err);
#endif
}
