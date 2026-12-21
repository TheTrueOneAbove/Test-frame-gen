/* SPDX-License-Identifier: GPL-3.0-or-later */
// FrameGen: common interface of the LSFG 3.1 and LSFG 4 frame generation contexts.

#pragma once

#include "lsfg-vk-backend/lsfgvk.hpp"
#include "lsfg-vk-common/vulkan/shader.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <cstddef>
#include <memory>
#include <vector>

#include <vulkan/vulkan_core.h>

namespace lsfgvk::backend {

    class ContextImpl {
    public:
        ContextImpl() = default;
        ContextImpl(const ContextImpl&) = delete;
        ContextImpl& operator=(const ContextImpl&) = delete;
        ContextImpl(ContextImpl&&) = delete;
        ContextImpl& operator=(ContextImpl&&) = delete;
        virtual ~ContextImpl() = default;

        /// record and submit generation for the frame in source(fidx)
        virtual void scheduleFrames() = 0;
        /// advance the frame index without generating
        virtual void skipFrame() = 0;
        [[nodiscard]] virtual ImageRef source(size_t frameIndex) const = 0;
        [[nodiscard]] virtual ImageRef dest(size_t i) const = 0;
        [[nodiscard]] virtual bool isLsfg4() const { return false; }
        /// GPU ms per stage of the last finished batch (LSFG 4 only, else zeros)
        [[nodiscard]] virtual StageTimes stageTimes() const { return {}; }
    };

    /// create an LSFG 4 context
    /// @param shaders the registry's LSFG 4 shaders (index = id - 401)
    /// @param flowScale flow resolution fraction (0.25 .. 1)
    /// @throws ls::error / lsvk::vulkan_error on failure
    std::unique_ptr<ContextImpl> createLsfg4Context(const lsvk::Vulkan& vk,
        const std::vector<lsvk::Shader>& shaders, VkExtent2D extent,
        float flowScale, bool perf, size_t count);

}
