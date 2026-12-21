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
    VkShaderModule sfs = makeShaderModule(dev, spv::sgsr1_frag, sizeof(spv::sgsr1_frag));
    VkShaderModule lfs = makeShaderModule(dev, spv::lanczos_frag, sizeof(spv::lanczos_frag));
    VkShaderModule ffs = makeShaderModule(dev, spv::fxaa_frag, sizeof(spv::fxaa_frag));
    VkShaderModule tfs = makeShaderModule(dev, spv::taa_frag, sizeof(spv::taa_frag));
    VkShaderModule bfs = makeShaderModule(dev, spv::blit_frag, sizeof(spv::blit_frag));
    VkShaderModule gfs = makeShaderModule(dev, spv::gsr2_upscale_frag, sizeof(spv::gsr2_upscale_frag));
    if (vs && wfs && efs && rfs && sfs && lfs && ffs && tfs && bfs && gfs) {
        warp_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.warpLayout, vs, wfs);
        easu_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.blitLayout, vs, efs);
        rcas_ = makeFullscreenPipeline(dev, cache, finalPass, gfx.blitLayout, vs, rfs);
        sgsr_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.blitLayout, vs, sfs);
        lanczos_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.blitLayout, vs, lfs);
        fxaa_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.blitLayout, vs, ffs);
        taa_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.warpLayout, vs, tfs);
        copy_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.blitLayout, vs, bfs);
        gsr2_ = makeFullscreenPipeline(dev, cache, offscreen_, gfx.warpLayout, vs, gfs);
    }
    for (VkShaderModule m : {vs, wfs, efs, rfs, sfs, lfs, ffs, tfs, bfs, gfs})
        if (m) vkDestroyShaderModule(dev, m, nullptr);
    if (!warp_ || !easu_ || !rcas_ || !sgsr_ || !lanczos_ || !fxaa_ || !taa_ || !copy_ || !gsr2_) {
        err = "fsr: pipelines";
        destroy();
        return false;
    }
    // 7 single-image sets + 2 three-image TAA sets + 4 three-image GSR 2 sets
    constexpr uint32_t kSets = 13;
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 7 + 6 * 3};
    const VkDescriptorPoolCreateInfo pci{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kSets,
        .poolSizeCount = 1,
        .pPoolSizes = &ps,
    };
    if (vkCreateDescriptorPool(dev, &pci, nullptr, &pool_) != VK_SUCCESS) {
        err = "fsr: descriptor pool";
        destroy();
        return false;
    }
    const VkDescriptorSetLayout b = gfx.blitSetLayout;
    const VkDescriptorSetLayout w = gfx.warpSetLayout;
    const VkDescriptorSetLayout layouts[kSets] = {b, b, b, b, b, w, w, b, b, w, w, w, w};
    VkDescriptorSet sets[kSets] = {};
    const VkDescriptorSetAllocateInfo ai{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool_,
        .descriptorSetCount = kSets,
        .pSetLayouts = layouts,
    };
    if (vkAllocateDescriptorSets(dev, &ai, sets) != VK_SUCCESS) {
        err = "fsr: descriptor sets";
        destroy();
        return false;
    }
    genSet_ = sets[0];
    upSet_ = sets[1];
    aaSet_ = sets[2];
    histSet_[0] = sets[3];
    histSet_[1] = sets[4];
    taaSet_[0] = sets[5];
    taaSet_[1] = sets[6];
    gsrHistSet_[0] = sets[7];
    gsrHistSet_[1] = sets[8];
    gsrSet_[0][0] = sets[9];
    gsrSet_[0][1] = sets[10];
    gsrSet_[1][0] = sets[11];
    gsrSet_[1][1] = sets[12];
    finalSet_ = upSet_;
    return true;
}

void Upscaler::destroy() {
    if (!ctx_ || ctx_->device == VK_NULL_HANDLE) {
        ctx_ = nullptr;
        return;
    }
    const VkDevice dev = ctx_->device;
    for (Target* t : {&gen_, &up_, &aa_, &hist_[0], &hist_[1], &gsrHist_[0], &gsrHist_[1]})
        t->destroy(dev);
    if (pool_) vkDestroyDescriptorPool(dev, pool_, nullptr);
    for (VkPipeline p : {warp_, easu_, rcas_, sgsr_, lanczos_, fxaa_, taa_, copy_, gsr2_})
        if (p) vkDestroyPipeline(dev, p, nullptr);
    if (offscreen_) vkDestroyRenderPass(dev, offscreen_, nullptr);
    pool_ = VK_NULL_HANDLE;
    genSet_ = upSet_ = aaSet_ = VK_NULL_HANDLE;
    histSet_[0] = histSet_[1] = taaSet_[0] = taaSet_[1] = VK_NULL_HANDLE;
    gsrHistSet_[0] = gsrHistSet_[1] = finalSet_ = VK_NULL_HANDLE;
    gsrSet_[0][0] = gsrSet_[0][1] = gsrSet_[1][0] = gsrSet_[1][1] = VK_NULL_HANDLE;
    warp_ = easu_ = rcas_ = sgsr_ = lanczos_ = fxaa_ = taa_ = copy_ = gsr2_ = VK_NULL_HANDLE;
    taaValid_ = false;
    gsrFrames_ = 0;
    motion_[0] = motion_[1] = VK_NULL_HANDLE;
    motionW_ = motionH_ = 0;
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

namespace {
bool sizeIs(const GpuImage& img, uint32_t w, uint32_t h) { return img.width == w && img.height == h; }
} // namespace

bool Upscaler::needsRealloc(uint32_t srcW, uint32_t srcH, uint32_t outW, uint32_t outH,
                            bool warp, int aa, int mode) const {
    const bool gsr = mode == kGsr2 && outW != 0;
    if (outW != 0 && !gsr && !sizeIs(up_.img, outW, outH))
        return true;
    if (gsr && (!sizeIs(gsrHist_[0].img, outW, outH) || !sizeIs(gsrHist_[1].img, outW, outH)))
        return true;
    if ((warp || aa == kTaa || gsr) && !sizeIs(gen_.img, srcW, srcH))
        return true;
    if (aa == kFxaa && !sizeIs(aa_.img, srcW, srcH))
        return true;
    return aa == kTaa && (!sizeIs(hist_[0].img, srcW, srcH) || !sizeIs(hist_[1].img, srcW, srcH));
}

bool Upscaler::prepare(uint32_t srcW, uint32_t srcH, uint32_t outW, uint32_t outH, bool warp,
                       int aa, int mode, std::string& err) {
    if (!ready() || srcW == 0 || srcH == 0) {
        err = "fsr: not ready";
        return false;
    }
    const bool gsr = mode == kGsr2 && outW != 0;
    if (outW != 0 && !gsr && !sizeIs(up_.img, outW, outH) &&
        !makeTarget(up_, outW, outH, upSet_, err))
        return false;
    bool genChanged = false;
    if ((warp || aa == kTaa || gsr) && !sizeIs(gen_.img, srcW, srcH)) {
        if (!makeTarget(gen_, srcW, srcH, genSet_, err))
            return false;
        genChanged = true;
    }
    if (gsr) {
        bool histChanged = false;
        for (int i = 0; i < 2; i++) {
            if (sizeIs(gsrHist_[i].img, outW, outH))
                continue;
            if (!makeTarget(gsrHist_[i], outW, outH, gsrHistSet_[i], err))
                return false;
            histChanged = true;
        }
        if (histChanged || genChanged) {
            writeGsrSets();
            gsrFrames_ = 0;
        }
    }
    if (aa == kFxaa && !sizeIs(aa_.img, srcW, srcH) && !makeTarget(aa_, srcW, srcH, aaSet_, err))
        return false;
    if (aa == kTaa) {
        bool histChanged = false;
        for (int i = 0; i < 2; i++) {
            if (sizeIs(hist_[i].img, srcW, srcH))
                continue;
            if (!makeTarget(hist_[i], srcW, srcH, histSet_[i], err))
                return false;
            histChanged = true;
        }
        if (histChanged || genChanged) {
            // taaSet_[i]: binding 0 history (the other target), 1 current, 2 unused (current)
            for (int i = 0; i < 2; i++) {
                const VkDescriptorImageInfo infos[3] = {
                    {gfx_->sampler, hist_[1 - i].img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                    {gfx_->sampler, gen_.img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                    {gfx_->sampler, gen_.img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                };
                VkWriteDescriptorSet wr[3];
                for (uint32_t k = 0; k < 3; k++) wr[k] = writeSampled(taaSet_[i], k, &infos[k]);
                vkUpdateDescriptorSets(ctx_->device, 3, wr, 0, nullptr);
            }
            taaValid_ = false;
        }
    }
    return true;
}

void Upscaler::writeGsrSets() {
    if (!gen_.img.view || !gsrHist_[0].img.view || !gsrHist_[1].img.view)
        return;
    // gsrSet_[i][k]: binding 0 history (the other target), 1 current, 2 flow k (none: current)
    for (int i = 0; i < 2; i++) {
        for (int k = 0; k < 2; k++) {
            const bool flow = motion_[k] != VK_NULL_HANDLE;
            const VkDescriptorImageInfo infos[3] = {
                {gfx_->sampler, gsrHist_[1 - i].img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {gfx_->sampler, gen_.img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                {gfx_->sampler, flow ? motion_[k] : gen_.img.view,
                 flow ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            };
            VkWriteDescriptorSet wr[3];
            for (uint32_t b = 0; b < 3; b++) wr[b] = writeSampled(gsrSet_[i][k], b, &infos[b]);
            vkUpdateDescriptorSets(ctx_->device, 3, wr, 0, nullptr);
        }
    }
}

void Upscaler::setMotion(VkImageView flow0, VkImageView flow1, uint32_t w, uint32_t h) {
    if (!ctx_ || (motion_[0] == flow0 && motion_[1] == flow1 && motionW_ == w && motionH_ == h))
        return;
    vkQueueWaitIdle(ctx_->queue); // the sets may be in use by frames in flight
    motion_[0] = flow0;
    motion_[1] = flow1;
    motionW_ = w;
    motionH_ = h;
    writeGsrSets();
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

VkDescriptorSet Upscaler::recordPre(VkCommandBuffer cmd, VkDescriptorSet srcSet, bool warp,
                                   const PresentPush& warpPush, int mode, int aa, int flowIdx,
                                   float motionStep) {
    VkDescriptorSet s = srcSet;
    if (mode != kGsr2)
        gsrFrames_ = 0;
    if (warp || aa == kTaa || mode == kGsr2) {
        PresentPush wp = warpPush;
        wp.rect[0] = 0.0F;
        wp.rect[1] = 0.0F;
        wp.rect[2] = 1.0F;
        wp.rect[3] = 1.0F;
        wp.transform = 0;
        if (warp)
            draw(cmd, gen_, warp_, gfx_->warpLayout, srcSet, wp);
        else
            draw(cmd, gen_, copy_, gfx_->blitLayout, srcSet, wp);
        s = genSet_;
    }
    if (aa == kFxaa) {
        draw(cmd, aa_, fxaa_, gfx_->blitLayout, s, PresentPush{});
        s = aaSet_;
    } else if (aa == kTaa) {
        PresentPush tp{};
        tp.params[0] = taaValid_ ? 0.0F : 1.0F;
        tp.params[1] = 0.8F; // history weight: ~5 frames of accumulation
        draw(cmd, hist_[histCur_], taa_, gfx_->warpLayout, taaSet_[histCur_], tp);
        s = histSet_[histCur_];
        histCur_ ^= 1U;
        taaValid_ = true;
    } else {
        taaValid_ = false;
    }
    finalSet_ = upSet_;
    if (mode == kNone)
        return s;
    if (mode == kGsr2) {
        const bool flow = flowIdx >= 0 && flowIdx < 2 && motion_[flowIdx] != VK_NULL_HANDLE;
        PresentPush gp{};
        gp.flowSize[0] = flow ? static_cast<float>(motionW_) : 1.0F;
        gp.flowSize[1] = flow ? static_cast<float>(motionH_) : 1.0F;
        gp.params[0] = gsrFrames_ == 0 ? 1.0F : 0.0F; // reset
        gp.params[1] = gsrFrames_ > 5 ? 0.3F : 0.0F;  // minLerpContribution, as upstream
        gp.params[2] = flow ? motionStep : 0.0F;
        draw(cmd, gsrHist_[gsrCur_], gsr2_, gfx_->warpLayout, gsrSet_[gsrCur_][flow ? flowIdx : 0],
             gp);
        finalSet_ = gsrHistSet_[gsrCur_];
        gsrCur_ ^= 1U;
        gsrFrames_++;
        return finalSet_;
    }
    PresentPush ep{};
    ep.flowSize[0] = static_cast<float>(up_.img.width);
    ep.flowSize[1] = static_cast<float>(up_.img.height);
    const VkPipeline pipe = mode == kSgsr1 ? sgsr_ : mode == kLanczos ? lanczos_ : easu_;
    draw(cmd, up_, pipe, gfx_->blitLayout, s, ep);
    return upSet_;
}

void Upscaler::recordFinal(VkCommandBuffer cmd, const PresentPush& push) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, rcas_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfx_->blitLayout, 0, 1,
                            &finalSet_, 0, nullptr);
    vkCmdPushConstants(cmd, gfx_->blitLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push),
                       &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

} // namespace fg
