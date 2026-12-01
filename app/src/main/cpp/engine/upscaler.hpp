// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gfx.hpp"
#include "gpu.hpp"
#include "vkctx.hpp"

#include <cstdint>
#include <string>

namespace fg {

/// AMD FidelityFX Super Resolution 1 (EASU + RCAS) for the present path.
///
/// Passes, recorded before and inside the final (swapchain) render pass:
///  1. generated frames of the built-in interpolator only: the warp at source
///     resolution into an intermediate image,
///  2. EASU: source -> an image the size of the content rectangle on screen,
///  3. RCAS: that image -> the final render pass, with letterbox and
///     pre-rotation (inside the caller's render pass).
///
/// The intermediates are shared by every frame in flight; the offscreen render
/// pass orders each write after the previous frame's reads on the same queue.
class Upscaler {
public:
    Upscaler() = default;
    Upscaler(const Upscaler&) = delete;
    Upscaler& operator=(const Upscaler&) = delete;
    ~Upscaler() { destroy(); }

    /// {@code finalPass}: the render pass RCAS draws into (RGBA8).
    bool init(const VkCtx& ctx, VkPipelineCache cache, const GfxPipelines& gfx,
              VkRenderPass finalPass, std::string& err);
    void destroy();

    /// (Re)create the intermediates; the caller makes sure the GPU no longer
    /// uses them when sizes change (see {@link #needsRealloc}).
    bool prepare(uint32_t srcW, uint32_t srcH, uint32_t outW, uint32_t outH, bool warp,
                 std::string& err);
    [[nodiscard]] bool needsRealloc(uint32_t srcW, uint32_t srcH, uint32_t outW, uint32_t outH,
                                    bool warp) const;

    /// Outside a render pass: optional warp (warpPush.rect/transform are
    /// overridden) and EASU into the upscaled image.
    void recordPre(VkCommandBuffer cmd, VkDescriptorSet srcSet, bool warp,
                   const PresentPush& warpPush);
    /// Inside the final render pass (viewport and scissor already set): RCAS.
    /// {@code push.params[0]} is the sharpness (0 .. 1).
    void recordFinal(VkCommandBuffer cmd, const PresentPush& push);

    [[nodiscard]] bool ready() const { return easu_ != VK_NULL_HANDLE; }

private:
    struct Target {
        GpuImage img;
        VkFramebuffer fb = VK_NULL_HANDLE;
        void destroy(VkDevice dev);
    };
    bool makeTarget(Target& t, uint32_t w, uint32_t h, VkDescriptorSet set, std::string& err);
    void draw(VkCommandBuffer cmd, const Target& t, VkPipeline pipe, VkPipelineLayout layout,
              VkDescriptorSet set, const PresentPush& push);

    const VkCtx* ctx_ = nullptr;
    const GfxPipelines* gfx_ = nullptr;
    VkRenderPass offscreen_ = VK_NULL_HANDLE;
    VkPipeline warp_ = VK_NULL_HANDLE;
    VkPipeline easu_ = VK_NULL_HANDLE;
    VkPipeline rcas_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet genSet_ = VK_NULL_HANDLE; ///< samples gen_
    VkDescriptorSet upSet_ = VK_NULL_HANDLE;  ///< samples up_
    Target gen_;
    Target up_;
};

} // namespace fg
