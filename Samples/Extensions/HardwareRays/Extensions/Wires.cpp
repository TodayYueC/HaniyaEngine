// The triangles of meshes as lines, straight from the engine's own vertex and index buffers.
#include "HardwareRays.hpp"
#include "wires.spv.h"
#include <iterator>
#include <map>
#include <tuple>

struct Wires {
    const HaniyaVulkanDevice& device;
    Functions f;
    VkShaderModule code{};
    VkPipelineLayout layout{};
    std::map<std::tuple<VkFormat, VkFormat, uint32_t, VkFormat>, VkPipeline> pipelines;  // By colour, depth, samples and positions.

    ~Wires() {
        for (const auto& [key, pipeline] : pipelines) f.vkDestroyPipeline(device.device, pipeline, nullptr);
        f.vkDestroyPipelineLayout(device.device, layout, nullptr);
        f.vkDestroyShaderModule(device.device, code, nullptr);
    }

    VkPipeline pipeline(VkFormat color, VkFormat depth, uint32_t samples, VkFormat positions) {
        auto& made = pipelines[{color, depth, samples, positions}];
        if (made) return made;
        VkPipelineShaderStageCreateInfo stages[2]{};
        for (int i = 0; i < 2; ++i) {
            stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
            stages[i].module = code;
            stages[i].pName = i ? "wireFragment" : "wireVertex";
        }
        const VkVertexInputBindingDescription binding{0, 0, VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription position{0, 0, positions, 0};
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = input.vertexAttributeDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.pVertexAttributeDescriptions = &position;
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_LINE;
        raster.lineWidth = 1;
        raster.depthBiasEnable = VK_TRUE;  // Lines lie on the surfaces they belong to.
        raster.depthBiasConstantFactor = -40;
        raster.depthBiasSlopeFactor = -1;
        VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = static_cast<VkSampleCountFlagBits>(samples);
        VkPipelineDepthStencilStateCreateInfo test{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        test.depthTestEnable = depth != VK_FORMAT_UNDEFINED;
        test.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = 15;
        VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blending.attachmentCount = 1;
        blending.pAttachments = &blend;
        const VkDynamicState moving[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 3, moving};
        VkPipelineRenderingCreateInfo targets{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        targets.colorAttachmentCount = 1;
        targets.pColorAttachmentFormats = &color;
        targets.depthAttachmentFormat = depth;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &targets};
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &multisample;
        info.pDepthStencilState = &test;
        info.pColorBlendState = &blending;
        info.pDynamicState = &dynamic;
        info.layout = layout;
        check(f.vkCreateGraphicsPipelines(device.device, VK_NULL_HANDLE, 1, &info, nullptr, &made), "vkCreateGraphicsPipelines");
        return made;
    }
};

Wires* startWires(const HaniyaVulkanDevice& d) {
    auto* w = new Wires{d, Functions(d)};
    const VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof wiresCode, wiresCode};
    check(w->f.vkCreateShaderModule(d.device, &code, nullptr, &w->code), "vkCreateShaderModule");
    const VkPushConstantRange constants{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &constants;
    check(w->f.vkCreatePipelineLayout(d.device, &layout, nullptr, &w->layout), "vkCreatePipelineLayout");
    return w;
}

void stopWires(Wires* wires) { delete wires; }

void recordWires(Wires& w, const HaniyaVulkanPass& pass) {
    if (!pass.has_camera) return;
    const auto world = ask<HaniyaVulkanScene>([&](auto* out, auto* err) { return pass.scene(pass.ctx, out, err); });
    const auto color = ask<HaniyaVulkanImage>([&](auto* out, auto* err) { return pass.image(pass.ctx, "color", out, err); });
    const auto depth = ask<HaniyaVulkanImage>([&](auto* out, auto* err) { return pass.image(pass.ctx, "depth", out, err); });
    const auto ink = ask<HaniyaBufferView>([&](auto* out, auto* err) { return pass.uniform(pass.ctx, "color", out, err); });
    const auto layers = ask<HaniyaBufferView>([&](auto* out, auto* err) { return pass.uniform(pass.ctx, "layers", out, err); });
    if (ink.count != 4 || ink.dtype != HANIYA_DTYPE_F32 || layers.dtype != HANIYA_DTYPE_U32) throw std::runtime_error("wires take the uniforms color: vec4 and layers: uint");
    VkPipeline bound{};
    for (uint32_t i = 0; i < world.instance_count; ++i) {
        const auto& item = world.instances[i];
        const auto& mesh = world.meshes[item.mesh];
        if (item.flags & 4 || !(item.layers & *static_cast<const uint32_t*>(layers.data)) || mesh.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST) continue;
        const auto pipeline = w.pipeline(color.format, depth.format, color.samples, mesh.position_format);
        if (std::exchange(bound, pipeline) != pipeline) w.f.vkCmdBindPipeline(pass.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        float constants[20]{};
        for (int column = 0; column < 4; ++column)
            for (int row = 0; row < 4; ++row)
                for (int k = 0; k < 4; ++k) constants[column * 4 + row] += pass.view_projection[k * 4 + row] * (k < 3 ? item.transform[k * 4 + column] : column == 3 ? 1.0f : 0.0f);
        std::copy_n(static_cast<const float*>(ink.data), 4, constants + 16);
        w.f.vkCmdPushConstants(pass.commands, w.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof constants, constants);
        const VkDeviceSize stride = mesh.position_stride;
        w.f.vkCmdBindVertexBuffers2(pass.commands, 0, 1, &mesh.buffer.buffer, &mesh.position_offset, nullptr, &stride);
        w.f.vkCmdBindIndexBuffer(pass.commands, mesh.index_buffer.buffer, mesh.index_offset, mesh.index_type);
        w.f.vkCmdDrawIndexed(pass.commands, item.index_count, 1, item.first_index, 0, 0);
    }
}
