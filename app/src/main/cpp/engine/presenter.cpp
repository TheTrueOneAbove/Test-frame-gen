// SPDX-License-Identifier: GPL-3.0-or-later
#include "presenter.hpp"
#include "gpu.hpp"
#include "../common/log.hpp"

#include <algorithm>
#include <cmath>

namespace fg {

bool Presenter::init(VkPipelineCache cache, std::string& err) {
    renderPass_ = makeColorRenderPass(ctx_.device, VK_FORMAT_R8G8B8A8_UNORM,
                                      VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    if (!renderPass_) {
        err = "present: render pass";
        return false;
    }
    if (!gfx_.init(ctx_.device, cache, renderPass_, err))
        return false;
    std::string fsrErr;
    if (!upscaler_.init(ctx_, cache, gfx_, renderPass_, fsrErr))
        LOGW("FSR unavailable: %s", fsrErr.c_str()); // presenting still works without it

    const VkCommandPoolCreateInfo pci{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = ctx_.family,
    };
    if (vkCreateCommandPool(ctx_.device, &pci, nullptr, &cmdPool_) != VK_SUCCESS) {
        err = "present: command pool";
        return false;
    }
    const VkCommandBufferAllocateInfo cai{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = cmdPool_,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = kFrames,
    };
    if (vkAllocateCommandBuffers(ctx_.device, &cai, cmds_.data()) != VK_SUCCESS) {
        err = "present: command buffers";
        return false;
    }
    const VkFenceCreateInfo fci{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
                                .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    const VkSemaphoreCreateInfo sci{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < kFrames; i++) {
        if (vkCreateFence(ctx_.device, &fci, nullptr, &fences_[i]) != VK_SUCCESS ||
            vkCreateSemaphore(ctx_.device, &sci, nullptr, &acquireSems_[i]) != VK_SUCCESS) {
            err = "present: sync objects";
            return false;
        }
    }
    return true;
}

void Presenter::destroy() {
    detach();
    if (ctx_.device == VK_NULL_HANDLE)
        return;
    vkDeviceWaitIdle(ctx_.device);
    for (uint32_t i = 0; i < kFrames; i++) {
        if (fences_[i]) vkDestroyFence(ctx_.device, fences_[i], nullptr);
        if (acquireSems_[i]) vkDestroySemaphore(ctx_.device, acquireSems_[i], nullptr);
        fences_[i] = VK_NULL_HANDLE;
        acquireSems_[i] = VK_NULL_HANDLE;
    }
    if (cmdPool_) vkDestroyCommandPool(ctx_.device, cmdPool_, nullptr);
    cmdPool_ = VK_NULL_HANDLE;
    upscaler_.destroy();
    gfx_.destroy();
    if (renderPass_) vkDestroyRenderPass(ctx_.device, renderPass_, nullptr);
    renderPass_ = VK_NULL_HANDLE;
}

bool Presenter::attach(ANativeWindow* window, bool preRotate, std::string& err) {
    detach();
    ANativeWindow_acquire(window);
    window_ = window;
    preRotate_ = preRotate;

    const VkAndroidSurfaceCreateInfoKHR sci{
        .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
        .window = window_,
    };
    VkResult r = vkCreateAndroidSurfaceKHR(ctx_.instance, &sci, nullptr, &surface_);
    if (r != VK_SUCCESS) {
        err = "vkCreateAndroidSurfaceKHR failed (" + std::to_string(r) + ")";
        detach();
        return false;
    }
    VkBool32 supported = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(ctx_.phys, ctx_.family, surface_, &supported);
    if (!supported) {
        err = "Queue cannot present to this surface";
        detach();
        return false;
    }
    if (!createSwapchain(err)) {
        detach();
        return false;
    }
    return true;
}

void Presenter::detach() {
    if (ctx_.device != VK_NULL_HANDLE && (swapchain_ || surface_))
        vkQueueWaitIdle(ctx_.queue);
    destroySwapchain(false);
    if (surface_) vkDestroySurfaceKHR(ctx_.instance, surface_, nullptr);
    surface_ = VK_NULL_HANDLE;
    if (window_) ANativeWindow_release(window_);
    window_ = nullptr;
}

void Presenter::setPreRotate(bool on) {
    if (on != preRotate_) {
        preRotate_ = on;
        dirty_ = true;
    }
}

void Presenter::setUpscale(int mode, int aa, float sharpness, float vibrance) {
    if (aa != aa_)
        upscaler_.resetHistory();
    mode_ = std::clamp(mode, 0, 4);
    aa_ = std::clamp(aa, 0, 2);
    sharpness_ = std::clamp(sharpness, 0.0F, 1.0F);
    vibrance_ = std::clamp(vibrance, 0.0F, 1.0F);
}

int Presenter::prepareUpscale(const Draw& draw, const float rect[4], bool& chain) {
    chain = false;
    if ((mode_ == 0 && aa_ == 0) || !upscaler_.ready())
        return 0;
    float lw = static_cast<float>(extent_.width);
    float lh = static_cast<float>(extent_.height);
    if (transform_ == 1 || transform_ == 3)
        std::swap(lw, lh);
    const auto outW = static_cast<uint32_t>(std::max(1L, std::lround(rect[2] * lw)));
    const auto outH = static_cast<uint32_t>(std::max(1L, std::lround(rect[3] * lh)));
    // upscale only when the frame is smaller than its area on screen; at 1:1
    // the plain blit is exact
    const int mode = (outW <= draw.contentW && outH <= draw.contentH) ? 0 : mode_;
    if (mode * 4 + aa_ != loggedUp_) {
        loggedUp_ = mode * 4 + aa_;
        LOGI("upscale: mode %d (chosen %d) aa %d, %ux%u -> %ux%u", mode, mode_, aa_, draw.contentW,
             draw.contentH, outW, outH);
    }
    // GSR 2 accumulates over frames itself: a second temporal blend (TAA) only blurs
    const int aa = mode == Upscaler::kGsr2 ? 0 : aa_;
    if (mode == 0 && aa == 0)
        return 0;
    const uint32_t upW = mode ? outW : 0;
    const uint32_t upH = mode ? outH : 0;
    if (upscaler_.needsRealloc(draw.contentW, draw.contentH, upW, upH, draw.warp, aa, mode))
        vkQueueWaitIdle(ctx_.queue); // the intermediates are shared by frames in flight
    std::string err;
    if (!upscaler_.prepare(draw.contentW, draw.contentH, upW, upH, draw.warp, aa, mode, err)) {
        if (!fsrWarned_) LOGW("upscale/AA off: %s", err.c_str());
        fsrWarned_ = true;
        return 0;
    }
    chain = true;
    return mode;
}

void Presenter::destroySwapchain(bool keepHandle) {
    for (auto fb : framebuffers_) vkDestroyFramebuffer(ctx_.device, fb, nullptr);
    for (auto v : views_) vkDestroyImageView(ctx_.device, v, nullptr);
    for (auto s : renderSems_) vkDestroySemaphore(ctx_.device, s, nullptr);
    framebuffers_.clear();
    views_.clear();
    renderSems_.clear();
    images_.clear();
    if (!keepHandle && swapchain_) {
        vkDestroySwapchainKHR(ctx_.device, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

bool Presenter::createSwapchain(std::string& err) {
    VkSurfaceCapabilitiesKHR caps{};
    VkResult r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_.phys, surface_, &caps);
    if (r != VK_SUCCESS) {
        err = "surface capabilities (" + std::to_string(r) + ")";
        return false;
    }
    uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_.phys, surface_, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_.phys, surface_, &fmtCount, fmts.data());
    const bool hasRgba = std::any_of(fmts.begin(), fmts.end(), [](const VkSurfaceFormatKHR& f) {
        return f.format == VK_FORMAT_R8G8B8A8_UNORM;
    });
    if (!hasRgba) {
        err = "Surface does not support RGBA8";
        return false;
    }

    // Pre-rotation: render in the panel's native orientation and let the
    // shader rotate, so the compositor can scan out the buffer directly.
    const VkSurfaceTransformFlagBitsKHR hint = caps.currentTransform;
    VkSurfaceTransformFlagBitsKHR pre = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    transform_ = 0;
    if (preRotate_) {
        switch (hint) {
            case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR: transform_ = 1; pre = hint; break;
            case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR: transform_ = 2; pre = hint; break;
            case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR: transform_ = 3; pre = hint; break;
            default: break;
        }
    }
    if ((caps.supportedTransforms & pre) == 0) {
        pre = hint;
        transform_ = 0;
        if (hint == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR) transform_ = 1;
        else if (hint == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR) transform_ = 2;
        else if (hint == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) transform_ = 3;
        else pre = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    }

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX || extent.width == 0 || extent.height == 0) {
        extent.width = static_cast<uint32_t>(std::max(1, ANativeWindow_getWidth(window_)));
        extent.height = static_cast<uint32_t>(std::max(1, ANativeWindow_getHeight(window_)));
    }
    createdCurrentExtent_ = extent;
    createdHint_ = hint;
    if (transform_ == 1 || transform_ == 3)
        std::swap(extent.width, extent.height); // native orientation
    extent.width = std::clamp(extent.width, caps.minImageExtent.width,
                              std::max(caps.minImageExtent.width, caps.maxImageExtent.width));
    extent.height = std::clamp(extent.height, caps.minImageExtent.height,
                               std::max(caps.minImageExtent.height, caps.maxImageExtent.height));

    uint32_t count = std::max<uint32_t>(caps.minImageCount, 3);
    if (caps.maxImageCount > 0)
        count = std::min(count, caps.maxImageCount);

    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
        alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    else if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) == 0)
        alpha = static_cast<VkCompositeAlphaFlagBitsKHR>(
            caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1));

    VkSwapchainKHR old = swapchain_;
    const VkSwapchainCreateInfoKHR ci{
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface_,
        .minImageCount = count,
        .imageFormat = VK_FORMAT_R8G8B8A8_UNORM,
        .imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = pre,
        .compositeAlpha = alpha,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE,
        .oldSwapchain = old,
    };
    VkSwapchainKHR sc = VK_NULL_HANDLE;
    r = vkCreateSwapchainKHR(ctx_.device, &ci, nullptr, &sc);
    if (old) {
        destroySwapchain(true);
        vkDestroySwapchainKHR(ctx_.device, old, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
    if (r != VK_SUCCESS) {
        err = "vkCreateSwapchainKHR failed (" + std::to_string(r) + ")";
        return false;
    }
    swapchain_ = sc;
    extent_ = extent;

    uint32_t n = 0;
    vkGetSwapchainImagesKHR(ctx_.device, swapchain_, &n, nullptr);
    images_.resize(n);
    vkGetSwapchainImagesKHR(ctx_.device, swapchain_, &n, images_.data());
    const VkSemaphoreCreateInfo semInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkImage img : images_) {
        VkImageView view = VK_NULL_HANDLE;
        const VkImageViewCreateInfo vci{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = img,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = VK_FORMAT_R8G8B8A8_UNORM,
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
        };
        if (vkCreateImageView(ctx_.device, &vci, nullptr, &view) != VK_SUCCESS) {
            err = "swapchain image view";
            return false;
        }
        views_.push_back(view);
        VkFramebuffer fb = VK_NULL_HANDLE;
        const VkFramebufferCreateInfo fci{
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = renderPass_,
            .attachmentCount = 1,
            .pAttachments = &view,
            .width = extent.width,
            .height = extent.height,
            .layers = 1,
        };
        if (vkCreateFramebuffer(ctx_.device, &fci, nullptr, &fb) != VK_SUCCESS) {
            err = "swapchain framebuffer";
            return false;
        }
        framebuffers_.push_back(fb);
        VkSemaphore s = VK_NULL_HANDLE;
        if (vkCreateSemaphore(ctx_.device, &semInfo, nullptr, &s) != VK_SUCCESS) {
            err = "swapchain semaphore";
            return false;
        }
        renderSems_.push_back(s);
    }
    dirty_ = false;
    LOGI("Swapchain %ux%u images=%u transform=%d (hint=%d) preRotate=%d", extent.width,
         extent.height, n, transform_, static_cast<int>(hint), preRotate_);
    return true;
}

void Presenter::computeRect(uint32_t contentW, uint32_t contentH, float rect[4]) const {
    // logical (user-facing) extent
    float lw = static_cast<float>(extent_.width);
    float lh = static_cast<float>(extent_.height);
    if (transform_ == 1 || transform_ == 3)
        std::swap(lw, lh);
    const float la = lw / lh;
    const float ca = static_cast<float>(contentW) / static_cast<float>(std::max(1U, contentH));
    rect[0] = 0.0F;
    rect[1] = 0.0F;
    rect[2] = 1.0F;
    rect[3] = 1.0F;
    if (std::fabs(la / ca - 1.0F) < 0.01F)
        return; // same aspect: fill (avoids hairline bars from rounding)
    if (la > ca) {
        rect[2] = ca / la;
        rect[0] = (1.0F - rect[2]) * 0.5F;
    } else {
        rect[3] = la / ca;
        rect[1] = (1.0F - rect[3]) * 0.5F;
    }
}

VkResult Presenter::present(const Draw& draw) {
    if (!window_ || !surface_)
        return VK_ERROR_SURFACE_LOST_KHR;
    if (!swapchain_ || dirty_) {
        vkQueueWaitIdle(ctx_.queue);
        std::string err;
        if (!createSwapchain(err)) {
            LOGW("swapchain recreate failed: %s", err.c_str());
            return VK_ERROR_OUT_OF_DATE_KHR;
        }
    }

    PresentPush pc{};
    computeRect(draw.contentW, draw.contentH, pc.rect);
    pc.transform = transform_;
    pc.t = draw.t;
    pc.flowSize[0] = draw.flowW;
    pc.flowSize[1] = draw.flowH;
    defaultWarpParams(pc.params);
    bool chain = false;
    const int upMode = prepareUpscale(draw, pc.rect, chain);

    const uint32_t slot = frame_ % kFrames;
    VkResult r = vkWaitForFences(ctx_.device, 1, &fences_[slot], VK_TRUE, 2000000000ULL);
    if (r != VK_SUCCESS)
        return r;

    uint32_t index = 0;
    r = vkAcquireNextImageKHR(ctx_.device, swapchain_, 1000000000ULL, acquireSems_[slot],
                              VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        dirty_ = true;
        return r;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
        return r;

    vkResetFences(ctx_.device, 1, &fences_[slot]);
    VkCommandBuffer cmd = cmds_[slot];
    vkResetCommandBuffer(cmd, 0);
    const VkCommandBufferBeginInfo bi{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &bi);
    // make compute / transfer output of the frame pipeline visible to sampling
    memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    VkDescriptorSet chainSet = VK_NULL_HANDLE;
    if (chain)
        chainSet = upscaler_.recordPre(cmd, draw.set, draw.warp, pc, upMode,
                                       upMode == Upscaler::kGsr2 ? 0 : aa_, draw.flowIdx,
                                       draw.motionStep);
    pc.vibrance = vibrance_; // only the last pass: the history images keep the game's colours
    const VkClearValue clear{};
    const VkRenderPassBeginInfo rbi{
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = renderPass_,
        .framebuffer = framebuffers_[index],
        .renderArea = {{0, 0}, extent_},
        .clearValueCount = 1,
        .pClearValues = &clear,
    };
    vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport vp{0.0F, 0.0F, static_cast<float>(extent_.width),
                        static_cast<float>(extent_.height), 0.0F, 1.0F};
    const VkRect2D sc{{0, 0}, extent_};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);

    if (upMode != 0) {
        PresentPush rp = pc;
        rp.params[0] = sharpness_;
        upscaler_.recordFinal(cmd, rp);
    } else {
        // the chain already warped (or the frame needs no warp): plain blit
        const bool warp = draw.warp && !chain;
        const VkPipeline pipe = warp ? gfx_.warp : gfx_.blit;
        const VkPipelineLayout layout = warp ? gfx_.warpLayout : gfx_.blitLayout;
        const VkDescriptorSet set = chain ? chainSet : draw.set;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0,
                                nullptr);
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    lastUpscaled_ = upMode;
    vkCmdEndRenderPass(cmd);
    vkEndCommandBuffer(cmd);

    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkSubmitInfo si{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &acquireSems_[slot],
        .pWaitDstStageMask = &waitStage,
        .commandBufferCount = 1,
        .pCommandBuffers = &cmd,
        .signalSemaphoreCount = 1,
        .pSignalSemaphores = &renderSems_[index],
    };
    r = vkQueueSubmit(ctx_.queue, 1, &si, fences_[slot]);
    if (r != VK_SUCCESS)
        return r;
    frame_++;

    const VkPresentInfoKHR pi{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &renderSems_[index],
        .swapchainCount = 1,
        .pSwapchains = &swapchain_,
        .pImageIndices = &index,
    };
    r = vkQueuePresentKHR(ctx_.queue, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        dirty_ = true;
        return r;
    }
    if (r == VK_SUBOPTIMAL_KHR) {
        // Android reports SUBOPTIMAL while the transform differs from the
        // hint (e.g. pre-rotation disabled); only rebuild on a real change.
        VkSurfaceCapabilitiesKHR caps{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_.phys, surface_, &caps) == VK_SUCCESS) {
            const bool sizeChanged = caps.currentExtent.width != UINT32_MAX &&
                (caps.currentExtent.width != createdCurrentExtent_.width ||
                 caps.currentExtent.height != createdCurrentExtent_.height);
            if (caps.currentTransform != createdHint_ || sizeChanged)
                dirty_ = true;
        }
        return VK_SUCCESS;
    }
    return r;
}

} // namespace fg
