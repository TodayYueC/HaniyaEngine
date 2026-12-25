#ifndef HANIYA_EXT_CONTENT_H
#define HANIYA_EXT_CONTENT_H
/* The part of haniya/ext_abi.h that describes content; that header includes it. */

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
    uint32_t bone;              /* 0, or 1 + the joint of the rig that moves it. */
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

/* Which joints of a pose move each vertex. */
typedef struct HaniyaSkin {
    uint32_t per_vertex;        /* How many joints each vertex has room for. */
    const uint16_t* joints;     /* Of `binds`, vertex after vertex, */
    const float* weights;       /* and beside them how much; those of a vertex are made to add up to 1. */
    uint32_t bind_count;
    const uint32_t* binds;      /* Joints of the rig. */
    const float* inverse;       /* For each of them 12 numbers, axes and place: from the mesh at rest to the joint. */
} HaniyaSkin;

/* Another shape: how far the vertices from `first` on move when it is there in full. */
typedef struct HaniyaMorph {
    uint32_t channel;           /* Of the morphs of the rig. */
    uint32_t first, count;
    const float* positions;     /* xyz; the others may be NULL. */
    const float* normals;
    const float* tangents;
} HaniyaMorph;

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
    const HaniyaSkin* skin;     /* Optional. A model with a skin or morphs needs a rig. */
    const HaniyaMorph* morphs;
    uint32_t morph_count;
} HaniyaMeshDesc;
#define HANIYA_LATER (-2)

typedef struct HaniyaPose {
    float position[3];
    float rotation[4];          /* xyzw */
    float scale[3];
} HaniyaPose;

typedef struct HaniyaJoint {
    const char* name;
    int32_t parent;             /* An earlier joint, or -1. */
    HaniyaPose rest;            /* Relative to the parent. */
} HaniyaJoint;

typedef enum HaniyaTrackOf { HANIYA_TRACK_POSITION = 0, HANIYA_TRACK_ROTATION = 1, HANIYA_TRACK_SCALE = 2, HANIYA_TRACK_MORPH = 3 } HaniyaTrackOf;
typedef enum HaniyaBetween { HANIYA_BETWEEN_LINEAR = 0, HANIYA_BETWEEN_STEP = 1, HANIYA_BETWEEN_CUBIC = 2 } HaniyaBetween;

/* What moves one property of a joint, or how much of a shape is there. */
typedef struct HaniyaTrack {
    uint32_t of;                /* HaniyaTrackOf */
    uint32_t between;           /* HaniyaBetween */
    uint32_t index;             /* Of the joint, or of the morph. */
    uint32_t count;
    const float* times;         /* Seconds, growing. */
    const float* values;        /* 3, 4 (xyzw), 3 or 1 for each time. With CUBIC the slope that arrives, the value and the slope that leaves. */
} HaniyaTrack;

typedef struct HaniyaClip {
    const char* name;
    float seconds;
    const HaniyaTrack* tracks;  /* At most one for each property; the others are at rest. */
    uint32_t track_count;
} HaniyaClip;

typedef struct HaniyaRig {
    uint32_t struct_size;
    float base[12];             /* From what joints without a parent stand in to the model: axes and place. */
    const HaniyaJoint* joints;
    uint32_t joint_count;
    const char* const* morphs;  /* Names of shapes, */
    const float* morph_rest;    /* and how much of each is there at rest. */
    uint32_t morph_count;
    const HaniyaClip* clips;
    uint32_t clip_count;
} HaniyaRig;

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
    const HaniyaRig* rig;                   /* Of a model that has one, or NULL. */
} HaniyaContentView;

typedef enum HaniyaContentPart { HANIYA_PART_IMAGE = 0, HANIYA_PART_MATERIAL = 1, HANIYA_PART_MESH = 2, HANIYA_PART_RIG = 3 } HaniyaContentPart;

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
       and for nodes that will name it. Asked for the same again, it gives the same index. The rig has the index 0 and gives that
       of its first joint; meshes that are kept before it lose what bends them. */
    int32_t (*keep)(void* ctx, uint32_t input, uint32_t part, uint32_t index, uint32_t* out_index);
    /* Hands on a whole model with its nodes, lights and all, below a new node with this place. Placing it again shares its
       meshes, unless they bend. */
    int32_t (*keep_model)(void* ctx, uint32_t input, const HaniyaNodeDesc* place, uint32_t* out_node);
    /* The joints, morphs and clips of the model; once. */
    int32_t (*rig)(void* ctx, const HaniyaRig* rig);
    /* Something that was left out or reduced, and where. Strict imports fail on it. */
    int32_t (*loss)(void* ctx, const char* where, const char* what);
} HaniyaContentOutput;
#endif
