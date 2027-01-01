/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk (lsfg-vk-backend/include/lsfg-vk-backend/lsfgvk.hpp).
//
// FrameGen changes (Android):
//  - the backend borrows the engine's VkDevice/VkQueue instead of creating a
//    second device, so frames never leave the device;
//  - source and destination images are owned by the context; the host copies
//    each captured frame into sourceImage(frameIndex % 2) and samples the
//    generated frames from destImage(i) on the same queue;
//  - synchronisation uses submission order + pipeline barriers and one fence
//    per batch instead of exported timeline semaphores.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include <vulkan/vulkan_core.h>

namespace lsfgvk::backend {

    class ContextImpl;
    class InstanceImpl;

    using Context = ContextImpl;

    /// GPU ms per LSFG 4 stage (see Instance::stageTimes)
    using StageTimes = std::array<float, 6>;

    /// map of DLL resource ids to their contents
    using ResourceMap = std::unordered_map<uint32_t, std::vector<uint8_t>>;

    /// error with a detailed message
    class error : public std::runtime_error {
    public:
        explicit error(const std::string& msg, const std::exception& inner);
        explicit error(const std::string& msg);
    };

    /// the GPU did not finish the previous batch in time; the context stays usable
    class timeout_error : public error {
    public:
        using error::error;
    };

    /// device features relevant to the DLL shaders
    struct DeviceFeatures {
        uint32_t maxSpirv{0x10300};
        bool fp16{};
        bool float64{};
        bool int64{};
        bool int16{};
        bool int8{};
        bool extFormats{};
        bool readNoFormat{};
        bool writeNoFormat{};
        bool storage16{};
        bool uniformStorage16{};
        bool pushConstant16{};
        bool inputOutput16{};
        bool memoryModel{};
        bool memoryModelDeviceScope{};
        bool subgroupCompute{};
        uint32_t subgroupOps{};
        bool relaxed{}; ///< run translated shaders in half precision where safe (set by Instance)
    };

    /// image handles exposed to the host
    struct ImageRef {
        VkImage image;
        VkImageView view;
    };

    /// Extract the frame generation shader resources from Lossless.dll.
    /// Only the SPIR-V resources are kept.
    /// @throws backend::error when the file is not a usable Lossless.dll
    ResourceMap extractShaderResources(const std::filesystem::path& dll);

    /// Write resources to a compact cache file.
    /// @throws backend::error on I/O failure
    void saveResources(const ResourceMap& resources, const std::filesystem::path& file);

    /// Read resources from a cache file written by saveResources.
    /// @throws backend::error on I/O failure or corrupt data
    ResourceMap loadResources(const std::filesystem::path& file);

    /// Whether a full shader set (fp16 or fp32) is present.
    bool hasShaderSet(const ResourceMap& resources, bool fp16);

    ///
    /// Main entry point of the library
    ///
    class Instance {
    public:
        /// @param physdev physical device of the engine
        /// @param device engine device (borrowed)
        /// @param queue engine queue (borrowed, used by the render thread only)
        /// @param queueFamily queue family index
        /// @param features device features (fp16 must already be enabled if used)
        /// @param resources shader resources from extractShaderResources/loadResources
        /// @param allowLowPrecision load fp16 shaders when supported
        /// @param performance build the performance (cheaper) shader set
        /// @param cacheFile optional pipeline cache file
        /// @throws backend::error on failure
        Instance(VkPhysicalDevice physdev, VkDevice device, VkQueue queue,
            uint32_t queueFamily, const DeviceFeatures& features,
            const ResourceMap& resources, bool allowLowPrecision, bool performance,
            const std::optional<std::filesystem::path>& cacheFile);

        /// Open a frame generation context (RGBA8 images).
        /// @param width source width
        /// @param height source height
        /// @param flowScale flow resolution scale (0.25 .. 1.0)
        /// @param generated number of frames generated between two real frames
        /// @param lsfg4 use the LSFG 4 model when its shaders are available
        ///        (falls back to LSFG 3.1 otherwise)
        /// @throws backend::error on failure
        Context& openContext(uint32_t width, uint32_t height, float flowScale, size_t generated,
            bool lsfg4 = false);

        /// Source image the host must fill for the given frame index.
        [[nodiscard]] ImageRef sourceImage(const Context& context, size_t frameIndex) const;
        /// Generated image i (0 .. generated-1), valid after scheduleFrames.
        [[nodiscard]] ImageRef destImage(const Context& context, size_t i) const;

        /// Record and submit generation for the frame in sourceImage(frameIndex).
        /// Waits on the CPU for the previous batch first.
        /// @throws backend::error on failure
        void scheduleFrames(Context& context);
        /// Count the frame in sourceImage(next index) as seen without generating from it, so the
        /// source index parity stays in step. The next generation after a skip reads stale history.
        void skipFrame(Context& context);

        /// Close a frame generation context (waits for the device to go idle).
        void closeContext(const Context& context);

        [[nodiscard]] bool usesFp16() const;
        [[nodiscard]] bool isPerformance() const;
        /// whether the DLL carried usable LSFG 4 shaders
        [[nodiscard]] bool hasLsfg4() const;
        /// whether this context runs the LSFG 4 model
        [[nodiscard]] bool isLsfg4(const Context& context) const;
        /// GPU ms of the last finished LSFG 4 batch: pyramid, features, UI mask, flow, 403, generation.
        /// All zeros for LSFG 3.1, before the first batch, or without timestamp support.
        [[nodiscard]] StageTimes stageTimes(const Context& context) const;

        Instance(const Instance&) = delete;
        Instance& operator=(const Instance&) = delete;
        Instance(Instance&&) = delete;
        Instance& operator=(Instance&&) = delete;
        ~Instance();
    private:
        std::unique_ptr<InstanceImpl> m_impl;
        std::vector<std::unique_ptr<Context>> m_contexts;
    };

}
