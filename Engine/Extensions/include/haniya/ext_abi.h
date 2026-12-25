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

#define HANIYA_EXT_ABI_VERSION 5u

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

/* 2. Content: what operators and importers produce, and what operators take. Every function returns a HaniyaExtStatus;
   the first failure also fails the operator or importer. Indices count from 0 in the order of the calls. */
typedef enum HaniyaContentKind {
    HANIYA_CONTENT_MODEL = 0,
    HANIYA_CONTENT_IMAGE = 1,
    HANIYA_CONTENT_SOUND = 2,
    HANIYA_CONTENT_FONT = 3,
    HANIYA_CONTENT_DATA = 4,    /* Bytes that mean something to the extension or the scripts that read them. */
    HANIYA_CONTENT_ANY = 5      /* Only for what an operator takes. */
} HaniyaContentKind;

/* A number says how many bits each channel has; F is a float, UI and I are integers, the others go from 0 to 1. */
typedef enum HaniyaPixelFormat {
    HANIYA_PIXEL_RGBA8 = 0, HANIYA_PIXEL_R8 = 1, HANIYA_PIXEL_RG8 = 2,
    HANIYA_PIXEL_RGBA16F = 3, HANIYA_PIXEL_RGBA32F = 4, HANIYA_PIXEL_R16F = 5, HANIYA_PIXEL_R32F = 6,
    HANIYA_PIXEL_RG16F = 8, HANIYA_PIXEL_RG32F = 9, HANIYA_PIXEL_RG11B10F = 10, HANIYA_PIXEL_RGB10A2 = 11,
    HANIYA_PIXEL_R16 = 12, HANIYA_PIXEL_RG16 = 13, HANIYA_PIXEL_RGBA16 = 14,
    HANIYA_PIXEL_R8UI = 15, HANIYA_PIXEL_RG8UI = 16, HANIYA_PIXEL_RGBA8UI = 17,
    HANIYA_PIXEL_R16UI = 18, HANIYA_PIXEL_RG16UI = 19, HANIYA_PIXEL_RGBA16UI = 20,
    HANIYA_PIXEL_R32UI = 21, HANIYA_PIXEL_RG32UI = 22, HANIYA_PIXEL_RGBA32UI = 23,
    HANIYA_PIXEL_R8I = 24, HANIYA_PIXEL_RG8I = 25, HANIYA_PIXEL_RGBA8I = 26,
    HANIYA_PIXEL_R16I = 27, HANIYA_PIXEL_RG16I = 28, HANIYA_PIXEL_RGBA16I = 29,
    HANIYA_PIXEL_R32I = 30, HANIYA_PIXEL_RG32I = 31, HANIYA_PIXEL_RGBA32I = 32,
    /* Blocks of 4 x 4 texels. An S has values from -1 to 1. */
    HANIYA_PIXEL_BC1 = 33, HANIYA_PIXEL_BC2 = 34, HANIYA_PIXEL_BC3 = 35, HANIYA_PIXEL_BC4 = 36, HANIYA_PIXEL_BC4S = 37,
    HANIYA_PIXEL_BC5 = 38, HANIYA_PIXEL_BC5S = 39, HANIYA_PIXEL_BC6H = 40, HANIYA_PIXEL_BC6HS = 41, HANIYA_PIXEL_BC7 = 42
} HaniyaPixelFormat;

typedef enum HaniyaImageUsage {
    HANIYA_IMAGE_COLOR = 0,     /* sRGB for formats of 8 bits and blocks, linear for the others. */
    HANIYA_IMAGE_DATA = 1,
    HANIYA_IMAGE_NORMAL = 2
} HaniyaImageUsage;

typedef enum HaniyaImageDimension { HANIYA_IMAGE_2D = 0, HANIYA_IMAGE_CUBE = 1, HANIYA_IMAGE_ARRAY = 2, HANIYA_IMAGE_VOLUME = 3 } HaniyaImageDimension;
typedef enum HaniyaWrap { HANIYA_WRAP_REPEAT = 0, HANIYA_WRAP_CLAMP = 1, HANIYA_WRAP_MIRROR = 2 } HaniyaWrap;
typedef enum HaniyaFilter { HANIYA_FILTER_LINEAR = 0, HANIYA_FILTER_NEAREST = 1, HANIYA_FILTER_CRISP = 2 } HaniyaFilter;
typedef enum HaniyaMipmaps { HANIYA_MIPMAPS_USUAL = 0, HANIYA_MIPMAPS_ALWAYS = 1, HANIYA_MIPMAPS_NEVER = 2 } HaniyaMipmaps;

typedef enum HaniyaTopology {
    HANIYA_TRIANGLES = 0,
    HANIYA_LINES = 1,
    HANIYA_POINTS = 2
} HaniyaTopology;

typedef struct HaniyaImageDesc {
    uint32_t struct_size;
    const char* name;           /* Optional. */
    uint32_t width, height;
    uint32_t format;            /* HaniyaPixelFormat */
    uint32_t usage;             /* HaniyaImageUsage */
    const void* pixels;         /* Rows from the top, without gaps, layer after layer. */
    /* Zeros below are a flat picture that repeats and is smoothed. */
    uint32_t dimension;         /* HaniyaImageDimension */
    uint32_t layers;            /* 6 of a cube; the depth of a volume. */
    uint32_t wrap_u, wrap_v;    /* HaniyaWrap */
    uint32_t filter;            /* HaniyaFilter */
    uint32_t mipmaps;           /* HaniyaMipmaps */
    const float* frame_seconds; /* How long each frame of an animation shows. */
    uint32_t frame_count;
    uint32_t frame_columns;     /* Of frames beside each other in one picture; 0 when they are layers. */
} HaniyaImageDesc;

typedef struct HaniyaMaterialDesc {
    uint32_t struct_size;
    const char* name;           /* Optional. */
    float base_color[4];
    float metallic, roughness;
    float emissive[3];
    uint32_t alpha;             /* 0 opaque, 1 mask, 2 blend */
    float cutoff;
    uint32_t double_sided, unlit;
    /* Image indices, or -1. */
    int32_t base_color_image, normal_image, metallic_roughness_image, occlusion_image, emissive_image;
    /* 0, or 1 + an earlier material, whose clear coat, shader and whatever else is not said here this one has too. */
    uint32_t like;
} HaniyaMaterialDesc;

typedef struct HaniyaNodeDesc {
    uint32_t struct_size;
    const char* name;           /* Optional. */
    int32_t parent;             /* An earlier node, or -1. */
    float matrix[16];           /* Column-major, relative to the parent. */
    const uint32_t* meshes;     /* Earlier meshes that it shows. Many nodes may show the same one. */
    uint32_t mesh_count;
} HaniyaNodeDesc;

typedef struct HaniyaSubmesh {
    uint32_t first_index, index_count;
    int32_t material;           /* A material index, or -1 for a plain one. */
} HaniyaSubmesh;

/* Values for shaders of the project, which read them by their name. */
typedef struct HaniyaVertexValues {
    const char* name;
    uint32_t components;        /* 1 to 4 for each vertex */
    const float* values;
} HaniyaVertexValues;

typedef struct HaniyaMeshDesc {
    uint32_t struct_size;
    const char* name;           /* Optional. */
    uint32_t topology;          /* HaniyaTopology */
    uint32_t vertex_count, index_count;
    const uint32_t* indices;
    const float* positions;     /* xyz. The others may be NULL. */
    const float* normals;       /* xyz; computed for triangles when NULL. */
    const float* tangents;      /* xyzw */
    const float* uvs;           /* xy */
    const float* uvs1;          /* xy, the second set */
    const float* colors;        /* rgba, linear */
    int32_t material;           /* A material index, or -1 for a plain one. */
    int32_t node;               /* The node that shows it, -1 for one of its own, or HANIYA_LATER for nodes that will name it. */
    const HaniyaSubmesh* parts; /* Optional: which indices have which material, instead of `material`. */
    uint32_t part_count;
    const HaniyaVertexValues* values;   /* Optional. */
    uint32_t value_count;
} HaniyaMeshDesc;
#define HANIYA_LATER (-2)

typedef struct HaniyaSoundDesc {
    uint32_t struct_size;
    uint32_t sample_rate, channels;
    uint64_t frames;
    const float* samples;       /* Interleaved; full scale is 1. */
    uint64_t loop_first, loop_last;     /* Frames between which it repeats; without a loop both are 0. */
} HaniyaSoundDesc;

/* A character as outlines, or as a picture from which the engine makes them. Units are those of the font, y goes up from
   the line that letters stand on. */
typedef struct HaniyaGlyph {
    uint32_t character;         /* In Unicode, or HANIYA_NO_CHARACTER for what stands for characters that the font lacks. */
    float advance;              /* To the next character. */
    const float* points;        /* xy of closed contours, with the inside on the right. */
    const uint8_t* controls;    /* Optional: nonzero for points beside a quadratic curve, as in TrueType. */
    const uint32_t* contours;   /* How many points each has. */
    uint32_t contour_count;
    const float* picture;       /* Rows from the top. More than one half is inside; distances give smooth edges. */
    uint32_t picture_width, picture_height;
    float picture_x, picture_y; /* Where its top left corner goes, */
    float picture_scale;        /* and the size of a texel. */
} HaniyaGlyph;
#define HANIYA_NO_CHARACTER 0xffffffffu

typedef struct HaniyaKerning {
    uint32_t first, second;     /* Characters */
    float amount;               /* Added to the advance of the first; negative brings them closer. */
} HaniyaKerning;

typedef struct HaniyaFontDesc {
    uint32_t struct_size;
    const char* family;         /* Optional. */
    float units_per_em;         /* The height that a font size stands for. */
    float ascender, descender;  /* Of a line, above and below that letters stand on; the latter is negative. */
    const HaniyaGlyph* glyphs;
    uint32_t glyph_count;
    const HaniyaKerning* kernings;
    uint32_t kerning_count;
} HaniyaFontDesc;

/* What an operator is given. Only what its kind has is there; all of it stays valid until the operator returns. */
typedef struct HaniyaContentView {
    uint32_t struct_size;
    uint32_t kind;              /* HaniyaContentKind */
    const HaniyaImageDesc* images;          /* One of a picture; of a model those of its materials. */
    uint32_t image_count;
    const HaniyaMaterialDesc* materials;    /* What a description does not say, `keep` retains. */
    uint32_t material_count;
    const HaniyaMeshDesc* meshes;           /* `node` is HANIYA_LATER: */
    uint32_t mesh_count;
    const HaniyaNodeDesc* nodes;            /* these say what they show. Parents come before children. */
    uint32_t node_count;
    const HaniyaSoundDesc* sound;
    const void* font;                       /* A TrueType or OpenType file, */
    size_t font_size;
    uint32_t font_face;                     /* and which font of a collection. */
    const void* data;                       /* Of HANIYA_CONTENT_DATA, */
    size_t data_size;
    const char* data_type;                  /* and what they are, as whoever made them says. */
    /* Four floats for each texel of an image, whatever its format: as a shader reads them, but colours stay as they are stored. */
    int32_t (*texels)(void* ctx, uint32_t image, float* rgba);
    void* ctx;
} HaniyaContentView;

typedef enum HaniyaContentPart { HANIYA_PART_IMAGE = 0, HANIYA_PART_MATERIAL = 1, HANIYA_PART_MESH = 2 } HaniyaContentPart;

typedef struct HaniyaContentOutput {
    uint32_t struct_size;
    void* ctx;
    /* out_index may be NULL. */
    int32_t (*image)(void* ctx, const HaniyaImageDesc* desc, uint32_t* out_index);
    /* An image file in memory, in any format the engine or an extension reads. */
    int32_t (*encoded_image)(void* ctx, const char* name, const void* bytes, size_t size, uint32_t usage, uint32_t* out_index);
    int32_t (*material)(void* ctx, const HaniyaMaterialDesc* desc, uint32_t* out_index);
    int32_t (*node)(void* ctx, const HaniyaNodeDesc* desc, uint32_t* out_index);
    int32_t (*mesh)(void* ctx, const HaniyaMeshDesc* desc, uint32_t* out_index);
    int32_t (*sound)(void* ctx, const HaniyaSoundDesc* desc);
    int32_t (*font)(void* ctx, const HaniyaFontDesc* desc);
    /* A font file in memory, in any format the engine or an extension reads. */
    int32_t (*encoded_font)(void* ctx, const char* name, const void* bytes, size_t size, uint32_t face);
    /* The bytes of HANIYA_CONTENT_DATA. type is for messages when something else is given: "physics-jolt collision". */
    int32_t (*data)(void* ctx, const char* type, const void* bytes, size_t size);
    /* Hands on a HaniyaContentPart of an input with all that it has: a material with its images, a mesh with its materials
       and for nodes that will name it. Asked for the same again, it gives the same index. */
    int32_t (*keep)(void* ctx, uint32_t input, uint32_t part, uint32_t index, uint32_t* out_index);
    /* Hands on a whole model with its nodes, lights and all, below a new node with this place. Placing it again shares its
       meshes. */
    int32_t (*keep_model)(void* ctx, uint32_t input, const HaniyaNodeDesc* place, uint32_t* out_node);
    /* Something that was left out or reduced, and where. Strict imports fail on it. */
    int32_t (*loss)(void* ctx, const char* where, const char* what);
} HaniyaContentOutput;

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

/* Where something is in the world, with all of its parents. */
typedef struct HaniyaPose {
    float position[3];
    float rotation[4];          /* xyzw */
    float scale[3];
} HaniyaPose;

/* A mesh that an entity shows. */
typedef struct HaniyaShown {
    uint32_t struct_size;
    uint64_t entity;
    uint64_t mesh;              /* For geometry. */
    uint64_t version;           /* Another number when the mesh was changed. */
    float matrix[16];           /* Column-major, from the mesh to the world. */
} HaniyaShown;
typedef int32_t (*HaniyaShownFn)(void* user, const HaniyaShown* shown);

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
    /* What people call an entity, for messages: "yard/tower2" and the line of the code that made it. */
    int32_t (*name)(void* ctx, uint64_t entity, HaniyaText* out);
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

typedef struct HaniyaHostApi {
    uint32_t abi_version;
    uint32_t struct_size;
    int32_t (*register_ts_function)(void* host, const HaniyaTsFnDesc* desc, HaniyaExtError* err);
    int32_t (*register_operator)(void* host, const HaniyaOperatorDesc* desc, HaniyaExtError* err);
    int32_t (*register_system)(void* host, const HaniyaSystemDesc* desc, HaniyaExtError* err);
    int32_t (*register_importer)(void* host, const HaniyaImporterDesc* desc, HaniyaExtError* err);
    int32_t (*register_gpu_operator)(void* host, const HaniyaGpuOperatorDesc* desc, HaniyaExtError* err);
    int32_t (*register_event)(void* host, const HaniyaEventDesc* desc, HaniyaExtError* err);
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
