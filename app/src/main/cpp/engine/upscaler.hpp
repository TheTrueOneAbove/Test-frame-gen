// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gfx.hpp"
#include "gpu.hpp"
#include "vkctx.hpp"

#include <cstdint>
#include <string>

namespace fg {

/// Post-processing chain of the present path: anti-aliasing at source
/// resolution, then spatial upscaling.
///
/// Passes, recorded before and inside the final (swapchain) render pass:
///  1. generated frames of the built-in interpolator: the warp at source
///     resolution into an intermediate image (a plain copy when TAA needs the
///     frame in a fixed image),
///  2. anti-aliasing: FXAA, or TAA blending with the previous output,
///  3. upscaling: FSR 1 EASU, SGSR 1 or Lanczos-2 -> an image the size of the
///     content rectangle on screen; or GSR 2, temporal: blends with its own
///     history at that size, reprojected with the motion set by {@link #setMotion},

///  4. RCAS: that image -> the final render pass, with letterbox and
///     pre-rotation (inside the caller's render pass). Without upscaling the
///     caller blits {@link #recordPre}'s result instead.
///
/// The intermediates are shared by every frame in flight; the offscreen render
/// pass orders each write after the previous frame's reads on the same queue.
class Upscaler {
public:
    enum Mode : int32_t { kNone = 0, kFsr1 = 1, kSgsr1 = 2, kLanczos = 3, kGsr2 = 4 };
    enum Aa : int32_t { kAaOff = 0, kFxaa = 1, kTaa = 2 };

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
    /// {@code outW}/{@code outH} 0: no upscaling.
    bool prepare(uint32_t srcW, uint32_t srcH, uint32_t outW, uint32_t outH, bool warp, int aa,
                 int mode, std::string& err);
    [[nodiscard]] bool needsRealloc(uint32_t srcW, uint32_t srcH, uint32_t outW, uint32_t outH,
                                    bool warp, int aa, int mode) const;

    /// Motion for GSR 2: two flow fields (RGBA16F, .xy = previous -> current
    /// frame displacement in texels, GENERAL layout) of {@code w} x {@code h};
    /// null views: no motion. Waits for the queue when the views change.
    void setMotion(VkImageView flow0, VkImageView flow1, uint32_t w, uint32_t h);

    /// Outside a render pass: optional warp (warpPush.rect/transform are
    /// overridden), anti-aliasing and upscaling ({@code mode} kNone: none).
    /// Returns the set the final pass samples: with upscaling call
    /// {@link #recordFinal}, otherwise blit the returned set.
    /// GSR 2: {@code flowIdx} picks the {@link #setMotion} field (-1: none),
    /// {@code motionStep} the share of its motion one presented frame covers.
    VkDescriptorSet recordPre(VkCommandBuffer cmd, VkDescriptorSet srcSet, bool warp,
                              const PresentPush& warpPush, int mode, int aa, int flowIdx = -1,
                              float motionStep = 0.0F);
    /// Inside the final render pass (viewport and scissor already set): RCAS.
    /// {@code push.params[0]} is the sharpness (0 .. 1).
    void recordFinal(VkCommandBuffer cmd, const PresentPush& push);

    [[nodiscard]] bool ready() const { return easu_ != VK_NULL_HANDLE; }
    /// drop the TAA history (scene cut, settings change)
    void resetHistory() { taaValid_ = false; gsrFrames_ = 0; }

private:
    struct Target {
        GpuImage img;
        VkFramebuffer fb = VK_NULL_HANDLE;
        void destroy(VkDevice dev);
    };
    bool makeTarget(Target& t, uint32_t w, uint32_t h, VkDescriptorSet set, std::string& err);
    void draw(VkCommandBuffer cmd, const Target& t, VkPipeline pipe, VkPipelineLayout layout,
              VkDescriptorSet set, const PresentPush& push);
    void writeGsrSets();

    const VkCtx* ctx_ = nullptr;
    const GfxPipelines* gfx_ = nullptr;
    VkRenderPass offscreen_ = VK_NULL_HANDLE;
    VkPipeline warp_ = VK_NULL_HANDLE;
    VkPipeline easu_ = VK_NULL_HANDLE;
    VkPipeline rcas_ = VK_NULL_HANDLE;
    VkPipeline sgsr_ = VK_NULL_HANDLE;
    VkPipeline lanczos_ = VK_NULL_HANDLE;
    VkPipeline fxaa_ = VK_NULL_HANDLE;
    VkPipeline taa_ = VK_NULL_HANDLE;
    VkPipeline copy_ = VK_NULL_HANDLE;
    VkPipeline gsr2_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet genSet_ = VK_NULL_HANDLE; ///< samples gen_
    VkDescriptorSet upSet_ = VK_NULL_HANDLE;  ///< samples up_
    VkDescriptorSet aaSet_ = VK_NULL_HANDLE;  ///< samples aa_
    VkDescriptorSet histSet_[2] = {};         ///< samples hist_[i]
    VkDescriptorSet taaSet_[2] = {};          ///< history hist_[1 - i], current gen_
    VkDescriptorSet gsrHistSet_[2] = {};      ///< samples gsrHist_[i]
    VkDescriptorSet gsrSet_[2][2] = {};       ///< history gsrHist_[1 - i], current gen_, flow k
    VkDescriptorSet finalSet_ = VK_NULL_HANDLE; ///< what RCAS samples
    Target gen_;
    Target up_;
    Target aa_;
    Target hist_[2];
    uint32_t histCur_ = 0;
    bool taaValid_ = false;
    Target gsrHist_[2];
    uint32_t gsrCur_ = 0;
    uint32_t gsrFrames_ = 0; ///< frames accumulated in the GSR 2 history (0: reset)
    VkImageView motion_[2] = {};
    uint32_t motionW_ = 0;
    uint32_t motionH_ = 0;
};

} // namespace fg
