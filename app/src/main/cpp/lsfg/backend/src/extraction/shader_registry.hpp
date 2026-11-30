/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk. FrameGen changes: only the selected (quality or
// performance) shader set is built, SPIR-V capabilities are validated against
// the device before pipeline creation, and HDR generate is not built.

#pragma once

#include "lsfg-vk-backend/lsfgvk.hpp"
#include "lsfg-vk-common/vulkan/shader.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace lsfgvk::backend {

    /// shader collection struct
    struct Shaders {
        std::array<lsvk::Shader, 4> alpha;
        std::array<lsvk::Shader, 5> beta;
        std::array<lsvk::Shader, 5> gamma;
        std::array<lsvk::Shader, 10> delta;
    };

    /// shader registry struct
    struct ShaderRegistry {
        lsvk::Shader mipmaps;
        lsvk::Shader generate;
        Shaders active; //!< quality or performance set

        bool is_fp16; //!< whether the fp16 shader variants were loaded
        bool is_perf; //!< whether the performance set was loaded
    };

    /// build a shader registry from resources
    /// @param vk Vulkan instance
    /// @param fp16 whether to load fp16 variants
    /// @param perf whether to load the performance set
    /// @param resources map of resource IDs to their binary data
    /// @param features device features used to validate SPIR-V capabilities
    /// @throws ls::error if shaders are missing or need unsupported features
    /// @throws lsvk::vulkan_error on Vulkan errors
    ShaderRegistry buildShaderRegistry(const lsvk::Vulkan& vk, bool fp16, bool perf,
        const ResourceMap& resources, const DeviceFeatures& features);

    /// check whether all shaders of a variant are present
    bool hasShaderSet(const ResourceMap& resources, bool fp16);

}
