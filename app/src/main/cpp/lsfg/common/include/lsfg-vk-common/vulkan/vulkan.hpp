/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk (lsfg-vk-common/vulkan/vulkan.hpp).
// FrameGen change: instead of creating its own VkInstance/VkDevice, the
// wrapper borrows the engine's single device and queue, so LSFG output never
// crosses a device boundary (no FD export, no cross-device semaphores).

#pragma once

#include <bitset>
#include <cstdint>
#include <filesystem>
#include <optional>

#include <vulkan/vulkan_core.h>

namespace lsvk {

    /// vulkan device function pointers (subset used by the backend)
    struct VulkanDeviceFuncs {
        PFN_vkDeviceWaitIdle DeviceWaitIdle;
        PFN_vkCreateCommandPool CreateCommandPool;
        PFN_vkDestroyCommandPool DestroyCommandPool;
        PFN_vkCreateDescriptorPool CreateDescriptorPool;
        PFN_vkDestroyDescriptorPool DestroyDescriptorPool;
        PFN_vkCreateBuffer CreateBuffer;
        PFN_vkDestroyBuffer DestroyBuffer;
        PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements;
        PFN_vkAllocateMemory AllocateMemory;
        PFN_vkFreeMemory FreeMemory;
        PFN_vkBindBufferMemory BindBufferMemory;
        PFN_vkMapMemory MapMemory;
        PFN_vkUnmapMemory UnmapMemory;
        PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
        PFN_vkFreeCommandBuffers FreeCommandBuffers;
        PFN_vkBeginCommandBuffer BeginCommandBuffer;
        PFN_vkEndCommandBuffer EndCommandBuffer;
        PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
        PFN_vkCmdBindPipeline CmdBindPipeline;
        PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets;
        PFN_vkCmdDispatch CmdDispatch;
        PFN_vkCmdClearColorImage CmdClearColorImage;
        PFN_vkQueueSubmit QueueSubmit;
        PFN_vkAllocateDescriptorSets AllocateDescriptorSets;
        PFN_vkFreeDescriptorSets FreeDescriptorSets;
        PFN_vkUpdateDescriptorSets UpdateDescriptorSets;
        PFN_vkCreateFence CreateFence;
        PFN_vkDestroyFence DestroyFence;
        PFN_vkResetFences ResetFences;
        PFN_vkWaitForFences WaitForFences;
        PFN_vkCreateImage CreateImage;
        PFN_vkDestroyImage DestroyImage;
        PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements;
        PFN_vkBindImageMemory BindImageMemory;
        PFN_vkCreateImageView CreateImageView;
        PFN_vkDestroyImageView DestroyImageView;
        PFN_vkCreateSampler CreateSampler;
        PFN_vkDestroySampler DestroySampler;
        PFN_vkCreateShaderModule CreateShaderModule;
        PFN_vkDestroyShaderModule DestroyShaderModule;
        PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout;
        PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout;
        PFN_vkCreatePipelineLayout CreatePipelineLayout;
        PFN_vkDestroyPipelineLayout DestroyPipelineLayout;
        PFN_vkCreatePipelineCache CreatePipelineCache;
        PFN_vkDestroyPipelineCache DestroyPipelineCache;
        PFN_vkGetPipelineCacheData GetPipelineCacheData;
        PFN_vkCreateComputePipelines CreateComputePipelines;
        PFN_vkDestroyPipeline DestroyPipeline;
        PFN_vkCreateQueryPool CreateQueryPool;
        PFN_vkDestroyQueryPool DestroyQueryPool;
        PFN_vkCmdResetQueryPool CmdResetQueryPool;
        PFN_vkCmdWriteTimestamp CmdWriteTimestamp;
        PFN_vkGetQueryPoolResults GetQueryPoolResults;
    };

    /// borrowed vulkan device
    class Vulkan {
    public:
        /// wrap an existing device
        /// @param physdev physical device handle
        /// @param device logical device handle (not owned)
        /// @param queue queue used for all submissions (not owned)
        /// @param queueFamily queue family index of the queue
        /// @param fp16 whether shaderFloat16 is enabled on the device
        /// @param cachefile optional path to a pipeline cache file
        /// @throws ls::vulkan_error on failure
        Vulkan(VkPhysicalDevice physdev, VkDevice device, VkQueue queue,
            uint32_t queueFamily, bool fp16,
            const std::optional<std::filesystem::path>& cachefile = std::nullopt);

        /// find a memory type index
        /// @param validTypes bitset of valid memory types
        /// @param hostVisibility whether the memory should be host visible
        /// @return the memory type index
        [[nodiscard]] std::optional<uint32_t> findMemoryTypeIndex(
            std::bitset<32> validTypes, bool hostVisibility) const;

        /// persist the pipeline cache to file, silently failing on error
        void persistPipelineCache() const noexcept;

        [[nodiscard]] VkDevice dev() const { return this->device; }
        [[nodiscard]] VkPhysicalDevice physdev() const { return this->phys_dev; }
        [[nodiscard]] VkCommandPool cmdpool() const { return this->cmdPool; }
        [[nodiscard]] VkPipelineCache cache() const { return this->pipelineCache; }
        [[nodiscard]] VkQueue queue() const { return this->computeQueue; }
        [[nodiscard]] bool supportsFP16() const { return this->fp16; }
        [[nodiscard]] const VulkanDeviceFuncs& df() const { return this->device_funcs; }

        Vulkan(const Vulkan&) = delete;
        Vulkan& operator=(const Vulkan&) = delete;
        Vulkan(Vulkan&&) = delete;
        Vulkan& operator=(Vulkan&&) = delete;
        ~Vulkan();
    private:
        VkPhysicalDevice phys_dev;
        VkDevice device;
        VkQueue computeQueue;
        bool fp16;
        VulkanDeviceFuncs device_funcs{};
        VkPhysicalDeviceMemoryProperties memProps{};

        VkCommandPool cmdPool{VK_NULL_HANDLE};
        VkPipelineCache pipelineCache{VK_NULL_HANDLE};
        std::optional<std::filesystem::path> cachefile;
    };
}
