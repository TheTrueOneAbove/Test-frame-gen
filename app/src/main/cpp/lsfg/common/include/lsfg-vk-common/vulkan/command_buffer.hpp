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
#include <unordered_map>
#include <vector>

#include <vulkan/vulkan_core.h>

namespace lsvk {

    using Barrier = VkImageMemoryBarrier;

    /// an image a compute pass reads or writes
    struct ImageAccess { VkImage image; bool write; };

    /// vulkan command buffer
    class CommandBuffer {
    public:
        /// create a command buffer
        /// @throws ls::vulkan_error on failure
        CommandBuffer(const lsvk::Vulkan& vk);

        /// begin recording commands (the buffer can be submitted again once it has finished)
        void begin(const lsvk::Vulkan& vk) const;

        /// queue a compute pass: recorded by flush() / end()
        void dispatch(const lsvk::Shader& shader, const lsvk::DescriptorSet& set,
            const std::vector<ImageAccess>& images, uint32_t x, uint32_t y, uint32_t z) const;

        /// record the queued passes. Passes that don't touch each other's images run together,
        /// so the GPU drains once per step of the longest chain instead of once per pass.
        void flush(const lsvk::Vulkan& vk) const;

        /// end recording commands
        void end(const lsvk::Vulkan& vk) const;

        /// submit the command buffer to the shared queue
        /// @param fence optional fence to signal on completion
        void submit(const lsvk::Vulkan& vk, VkFence fence) const;

        /// submit several command buffers, in order, in one call
        static void submit(const lsvk::Vulkan& vk, const std::vector<CommandBuffer>& cmdbufs, VkFence fence);

        /// submit the command buffer and wait for completion
        void submit(const lsvk::Vulkan& vk) const;

        /// get the raw handle
        [[nodiscard]] VkCommandBuffer handle() const { return *this->commandBuffer; }
    private:
        struct Pass {
            VkPipeline pipeline;
            VkPipelineLayout layout;
            VkDescriptorSet set;
            uint32_t x, y, z;
            uint32_t step; // position in the longest chain of dependent passes
        };
        struct LastUse { uint32_t read, write; }; // step after the last read / write, 0: none

        ls::owned_ptr<VkCommandBuffer> commandBuffer;
        mutable std::vector<Pass> queued;
        mutable std::unordered_map<VkImage, LastUse> uses;
    };
}
