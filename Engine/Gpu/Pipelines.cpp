// Graphics and compute pipelines.
#include "Internal.hpp"

#include <algorithm>
#include <bit>

namespace haniya::gpu {
using namespace detail;

namespace {
Result<VkShaderModule> shaderModule(Device::Impl& d, const ShaderStage& stage, const std::string& where) {
    if (stage.spirv.empty())
        return Error{ErrorCode::InvalidValue, where, "SPIR-V is required for every stage"};
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = stage.spirv.size_bytes();
    info.pCode = stage.spirv.data();
    VkShaderModule module = VK_NULL_HANDLE;
    if (VkResult r = d.vk.vkCreateShaderModule(d.device, &info, nullptr, &module); r != VK_SUCCESS)
        return vkError(where, "vkCreateShaderModule", r);
    return module;
}

std::optional<Error> checkConstants(std::uint32_t bytes, const std::string& where) {
    if (bytes > 128 || bytes % 4 != 0)
        return Error{ErrorCode::OutOfRange, where, "push constants must be a multiple of 4 and at most 128 bytes"};
    return std::nullopt;
}
}

Result<PipelineHandle> Device::createPipeline(const GraphicsPipelineDesc& desc) {
    auto& d = *impl_;
    auto where = "pipeline." + (desc.label.empty() ? std::string("unnamed") : desc.label);
    if (desc.vertex.spirv.empty() || desc.fragment.spirv.empty())
        return Error{ErrorCode::InvalidValue, where, "vertex and fragment SPIR-V are required"};
    if (auto e = checkConstants(desc.pushConstantBytes, where))
        return *e;
    if (desc.colors.empty() && !desc.depth)
        return Error{ErrorCode::InvalidValue, where, "a pipeline needs at least one colour or depth format"};
    for (Format f : desc.colors)
        if (isDepth(f))
            return Error{ErrorCode::InvalidValue, where, "depth format listed as a colour target"};
    if (desc.depth && !isDepth(*desc.depth))
        return Error{ErrorCode::InvalidValue, where, "depth target has a colour format"};
    if (!std::has_single_bit(desc.samples) || !(d.adapter.sampleCounts & desc.samples))
        return Error{ErrorCode::GpuFeature, where, std::to_string(desc.samples) + " samples; " + d.adapter.name + " has " + sampleCountText(d.adapter.sampleCounts)};
    for (auto& a : desc.attributes)
        if (std::ranges::none_of(desc.bindings, [&](auto& b) { return b.binding == a.binding; }))
            return Error{ErrorCode::InvalidValue, where, "attribute " + std::to_string(a.location) + " uses undeclared binding " + std::to_string(a.binding)};

    auto& vk = d.vk;
    auto vertex = shaderModule(d, desc.vertex, where);
    if (auto* e = std::get_if<Error>(&vertex))
        return *e;
    auto fragment = shaderModule(d, desc.fragment, where);
    if (auto* e = std::get_if<Error>(&fragment)) {
        vk.vkDestroyShaderModule(d.device, std::get<VkShaderModule>(vertex), nullptr);
        return *e;
    }
    VkShaderModule modules[2] = {std::get<VkShaderModule>(vertex), std::get<VkShaderModule>(fragment)};
    const ShaderStage* stages[2] = {&desc.vertex, &desc.fragment};
    VkPipelineShaderStageCreateInfo shaderStages[2]{};
    for (int i = 0; i < 2; ++i) {
        shaderStages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        shaderStages[i].stage = i == 0 ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
        shaderStages[i].module = modules[i];
        shaderStages[i].pName = stages[i]->entry.c_str();
    }
    std::vector<VkVertexInputBindingDescription> bindings;
    for (auto& b : desc.bindings)
        bindings.push_back({b.binding, b.stride, b.perInstance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX});
    std::vector<VkVertexInputAttributeDescription> attributes;
    for (auto& a : desc.attributes)
        attributes.push_back({a.location, a.binding, toVk(a.format), a.offset});
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindings.size());
    input.pVertexBindingDescriptions = bindings.data();
    input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    input.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = desc.topology == Topology::Triangles ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
                      : desc.topology == Topology::TriangleStrip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                      : desc.topology == Topology::Points ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                                                          : VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = desc.cull == Cull::None ? VK_CULL_MODE_NONE : desc.cull == Cull::Back ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_FRONT_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;  // with the flipped viewport, matching the engine's y-up convention
    raster.lineWidth = 1.0f;
    raster.depthBiasEnable = desc.depthBias != 0 || desc.depthBiasSlope != 0;
    raster.depthBiasConstantFactor = desc.depthBias;
    raster.depthBiasSlopeFactor = desc.depthBiasSlope;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = static_cast<VkSampleCountFlagBits>(desc.samples);
    multisample.alphaToCoverageEnable = desc.alphaToCoverage;
    multisample.alphaToOneEnable = desc.alphaToCoverage && d.alphaToOne;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = desc.depth.has_value();
    depth.depthWriteEnable = desc.depth.has_value() && desc.depthWrite;
    depth.depthCompareOp = static_cast<VkCompareOp>(desc.depthCompare);  // CompareOp mirrors VkCompareOp
    std::vector<VkPipelineColorBlendAttachmentState> blends(desc.colors.size());
    for (auto& b : blends) {
        b.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        b.blendEnable = desc.blend != Blend::Opaque && !isInteger(desc.colors[static_cast<std::size_t>(&b - blends.data())]);
        b.colorBlendOp = VK_BLEND_OP_ADD;
        b.alphaBlendOp = VK_BLEND_OP_ADD;
        if (desc.blend == Blend::Multiply) {
            b.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
            b.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            b.srcAlphaBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
            b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        } else {
            b.srcColorBlendFactor = desc.blend == Blend::Premultiplied ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA;
            b.dstColorBlendFactor = desc.blend == Blend::Additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            b.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            b.dstAlphaBlendFactor = desc.blend == Blend::Additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        }
    }
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = static_cast<std::uint32_t>(blends.size());
    blend.pAttachments = blends.data();
    VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_FRONT_FACE};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 3;
    dynamic.pDynamicStates = dynamics;
    std::vector<VkFormat> colorFormats;
    for (Format f : desc.colors)
        colorFormats.push_back(toVk(f));
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = static_cast<std::uint32_t>(colorFormats.size());
    rendering.pColorAttachmentFormats = colorFormats.data();
    rendering.depthAttachmentFormat = desc.depth ? toVk(*desc.depth) : VK_FORMAT_UNDEFINED;

    PipelineObject object;
    object.pushConstantBytes = desc.pushConstantBytes;
    object.colors = desc.colors;
    object.depth = desc.depth;
    object.samples = desc.samples;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering};
    info.stageCount = 2;
    info.pStages = shaderStages;
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = d.layout;
    VkResult r = vk.vkCreateGraphicsPipelines(d.device, d.cache, 1, &info, nullptr, &object.pipeline);
    vk.vkDestroyShaderModule(d.device, modules[0], nullptr);
    vk.vkDestroyShaderModule(d.device, modules[1], nullptr);
    if (r != VK_SUCCESS)
        return vkError(where, "vkCreateGraphicsPipelines", r);
    std::unique_lock guard(d.lock);
    return d.pipelines.add<PipelineHandle>(std::move(object));
}

Result<PipelineHandle> Device::createPipeline(const ComputePipelineDesc& desc) {
    auto& d = *impl_;
    auto where = "pipeline." + (desc.label.empty() ? std::string("unnamed") : desc.label);
    if (auto e = checkConstants(desc.pushConstantBytes, where))
        return *e;
    auto module = shaderModule(d, desc.compute, where);
    if (auto* e = std::get_if<Error>(&module))
        return *e;
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = std::get<VkShaderModule>(module);
    info.stage.pName = desc.compute.entry.c_str();
    info.layout = d.layout;
    PipelineObject object;
    object.compute = true;
    object.pushConstantBytes = desc.pushConstantBytes;
    VkResult r = d.vk.vkCreateComputePipelines(d.device, d.cache, 1, &info, nullptr, &object.pipeline);
    d.vk.vkDestroyShaderModule(d.device, info.stage.module, nullptr);
    if (r != VK_SUCCESS)
        return vkError(where, "vkCreateComputePipelines", r);
    std::unique_lock guard(d.lock);
    return d.pipelines.add<PipelineHandle>(std::move(object));
}

std::optional<Error> Device::destroy(PipelineHandle h) {
    auto& d = *impl_;
    std::unique_lock guard(d.lock);
    auto object = d.pipelines.take(h);
    if (!object)
        return stale("pipeline", "pipeline");
    d.defer(*object, [&d, p = object->pipeline] { d.vk.vkDestroyPipeline(d.device, p, nullptr); });
    d.collect();
    return std::nullopt;
}
}
