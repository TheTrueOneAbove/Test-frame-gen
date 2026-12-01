// SPDX-License-Identifier: GPL-3.0-or-later
#include "upscaler.hpp"
#include "../generated/shaders_spv.hpp"

namespace fg {

namespace {

/// Colour pass for the intermediates: writes wait for earlier fragment reads
/// of the same image (previous frame), and the result is made visible to
/// fragment shader reads (EASU / RCAS) after the pass.
VkRenderPass makeOffscreenPass(VkDevice device) {
    const VkAttachmentDescription att{
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, // every pixel is written
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkSubpassDescription sub{
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &ref,
    };
    const VkSubpassDependency deps[2] = {
        {
            .srcSubpass = VK_SUBPASS_EXTERNAL,
            .dstSubpass = 0,
            .srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        },
        {
            .srcSubpass = 0,
            .dstSubpass = VK_SUBPASS_EXTERNAL,
            .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
        },
    };
    const VkRenderPassCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &att,
        .subpassCount = 1,
        .pSubpasses = &sub,
        .dependencyCount = 2,
        .pDependencies = deps,
    };
    VkRenderPass rp = VK_NULL_HANDLE;
    if (vkCreateRenderPass(device, &ci, nullptr, &rp) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return rp;
}

} // namespace

void Upscaler::Target::destroy(VkDevice dev) {
    if (fb) vkDestroyFramebuffer(dev, fb, nullptr);
    fb = VK_NULL_HANDLE;
    img.destroy(dev);
    img.width = img.height = 0;
}

bool Upscaler::init(const VkCtx& ctx, VkPipelineCache cache, const GfxPipelines& gfx,
                    VkRenderPass finalPass, std::string& err) {
    destroy();
    ctx_ = &ctx;
    gfx_ = &gfx;
    const VkDevice dev = ctx.device;
    offscreen_ = makeOffscreenPass(dev);
    if (!offscreen_) {
        err = "fsr: render pass";
        destroy();
        return false;
    }
    VkShaderModule vs = makeShaderModule(dev, spv::fullscreen_vert, sizeof(spv::fullscreen_vert));
    VkShaderModule wfs = makeShaderModule(dev, spv::warp_frag, sizeof(spv::warp_frag));
    VkShaderModule efs = makeShaderModule(dev, spv::easu_frag, sizeof(spv::easu_frag));
    VkShaderModule rfs = makeShaderModule(dev, spv::rcas_frag, sizeof(spv::rcas_frag));
    if (vs && wfs && efs && rfs) {
        warp_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.warpLayout, vs, wfs);
        easu_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.blitLayout, vs, efs);
        rcas_ = makeFullscreenPipeline(dev, cache, finalPass, gfx.blitLayout, vs, rfs);
    }
    for (VkShaderModule m : {vs, wfs, efs, rfs})
        if (m) vkDestroyShaderModule(dev, m, nullptr);
    if (!warp_ || !easu_ || !rcas_) {
        err = "fsr: pipelines";
        destroy();
        return false;
    }
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
    const VkDescriptorPoolCreateInfo pci{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 2,
        .poolSizeCount = 1,
        .pPoolSizes = &ps,
    };
    if (vkCreateDescriptorPool(dev, &pci, nullptr, &pool_) != VK_SUCCESS) {
        err = "fsr: descriptor pool";
        destroy();
        return false;
    }
    const VkDescriptorSetLayout layouts[2] = {gfx.blitSetLayout, gfx.blitSetLayout};
    VkDescriptorSet sets[2] = {};
    const VkDescriptorSetAllocateInfo ai{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = 2,
        .pSetLayouts = layouts,
    };
    if (vkAllocateDescriptorSets(dev, &ai, sets) != VK_SUCCESS) {
        err = "fsr: descriptor sets";
        destroy();
        return false;
    }
    genSet_ = sets[0];
    upSet_ = sets[1];
    return true;
}

void Upscaler::destroy() {
    if (!ctx_ || ctx_->device == VK_NULL_HANDLE) {
        ctx_ = nullptr;
        return;
    }
    const VkDevice dev = ctx_->device;
    gen_.destroy(dev);
    up_.destroy(dev);
    if (pool_) vkDestroyDescriptorPool(dev, pool_, nullptr);
    for (VkPipeline p : {warp_, easu_, rcas_})
        if (p) vkDestroyPipeline(dev, p, nullptr);
    if (offscreen_) vkDestroyRenderPass(dev, offscreen_, nullptr);
    pool_ = VK_NULL_HANDLE;
    genSet_ = upSet_ = VK_NULL_HANDLE;
    warp_ = easu_ = rcas_ = VK_NULL_HANDLE;
    offscreen_ = VK_NULL_HANDLE;
    ctx_ = nullptr;
    gfx_ = nullptr;
}

bool Upscaler::makeTarget(Target& t, uint32_t w, uint32_t h, VkDescriptorSet set,
                          std::string& err) {
    t.destroy(ctx_->device);
    if (!t.img.create(*ctx_, w, h, VK_FORMAT_R8G8B8A8_UNORM,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, err))
        return false;
    const VkFramebufferCreateInfo fci{
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass = offscreen_,
        .attachmentCount = 1,
        .pAttachments = &t.img.view,
        .width = w,
        .height = h,
        .layers = 1,
    };
    if (vkCreateFramebuffer(ctx_->device, &fci, nullptr, &t.fb) != VK_SUCCESS) {
        err = "fsr: framebuffer";
        t.destroy(ctx_->device);
        return false;
    }
    const VkDescriptorImageInfo info{gfx_->sampler, t.img.view,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet wr = writeSampled(set, 0, &info);
    vkUpdateDescriptorSets(ctx_->device, 1, &wr, 0, nullptr);
    return true;
}

bool Upscaler::needsRealloc(uint32_t srcW, uint32_t srcH, uint32_t outW, uint32_t outH,
                            bool warp) const {
    if (up_.img.width != outW || up_.img.height != outH)
        return true;
    return warp && (gen_.img.width != srcW || gen_.img.height != srcH);
}

bool Upscaler::prepare(uint32_t srcW, uint32_t srcH, uint32_t outW, uint32_t outH, bool warp,
                       std::string& err) {
    if (!ready() || srcW == 0 || srcH == 0 || outW == 0 || outH == 0) {
        err = "fsr: not ready";
        return false;
    }
    if ((up_.img.width != outW || up_.img.height != outH) &&
        !makeTarget(up_, outW, outH, upSet_, err))
        return false;
    if (warp && (gen_.img.width != srcW || gen_.img.height != srcH) &&
        !makeTarget(gen_, srcW, srcH, genSet_, err))
        return false;
    return true;
}

void Upscaler::draw(VkCommandBuffer cmd, const Target& t, VkPipeline pipe,
                    VkPipelineLayout layout, VkDescriptorSet set, const PresentPush& push) {
    const VkExtent2D ext{t.img.width, t.img.height};
    const VkRenderPassBeginInfo rbi{
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = offscreen_,
        .framebuffer = t.fb,
        .renderArea = {{0, 0}, ext},
    };
    vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport vp{0.0F, 0.0F, static_cast<float>(ext.width),
                        static_cast<float>(ext.height), 0.0F, 1.0F};
    const VkRect2D sc{{0, 0}, ext};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
}

void Upscaler::recordPre(VkCommandBuffer cmd, VkDescriptorSet srcSet, bool warp,
                         const PresentPush& warpPush) {
    VkDescriptorSet easuSrc = srcSet;
    if (warp) {
        PresentPush wp = warpPush;
        wp.rect[0] = 0.0F;
        wp.rect[1] = 0.0F;
        wp.rect[2] = 1.0F;
        wp.rect[3] = 1.0F;
        wp.transform = 0;
        draw(cmd, gen_, warp_, gfx_->warpLayout, srcSet, wp);
        easuSrc = genSet_;
    }
    PresentPush ep{};
    ep.flowSize[0] = static_cast<float>(up_.img.width);
    ep.flowSize[1] = static_cast<float>(up_.img.height);
    draw(cmd, up_, easu_, gfx_->blitLayout, easuSrc, ep);
}

void Upscaler::recordFinal(VkCommandBuffer cmd, const PresentPush& push) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, rcas_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfx_->blitLayout, 0, 1,
                            &upSet_, 0, nullptr);
    vkCmdPushConstants(cmd, gfx_->blitLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push),
                       &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

} // namespace fg
