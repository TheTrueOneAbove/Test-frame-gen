// SPDX-License-Identifier: GPL-3.0-or-later
#include "capture.hpp"
#include "../common/log.hpp"

#include <utility>

namespace fg {

bool FrameReader::create(int32_t width, int32_t height, uint64_t usage, std::function<void()> onFrame,
                         std::string& err) {
    destroy();
    onFrame_ = std::move(onFrame);
    // 4 images: up to 2 held by in-flight GPU copies + headroom for
    // acquireLatestImage, which needs a free slot to skip stale frames.
    media_status_t s = AImageReader_newWithUsage(width, height, AIMAGE_FORMAT_RGBA_8888,
                                                 usage, 4,
                                                 &reader_);
    if (s != AMEDIA_OK || reader_ == nullptr) {
        err = "AImageReader_newWithUsage failed (" + std::to_string(s) + ")";
        reader_ = nullptr;
        return false;
    }
    AImageReader_ImageListener listener{this, &FrameReader::onImageAvailable};
    s = AImageReader_setImageListener(reader_, &listener);
    if (s != AMEDIA_OK) {
        err = "AImageReader_setImageListener failed (" + std::to_string(s) + ")";
        destroy();
        return false;
    }
    s = AImageReader_getWindow(reader_, &window_);
    if (s != AMEDIA_OK || window_ == nullptr) {
        err = "AImageReader_getWindow failed (" + std::to_string(s) + ")";
        destroy();
        return false;
    }
    LOGI("FrameReader %dx%d ready (usage 0x%llx)", width, height, static_cast<unsigned long long>(usage));
    return true;
}

void FrameReader::destroy() {
    if (reader_ != nullptr) {
        // Callers delete every AImage they hold before this point: the reader
        // invalidates outstanding images when it is deleted.
        AImageReader_setImageListener(reader_, nullptr);
        AImageReader_delete(reader_);
    }
    reader_ = nullptr;
    window_ = nullptr;
}

AImage* FrameReader::acquireLatest() {
    if (reader_ == nullptr)
        return nullptr;
    AImage* image = nullptr;
    const media_status_t s = AImageReader_acquireLatestImage(reader_, &image);
    if (s != AMEDIA_OK)
        return nullptr;
    return image;
}

void FrameReader::onImageAvailable(void* context, AImageReader* /*reader*/) {
    auto* self = static_cast<FrameReader*>(context);
    if (self != nullptr && self->onFrame_)
        self->onFrame_();
}

const AhbImporter::Entry* AhbImporter::get(AHardwareBuffer* buffer, std::string& err) {
    auto it = cache_.find(buffer);
    if (it != cache_.end())
        return &it->second;

    // A reader only cycles a handful of buffers; a growing cache means the
    // producer reallocated. Callers clear it when the GPU is idle.
    AHardwareBuffer_Desc desc{};
    AHardwareBuffer_describe(buffer, &desc);

    VkAndroidHardwareBufferFormatPropertiesANDROID fmt{
        .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
    VkAndroidHardwareBufferPropertiesANDROID props{
        .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID,
        .pNext = &fmt};
    VkResult r = ctx_.getAhbProps(ctx_.device, buffer, &props);
    if (r != VK_SUCCESS) {
        err = "vkGetAndroidHardwareBufferPropertiesANDROID failed (" + std::to_string(r) + ")";
        return nullptr;
    }
    if (fmt.format == VK_FORMAT_UNDEFINED) {
        err = "Capture buffer uses an opaque vendor format";
        return nullptr;
    }

    Entry e{};
    e.format = fmt.format;
    e.width = desc.width;
    e.height = desc.height;
    e.blitSource = (fmt.formatFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) != 0;

    const VkExternalMemoryImageCreateInfo ext{
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID,
    };
    const VkImageCreateInfo ici{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &ext,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = fmt.format,
        .extent = {desc.width, desc.height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    r = vkCreateImage(ctx_.device, &ici, nullptr, &e.image);
    if (r != VK_SUCCESS) {
        err = "vkCreateImage(AHB) failed (" + std::to_string(r) + ")";
        return nullptr;
    }
    uint32_t typeIndex = 0;
    while (typeIndex < 32 && (props.memoryTypeBits & (1U << typeIndex)) == 0)
        typeIndex++;
    if (typeIndex >= 32) {
        vkDestroyImage(ctx_.device, e.image, nullptr);
        err = "No memory type for capture buffer";
        return nullptr;
    }
    const VkImportAndroidHardwareBufferInfoANDROID import{
        .sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,
        .buffer = buffer,
    };
    const VkMemoryDedicatedAllocateInfo dedicated{
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
        .pNext = &import,
        .image = e.image,
    };
    const VkMemoryAllocateInfo mai{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = &dedicated,
        .allocationSize = props.allocationSize,
        .memoryTypeIndex = typeIndex,
    };
    r = vkAllocateMemory(ctx_.device, &mai, nullptr, &e.memory);
    if (r != VK_SUCCESS) {
        vkDestroyImage(ctx_.device, e.image, nullptr);
        err = "vkAllocateMemory(AHB) failed (" + std::to_string(r) + ")";
        return nullptr;
    }
    r = vkBindImageMemory(ctx_.device, e.image, e.memory, 0);
    if (r != VK_SUCCESS) {
        vkDestroyImage(ctx_.device, e.image, nullptr);
        vkFreeMemory(ctx_.device, e.memory, nullptr);
        err = "vkBindImageMemory(AHB) failed (" + std::to_string(r) + ")";
        return nullptr;
    }
    AHardwareBuffer_acquire(buffer); // keep the key alive while cached
    auto res = cache_.emplace(buffer, e);
    LOGI("Imported capture buffer %ux%u vkFormat=%d (%zu cached)", desc.width, desc.height,
         static_cast<int>(fmt.format), cache_.size());
    return &res.first->second;
}

void AhbImporter::clear() {
    for (auto& [buffer, e] : cache_) {
        vkDestroyImage(ctx_.device, e.image, nullptr);
        vkFreeMemory(ctx_.device, e.memory, nullptr);
        AHardwareBuffer_release(buffer);
    }
    cache_.clear();
}

} // namespace fg
