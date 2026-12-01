// SPDX-License-Identifier: GPL-3.0-or-later
#include "gfx.hpp"
#include "gpu.hpp"
#include "../generated/shaders_spv.hpp"

#include <vector>

namespace fg {

namespace {

VkDescriptorSetLayout makeSamplerLayout(VkDevice device, uint32_t count) {
    std::vector<VkDescriptorSetLayoutBinding> b(count);
    for (uint32_t i = 0; i < count; i++) {
        b[i] = VkDescriptorSetLayoutBinding{
            .binding = i,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        };
    }
    const VkDescriptorSetLayoutCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = count,
        .pBindings = b.data(),
    };
    VkDescriptorSetLayout l = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(device, &ci, nullptr, &l) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return l;
}

VkPipelineLayout makeLayout(VkDevice device, VkDescriptorSetLayout setLayout) {
    const VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PresentPush)};
    const VkPipelineLayoutCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &setLayout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pcr,
    };
    VkPipelineLayout l = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(device, &ci, nullptr, &l) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return l;
}

} // namespace

VkPipeline makeFullscreenPipeline(VkDevice device, VkPipelineCache cache, VkRenderPass rp,
                                  VkPipelineLayout layout, VkShaderModule vs, VkShaderModule fs) {
    const VkPipelineShaderStageCreateInfo stages[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main"},
    };
    const VkPipelineVertexInputStateCreateInfo vi{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    const VkPipelineInputAssemblyStateCreateInfo ia{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    const VkPipelineViewportStateCreateInfo vp{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1};
    const VkPipelineRasterizationStateCreateInfo rs{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1.0F};
    const VkPipelineMultisampleStateCreateInfo ms{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    const VkPipelineColorBlendAttachmentState cba{
        .blendEnable = VK_FALSE,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
    const VkPipelineColorBlendStateCreateInfo cb{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &cba};
    const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    const VkPipelineDynamicStateCreateInfo ds{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 2,
        .pDynamicStates = dyn};
    const VkGraphicsPipelineCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2,
        .pStages = stages,
        .pVertexInputState = &vi,
        .pInputAssemblyState = &ia,
        .pViewportState = &vp,
        .pRasterizationState = &rs,
        .pMultisampleState = &ms,
        .pColorBlendState = &cb,
        .pDynamicState = &ds,
        .layout = layout,
        .renderPass = rp,
        .subpass = 0,
    };
    VkPipeline p = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(device, cache, 1, &ci, nullptr, &p) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return p;
}

bool GfxPipelines::init(VkDevice dev, VkPipelineCache cache, VkRenderPass renderPass,
                        std::string& err) {
    destroy();
    device = dev;
    sampler = makeLinearClampSampler(device);
    blitSetLayout = makeSamplerLayout(device, 1);
    warpSetLayout = makeSamplerLayout(device, 3);
    if (!sampler || !blitSetLayout || !warpSetLayout) {
        err = "gfx: sampler/set layout";
        destroy();
        return false;
    }
    blitLayout = makeLayout(device, blitSetLayout);
    warpLayout = makeLayout(device, warpSetLayout);
    if (!blitLayout || !warpLayout) {
        err = "gfx: pipeline layout";
        destroy();
        return false;
    }
    VkShaderModule vs = makeShaderModule(device, spv::fullscreen_vert, sizeof(spv::fullscreen_vert));
    VkShaderModule bfs = makeShaderModule(device, spv::blit_frag, sizeof(spv::blit_frag));
    VkShaderModule wfs = makeShaderModule(device, spv::warp_frag, sizeof(spv::warp_frag));
    if (vs && bfs && wfs) {
        blit = makeFullscreenPipeline(device, cache, renderPass, blitLayout, vs, bfs);
        warp = makeFullscreenPipeline(device, cache, renderPass, warpLayout, vs, wfs);
    }
    if (vs) vkDestroyShaderModule(device, vs, nullptr);
    if (bfs) vkDestroyShaderModule(device, bfs, nullptr);
    if (wfs) vkDestroyShaderModule(device, wfs, nullptr);
    if (!blit || !warp) {
        err = "gfx: graphics pipeline";
        destroy();
        return false;
    }
    return true;
}

void GfxPipelines::destroy() {
    if (device == VK_NULL_HANDLE)
        return;
    if (blit) vkDestroyPipeline(device, blit, nullptr);
    if (warp) vkDestroyPipeline(device, warp, nullptr);
    if (blitLayout) vkDestroyPipelineLayout(device, blitLayout, nullptr);
    if (warpLayout) vkDestroyPipelineLayout(device, warpLayout, nullptr);
    if (blitSetLayout) vkDestroyDescriptorSetLayout(device, blitSetLayout, nullptr);
    if (warpSetLayout) vkDestroyDescriptorSetLayout(device, warpSetLayout, nullptr);
    if (sampler) vkDestroySampler(device, sampler, nullptr);
    blit = warp = VK_NULL_HANDLE;
    blitLayout = warpLayout = VK_NULL_HANDLE;
    blitSetLayout = warpSetLayout = VK_NULL_HANDLE;
    sampler = VK_NULL_HANDLE;
    device = VK_NULL_HANDLE;
}

VkDescriptorSet GfxPipelines::makeBlitSet(VkDescriptorPool pool, VkImageView view,
                                          VkImageLayout layout) const {
    VkDescriptorSet set = VK_NULL_HANDLE;
    const VkDescriptorSetAllocateInfo ai{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &blitSetLayout,
    };
    if (vkAllocateDescriptorSets(device, &ai, &set) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    const VkDescriptorImageInfo info{sampler, view, layout};
    const VkWriteDescriptorSet w = writeSampled(set, 0, &info);
    vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
    return set;
}

VkDescriptorSet GfxPipelines::makeWarpSet(VkDescriptorPool pool, VkImageView prev,
                                          VkImageView cur, VkImageView flow) const {
    VkDescriptorSet set = VK_NULL_HANDLE;
    const VkDescriptorSetAllocateInfo ai{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool,
        .descriptorSetCount = 1,
        .pSetLayouts = &warpSetLayout,
    };
    if (vkAllocateDescriptorSets(device, &ai, &set) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    const VkDescriptorImageInfo i0{sampler, prev, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo i1{sampler, cur, VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo i2{sampler, flow, VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet w[3] = {writeSampled(set, 0, &i0), writeSampled(set, 1, &i1),
                                       writeSampled(set, 2, &i2)};
    vkUpdateDescriptorSets(device, 3, w, 0, nullptr);
    return set;
}

} // namespace fg
