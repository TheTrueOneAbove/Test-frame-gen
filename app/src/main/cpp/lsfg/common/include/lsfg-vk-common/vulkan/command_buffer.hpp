/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk. FrameGen change: submissions go to the single engine
// queue; ordering between submissions is guaranteed by pipeline barriers
// (whose scopes span earlier submissions on the same queue), so the timeline
// semaphore plumbing of the Linux layer is not needed.

#pragma once

#include "../helpers/pointers.hpp"
#include "descriptor_set.hpp"
#include "shader.hpp"
#include "vulkan.hpp"

#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

namespace lsvk {

    using Barrier = VkImageMemoryBarrier;

    /// vulkan command buffer
    class CommandBuffer {
    public:
        /// create a command buffer
        /// @throws ls::vulkan_error on failure
        CommandBuffer(const lsvk::Vulkan& vk);

        /// begin recording commands
        void begin(const lsvk::Vulkan& vk) const;

        /// insert a bunch of barriers
        void insertBarriers(const lsvk::Vulkan& vk,
            const std::vector<lsvk::Barrier>& barriers) const;

        /// dispatch a compute shader
        void dispatch(const lsvk::Vulkan& vk, const lsvk::Shader& shader,
            const lsvk::DescriptorSet& set,
            const std::vector<lsvk::Barrier>& barriers,
            uint32_t x, uint32_t y, uint32_t z) const;

        /// end recording commands
        void end(const lsvk::Vulkan& vk) const;

        /// submit the command buffer to the shared queue
        /// @param fence optional fence to signal on completion
        void submit(const lsvk::Vulkan& vk, VkFence fence) const;

        /// submit the command buffer and wait for completion
        void submit(const lsvk::Vulkan& vk) const;

        /// get the raw handle
        [[nodiscard]] VkCommandBuffer handle() const { return *this->commandBuffer; }
    private:
        ls::owned_ptr<VkCommandBuffer> commandBuffer;
    };
}
