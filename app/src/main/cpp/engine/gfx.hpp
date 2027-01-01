// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "vkctx.hpp"

#include <cstdint>
#include <string>

namespace fg {

/// Push constants shared by blit.frag and warp.frag (see present_common.glsl).
struct PresentPush {
    float rect[4];      ///< content rect in logical uv (x, y, w, h)
    int32_t transform;  ///< 0..3 = clockwise pre-rotation by 0/90/180/270 degrees
    float t;            ///< interpolation position
    float flowSize[2];  ///< motion grid size in texels
    float params[4];    ///< warp tuning
    float vibrance;     ///< 0 off .. 1, set for the pass that draws to the screen
};
static_assert(sizeof(PresentPush) == 52, "push layout");

/// Graphics pipelines that draw into a colour render pass: a plain blit and
/// the motion-compensated warp of the built-in interpolator.
class GfxPipelines {
public:
    GfxPipelines() = default;
    GfxPipelines(const GfxPipelines&) = delete;
    GfxPipelines& operator=(const GfxPipelines&) = delete;
    ~GfxPipelines() { destroy(); }

    bool init(VkDevice device, VkPipelineCache cache, VkRenderPass renderPass, std::string& err);
    void destroy();

    /// allocate + write a blit set (one texture)
    VkDescriptorSet makeBlitSet(VkDescriptorPool pool, VkImageView view, VkImageLayout layout) const;
    /// allocate + write a warp set (prev, cur, flow)
    VkDescriptorSet makeWarpSet(VkDescriptorPool pool, VkImageView prev, VkImageView cur,
                                VkImageView flow) const;

    VkDevice device = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout blitSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout warpSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout blitLayout = VK_NULL_HANDLE;
    VkPipelineLayout warpLayout = VK_NULL_HANDLE;
    VkPipeline blit = VK_NULL_HANDLE;
    VkPipeline warp = VK_NULL_HANDLE;
};

/// Graphics pipeline drawing a fullscreen triangle (no vertex input, no blending,
/// dynamic viewport + scissor) into subpass 0 of {@code rp}.
VkPipeline makeFullscreenPipeline(VkDevice device, VkPipelineCache cache, VkRenderPass rp,
                                  VkPipelineLayout layout, VkShaderModule vs, VkShaderModule fs);

/// Default warp tuning parameters.
inline void defaultWarpParams(float out[4]) {
    out[0] = 0.08F; // luma mismatch where blending starts to back off
    out[1] = 4.0F;  // slope of the mismatch fall-off
    out[2] = 0.05F; // matching cost where the vector starts to be distrusted
    out[3] = 8.0F;  // slope of the cost fall-off
}

} // namespace fg
