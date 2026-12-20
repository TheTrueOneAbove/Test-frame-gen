/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk. FrameGen changes: only the selected (quality or
// performance) shader set is built, SPIR-V capabilities are validated against
// the device before pipeline creation, and HDR generate is not built.

#pragma once

#include "dxbc_translate.hpp"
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

        std::vector<lsvk::Shader> lsfg4; //!< LSFG 4 chain (index = id - 401), empty if unavailable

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

    /// version-cap, memory-model-convert and capability-check one module
    /// exactly as the registry does (exposed for tests)
    /// @throws ls::error when the device cannot run it
    std::vector<uint8_t> prepareShaderForDevice(const std::vector<uint8_t>& code, uint32_t id,
        const DeviceFeatures& features);

    /// check whether all shaders of a variant are present
    bool hasShaderSet(const ResourceMap& resources, bool fp16);

    /// descriptor counts the backend binds for a DXBC resource id (255..302);
    /// false when the id is not used by the backend
    bool expectedDxbcBindings(uint32_t dxbcId, BindingCounts& out);

    /// LSFG 4 (Lossless Scaling 3.3+) shaders: DXBC ids 401..432
    constexpr uint32_t LSFG4_FIRST = 401;
    constexpr uint32_t LSFG4_LAST = 432;

    /// bindings of one LSFG 4 shader: uniform buffer, border sampler,
    /// clamp sampler, sampled and storage image counts
    struct Lsfg4Layout {
        bool uniform, border, clamp;
        uint32_t sampled, storage;
    };

    /// layout of an LSFG 4 shader (id in 401..432)
    const Lsfg4Layout& lsfg4Layout(uint32_t id);

    /// whether all LSFG 4 shaders are present
    bool hasLsfg4(const ResourceMap& resources);

}
