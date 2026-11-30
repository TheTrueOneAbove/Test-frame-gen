// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "vkctx.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace fg {

/// Device-local 2D image with a single mip level and a view.
struct GpuImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0;
    uint32_t height = 0;

    bool create(const VkCtx& ctx, uint32_t w, uint32_t h, VkFormat fmt,
                VkImageUsageFlags usage, std::string& err);
    void destroy(VkDevice device);
};

VkShaderModule makeShaderModule(VkDevice device, const uint32_t* code, size_t bytes);

VkSampler makeLinearClampSampler(VkDevice device);

/// Global memory barrier.
void memoryBarrier(VkCommandBuffer cmd,
                   VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                   VkPipelineStageFlags dstStage, VkAccessFlags dstAccess);

/// Layout transition / ownership transfer of a single-mip colour image.
void imageBarrier(VkCommandBuffer cmd, VkImage image,
                  VkImageLayout oldLayout, VkImageLayout newLayout,
                  VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                  VkPipelineStageFlags dstStage, VkAccessFlags dstAccess,
                  uint32_t srcFamily = VK_QUEUE_FAMILY_IGNORED,
                  uint32_t dstFamily = VK_QUEUE_FAMILY_IGNORED);

/// Write a combined image sampler descriptor.
VkWriteDescriptorSet writeSampled(VkDescriptorSet set, uint32_t binding,
                                  const VkDescriptorImageInfo* info);
/// Write a storage image descriptor.
VkWriteDescriptorSet writeStorage(VkDescriptorSet set, uint32_t binding,
                                  const VkDescriptorImageInfo* info);

/// Render pass with one colour attachment (cleared to black).
VkRenderPass makeColorRenderPass(VkDevice device, VkFormat format, VkImageLayout finalLayout);

} // namespace fg
