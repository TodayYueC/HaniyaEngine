// Faulty extension variants for negative tests (compiled with -DBAD_MODE=1..6).
#if BAD_MODE == 1 || BAD_MODE == 6
// Built for another ABI: 1 says so, 6 is from before extensions said which one they use.
#include <haniya/ext_abi.h>
extern "C" {
#if BAD_MODE == 1
HANIYA_EXT_EXPORT uint32_t haniya_extension_abi(void) { return HANIYA_EXT_ABI_VERSION + 99u; }
#endif
// Neither may be called: the structs of the two sides do not match.
HANIYA_EXT_EXPORT int32_t haniya_extension_register(const HaniyaHostApi*, HaniyaExtensionDesc*, HaniyaExtError*) {
    *static_cast<volatile int*>(nullptr) = 1;
    return HANIYA_EXT_OK;
}
}
#else
#include <haniya/ext.hpp>

#if BAD_MODE == 3
// Missing haniya_extension_register symbol entirely.
extern "C" HANIYA_EXT_EXPORT int32_t unrelated_symbol(void) { return 0; }
#else
namespace {
int32_t dummyFn(void*, const HaniyaValue*, uint32_t, HaniyaValue*, HaniyaExtError*) { return HANIYA_EXT_OK; }
int32_t dummyOp(void*, const HaniyaOpRequest*, const HaniyaContentOutput*, HaniyaExtError*) { return HANIYA_EXT_OK; }
}

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(
    const HaniyaHostApi* hostApi, HaniyaExtensionDesc* outDesc, HaniyaExtError* err) {
#if BAD_MODE == 2
    // struct_size too small.
    (void)hostApi; (void)err;
    outDesc->struct_size = 4u;
    outDesc->name = "bad_size";
    return HANIYA_EXT_OK;
#elif BAD_MODE == 4
    // Registers a function, then returns non-zero failure (must NOT leak partial registrations!).
    (void)outDesc;
    haniya::ext::Host host(hostApi);
    (void)host.registerFunction("leakedFn", "() => void", dummyFn, nullptr, err);
    return haniya::ext::fail(err, HANIYA_EXT_ERROR, "intentional init failure");
#elif BAD_MODE == 5
    // Attempts invalid control/semicolon characters in dts_sig and names; all must be rejected.
    haniya::ext::Host host(hostApi);
    const int32_t r1 = host.registerFunction("ok_fn", "() => void; inject", dummyFn, nullptr, err);
    const int32_t r2 = host.registerFunction("bad\nfn", "() => void", dummyFn, nullptr, err);
    const int32_t r3 = host.registerOperator("bad\nop", 1, {}, dummyOp, nullptr, err);
    if (r1 == HANIYA_EXT_INVALID_VALUE && r2 == HANIYA_EXT_INVALID_VALUE && r3 == HANIYA_EXT_INVALID_VALUE)
        return haniya::ext::fail(err, HANIYA_EXT_INVALID_VALUE, "rejected bad dts_sig/name");
    outDesc->struct_size = sizeof(HaniyaExtensionDesc);
    outDesc->name = "bad_sig_accepted";
    return HANIYA_EXT_OK;
#endif
}
#endif
#endif
