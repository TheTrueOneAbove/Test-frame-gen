// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gpu.hpp"
#include "vkctx.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace fg {

/// Ghostframe generator (port of github.com/Lyamon4/ghostframe, MIT).
///
/// Per real frame: a full-resolution luma pyramid, then a bilateral 8x8 block
/// search on the grid of the in-between frame (exhaustive on the coarsest
/// level, then seeded from the coarser level and refined by two neighbour
/// propagation passes per level) down to a reduced "search level", and a 3x3
/// vector median. compose() builds a full-resolution frame from the field:
/// interpolated at t between the last two frames, or extrapolated t frames
/// past the newest one (no frame is held back, so no added latency).
///
/// Pan mode (FrameGen) swaps the block search for one global camera shift,
/// searched coarse to fine on the same pyramid: far cheaper, best on camera
/// pans and scrolling; objects that move on their own snap to the nearer frame.
class GhostFrame {
public:
    static constexpr int kMaxLevels = 6;
    static constexpr int kMaxOut = 3; ///< generated frames per real frame (4x)

    GhostFrame() = default;
    GhostFrame(const GhostFrame&) = delete;
    GhostFrame& operator=(const GhostFrame&) = delete;
    ~GhostFrame() { destroy(); }

    bool init(const VkCtx& ctx, VkPipelineCache cache, uint32_t width, uint32_t height, std::string& err,
              bool pan = false);
    void destroy();

    /// Transition every image to GENERAL. Record once before the first frame.
    void recordInit(VkCommandBuffer cmd);
    /// Luma pyramid of history(cur); with hasPrev also the motion field of
    /// history(1 - cur) -> history(cur). history(cur) must be visible to compute.
    void recordMotion(VkCommandBuffer cmd, int cur, bool hasPrev);
    /// Write out(slot, k): interpolated at t (extrapolate = false) or pushed t
    /// frames forward from history(cur) (extrapolate = true). Needs recordMotion
    /// with hasPrev first; the caller adds the compute -> fragment barrier.
    void recordCompose(VkCommandBuffer cmd, int cur, int slot, int k, float t, bool extrapolate);

    [[nodiscard]] const GpuImage& history(int i) const { return history_[i & 1]; }
    [[nodiscard]] const GpuImage& out(int slot, int k) const { return out_[slot & 1][k]; }
    [[nodiscard]] int levels() const { return levels_; }
    [[nodiscard]] int searchLevel() const { return fine_; }
    [[nodiscard]] bool pan() const { return pan_; }

private:
    struct Pipe {
        VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        VkPipeline pipeline = VK_NULL_HANDLE;
    };
    bool makePipe(Pipe& pipe, const uint32_t* code, size_t bytes, std::initializer_list<VkDescriptorType> bindings,
                  uint32_t pushSize, VkPipelineCache cache, std::string& err);
    void destroyPipe(Pipe& pipe);
    VkDescriptorSet alloc(const Pipe& pipe);

    VkDevice device_ = VK_NULL_HANDLE;
    int levels_ = 0;
    int fine_ = 0; ///< finest searched level
    bool pan_ = false;
    std::array<VkExtent2D, kMaxLevels> size_{};
    std::array<VkExtent2D, kMaxLevels> grid_{};

    VkSampler sampler_ = VK_NULL_HANDLE;
    Pipe luma_, down_, motion_, median_, compose_, pan_search_, pan_fill_;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;

    std::array<GpuImage, 2> history_{};                             // RGBA8 frames
    std::array<std::array<GpuImage, kMaxLevels>, 2> luma_img_{};    // R32F luma pyramid
    std::array<std::array<GpuImage, 2>, kMaxLevels> field_{};       // RGBA16F ping-pong, levels >= fine_
    std::array<GpuImage, kMaxLevels> pan_cost_{};                   // RGBA32F (cost, v), Pan mode, levels >= fine_
    GpuImage dummy_{};                                              // RGBA16F 1x1 zero
    std::array<std::array<GpuImage, kMaxOut>, 2> out_{};            // RGBA8 generated frames

    std::array<VkDescriptorSet, 2> lumaSet_{};
    std::array<std::array<VkDescriptorSet, kMaxLevels>, 2> downSet_{};
    std::array<std::array<std::array<VkDescriptorSet, 3>, kMaxLevels>, 2> motionSet_{};
    VkDescriptorSet medianSet_ = VK_NULL_HANDLE;
    std::array<std::array<VkDescriptorSet, kMaxLevels>, 2> panSet_{};
    VkDescriptorSet panFillSet_ = VK_NULL_HANDLE;
    std::array<std::array<std::array<VkDescriptorSet, kMaxOut>, 2>, 2> composeSet_{}; // [cur][slot][k]
};

} // namespace fg
