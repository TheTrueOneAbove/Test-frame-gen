// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gpu.hpp"
#include "vkctx.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fg {

/// Built-in frame interpolation (no Lossless.dll needed).
///
/// Per real frame: luma pyramid of the new frame, hierarchical symmetric block
/// matching (coarse to fine, with spatial, temporal and zero candidates plus
/// local refinement) and a 3x3 vector median. The resulting motion field is
/// consumed by the warp fragment shader, which renders each intermediate frame
/// straight into the swapchain image (no intermediate full-resolution pass).
class FlowInterp {
public:
    static constexpr int kMaxLevels = 6;

    FlowInterp() = default;
    FlowInterp(const FlowInterp&) = delete;
    FlowInterp& operator=(const FlowInterp&) = delete;
    ~FlowInterp() { destroy(); }

    /// @param flowScale motion grid resolution relative to the frame (0.1 .. 0.5)
    bool init(const VkCtx& ctx, VkPipelineCache cache, uint32_t width, uint32_t height,
              float flowScale, std::string& err);
    void destroy();
    [[nodiscard]] bool valid() const { return device_ != VK_NULL_HANDLE; }

    /// Transition every image to GENERAL and clear the temporal flow fields.
    /// Must be recorded once before the first analysis.
    void recordInit(VkCommandBuffer cmd);

    /// Record motion analysis for the pair history(1 - cur) -> history(cur).
    /// history(cur) must already contain the new frame and be visible to
    /// compute shaders (caller's barrier). When hasPrev is false only the
    /// luma pyramid of the new frame is built.
    void recordAnalysis(VkCommandBuffer cmd, int cur, bool hasPrev);

    [[nodiscard]] const GpuImage& history(int i) const { return history_[i & 1]; }
    [[nodiscard]] const GpuImage& finalFlow(int cur) const { return final_[cur & 1]; }
    [[nodiscard]] uint32_t width() const { return width_; }
    [[nodiscard]] uint32_t height() const { return height_; }
    /// scene-change detector tuning (see scene.comp): a texel found no real match when
    /// its normalised cost exceeds sceneBadCost; ordinary motion (also fast pans,
    /// flicker, grain) leaves 4-11 % of the texels above 0.5, a cut about half
    float sceneBadCost = 0.5F;
    float sceneLo = 0.22F;
    float sceneHi = 0.40F;

    [[nodiscard]] VkExtent2D flowExtent() const { return levels_.empty() ? VkExtent2D{} : levels_[0]; }

private:
    struct Pipe {
        VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };
    bool makePipe(Pipe& pipe, const uint32_t* code, size_t bytes,
                  const std::vector<VkDescriptorType>& bindings, uint32_t pushSize,
                  VkPipelineCache cache, std::string& err);
    void destroyPipe(Pipe& pipe);
    void dispatch(VkCommandBuffer cmd, const Pipe& pipe, VkDescriptorSet set,
                  const void* push, uint32_t pushSize, VkExtent2D size);

    VkDevice device_ = VK_NULL_HANDLE;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t tapsX_ = 1;
    uint32_t tapsY_ = 1;
    std::vector<VkExtent2D> levels_;

    VkSampler sampler_ = VK_NULL_HANDLE;
    Pipe luma_, down_, search_, smooth_, scene_;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;

    std::array<GpuImage, 2> history_{};                                  // RGBA8 frames
    std::array<std::array<GpuImage, kMaxLevels>, 2> pyramid_{};          // RGBA8 luma (.r)
    std::array<GpuImage, kMaxLevels> flow_{};                            // RGBA16F per level
    std::array<GpuImage, 2> final_{};                                    // RGBA16F smoothed
    GpuImage dummy_{};                                                   // RGBA16F 1x1

    std::array<VkDescriptorSet, 2> lumaSet_{};
    std::array<std::array<VkDescriptorSet, kMaxLevels>, 2> downSet_{};
    std::array<std::array<VkDescriptorSet, kMaxLevels>, 2> searchSet_{};
    std::array<VkDescriptorSet, 2> smoothSet_{};
    std::array<VkDescriptorSet, 2> sceneSet_{};
};

} // namespace fg
