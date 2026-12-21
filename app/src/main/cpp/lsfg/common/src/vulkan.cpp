/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk (lsfg-vk-common/src/vulkan/vulkan.cpp), see vulkan.hpp.

#include "lsfg-vk-common/vulkan/vulkan.hpp"
#include "lsfg-vk-common/helpers/errors.hpp"

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <vector>

#include <vulkan/vulkan_core.h>

using namespace lsvk;

namespace {
    template<typename T>
    T dpa(VkDevice device, const char* name) {
        auto func = reinterpret_cast<T>(vkGetDeviceProcAddr(device, name));
        if (!func)
            throw ls::vulkan_error("failed to get device proc addr for " + std::string(name));
        return func;
    }

    VulkanDeviceFuncs loadFuncs(VkDevice d) {
        return {
            .DeviceWaitIdle = dpa<PFN_vkDeviceWaitIdle>(d, "vkDeviceWaitIdle"),
            .CreateCommandPool = dpa<PFN_vkCreateCommandPool>(d, "vkCreateCommandPool"),
            .DestroyCommandPool = dpa<PFN_vkDestroyCommandPool>(d, "vkDestroyCommandPool"),
            .CreateDescriptorPool = dpa<PFN_vkCreateDescriptorPool>(d, "vkCreateDescriptorPool"),
            .DestroyDescriptorPool = dpa<PFN_vkDestroyDescriptorPool>(d, "vkDestroyDescriptorPool"),
            .CreateBuffer = dpa<PFN_vkCreateBuffer>(d, "vkCreateBuffer"),
            .DestroyBuffer = dpa<PFN_vkDestroyBuffer>(d, "vkDestroyBuffer"),
            .GetBufferMemoryRequirements =
                dpa<PFN_vkGetBufferMemoryRequirements>(d, "vkGetBufferMemoryRequirements"),
            .AllocateMemory = dpa<PFN_vkAllocateMemory>(d, "vkAllocateMemory"),
            .FreeMemory = dpa<PFN_vkFreeMemory>(d, "vkFreeMemory"),
            .BindBufferMemory = dpa<PFN_vkBindBufferMemory>(d, "vkBindBufferMemory"),
            .MapMemory = dpa<PFN_vkMapMemory>(d, "vkMapMemory"),
            .UnmapMemory = dpa<PFN_vkUnmapMemory>(d, "vkUnmapMemory"),
            .AllocateCommandBuffers = dpa<PFN_vkAllocateCommandBuffers>(d, "vkAllocateCommandBuffers"),
            .FreeCommandBuffers = dpa<PFN_vkFreeCommandBuffers>(d, "vkFreeCommandBuffers"),
            .BeginCommandBuffer = dpa<PFN_vkBeginCommandBuffer>(d, "vkBeginCommandBuffer"),
            .EndCommandBuffer = dpa<PFN_vkEndCommandBuffer>(d, "vkEndCommandBuffer"),
            .CmdPipelineBarrier = dpa<PFN_vkCmdPipelineBarrier>(d, "vkCmdPipelineBarrier"),
            .CmdBindPipeline = dpa<PFN_vkCmdBindPipeline>(d, "vkCmdBindPipeline"),
            .CmdBindDescriptorSets = dpa<PFN_vkCmdBindDescriptorSets>(d, "vkCmdBindDescriptorSets"),
            .CmdDispatch = dpa<PFN_vkCmdDispatch>(d, "vkCmdDispatch"),
            .CmdClearColorImage = dpa<PFN_vkCmdClearColorImage>(d, "vkCmdClearColorImage"),
            .QueueSubmit = dpa<PFN_vkQueueSubmit>(d, "vkQueueSubmit"),
            .AllocateDescriptorSets = dpa<PFN_vkAllocateDescriptorSets>(d, "vkAllocateDescriptorSets"),
            .FreeDescriptorSets = dpa<PFN_vkFreeDescriptorSets>(d, "vkFreeDescriptorSets"),
            .UpdateDescriptorSets = dpa<PFN_vkUpdateDescriptorSets>(d, "vkUpdateDescriptorSets"),
            .CreateFence = dpa<PFN_vkCreateFence>(d, "vkCreateFence"),
            .DestroyFence = dpa<PFN_vkDestroyFence>(d, "vkDestroyFence"),
            .ResetFences = dpa<PFN_vkResetFences>(d, "vkResetFences"),
            .WaitForFences = dpa<PFN_vkWaitForFences>(d, "vkWaitForFences"),
            .CreateImage = dpa<PFN_vkCreateImage>(d, "vkCreateImage"),
            .DestroyImage = dpa<PFN_vkDestroyImage>(d, "vkDestroyImage"),
            .GetImageMemoryRequirements =
                dpa<PFN_vkGetImageMemoryRequirements>(d, "vkGetImageMemoryRequirements"),
            .BindImageMemory = dpa<PFN_vkBindImageMemory>(d, "vkBindImageMemory"),
            .CreateImageView = dpa<PFN_vkCreateImageView>(d, "vkCreateImageView"),
            .DestroyImageView = dpa<PFN_vkDestroyImageView>(d, "vkDestroyImageView"),
            .CreateSampler = dpa<PFN_vkCreateSampler>(d, "vkCreateSampler"),
            .DestroySampler = dpa<PFN_vkDestroySampler>(d, "vkDestroySampler"),
            .CreateShaderModule = dpa<PFN_vkCreateShaderModule>(d, "vkCreateShaderModule"),
            .DestroyShaderModule = dpa<PFN_vkDestroyShaderModule>(d, "vkDestroyShaderModule"),
            .CreateDescriptorSetLayout =
                dpa<PFN_vkCreateDescriptorSetLayout>(d, "vkCreateDescriptorSetLayout"),
            .DestroyDescriptorSetLayout =
                dpa<PFN_vkDestroyDescriptorSetLayout>(d, "vkDestroyDescriptorSetLayout"),
            .CreatePipelineLayout = dpa<PFN_vkCreatePipelineLayout>(d, "vkCreatePipelineLayout"),
            .DestroyPipelineLayout = dpa<PFN_vkDestroyPipelineLayout>(d, "vkDestroyPipelineLayout"),
            .CreatePipelineCache = dpa<PFN_vkCreatePipelineCache>(d, "vkCreatePipelineCache"),
            .DestroyPipelineCache = dpa<PFN_vkDestroyPipelineCache>(d, "vkDestroyPipelineCache"),
            .GetPipelineCacheData = dpa<PFN_vkGetPipelineCacheData>(d, "vkGetPipelineCacheData"),
            .CreateComputePipelines = dpa<PFN_vkCreateComputePipelines>(d, "vkCreateComputePipelines"),
            .DestroyPipeline = dpa<PFN_vkDestroyPipeline>(d, "vkDestroyPipeline"),
            .CreateQueryPool = dpa<PFN_vkCreateQueryPool>(d, "vkCreateQueryPool"),
            .DestroyQueryPool = dpa<PFN_vkDestroyQueryPool>(d, "vkDestroyQueryPool"),
            .CmdResetQueryPool = dpa<PFN_vkCmdResetQueryPool>(d, "vkCmdResetQueryPool"),
            .CmdWriteTimestamp = dpa<PFN_vkCmdWriteTimestamp>(d, "vkCmdWriteTimestamp"),
            .GetQueryPoolResults = dpa<PFN_vkGetQueryPoolResults>(d, "vkGetQueryPoolResults"),
        };
    }

    std::vector<uint8_t> readCacheFile(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file.is_open())
            return {};
        const auto size = static_cast<std::streamsize>(file.tellg());
        if (size <= 0)
            return {};
        std::vector<uint8_t> data(static_cast<size_t>(size));
        file.seekg(0, std::ios::beg);
        if (!file.read(reinterpret_cast<char*>(data.data()), size))
            return {};
        return data;
    }
}

Vulkan::Vulkan(VkPhysicalDevice physdev, VkDevice device, VkQueue queue,
        uint32_t queueFamily, bool fp16,
        const std::optional<std::filesystem::path>& cachefile) :
    phys_dev(physdev), device(device), computeQueue(queue), fp16(fp16),
    device_funcs(loadFuncs(device)), cachefile(cachefile) {
    vkGetPhysicalDeviceMemoryProperties(physdev, &this->memProps);

    const VkCommandPoolCreateInfo cmdpoolInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = queueFamily
    };
    auto res = this->device_funcs.CreateCommandPool(device, &cmdpoolInfo, nullptr, &this->cmdPool);
    if (res != VK_SUCCESS)
        throw ls::vulkan_error(res, "vkCreateCommandPool() failed");

    std::vector<uint8_t> cache;
    if (cachefile)
        cache = readCacheFile(*cachefile);
    VkPipelineCacheCreateInfo cacheInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
        .initialDataSize = cache.size(),
        .pInitialData = cache.empty() ? nullptr : cache.data()
    };
    res = this->device_funcs.CreatePipelineCache(device, &cacheInfo, nullptr, &this->pipelineCache);
    if (res != VK_SUCCESS && !cache.empty()) {
        // corrupt/incompatible cache data: retry empty
        cacheInfo.initialDataSize = 0;
        cacheInfo.pInitialData = nullptr;
        res = this->device_funcs.CreatePipelineCache(device, &cacheInfo, nullptr, &this->pipelineCache);
    }
    if (res != VK_SUCCESS) {
        this->device_funcs.DestroyCommandPool(device, this->cmdPool, nullptr);
        throw ls::vulkan_error(res, "vkCreatePipelineCache() failed");
    }
}

Vulkan::~Vulkan() {
    if (this->pipelineCache != VK_NULL_HANDLE)
        this->device_funcs.DestroyPipelineCache(this->device, this->pipelineCache, nullptr);
    if (this->cmdPool != VK_NULL_HANDLE)
        this->device_funcs.DestroyCommandPool(this->device, this->cmdPool, nullptr);
}

std::optional<uint32_t> Vulkan::findMemoryTypeIndex(
        std::bitset<32> validTypes, bool hostVisibility) const {
    const VkMemoryPropertyFlags desiredProps = hostVisibility ?
        (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) :
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

    for (uint32_t i = 0; i < this->memProps.memoryTypeCount; ++i)
        if (validTypes.test(i) &&
                (this->memProps.memoryTypes[i].propertyFlags & desiredProps) == desiredProps)
            return i;

    return std::nullopt;
}

void Vulkan::persistPipelineCache() const noexcept {
    if (!this->cachefile)
        return;

    size_t cacheSize{};
    auto res = this->device_funcs.GetPipelineCacheData(this->device, this->pipelineCache,
        &cacheSize, nullptr);
    if (res != VK_SUCCESS || cacheSize == 0)
        return;

    std::vector<uint8_t> cacheData(cacheSize);
    res = this->device_funcs.GetPipelineCacheData(this->device, this->pipelineCache,
        &cacheSize, cacheData.data());
    if (res != VK_SUCCESS)
        return;

    try {
        std::ofstream file(*this->cachefile, std::ios::binary | std::ios::trunc);
        if (!file.is_open())
            return;
        file.write(reinterpret_cast<const char*>(cacheData.data()),
            static_cast<std::streamsize>(cacheSize));
    } catch (...) {
        // best effort
    }
}
