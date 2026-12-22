/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk (lsfg-vk-common/src/vulkan/command_buffer.cpp).

#include "lsfg-vk-common/vulkan/command_buffer.hpp"
#include "lsfg-vk-common/helpers/errors.hpp"
#include "lsfg-vk-common/helpers/pointers.hpp"
#include "lsfg-vk-common/vulkan/descriptor_set.hpp"
#include "lsfg-vk-common/vulkan/fence.hpp"
#include "lsfg-vk-common/vulkan/shader.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

using namespace lsvk;

namespace {
    ls::owned_ptr<VkCommandBuffer> createCommandBuffer(const lsvk::Vulkan& vk) {
        VkCommandBuffer handle{};

        const VkCommandBufferAllocateInfo commandBufferInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = vk.cmdpool(),
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1
        };
        auto res = vk.df().AllocateCommandBuffers(vk.dev(), &commandBufferInfo, &handle);
        if (res != VK_SUCCESS)
            throw ls::vulkan_error(res, "vkAllocateCommandBuffers() failed");

        return ls::owned_ptr<VkCommandBuffer>(
            new VkCommandBuffer(handle),
            [dev = vk.dev(), pool = vk.cmdpool(), defunc = vk.df().FreeCommandBuffers](
                VkCommandBuffer& commandBufferModule
            ) {
                defunc(dev, pool, 1, &commandBufferModule);
            }
        );
    }
}

CommandBuffer::CommandBuffer(const lsvk::Vulkan& vk)
        : commandBuffer(createCommandBuffer(vk)) {}

void CommandBuffer::begin(const lsvk::Vulkan& vk) const {
    const VkCommandBufferBeginInfo beginInfo = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO
    };
    auto res = vk.df().BeginCommandBuffer(*this->commandBuffer, &beginInfo);
    if (res != VK_SUCCESS)
        throw ls::vulkan_error(res, "vkBeginCommandBuffer() failed");
}

void CommandBuffer::dispatch(const lsvk::Shader& shader, const lsvk::DescriptorSet& set,
        const std::vector<ImageAccess>& images, uint32_t x, uint32_t y, uint32_t z) const {
    uint32_t step = 0;
    for (const auto& i : images) {
        const LastUse& use = this->uses[i.image];
        step = std::max({ step, use.write, i.write ? use.read : 0U });
    }
    for (const auto& i : images) {
        LastUse& use = this->uses[i.image];
        (i.write ? use.write : use.read) = std::max(i.write ? use.write : use.read, step + 1);
    }
    this->queued.push_back({ shader.pipeline(), shader.pipelinelayout(), set.handle(), x, y, z, step });
}

void CommandBuffer::flush(const lsvk::Vulkan& vk) const {
    std::stable_sort(this->queued.begin(), this->queued.end(),
        [](const Pass& a, const Pass& b) { return a.step < b.step; });
    const VkMemoryBarrier barrier{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
    };
    for (size_t i = 0; i < this->queued.size(); i++) {
        const Pass& pass = this->queued.at(i);
        // the first one waits for earlier submissions
        if (i == 0 || pass.step != this->queued.at(i - 1).step)
            vk.df().CmdPipelineBarrier(*this->commandBuffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                0, 1, &barrier, 0, VK_NULL_HANDLE, 0, VK_NULL_HANDLE);
        if (i == 0 || pass.pipeline != this->queued.at(i - 1).pipeline)
            vk.df().CmdBindPipeline(*this->commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pass.pipeline);
        vk.df().CmdBindDescriptorSets(*this->commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
            pass.layout, 0, 1, &pass.set, 0, VK_NULL_HANDLE);
        vk.df().CmdDispatch(*this->commandBuffer, pass.x, pass.y, pass.z);
    }
    this->queued.clear();
    this->uses.clear();
}

void CommandBuffer::end(const lsvk::Vulkan& vk) const {
    this->flush(vk);
    auto res = vk.df().EndCommandBuffer(*this->commandBuffer);
    if (res != VK_SUCCESS)
        throw ls::vulkan_error(res, "vkEndCommandBuffer() failed");
}

void CommandBuffer::submit(const lsvk::Vulkan& vk, const std::vector<CommandBuffer>& cmdbufs, VkFence fence) {
    std::vector<VkCommandBuffer> handles;
    handles.reserve(cmdbufs.size());
    for (const auto& cmdbuf : cmdbufs)
        handles.push_back(cmdbuf.handle());
    const VkSubmitInfo submitInfo{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = static_cast<uint32_t>(handles.size()),
        .pCommandBuffers = handles.data()
    };
    auto res = vk.df().QueueSubmit(vk.queue(), 1, &submitInfo, fence);
    if (res != VK_SUCCESS)
        throw ls::vulkan_error(res, "vkQueueSubmit() failed");
}

void CommandBuffer::submit(const lsvk::Vulkan& vk, VkFence fence) const {
    const VkSubmitInfo submitInfo{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &*this->commandBuffer
    };
    auto res = vk.df().QueueSubmit(vk.queue(), 1, &submitInfo, fence);
    if (res != VK_SUCCESS)
        throw ls::vulkan_error(res, "vkQueueSubmit() failed");
}

void CommandBuffer::submit(const lsvk::Vulkan& vk) const {
    const lsvk::Fence fence{vk};
    this->submit(vk, fence.handle());
    if (!fence.wait(vk))
        throw ls::vulkan_error(VK_TIMEOUT, "Fence::wait() timed out");
}
