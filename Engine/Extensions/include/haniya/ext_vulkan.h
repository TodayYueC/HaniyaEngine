#ifndef HANIYA_EXT_VULKAN_H
#define HANIYA_EXT_VULKAN_H
/* The engine's own Vulkan 1.3 device for native extensions: for hardware ray tracing, mesh shaders, vendor libraries and
   whatever else the engine does not wrap. Optional; needs the Vulkan headers. An extension exports

     static const HaniyaVulkanDesc parts[] = {{ sizeof(HaniyaVulkanDesc), "grass", ... }};
     HANIYA_EXT_EXPORT const HaniyaVulkanDesc* haniya_extension_vulkan(uint32_t* count) { *count = 1; return parts; }

   and a pass { name: "grass", native: "grass" } of ctx.setRenderPipeline runs its record function. Such a pass has its place
   among the others and names what it uses (textures, storageTextures, buffers, outputs, depthTarget) like them. The engine
   puts images into the layouts given below and separates the pass from the work around it. */
#include <haniya/ext_abi.h>
#include <stddef.h>
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES    /* Take functions from get_device_proc: nothing links the loader. */
#endif
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

/* { HANIYA_VULKAN_FEATURE(VkPhysicalDeviceRayQueryFeaturesKHR, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, rayQuery) }
   Features of Vulkan 1.0 are features.<name> of VkPhysicalDeviceFeatures2; those that became part of 1.1 to 1.3 are in
   VkPhysicalDeviceVulkan11Features and its successors. */
#define HANIYA_VULKAN_FEATURE(structure, type, field) \
    { #structure "." #field, (uint32_t)(type), (uint32_t)sizeof(structure), (uint32_t)offsetof(structure, field) }

struct HaniyaVulkanDevice {
    uint32_t struct_size;
    uint32_t reserved;
    VkInstance instance;
    VkPhysicalDevice physical_device;
    VkDevice device;
    PFN_vkGetInstanceProcAddr get_instance_proc;
    PFN_vkGetDeviceProcAddr get_device_proc;
    /* Passes are recorded for `queue`, which draws and computes. The others are the same one where the GPU has no such queue. */
    VkQueue queue, compute_queue, transfer_queue;
    uint32_t queue_family, compute_family, transfer_family;
    uint32_t reserved2;
    /* Every texture, sampler, buffer and storage image of the game, as descriptor set 0 with the bindings 0 to 3; `slot`
       below is the index in it. */
    VkDescriptorSetLayout table_layout;
    VkDescriptorSet table;
    void* engine;
    /* Around every vkQueueSubmit2 of the extension or of a library it uses, for the engine submits to the same queues. */
    void (*lock_queues)(void* engine);
    void (*unlock_queues)(void* engine);
};

typedef struct HaniyaVulkanImage {
    VkImage image;
    VkImageView view;           /* Of all levels and layers; for an output, of what is drawn into. */
    VkFormat format;
    VkImageLayout layout;       /* During the pass. It has to be the same again when record returns. */
    uint32_t width, height, layers, mips, samples;
    uint32_t slot;              /* In the table, or UINT32_MAX. */
} HaniyaVulkanImage;

typedef struct HaniyaVulkanBuffer {
    VkBuffer buffer;
    VkDeviceSize size;
    VkDeviceAddress address;    /* 0 unless mesh_usage or buffer_usage has VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT. */
    uint32_t slot;              /* In the table. */
    uint32_t reserved;
} HaniyaVulkanBuffer;

/* A mesh on the GPU. One that the game rewrites keeps its id and gets another version. */
typedef struct HaniyaVulkanMesh {
    uint64_t id, version;
    HaniyaVulkanBuffer buffer;        /* Vertices. */
    HaniyaVulkanBuffer index_buffer;  /* Small meshes share one. */
    VkDeviceSize index_offset;
    VkDeviceSize position_offset;
    uint32_t position_stride;
    VkFormat position_format;
    uint32_t vertex_count, index_count;
    VkIndexType index_type;
    VkPrimitiveTopology topology;
} HaniyaVulkanMesh;

/* What one entity shows with one material. */
typedef struct HaniyaVulkanInstance {
    uint64_t entity;            /* As in TS. */
    uint32_t mesh;              /* Index into HaniyaVulkanScene.meshes. */
    uint32_t first_index, index_count;
    uint32_t material_slot;     /* Of the mesh. */
    float transform[12];        /* Three rows of four, as in VkTransformMatrixKHR. */
    float params[4];            /* MeshInstance.params */
    uint32_t layers;
    uint32_t flags;             /* 1: casts shadows, 2: blended, 4: drawn on the canvas */
} HaniyaVulkanInstance;

typedef struct HaniyaVulkanScene {
    const HaniyaVulkanMesh* meshes;
    const HaniyaVulkanInstance* instances;  /* All of the frame, whether a camera sees them or not. */
    uint32_t mesh_count, instance_count;
} HaniyaVulkanScene;

struct HaniyaVulkanPass {
    uint32_t struct_size;
    /* A pass of kind "graphics" (the default) has begun dynamic rendering into its outputs and depthTarget: bind a pipeline
       and draw. One of kind "compute" has not, and may record anything. 1 or 0. */
    uint32_t rendering;
    const HaniyaVulkanDevice* device;
    const char* name;
    VkCommandBuffer commands;   /* In the recording state, and to be left in it. */
    uint64_t frame;             /* Of the picture. The same one can be drawn more than once. */
    float time;                 /* In seconds, between steps too. */
    uint32_t width, height;     /* Of the outputs, or of the picture. */
    uint32_t has_camera;
    /* The camera, as pass.camera or viewIndex say, otherwise the first. Column-major; clip space has y up and depth 0 to 1,
       and the viewport of a graphics pass is set to match. */
    float view_projection[16];
    float eye[3];
    float reserved;
    /* By the names of the pass: its textures, storageTextures and outputs; "color" for the output of a pass without names
       for them, "depth" for the depthTarget. */
    int32_t (*image)(void* ctx, const char* name, HaniyaVulkanImage* out, HaniyaExtError* err);
    int32_t (*buffer)(void* ctx, const char* name, HaniyaVulkanBuffer* out, HaniyaExtError* err);
    int32_t (*uniform)(void* ctx, const char* name, HaniyaBufferView* out, HaniyaExtError* err);  /* 32-bit numbers. */
    int32_t (*scene)(void* ctx, HaniyaVulkanScene* out, HaniyaExtError* err);  /* Valid until record returns. */
    /* Calls run once the GPU is done with everything recorded so far: for objects that this pass replaced. Not after stop;
       what is left then runs before it. */
    void (*later)(void* ctx, void (*run)(void* user), void* user);
    void* ctx;
};

#ifdef __cplusplus
}
#endif
#endif
