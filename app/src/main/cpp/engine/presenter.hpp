// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gfx.hpp"
#include "upscaler.hpp"
#include "vkctx.hpp"

#include <android/native_window.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fg {

/// Vulkan swapchain on the output Surface (overlay or activity SurfaceView).
/// Frames are drawn with a fullscreen triangle (blit or motion-compensated
/// warp) so presenting costs a single render pass, and pre-rotation avoids an
/// extra rotation pass in the compositor.
class Presenter {
public:
    struct Draw {
        bool warp = false;
        VkDescriptorSet set = VK_NULL_HANDLE;
        float t = 0.0F;
        float flowW = 1.0F;
        float flowH = 1.0F;
        uint32_t contentW = 1;
        uint32_t contentH = 1;
        int flowIdx = -1;        ///< GSR 2: Upscaler::setMotion field of this frame (-1: none)
        float motionStep = 0.0F; ///< GSR 2: share of that field's motion this frame covers
    };

    explicit Presenter(const VkCtx& ctx) : ctx_(ctx) {}
    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;
    ~Presenter() { destroy(); }

    /// create render pass + pipelines (call once)
    bool init(VkPipelineCache cache, std::string& err);
    void destroy();

    /// take a reference to the window and create the swapchain
    bool attach(ANativeWindow* window, bool preRotate, std::string& err);
    /// destroy the swapchain and release the window
    void detach();
    [[nodiscard]] bool attached() const { return window_ != nullptr; }
    void setPreRotate(bool on);
    /// Upscaling of frames smaller than the content area on screen
    /// (Upscaler::Mode), anti-aliasing (Upscaler::Aa); {@code sharpness} 0 .. 1 (RCAS),
    /// {@code vibrance} 0 .. 1 (colours of the shown picture).
    void setUpscale(int mode, int aa, float sharpness, float vibrance);
    /// upscaler mode the last presented frame went through (0: none)
    [[nodiscard]] int lastFrameUpscaled() const { return lastUpscaled_; }
    /// GSR 2 motion source (see Upscaler::setMotion)
    void setMotion(VkImageView flow0, VkImageView flow1, uint32_t w, uint32_t h) {
        upscaler_.setMotion(flow0, flow1, w, h);
    }

    /// acquire, draw and present one frame
    VkResult present(const Draw& draw);

    [[nodiscard]] const GfxPipelines& gfx() const { return gfx_; }

private:
    bool createSwapchain(std::string& err);
    void destroySwapchain(bool keepHandle);
    void computeRect(uint32_t contentW, uint32_t contentH, float rect[4]) const;
    /// returns the upscale mode for this frame; {@code chain}: the Upscaler runs
    int prepareUpscale(const Draw& draw, const float rect[4], bool& chain);

    static constexpr uint32_t kFrames = 3;

    const VkCtx& ctx_;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    GfxPipelines gfx_;
    Upscaler upscaler_;
    int mode_ = 0;
    int aa_ = 0;
    float sharpness_ = 0.8F;
    float vibrance_ = 0.0F;
    bool fsrWarned_ = false;
    int loggedUp_ = -1; ///< upscale state last written to the log (mode * 4 + aa)
    int lastUpscaled_ = 0;
    VkCommandPool cmdPool_ = VK_NULL_HANDLE;
    std::array<VkCommandBuffer, kFrames> cmds_{};
    std::array<VkFence, kFrames> fences_{};
    std::array<VkSemaphore, kFrames> acquireSems_{};
    uint32_t frame_ = 0;

    ANativeWindow* window_ = nullptr;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    std::vector<VkFramebuffer> framebuffers_;
    std::vector<VkSemaphore> renderSems_;
    VkExtent2D extent_{};                  ///< native (swapchain) extent
    VkSurfaceTransformFlagBitsKHR createdHint_ = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    VkExtent2D createdCurrentExtent_{};
    int32_t transform_ = 0;                ///< 0..3 rotation applied in the shader
    bool preRotate_ = true;
    bool dirty_ = false;
};

} // namespace fg
