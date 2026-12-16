// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>

namespace fg {

/// Optional device capabilities that shaders (mostly the LSFG ones) may need.
struct DeviceCaps {
    uint32_t apiVersion = 0;     ///< device API version
    uint32_t maxSpirv = 0x10300; ///< highest SPIR-V version the device accepts
    bool fp16 = false;           ///< shaderFloat16 enabled
    bool int8 = false;           ///< shaderInt8 enabled
    bool int16 = false;          ///< shaderInt16 enabled
    bool extFormats = false;     ///< shaderStorageImageExtendedFormats enabled
    bool readNoFormat = false;   ///< shaderStorageImageReadWithoutFormat enabled
    bool writeNoFormat = false;  ///< shaderStorageImageWriteWithoutFormat enabled
    bool storage16 = false;      ///< storageBuffer16BitAccess enabled
    bool uniformStorage16 = false;
    bool pushConstant16 = false;
    bool inputOutput16 = false;
    bool memoryModel = false;    ///< vulkanMemoryModel enabled
    bool memoryModelDeviceScope = false;
    bool int64 = false;          ///< shaderInt64 enabled
    bool float64 = false;        ///< shaderFloat64 enabled
    bool subgroupCompute = false;///< subgroup ops available in compute shaders
    uint32_t subgroupOps = 0;    ///< VkSubgroupFeatureFlags
    uint32_t subgroupStages = 0; ///< VkShaderStageFlags with subgroup support
    uint32_t subgroupSize = 0, subgroupMinSize = 0, subgroupMaxSize = 0; ///< min/max: 0 below 1.3
    bool v13 = false;            ///< instance and device both at Vulkan 1.3+
    bool sync2 = false;          ///< synchronization2 enabled
    bool timestamps = false;     ///< queue supports timestamp queries
    bool lowPriority = false;    ///< queue created with LOW global priority
    float timestampPeriod = 1.0F;///< ns per timestamp tick
};

/// Owns the single Vulkan instance/device/queue used by the whole engine.
/// Every GPU stage (capture import, LSFG, built-in interpolation, present)
/// runs on this one queue, so no cross-device or cross-queue sync is needed.
class VkCtx {
public:
    VkCtx() = default;
    VkCtx(const VkCtx&) = delete;
    VkCtx& operator=(const VkCtx&) = delete;
    ~VkCtx() { destroy(); }

    /// @param allowFp16 enable shaderFloat16 when the device supports it
    bool init(bool allowFp16, std::string& err);

    /// Ask for a LOW global queue priority (set before init): the GPU then
    /// prefers other apps' work - the game - over FrameGen's.
    bool wantLowPriority = false;
    void destroy();

    [[nodiscard]] int32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags want) const;
    [[nodiscard]] bool formatHas(VkFormat format, VkFormatFeatureFlags features) const;

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceMemoryProperties memProps{};
    DeviceCaps caps{};

#ifdef __ANDROID__
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID getAhbProps = nullptr;
#endif
};

} // namespace fg
