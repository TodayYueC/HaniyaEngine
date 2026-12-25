#ifndef HANIYA_EXT_ABI_H
#define HANIYA_EXT_ABI_H
/* Versioned pure C11 ABI for HaniyaEngine project-level native extensions.
   No C++ or engine types cross this boundary. Memory belongs to the side that made it: the engine
   copies what an extension hands over before the call returns, and what the engine hands over is
   valid until the callback that received it returns. Set struct_size to sizeof of the struct. */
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

#define HANIYA_EXT_ABI_VERSION 8u

typedef enum HaniyaExtStatus {
    HANIYA_EXT_OK = 0,
    HANIYA_EXT_INVALID_VALUE = 1,
    HANIYA_EXT_OUT_OF_RANGE = 2,
    HANIYA_EXT_MISSING = 3,
    HANIYA_EXT_UNSUPPORTED = 4,
    HANIYA_EXT_CONFLICT = 5,
    HANIYA_EXT_UNDECLARED = 6,
    HANIYA_EXT_ERROR = 7,
    HANIYA_EXT_CORRUPT = 8      /* A file is damaged. */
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

typedef struct HaniyaText {
    const char* data;           /* UTF-8, not ended by a zero. */
    size_t size;
} HaniyaText;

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

/* 1. TS batch native function: exposed as ext.<name> in "@haniya/engine".
   To return a TypedArray, set out to a HANIYA_ARG_BUFFER whose memory stays valid until the function
   is called again, for example a vector in the extension's state. The engine copies it at once. */
typedef int32_t (*HaniyaTsNativeFn)(
    void* user, const HaniyaValue* args, uint32_t argc, HaniyaValue* out, HaniyaExtError* err);

typedef struct HaniyaTsFnDesc {
    uint32_t struct_size;
    const char* name;
    const char* dts_sig;    /* Callable TS signature, e.g. "(buf: Float32Array, scale: number) => number". */
    HaniyaTsNativeFn fn;
    void* user;
} HaniyaTsFnDesc;

#include <haniya/ext_content.h>

/* 2a. Content graph operator: exposed as gen.<name>, and as geometry.<name> when it makes a model. */
typedef struct HaniyaOpParamDesc {
    const char* name;
    double default_value;
} HaniyaOpParamDesc;

typedef struct HaniyaOpOptionDesc {
    const char* name;
    const char* default_value;
    const char* const* choices; /* Optional: the accepted values, ending with NULL. */
} HaniyaOpOptionDesc;

typedef struct HaniyaOpInputDesc {
    const char* name;           /* For the declarations. */
    uint32_t kind;              /* HaniyaContentKind */
    uint32_t optional;          /* It may be left out, together with all that follow. */
} HaniyaOpInputDesc;

typedef struct HaniyaOpRequest {
    uint32_t struct_size;
    const HaniyaOpParamDesc* params;    /* default_value holds the value to use. */
    uint32_t param_count;
    const char* const* option_names;
    const char* const* option_values;
    uint32_t option_count;
    uint64_t seed;
    uint64_t tick;
    uint32_t has_tick;
    uint32_t input_count;
    const HaniyaContentView* inputs;
} HaniyaOpRequest;

typedef int32_t (*HaniyaOperatorFn)(
    void* user, const HaniyaOpRequest* req, const HaniyaContentOutput* out, HaniyaExtError* err);

typedef struct HaniyaOperatorDesc {
    uint32_t struct_size;
    const char* name;
    const char* summary;        /* Optional, for the declarations and describe. */
    uint32_t version;           /* Change it when the same input gives another result. */
    uint32_t output;            /* HaniyaContentKind */
    const HaniyaOpParamDesc* params;
    uint32_t param_count;
    const HaniyaOpOptionDesc* options;
    uint32_t option_count;
    HaniyaOperatorFn evaluate;
    void* user;
    const HaniyaOpInputDesc* inputs;    /* Other content that it takes: gen.<name>(input, ..., { params }). */
    uint32_t input_count;
    uint32_t more_inputs;       /* Nonzero when any number may follow, like the last one. */
} HaniyaOperatorDesc;

/* 2b. Importer: asset.texture, asset.model, asset.sound and asset.font read its format like the built-in ones. */
typedef struct HaniyaImportRequest {
    uint32_t struct_size;
    const char* path;           /* Of the file, relative to the project. */
    const void* bytes;
    size_t size;
    /* What the project asked for, as far as the format has it. */
    uint32_t usage;             /* HaniyaImageUsage */
    float image_size;           /* Pixels along the longer side of a drawing; 0 is the size it asks for. */
    const char* layer;          /* Of an image with several, by its name. */
    uint32_t frames;            /* Of an animation: 0 the first, 1 all in one picture, 2 as layers. */
    uint32_t face;              /* Of a file with several fonts. */
    int32_t track;              /* Of a file with several sounds; -1 without a wish. */
    /* A file that list_files named, relative to this one. */
    int32_t (*read_file)(void* ctx, const char* path, HaniyaBufferView* out, HaniyaExtError* err);
    void* ctx;
} HaniyaImportRequest;

typedef struct HaniyaImporterDesc {
    uint32_t struct_size;
    const char* name;
    uint32_t version;
    uint32_t kind;              /* HaniyaContentKind */
    const char* const* extensions;  /* Lower case with the dot, ending with NULL. */
    /* Whether the content is in this format whatever the file is called; nonzero for yes. Optional. */
    int32_t (*matches)(void* user, const void* bytes, size_t size);
    /* Names every other file this one needs, so that a change to it is noticed. Optional. */
    int32_t (*list_files)(void* user, const void* bytes, size_t size,
                          void (*add)(void* ctx, const char* path), void* ctx, HaniyaExtError* err);
    int32_t (*import)(void* user, const HaniyaImportRequest* req, const HaniyaContentOutput* out, HaniyaExtError* err);
    void* user;
} HaniyaImporterDesc;

/* 2c. GPU operator: a Slang program that ships with the extension, exposed as gpu.<name>. It has the
   fields of a TS ShaderDesc: pass it to ctx.compileShader and use its name in passes, renderTexture
   and materials. */
typedef struct HaniyaGpuUniformDesc {
    const char* name;
    const char* type;           /* As in TS: "float", "vec3", "mat4", ... */
} HaniyaGpuUniformDesc;

typedef struct HaniyaGpuOperatorDesc {
    uint32_t struct_size;
    const char* name;
    const char* code;           /* Slang */
    const char* mode;           /* "compute", "pass", "hooks" or "raw" */
    const HaniyaGpuUniformDesc* uniforms;
    uint32_t uniform_count;
    /* Names, each list ending with NULL; a NULL list is empty. A texture that is not an ordinary 2D one says
       what it is after a colon, with the names of TextureKind in TS: "sky:cube", "noise:3d", "ids:uint2d". */
    const char* const* textures;
    const char* const* buffers;
    const char* const* storage_textures;
    const char* const* hooks;
    const char* const* outputs; /* What a pass or raw shader writes, each with its type: "albedo:vec4", "id:uint". */
} HaniyaGpuOperatorDesc;

/* 3. ECS native system. */
typedef enum HaniyaPhase {
    HANIYA_PHASE_BEGIN = 0,
    HANIYA_PHASE_PRE_GAME = 1,
    HANIYA_PHASE_PHYSICS = 2,
    HANIYA_PHASE_POST_GAME = 3,
    HANIYA_PHASE_PUBLISH = 4
} HaniyaPhase;

/* Entities that have all components of a query. Columns have one element per entity (vectors have
   2 to 4 numbers) in the order of `entities`, and hold copies: changes to components in the system's
   writes are checked and stored when the callback returns. */
typedef struct HaniyaBatch {
    uint32_t struct_size;
    uint32_t count;
    const uint64_t* entities;
    int32_t (*column)(void* ctx, const char* component, const char* field, HaniyaMutBufferView* out, HaniyaExtError* err);
    void* ctx;
} HaniyaBatch;

/* 3a. Events: messages between systems, shared with TypeScript (defineEvent) and other extensions by name.
   A system emits the events in its writes and receives those in its reads one step later. */
typedef enum HaniyaFieldType {  /* As in TS; the value that carries it. */
    HANIYA_FIELD_F32 = 0,       /* HANIYA_ARG_F64 */
    HANIYA_FIELD_F64 = 1,       /* HANIYA_ARG_F64 */
    HANIYA_FIELD_I32 = 2,       /* HANIYA_ARG_F64 */
    HANIYA_FIELD_BOOL = 3,      /* HANIYA_ARG_BOOL */
    HANIYA_FIELD_VEC2 = 4,      /* HANIYA_ARG_BUFFER of 2 to 4 F32 */
    HANIYA_FIELD_VEC3 = 5,
    HANIYA_FIELD_VEC4 = 6,
    HANIYA_FIELD_ENTITY = 7,    /* HANIYA_ARG_U64 */
    HANIYA_FIELD_STRING = 8     /* HANIYA_ARG_STRING */
} HaniyaFieldType;

typedef struct HaniyaEventField {
    const char* name;
    uint32_t type;              /* HaniyaFieldType */
} HaniyaEventField;

/* An event that exists already, from another extension, must have the same fields. */
typedef struct HaniyaEventDesc {
    uint32_t struct_size;
    const char* name;
    const HaniyaEventField* fields;
    uint32_t field_count;
} HaniyaEventDesc;

typedef struct HaniyaNamedValue {
    const char* name;
    HaniyaValue value;
} HaniyaNamedValue;

typedef int32_t (*HaniyaEventFn)(void* user, const HaniyaNamedValue* fields, uint32_t count, HaniyaExtError* err);

typedef int32_t (*HaniyaBatchFn)(void* user, const HaniyaBatch* batch, HaniyaExtError* err);

/* A mesh that an entity shows. */
typedef struct HaniyaShown {
    uint32_t struct_size;
    uint64_t entity;
    uint64_t mesh;              /* For geometry. */
    uint64_t version;           /* Another number when the mesh was changed. */
    float matrix[16];           /* Column-major, from the mesh to the world. */
} HaniyaShown;
typedef int32_t (*HaniyaShownFn)(void* user, const HaniyaShown* shown);

/* Content that stays where it is, even when it is unloaded or made anew, until release is called, from whatever thread. */
typedef struct HaniyaHeld {
    void* content;
    void (*release)(void* content);
} HaniyaHeld;

/* The "core.MeshInstance" of an entity, with the first of its materials. */
typedef struct HaniyaInstance {
    uint64_t mesh, material;
    float tint[4], params[4];
    uint32_t layers;
    uint8_t cast_shadows, pickable;
    uint8_t missing;            /* The entity has no such component; instances says so, set_instances takes only those that have one. */
    uint8_t reserved;
} HaniyaInstance;

typedef struct HaniyaSystemCtx {
    uint32_t struct_size;
    uint64_t tick;
    float dt;
    uint32_t entity_count;
    uint64_t structure;         /* Another number whenever entities, components or parents came, went or changed place. */
    int32_t (*set_metric)(void* ctx, const char* name, double value);
    /* The whole column of a component made with defineComponent, without a copy, in storage order. */
    int32_t (*query_column)(
        void* ctx, const char* component, const char* field, uint32_t write,
        HaniyaMutBufferView* out_col, HaniyaExtError* err);
    /* Like ctx.query in TS: several components at once, built-in ones such as "core.Transform" included. */
    int32_t (*query)(
        void* ctx, const char* const* components, uint32_t component_count,
        HaniyaBatchFn run, void* user, HaniyaExtError* err);
    /* Fields left out are 0, false or empty, or have the default that defineEvent gave them. */
    int32_t (*emit)(void* ctx, const char* event, const HaniyaNamedValue* fields, uint32_t count, HaniyaExtError* err);
    /* Calls run for each event of the previous step, in the order they were emitted, with all fields sorted by name. */
    int32_t (*events)(void* ctx, const char* event, HaniyaEventFn run, void* user, HaniyaExtError* err);

    /* What these hand out stays valid until the system returns. */
    /* The entities of a component made with defineComponent, in the order of query_column, */
    int32_t (*entities)(void* ctx, const char* component, const uint64_t** out, size_t* count, HaniyaExtError* err);
    /* and a field that holds text, in the same order. */
    int32_t (*texts)(void* ctx, const char* component, const char* field, const HaniyaText** out, size_t* count, HaniyaExtError* err);
    int32_t (*poses)(void* ctx, const uint64_t* entities, size_t count, HaniyaPose* out, HaniyaExtError* err);
    /* Moves entities to places in the world; their scale stays. For writes of "core.Transform". */
    int32_t (*set_poses)(void* ctx, const uint64_t* entities, size_t count, const HaniyaPose* poses, HaniyaExtError* err);
    /* A count of changes, and what happened to each entity after it was `since`: 1 when it was moved, by itself or by a
       parent, plus 2 when a component of it or something that hangs on it came or went. */
    uint64_t (*moves)(void* ctx);
    int32_t (*changes)(void* ctx, const uint64_t* entities, size_t count, uint64_t since, uint8_t* out, HaniyaExtError* err);
    /* 0 for those that hang on nothing. */
    int32_t (*parents)(void* ctx, const uint64_t* entities, size_t count, uint64_t* out, HaniyaExtError* err);
    /* Calls run for every mesh that the entity and those that hang on it show, parents first. What run returns:
       HANIYA_EXT_OK to go on, HANIYA_EXT_MISSING to leave out what hangs on this one, anything else to stop with it.
       An entity that shows nothing comes with mesh 0. For reads of "core.MeshInstance". */
    int32_t (*shown)(void* ctx, uint64_t entity, HaniyaShownFn run, void* user, HaniyaExtError* err);
    /* The meshes that entities show by themselves, 0 for none, and their versions. */
    int32_t (*meshes)(void* ctx, const uint64_t* entities, size_t count, uint64_t* meshes, uint64_t* versions, HaniyaExtError* err);
    /* Positions, indices and topology of a mesh. */
    int32_t (*geometry)(void* ctx, uint64_t mesh, HaniyaMeshDesc* out, HaniyaExtError* err);
    /* Content by its key that is HANIYA_CONTENT_DATA and loaded; version is another number when it was made anew. */
    int32_t (*data)(void* ctx, const char* key, HaniyaBufferView* out, uint64_t* version, HaniyaExtError* err);
    /* The same for a sound: HANIYA_CONTENT_SOUND. */
    int32_t (*sound)(void* ctx, const char* key, HaniyaSoundDesc* out, uint64_t* version, HaniyaExtError* err);
    /* Keeps what data or sound handed out for this key. */
    int32_t (*hold)(void* ctx, const char* key, HaniyaHeld* out, HaniyaExtError* err);
    /* What people call an entity, for messages: "yard/tower2" and the line of the code that made it. */
    int32_t (*name)(void* ctx, uint64_t entity, HaniyaText* out);
    /* Skeletons, shapes and clips of a loaded model, by its key. version is another number when the model was made anew;
       without out that is all it says. */
    int32_t (*rig)(void* ctx, const char* key, const HaniyaRig** out, uint64_t* version, HaniyaExtError* err);
    /* The "core.Pose" of an entity: 12 numbers for each joint, the axes and the place of what takes it to the entity, and how
       much of each shape is there. An entity without a pose has none of either. set_pose is for writes; the entity must have
       the component. */
    int32_t (*pose)(void* ctx, uint64_t entity, const float** joints, size_t* joint_count, const float** morphs, size_t* morph_count, HaniyaExtError* err);
    int32_t (*set_pose)(void* ctx, uint64_t entity, const float* joints, size_t joint_count, const float* morphs, size_t morph_count, HaniyaExtError* err);
    /* The "core.Transform" of entities as it is: relative to their parents, scale and all. */
    int32_t (*transforms)(void* ctx, const uint64_t* entities, size_t count, HaniyaPose* out, HaniyaExtError* err);
    int32_t (*set_transforms)(void* ctx, const uint64_t* entities, size_t count, const HaniyaPose* transforms, HaniyaExtError* err);
    /* How entities look, for thousands of them quicker than a query. */
    int32_t (*instances)(void* ctx, const uint64_t* entities, size_t count, HaniyaInstance* out, HaniyaExtError* err);
    int32_t (*set_instances)(void* ctx, const uint64_t* entities, size_t count, const HaniyaInstance* instances, HaniyaExtError* err);
    /* Another number whenever a text that texts hands out may have changed. */
    int32_t (*text_version)(void* ctx, const char* component, const char* field, uint64_t* out, HaniyaExtError* err);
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
    const char* const* after;   /* Systems of the same phase. "name?" is for one that may not be there. */
    uint32_t after_count;
    const char* const* before;
    uint32_t before_count;
    HaniyaSystemRunFn run;
    void* user;
} HaniyaSystemDesc;

/* 4. Vulkan: what the engine does not wrap, with its own device. This part only says what the extension needs, so that it
   can be read before the device is made; haniya/ext_vulkan.h has the rest. */
typedef struct HaniyaVulkanDevice HaniyaVulkanDevice;
typedef struct HaniyaVulkanPass HaniyaVulkanPass;

/* One VkBool32 of a Vulkan feature structure; write it with HANIYA_VULKAN_FEATURE. */
typedef struct HaniyaVulkanFeature {
    const char* name;           /* For messages: "VkPhysicalDeviceRayQueryFeaturesKHR.rayQuery" */
    uint32_t structure;         /* VkStructureType */
    uint32_t size;              /* Of the structure, */
    uint32_t offset;            /* and where the feature is in it. */
} HaniyaVulkanFeature;

typedef struct HaniyaVulkanDesc {
    uint32_t struct_size;
    const char* name;           /* A pass of ctx.setRenderPipeline calls record with { native: name }. */
    const char* const* extensions;  /* Device extensions, ending with NULL. Optional. */
    const HaniyaVulkanFeature* features;
    uint32_t feature_count;
    uint32_t mesh_usage;        /* VkBufferUsageFlags that all buffers with meshes get beside those of the engine, */
    uint32_t buffer_usage;      /* and those of ctx.createBuffer. */
    /* All of them get the state that haniya_extension_register returned, and come from one thread. A server has no
       device and calls none of them. */
    int32_t (*start)(void* state, const HaniyaVulkanDevice* device, HaniyaExtError* err);  /* Before the first pass. Optional. */
    void (*stop)(void* state);  /* After the last, when the GPU is done: destroy what start and record made. Optional. */
    int32_t (*record)(void* state, const HaniyaVulkanPass* pass, HaniyaExtError* err);     /* Optional. */
    /* When the GPU lacks something of the above, the game does not start and says what is missing. With this function it
       does, and the extension goes on without: neither start nor record will be called. */
    void (*unavailable)(void* state, const char* why);
} HaniyaVulkanDesc;

/* 5. Sound: what an extension adds to that of the engine and does with it. It is called from the thread of the sound output
   for every block, whether the game takes a step or stands still, so it must never wait for the game. */
typedef enum HaniyaMixStage {
    HANIYA_MIX_SOUNDS = 0,      /* The sounds of ctx.playSound are on their buses: add others. */
    HANIYA_MIX_BUSES = 1,       /* All sounds are there: change what is on a bus. */
    HANIYA_MIX_MASTER = 2       /* All buses have been added to "master", each with its gain. */
} HaniyaMixStage;

typedef struct HaniyaBusState {
    float gain;                 /* What ctx.setBus made it, fades and pauses included; that of "master" comes on top. */
    uint32_t halted;            /* Nonzero when it is paused: what plays there stands still. */
} HaniyaBusState;

typedef struct HaniyaMixBlock {
    uint32_t struct_size;
    uint32_t stage;             /* HaniyaMixStage; each block comes three times. */
    uint32_t rate, frames;
    uint32_t patient;           /* Nonzero when nobody listens and the game waits: rather take the time than leave something out. */
    /* Left and right in turn, before the gain of the bus; an unknown name makes a new one. Valid during the call. */
    float* (*bus)(void* ctx, const char* name, HaniyaBusState* state);
    void* ctx;
} HaniyaMixBlock;

typedef struct HaniyaMixerDesc {
    uint32_t struct_size;
    const char* name;
    void (*mix)(void* user, const HaniyaMixBlock* block);
    void* user;
} HaniyaMixerDesc;

typedef struct HaniyaHostApi {
    uint32_t abi_version;
    uint32_t struct_size;
    int32_t (*register_ts_function)(void* host, const HaniyaTsFnDesc* desc, HaniyaExtError* err);
    int32_t (*register_operator)(void* host, const HaniyaOperatorDesc* desc, HaniyaExtError* err);
    int32_t (*register_system)(void* host, const HaniyaSystemDesc* desc, HaniyaExtError* err);
    int32_t (*register_importer)(void* host, const HaniyaImporterDesc* desc, HaniyaExtError* err);
    int32_t (*register_gpu_operator)(void* host, const HaniyaGpuOperatorDesc* desc, HaniyaExtError* err);
    int32_t (*register_event)(void* host, const HaniyaEventDesc* desc, HaniyaExtError* err);
    int32_t (*register_mixer)(void* host, const HaniyaMixerDesc* desc, HaniyaExtError* err);
    void (*log)(void* host, int32_t level, const char* message);
    void* host_ctx;
} HaniyaHostApi;

typedef struct HaniyaExtensionDesc {
    uint32_t struct_size;
    const char* name;
    const char* version;
    const char* license;
    void* state;            /* Opaque extension state passed back to unregister(state). */
} HaniyaExtensionDesc;

/* Required exported symbol: "haniya_extension_abi", returning HANIYA_EXT_ABI_VERSION. It is asked before
   anything else is called, so an extension built for another engine is refused by name instead of
   crashing. haniya/ext.hpp exports it; C sources write HANIYA_EXT_DECLARE_ABI once. */
typedef uint32_t (*HaniyaExtensionAbiFn)(void);
#define HANIYA_EXT_DECLARE_ABI \
    HANIYA_EXT_EXPORT uint32_t haniya_extension_abi(void) { return HANIYA_EXT_ABI_VERSION; }

/* Required exported symbol: "haniya_extension_register". Return HANIYA_EXT_OK (0) on success. */
typedef int32_t (*HaniyaExtensionRegisterFn)(
    const HaniyaHostApi* host, HaniyaExtensionDesc* out_desc, HaniyaExtError* err);

/* Optional exported symbol: "haniya_extension_unregister". Called before unloading the library. */
typedef void (*HaniyaExtensionUnregisterFn)(void* state);

/* Optional exported symbol: "haniya_extension_vulkan". Returns count descriptions that stay valid while the library is
   loaded. It is asked before the device exists and before the extension is registered. */
typedef const HaniyaVulkanDesc* (*HaniyaExtensionVulkanFn)(uint32_t* count);

#ifdef __cplusplus
}
#endif
#endif
