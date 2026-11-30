/* SPDX-License-Identifier: GPL-3.0-or-later */

#pragma once

#include "../helpers/managed_shader.hpp"
#include "../helpers/utils.hpp"
#include "lsfg-vk-common/vulkan/command_buffer.hpp"
#include "lsfg-vk-common/vulkan/image.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <vector>

#include <vulkan/vulkan_core.h>

namespace ctx { struct Ctx; }

namespace lsfgvk::backend {
    /// beta shaderchain
    class Beta1 {
    public:
        /// create a beta shaderchain
        /// @param ctx context
        /// @param sourceImages source images
        Beta1(const Ctx& ctx,
            const std::vector<lsvk::Image>& sourceImages);

        /// prepare the shaderchain initially
        /// @param images vector to fill with image handles
        void prepare(std::vector<VkImage>& images) const;

        /// render the beta shaderchain
        /// @param vk the vulkan instance
        /// @param cmd command buffer
        void render(const lsvk::Vulkan& vk, const lsvk::CommandBuffer& cmd) const;

        /// get the generated images
        /// @return vector of images
        [[nodiscard]] const auto& getImages() const { return this->images; }
    private:
        std::vector<lsvk::Image> tempImages0;
        std::vector<lsvk::Image> tempImages1;
        std::vector<lsvk::Image> images;

        std::vector<ManagedShader> sets;
        VkExtent2D dispatchExtent0{};
        VkExtent2D dispatchExtent1{};
    };
}
