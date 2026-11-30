/* SPDX-License-Identifier: GPL-3.0-or-later */
// FrameGen addition: DXBC -> SPIR-V for Lossless.dll builds that only ship
// DXBC shaders (no embedded SPIR-V). Uses DXVK's DXBC compiler (thirdparty/dxbc).

#pragma once

#include <cstdint>
#include <vector>

namespace lsfgvk::backend {

    /// per-class descriptor counts of a translated shader
    struct BindingCounts {
        uint32_t buffers{};
        uint32_t samplers{};
        uint32_t sampledImages{};
        uint32_t storageImages{};
    };

    /// Translate a DXBC compute shader to SPIR-V and renumber its descriptor
    /// bindings to the layout the backend uses for the DLL's own SPIR-V:
    /// uniform buffers at 0+, samplers at 16+, sampled images at 32+,
    /// storage images at 48+ (register order within each class), set 0.
    /// @throws ls::error on failure
    std::vector<uint8_t> translateDxbc(const std::vector<uint8_t>& dxbc, BindingCounts* counts = nullptr);

    /// whether a blob is a DXBC container
    bool isDxbc(const std::vector<uint8_t>& data);

}
