// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "vkctx.hpp"

#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <media/NdkImageReader.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

namespace fg {

/// Producer-side surface for VirtualDisplay output. Frames arrive as GPU
/// sampleable AHardwareBuffers that are imported into Vulkan without copies.
class FrameReader {
public:
    FrameReader() = default;
    FrameReader(const FrameReader&) = delete;
    FrameReader& operator=(const FrameReader&) = delete;
    ~FrameReader() { destroy(); }

    /// @param usage AHARDWAREBUFFER_USAGE_* flags (GPU sampling and/or CPU reads)
    bool create(int32_t width, int32_t height, uint64_t usage, std::function<void()> onFrame, std::string& err);
    void destroy();
    [[nodiscard]] bool valid() const { return reader_ != nullptr; }
    /// window owned by the reader (do not release)
    [[nodiscard]] ANativeWindow* window() const { return window_; }
    /// newest available frame (older ones are dropped), or nullptr
    AImage* acquireLatest();

private:
    static void onImageAvailable(void* context, AImageReader* reader);

    AImageReader* reader_ = nullptr;
    ANativeWindow* window_ = nullptr;
    std::function<void()> onFrame_;
};

/// Cache of AHardwareBuffer -> VkImage imports (AImageReader recycles a small
/// set of buffers, so each buffer is imported once).
class AhbImporter {
public:
    struct Entry {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
        uint32_t width = 0;
        uint32_t height = 0;
        bool blitSource = false; ///< format supports vkCmdBlitImage as source
    };

    explicit AhbImporter(const VkCtx& ctx) : ctx_(ctx) {}
    AhbImporter(const AhbImporter&) = delete;
    AhbImporter& operator=(const AhbImporter&) = delete;
    ~AhbImporter() { clear(); }

    /// import (or fetch cached) image; nullptr + err on failure
    const Entry* get(AHardwareBuffer* buffer, std::string& err);
    /// destroy all imports; the GPU must not use them anymore
    void clear();
    [[nodiscard]] size_t size() const { return cache_.size(); }

private:
    const VkCtx& ctx_;
    std::unordered_map<AHardwareBuffer*, Entry> cache_;
};

} // namespace fg
