/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk. FrameGen change: images are always device-local
// allocations on the shared engine device (no FD import/export).

#pragma once

#include "../helpers/pointers.hpp"
#include "vulkan.hpp"

#include <vulkan/vulkan_core.h>

namespace lsvk {
    /// vulkan image
    class Image {
    public:
        /// create an image
        /// @param vk the vulkan instance
        /// @param extent extent of the image in pixels
        /// @param format vulkan format of the image
        /// @param usage usage flags
        /// @throws ls::vulkan_error on failure
        Image(const lsvk::Vulkan& vk,
            VkExtent2D extent,
            VkFormat format = VK_FORMAT_R8G8B8A8_UNORM,
            VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                VK_IMAGE_USAGE_TRANSFER_DST_BIT);

        /// get the image handle
        [[nodiscard]] const auto& handle() const { return this->image.get(); }
        /// get the image view handle
        [[nodiscard]] const auto& imageview() const { return this->view.get(); }
        /// get the extent of the image
        [[nodiscard]] VkExtent2D getExtent() const { return this->extent; }
    private:
        ls::owned_ptr<VkImage> image;
        ls::owned_ptr<VkDeviceMemory> memory;
        ls::owned_ptr<VkImageView> view;

        VkExtent2D extent{};
    };
}
