#ifndef HANIYA_EXT_ABI_H
#define HANIYA_EXT_ABI_H
/* Versioned pure C11 ABI for HaniyaEngine project-level native extensions (M1-D).
   Zero C++ STL or engine internal types cross this boundary. */
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#  define HANIYA_EXT_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#  define HANIYA_EXT_EXPORT __attribute__((visibility("default")))
#else
#  define HANIYA_EXT_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define HANIYA_EXT_ABI_VERSION 1u

typedef enum HaniyaExtStatus {
    HANIYA_EXT_OK = 0,
    HANIYA_EXT_INVALID_VALUE = 1,
    HANIYA_EXT_OUT_OF_RANGE = 2,
    HANIYA_EXT_MISSING = 3,
    HANIYA_EXT_UNSUPPORTED = 4,
    HANIYA_EXT_CONFLICT = 5,
    HANIYA_EXT_UNDECLARED = 6,
    HANIYA_EXT_ERROR = 7
} HaniyaExtStatus;

typedef struct HaniyaExtError {
    int32_t code;
    char* message;      /* Host-owned buffer; extension writes NUL-terminated UTF-8. */
    uint32_t capacity;
} HaniyaExtError;

typedef enum HaniyaDType {
    HANIYA_DTYPE_F32 = 0,
    HANIYA_DTYPE_F64 = 1,
    HANIYA_DTYPE_I32 = 2,
    HANIYA_DTYPE_U32 = 3,
    HANIYA_DTYPE_U8 = 4,
    HANIYA_DTYPE_U64 = 5
} HaniyaDType;

typedef struct HaniyaBufferView {
    const void* data;
    size_t count;       /* Element count (not byte length). */
    uint32_t dtype;     /* HaniyaDType */
    uint32_t reserved;
} HaniyaBufferView;

typedef struct HaniyaMutBufferView {
    void* data;
    size_t count;       /* Element count (not byte length). */
    uint32_t dtype;     /* HaniyaDType */
    uint32_t reserved;
} HaniyaMutBufferView;

typedef enum HaniyaArgKind {
    HANIYA_ARG_NONE = 0,
    HANIYA_ARG_F64 = 1,
    HANIYA_ARG_BOOL = 2,
    HANIYA_ARG_STRING = 3,
    HANIYA_ARG_U64 = 4,
    HANIYA_ARG_BUFFER = 5,
    HANIYA_ARG_MUT_BUFFER = 6
} HaniyaArgKind;

typedef struct HaniyaValue {
    uint32_t kind;      /* HaniyaArgKind */
    uint32_t reserved;
    union {
        double f64;
        uint32_t b;
        struct {
            const char* ptr;
            size_t len;
        } str;
        uint64_t u64;
        HaniyaBufferView buf;
        HaniyaMutBufferView mut_buf;
    } as;
} HaniyaValue;

/* 1. TS batch native function: exposed as ext.<name> in "@haniya/engine". */
typedef int32_t (*HaniyaTsNativeFn)(
    void* user, const HaniyaValue* args, uint32_t argc, HaniyaValue* out, HaniyaExtError* err);

typedef struct HaniyaTsFnDesc {
    uint32_t struct_size;
    const char* name;
    const char* dts_sig;    /* Callable TS signature, e.g. "(buf: Float32Array, scale: number) => number". */
    HaniyaTsNativeFn fn;
    void* user;
} HaniyaTsFnDesc;

/* 2. Content graph native operator: exposed as gen.<name> in "@haniya/engine". */
typedef struct HaniyaOpParamDesc {
    const char* name;
    double default_value;
} HaniyaOpParamDesc;

typedef struct HaniyaOpRequest {
    uint32_t struct_size;
    const HaniyaOpParamDesc* params;
    uint32_t param_count;
    const char* const* option_names;
    const char* const* option_values;
    uint32_t option_count;
    uint64_t seed;
    uint64_t tick;
    uint32_t has_tick;
    uint32_t reserved;
} HaniyaOpRequest;

typedef struct HaniyaMeshOutput {
    int32_t (*emit_mesh)(
        void* out_ctx,
        const float* positions_xyz, uint32_t vertex_count,
        const float* normals_xyz,   /* Optional (NULL allowed). */
        const float* uvs_xy,        /* Optional (NULL allowed). */
        const uint32_t* indices, uint32_t index_count);
    void* out_ctx;
} HaniyaMeshOutput;

typedef int32_t (*HaniyaOperatorEvalMeshFn)(
    void* user, const HaniyaOpRequest* req, const HaniyaMeshOutput* out, HaniyaExtError* err);

typedef struct HaniyaOperatorDesc {
    uint32_t struct_size;
    const char* name;
    uint32_t version;
    const HaniyaOpParamDesc* defaults;
    uint32_t default_count;
    HaniyaOperatorEvalMeshFn evaluate_mesh;
    void* user;
} HaniyaOperatorDesc;

/* 3. ECS native system. */
typedef enum HaniyaPhase {
    HANIYA_PHASE_BEGIN = 0,
    HANIYA_PHASE_PRE_GAME = 1,
    HANIYA_PHASE_PHYSICS = 2,
    HANIYA_PHASE_POST_GAME = 3,
    HANIYA_PHASE_PUBLISH = 4
} HaniyaPhase;

typedef struct HaniyaSystemCtx {
    uint32_t struct_size;
    uint64_t tick;
    float dt;
    uint32_t entity_count;
    int32_t (*set_metric)(void* ctx, const char* name, double value);
    int32_t (*query_column)(
        void* ctx, const char* component, const char* field, uint32_t write,
        HaniyaMutBufferView* out_col, HaniyaExtError* err);
    void* ctx;
} HaniyaSystemCtx;

typedef int32_t (*HaniyaSystemRunFn)(void* user, const HaniyaSystemCtx* ctx, HaniyaExtError* err);

typedef struct HaniyaSystemDesc {
    uint32_t struct_size;
    const char* name;
    uint32_t phase;         /* HaniyaPhase */
    const char* const* reads;
    uint32_t read_count;
    const char* const* writes;
    uint32_t write_count;
    const char* const* after;
    uint32_t after_count;
    const char* const* before;
    uint32_t before_count;
    HaniyaSystemRunFn run;
    void* user;
} HaniyaSystemDesc;

typedef struct HaniyaHostApi {
    uint32_t abi_version;
    uint32_t struct_size;
    int32_t (*register_ts_function)(void* host, const HaniyaTsFnDesc* desc, HaniyaExtError* err);
    int32_t (*register_operator)(void* host, const HaniyaOperatorDesc* desc, HaniyaExtError* err);
    int32_t (*register_system)(void* host, const HaniyaSystemDesc* desc, HaniyaExtError* err);
    void (*log)(void* host, int32_t level, const char* message);
    void* host_ctx;
} HaniyaHostApi;

typedef struct HaniyaExtensionDesc {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* name;
    const char* version;
    const char* license;
    void* state;            /* Opaque extension state passed back to unregister(state). */
} HaniyaExtensionDesc;

/* Required exported symbol: "haniya_extension_register". Return HANIYA_EXT_OK (0) on success. */
typedef int32_t (*HaniyaExtensionRegisterFn)(
    const HaniyaHostApi* host, HaniyaExtensionDesc* out_desc, HaniyaExtError* err);

/* Optional exported symbol: "haniya_extension_unregister". Called before unloading the library. */
typedef void (*HaniyaExtensionUnregisterFn)(void* state);

#ifdef __cplusplus
}
#endif
#endif
