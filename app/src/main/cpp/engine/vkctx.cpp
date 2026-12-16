// SPDX-License-Identifier: GPL-3.0-or-later
#include "vkctx.hpp"
#include "../common/log.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace fg {

namespace {

bool hasExt(const std::vector<VkExtensionProperties>& exts, const char* name) {
    return std::any_of(exts.begin(), exts.end(), [name](const VkExtensionProperties& e) {
        return std::strcmp(e.extensionName, name) == 0;
    });
}

} // namespace

bool VkCtx::init(bool allowFp16, std::string& err) {
    uint32_t instVersion = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion(&instVersion) != VK_SUCCESS)
        instVersion = VK_API_VERSION_1_0;
    if (instVersion < VK_API_VERSION_1_1) {
        err = "Vulkan 1.1 is required";
        return false;
    }

    std::vector<const char*> instExts;
#ifdef __ANDROID__
    instExts.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
    instExts.push_back(VK_KHR_ANDROID_SURFACE_EXTENSION_NAME);
#endif

    const VkApplicationInfo app{
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "FrameGen",
        .applicationVersion = VK_MAKE_API_VERSION(0, 1, 0, 0),
        .pEngineName = "FrameGen",
        .engineVersion = VK_MAKE_API_VERSION(0, 1, 0, 0),
        .apiVersion = std::min<uint32_t>(instVersion, VK_API_VERSION_1_3),
    };
    const VkInstanceCreateInfo ici{
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
        .enabledExtensionCount = static_cast<uint32_t>(instExts.size()),
        .ppEnabledExtensionNames = instExts.data(),
    };
    VkResult r = vkCreateInstance(&ici, nullptr, &instance);
    if (r != VK_SUCCESS) {
        err = "vkCreateInstance failed (" + std::to_string(r) + ")";
        return false;
    }

    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance, &count, nullptr);
    if (count == 0) {
        err = "No Vulkan device";
        return false;
    }
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance, &count, devices.data());
    phys = devices[0];
    vkGetPhysicalDeviceProperties(phys, &props);
    vkGetPhysicalDeviceMemoryProperties(phys, &memProps);
    caps.apiVersion = props.apiVersion;
    caps.timestampPeriod = props.limits.timestampPeriod;
    if (VK_API_VERSION_MAJOR(props.apiVersion) == 1 && VK_API_VERSION_MINOR(props.apiVersion) < 1) {
        err = "Device does not support Vulkan 1.1";
        return false;
    }
    const uint32_t minor = VK_API_VERSION_MINOR(props.apiVersion);
    caps.maxSpirv = minor >= 3 ? 0x10600 : (minor >= 2 ? 0x10500 : 0x10300);

    // Queue family: one universal queue for graphics + compute + present.
    uint32_t qfCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &qfCount, nullptr);
    std::vector<VkQueueFamilyProperties> qfs(qfCount);
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &qfCount, qfs.data());
    bool found = false;
    for (uint32_t i = 0; i < qfCount; i++) {
        const VkQueueFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        if ((qfs[i].queueFlags & need) == need) {
            family = i;
            found = true;
            caps.timestamps = qfs[i].timestampValidBits > 0;
            break;
        }
    }
    if (!found) {
        err = "No graphics+compute queue";
        return false;
    }

    // Device extensions.
    uint32_t extCount = 0;
    vkEnumerateDeviceExtensionProperties(phys, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> exts(extCount);
    vkEnumerateDeviceExtensionProperties(phys, nullptr, &extCount, exts.data());

    std::vector<const char*> devExts;
    auto addIf = [&](const char* name) {
        if (hasExt(exts, name)) {
            devExts.push_back(name);
            return true;
        }
        return false;
    };
#ifdef __ANDROID__
    const char* required[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME,
        VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,
    };
    for (const char* name : required) {
        if (!addIf(name)) {
            err = std::string("Missing Vulkan extension ") + name;
            return false;
        }
    }
    // Dependencies of the AHB extension; core in 1.1 but enable when listed.
    addIf(VK_KHR_SAMPLER_YCBCR_CONVERSION_EXTENSION_NAME);
    addIf(VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME);
    addIf(VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME);
    addIf(VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME);
    addIf(VK_KHR_BIND_MEMORY_2_EXTENSION_NAME);
    addIf(VK_KHR_MAINTENANCE1_EXTENSION_NAME);
#endif
    const bool v12 = minor >= 2;
    // SPIR-V 1.4 on Vulkan 1.1 drivers (needed by translated LSFG shaders)
    if (!v12 && hasExt(exts, VK_KHR_SPIRV_1_4_EXTENSION_NAME) &&
        hasExt(exts, VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME)) {
        addIf(VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME);
        addIf(VK_KHR_SPIRV_1_4_EXTENSION_NAME);
        caps.maxSpirv = 0x10400;
    }
    const bool hasF16Ext = v12 || addIf(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
    const bool hasVmmExt = v12 || addIf(VK_KHR_VULKAN_MEMORY_MODEL_EXTENSION_NAME);
    if (!v12) addIf(VK_KHR_16BIT_STORAGE_EXTENSION_NAME); // core in 1.1, harmless

    // Query optional features and enable exactly the supported ones we use.
    VkPhysicalDeviceVulkanMemoryModelFeatures vmm{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES};
    VkPhysicalDeviceShaderFloat16Int8Features f16{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES};
    VkPhysicalDevice16BitStorageFeatures s16{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
    VkPhysicalDeviceSynchronization2Features sync2{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
    // ZeroFG needs an effective Vulkan 1.3 (instance and device) with synchronization2.
    const bool v13 = minor >= 3 && instVersion >= VK_API_VERSION_1_3;
    VkPhysicalDeviceFeatures2 f2{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    void** tail = &f2.pNext;
    *tail = &s16;
    tail = &s16.pNext;
    if (hasF16Ext) {
        *tail = &f16;
        tail = &f16.pNext;
    }
    if (hasVmmExt) {
        *tail = &vmm;
        tail = &vmm.pNext;
    }
    if (v13) {
        *tail = &sync2;
        tail = &sync2.pNext;
    }
    vkGetPhysicalDeviceFeatures2(phys, &f2);

    VkPhysicalDeviceVulkanMemoryModelFeatures vmmOn{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES,
        .vulkanMemoryModel = vmm.vulkanMemoryModel,
        .vulkanMemoryModelDeviceScope = vmm.vulkanMemoryModel ? vmm.vulkanMemoryModelDeviceScope : VK_FALSE,
    };
    VkPhysicalDeviceShaderFloat16Int8Features f16On{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES,
        .shaderFloat16 = allowFp16 ? f16.shaderFloat16 : VK_FALSE,
        .shaderInt8 = f16.shaderInt8,
    };
    VkPhysicalDevice16BitStorageFeatures s16On{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES,
        .storageBuffer16BitAccess = s16.storageBuffer16BitAccess,
        .uniformAndStorageBuffer16BitAccess = s16.uniformAndStorageBuffer16BitAccess,
        .storagePushConstant16 = s16.storagePushConstant16,
        .storageInputOutput16 = s16.storageInputOutput16,
    };
    VkPhysicalDeviceFeatures2 f2On{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2On.features.shaderInt16 = f2.features.shaderInt16;
    f2On.features.shaderInt64 = f2.features.shaderInt64;
    f2On.features.shaderFloat64 = f2.features.shaderFloat64;
    f2On.features.shaderStorageImageExtendedFormats = f2.features.shaderStorageImageExtendedFormats;
    f2On.features.shaderStorageImageReadWithoutFormat = f2.features.shaderStorageImageReadWithoutFormat;
    f2On.features.shaderStorageImageWriteWithoutFormat = f2.features.shaderStorageImageWriteWithoutFormat;
    tail = &f2On.pNext;
    *tail = &s16On;
    tail = &s16On.pNext;
    if (hasF16Ext) {
        *tail = &f16On;
        tail = &f16On.pNext;
    }
    if (hasVmmExt) {
        *tail = &vmmOn;
        tail = &vmmOn.pNext;
    }
    VkPhysicalDeviceSynchronization2Features sync2On{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES,
        .synchronization2 = sync2.synchronization2};
    if (v13) {
        *tail = &sync2On;
        tail = &sync2On.pNext;
    }

    caps.v13 = v13;
    caps.sync2 = v13 && sync2On.synchronization2;
    caps.fp16 = hasF16Ext && f16On.shaderFloat16;
    caps.int8 = hasF16Ext && f16On.shaderInt8;
    caps.int16 = f2On.features.shaderInt16;
    caps.extFormats = f2On.features.shaderStorageImageExtendedFormats;
    caps.readNoFormat = f2On.features.shaderStorageImageReadWithoutFormat;
    caps.writeNoFormat = f2On.features.shaderStorageImageWriteWithoutFormat;
    caps.storage16 = s16On.storageBuffer16BitAccess;
    caps.uniformStorage16 = s16On.uniformAndStorageBuffer16BitAccess;
    caps.pushConstant16 = s16On.storagePushConstant16;
    caps.inputOutput16 = s16On.storageInputOutput16;
    caps.memoryModel = hasVmmExt && vmmOn.vulkanMemoryModel;
    caps.memoryModelDeviceScope = hasVmmExt && vmmOn.vulkanMemoryModelDeviceScope;
    caps.int64 = f2On.features.shaderInt64;
    caps.float64 = f2On.features.shaderFloat64;

    VkPhysicalDeviceSubgroupProperties subgroup{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceSubgroupSizeControlProperties sizeCtl{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES};
    if (v13) subgroup.pNext = &sizeCtl;
    VkPhysicalDeviceProperties2 props2{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &subgroup};
    vkGetPhysicalDeviceProperties2(phys, &props2);
    caps.subgroupCompute = (subgroup.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) != 0;
    caps.subgroupOps = subgroup.supportedOperations;
    caps.subgroupStages = subgroup.supportedStages;
    caps.subgroupSize = subgroup.subgroupSize;
    caps.subgroupMinSize = sizeCtl.minSubgroupSize;
    caps.subgroupMaxSize = sizeCtl.maxSubgroupSize;

    const float priority = wantLowPriority ? 0.0F : 1.0F;
    const char* gpExt = nullptr;
    if (wantLowPriority) {
        if (hasExt(exts, VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME))
            gpExt = VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME;
        else if (hasExt(exts, VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME))
            gpExt = VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME;
    }
    const VkDeviceQueueGlobalPriorityCreateInfoKHR gp{
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR,
        .globalPriority = VK_QUEUE_GLOBAL_PRIORITY_LOW_KHR,
    };
    VkDeviceQueueCreateInfo qci{
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .pNext = gpExt != nullptr ? &gp : nullptr,
        .queueFamilyIndex = family,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };
    if (gpExt != nullptr)
        devExts.push_back(gpExt);
    VkDeviceCreateInfo dci{
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &f2On,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &qci,
        .enabledExtensionCount = static_cast<uint32_t>(devExts.size()),
        .ppEnabledExtensionNames = devExts.data(),
    };
    r = vkCreateDevice(phys, &dci, nullptr, &device);
    if (r != VK_SUCCESS && gpExt != nullptr) {
        // the driver refused the priority (or the extension): use the default queue
        LOGW("low-priority queue unavailable (%d), using the default priority", static_cast<int>(r));
        devExts.pop_back();
        qci.pNext = nullptr;
        dci.enabledExtensionCount = static_cast<uint32_t>(devExts.size());
        gpExt = nullptr;
        r = vkCreateDevice(phys, &dci, nullptr, &device);
    }
    caps.lowPriority = gpExt != nullptr && r == VK_SUCCESS;
    if (r != VK_SUCCESS) {
        err = "vkCreateDevice failed (" + std::to_string(r) + ")";
        return false;
    }
    vkGetDeviceQueue(device, family, 0, &queue);

#ifdef __ANDROID__
    getAhbProps = reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(
        vkGetDeviceProcAddr(device, "vkGetAndroidHardwareBufferPropertiesANDROID"));
    if (!getAhbProps) {
        err = "vkGetAndroidHardwareBufferPropertiesANDROID unavailable";
        return false;
    }
#endif

    LOGI("Vulkan device: %s api=%u.%u fp16=%d extFmt=%d wNoFmt=%d vmm=%d sync2=%d lowPrio=%d",
         props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), minor,
         caps.fp16, caps.extFormats, caps.writeNoFormat, caps.memoryModel, caps.sync2, caps.lowPriority);
    return true;
}

void VkCtx::destroy() {
    if (device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device);
        vkDestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
    }
    if (instance != VK_NULL_HANDLE) {
        vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
    }
    queue = VK_NULL_HANDLE;
    phys = VK_NULL_HANDLE;
}

int32_t VkCtx::findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags want) const {
    for (uint32_t i = 0; i < memProps.memoryTypeCount; i++) {
        if ((typeBits & (1U << i)) && (memProps.memoryTypes[i].propertyFlags & want) == want)
            return static_cast<int32_t>(i);
    }
    return -1;
}

bool VkCtx::formatHas(VkFormat format, VkFormatFeatureFlags features) const {
    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(phys, format, &fp);
    return (fp.optimalTilingFeatures & features) == features;
}

} // namespace fg
