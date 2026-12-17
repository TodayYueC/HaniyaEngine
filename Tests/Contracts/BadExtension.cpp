// Faulty extension variants for M1-D negative tests (compiled with -DBAD_MODE=1..4).
#include <haniya/ext.hpp>

#if BAD_MODE == 3
// Missing haniya_extension_register symbol entirely.
extern "C" HANIYA_EXT_EXPORT int32_t unrelated_symbol(void) { return 0; }
#else
namespace {
int32_t dummyFn(void*, const HaniyaValue*, uint32_t, HaniyaValue*, HaniyaExtError*) { return HANIYA_EXT_OK; }
int32_t dummyOp(void*, const HaniyaOpRequest*, const HaniyaMeshOutput*, HaniyaExtError*) { return HANIYA_EXT_OK; }
}

extern "C" HANIYA_EXT_EXPORT int32_t haniya_extension_register(
    const HaniyaHostApi* hostApi, HaniyaExtensionDesc* outDesc, HaniyaExtError* err) {
#if BAD_MODE == 1
    // ABI version mismatch.
    (void)hostApi; (void)err;
    outDesc->abi_version = HANIYA_EXT_ABI_VERSION + 99u;
    outDesc->struct_size = sizeof(HaniyaExtensionDesc);
    outDesc->name = "bad_abi";
    return HANIYA_EXT_OK;
#elif BAD_MODE == 2
    // struct_size too small.
    (void)hostApi; (void)err;
    outDesc->abi_version = HANIYA_EXT_ABI_VERSION;
    outDesc->struct_size = 4u;
    outDesc->name = "bad_size";
    return HANIYA_EXT_OK;
#elif BAD_MODE == 4
    // Registers a function, then returns non-zero failure (must NOT leak partial registrations!).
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
    outDesc->abi_version = HANIYA_EXT_ABI_VERSION;
    outDesc->struct_size = sizeof(HaniyaExtensionDesc);
    outDesc->name = "bad_sig_accepted";
    return HANIYA_EXT_OK;
#endif
}
#endif
