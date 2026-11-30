/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk (lsfg-vk-backend/src/extraction/shader_registry.cpp).

#include "shader_registry.hpp"
#include "lsfg-vk-common/helpers/errors.hpp"
#include "lsfg-vk-common/vulkan/shader.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

using namespace lsfgvk;
using namespace lsfgvk::backend;

namespace {
    constexpr size_t BASE_OFFSET = 49;
    constexpr size_t OFFSET_PERF = 23;
    constexpr size_t OFFSET_FP32 = 49;

    /// resource id of a shader
    uint32_t resourceId(uint32_t id, bool fp16, bool perf) {
        return static_cast<uint32_t>(BASE_OFFSET + id +
            (perf ? OFFSET_PERF : 0) + (fp16 ? 0 : OFFSET_FP32));
    }

    /// all (id, perf) pairs used by the backend
    struct Use { uint32_t id; bool perf; };
    const std::vector<Use>& allUses() {
        static const std::vector<Use> uses = [] {
            std::vector<Use> v{{255, false}, {256, false}};
            for (const bool perf : {false, true})
                for (uint32_t id : {267u, 268u, 269u, 270u, 275u, 276u, 277u, 278u, 279u,
                        257u, 259u, 260u, 261u, 262u, 263u, 264u, 265u, 266u, 258u,
                        271u, 272u, 273u, 274u})
                    v.push_back({id, perf});
            return v;
        }();
        return uses;
    }

    /// get the source code for a shader
    const std::vector<uint8_t>& getShaderSource(uint32_t id, bool fp16, bool perf,
            const ResourceMap& resources) {
        auto it = resources.find(resourceId(id, fp16, perf));
        if (it == resources.end())
            throw ls::error("unable to find shader with id: " + std::to_string(id));
        return it->second;
    }

    /// validate SPIR-V capabilities and version against the device, returning
    /// a (possibly version-patched) copy of the code
    std::vector<uint8_t> prepareSpirv(const std::vector<uint8_t>& src, uint32_t id,
            const DeviceFeatures& f) {
        if (src.size() < 20 || (src.size() % 4) != 0)
            throw ls::error("shader " + std::to_string(id) + " is not valid SPIR-V");
        std::vector<uint8_t> data = src;
        auto word = [&data](size_t i) {
            uint32_t w{};
            std::memcpy(&w, data.data() + (i * 4), 4);
            return w;
        };
        if (word(0) != 0x07230203U)
            throw ls::error("shader " + std::to_string(id) + " has a bad SPIR-V magic");

        // SPIR-V version: Vulkan 1.1 accepts up to 1.3, 1.2 up to 1.5, 1.3 up to 1.6.
        const uint32_t version = word(1);
        if (version > f.maxSpirv) {
            const uint32_t capped = f.maxSpirv;
            std::memcpy(data.data() + 4, &capped, 4);
        }

        const size_t words = data.size() / 4;
        for (size_t i = 5; i < words;) {
            const uint32_t w = word(i);
            const uint32_t wc = w >> 16;
            const uint32_t op = w & 0xFFFF;
            if (wc == 0 || i + wc > words)
                throw ls::error("shader " + std::to_string(id) + " is malformed");
            if (op == 17 && wc >= 2) { // OpCapability
                const uint32_t cap = word(i + 1);
                bool ok = true;
                const char* name = "";
                switch (cap) {
                    case 9: ok = f.fp16; name = "shaderFloat16"; break;
                    case 10: ok = f.float64; name = "shaderFloat64"; break;
                    case 11: ok = f.int64; name = "shaderInt64"; break;
                    case 22: ok = f.int16; name = "shaderInt16"; break;
                    case 39: ok = f.int8; name = "shaderInt8"; break;
                    case 49: ok = f.extFormats; name = "shaderStorageImageExtendedFormats"; break;
                    case 55: ok = f.readNoFormat; name = "shaderStorageImageReadWithoutFormat"; break;
                    case 56: ok = f.writeNoFormat; name = "shaderStorageImageWriteWithoutFormat"; break;
                    case 61: case 62: case 63: case 64: case 65: case 66: case 67: case 68: {
                        // GroupNonUniform*: bit (cap - 61) of VkSubgroupFeatureFlags
                        const uint32_t bit = 1U << (cap - 61);
                        ok = f.subgroupCompute && (f.subgroupOps & bit) != 0;
                        name = "subgroup operations";
                        break;
                    }
                    case 4433: ok = f.storage16; name = "storageBuffer16BitAccess"; break;
                    case 4434: ok = f.uniformStorage16; name = "uniformAndStorageBuffer16BitAccess"; break;
                    case 4435: ok = f.pushConstant16; name = "storagePushConstant16"; break;
                    case 4436: ok = f.inputOutput16; name = "storageInputOutput16"; break;
                    case 5345: ok = f.memoryModel; name = "vulkanMemoryModel"; break;
                    default: break;
                }
                if (!ok)
                    throw ls::error("shader " + std::to_string(id) +
                        " requires unsupported GPU feature: " + name);
            } else if (op == 54) { // OpFunction: capabilities are declared before this
                break;
            }
            i += wc;
        }
        return data;
    }

    /// patch the generate shader
    void patchGenerateShader(std::vector<uint8_t>& data, bool hdr) {
        const size_t words = data.size() / sizeof(uint32_t);
        auto rd = [&data](size_t i) {
            uint32_t w{};
            std::memcpy(&w, data.data() + (i * 4), 4);
            return w;
        };
        auto wr = [&data](size_t i, uint32_t v) {
            std::memcpy(data.data() + (i * 4), &v, 4);
        };

        const uint16_t SpvOpCapability = 17;
        const uint16_t SpvOpTypeImage = 25;
        const uint32_t SpvCapabilityStorageImageWriteWithoutFormat = 56;
        const uint32_t SpvCapabilityShader = 1;
        const uint32_t SpvImageFormatRgba16f = 2;
        const uint32_t SpvImageFormatRgba8 = 4;

        for (size_t i = 5; i < words;) {
            const uint32_t word = rd(i);
            const uint16_t wc = static_cast<uint16_t>(word >> 16);
            const uint16_t op = static_cast<uint16_t>(word & 0xFFFF);

            // remove write without format capability
            if (op == SpvOpCapability && wc >= 2 && i + 1 < words) {
                if (rd(i + 1) == SpvCapabilityStorageImageWriteWithoutFormat)
                    wr(i + 1, SpvCapabilityShader);
            }

            // patch format in image instructions
            if (op == SpvOpTypeImage && wc >= 9 && i + 8 < words) {
                const uint32_t sampled = rd(i + 7);
                if (sampled == 2)
                    wr(i + 8, hdr ? SpvImageFormatRgba16f : SpvImageFormatRgba8);
            }

            i += wc ? wc : 1;
        }
    }
}

bool backend::hasShaderSet(const ResourceMap& resources, bool fp16) {
    for (const auto& use : allUses())
        if (resources.find(resourceId(use.id, fp16, use.perf)) == resources.end())
            return false;
    return true;
}

ShaderRegistry backend::buildShaderRegistry(const lsvk::Vulkan& vk, bool fp16, bool perf,
        const ResourceMap& resources, const DeviceFeatures& features) {
    // patch the generate shader (patch first: it removes a capability)
    std::vector<uint8_t> generate_data = getShaderSource(256, fp16, false, resources);
    patchGenerateShader(generate_data, false);
    generate_data = prepareSpirv(generate_data, 256, features);

    const auto shader = [&](uint32_t id, bool p, size_t p1, size_t p2, size_t p3, size_t p4) {
        return lsvk::Shader(vk,
            prepareSpirv(getShaderSource(id, fp16, p, resources), id, features),
            p1, p2, p3, p4);
    };

    if (!perf) {
        return {
            .mipmaps = shader(255, false, 1, 7, 1, 1),
            .generate = lsvk::Shader(vk, generate_data, 5, 1, 1, 2),
            .active = {
                .alpha = {
                    shader(267, false, 1, 2, 0, 1),
                    shader(268, false, 2, 2, 0, 1),
                    shader(269, false, 2, 4, 0, 1),
                    shader(270, false, 4, 4, 0, 1)
                },
                .beta = {
                    shader(275, false, 12, 2, 0, 1),
                    shader(276, false, 2, 2, 0, 1),
                    shader(277, false, 2, 2, 0, 1),
                    shader(278, false, 2, 2, 0, 1),
                    shader(279, false, 2, 6, 1, 1)
                },
                .gamma = {
                    shader(257, false, 9, 3, 1, 2),
                    shader(259, false, 3, 4, 0, 1),
                    shader(260, false, 4, 4, 0, 1),
                    shader(261, false, 4, 4, 0, 1),
                    shader(262, false, 6, 1, 1, 2)
                },
                .delta = {
                    shader(257, false, 9, 3, 1, 2),
                    shader(263, false, 3, 4, 0, 1),
                    shader(264, false, 4, 4, 0, 1),
                    shader(265, false, 4, 4, 0, 1),
                    shader(266, false, 6, 1, 1, 2),
                    shader(258, false, 10, 2, 1, 2),
                    shader(271, false, 2, 2, 0, 1),
                    shader(272, false, 2, 2, 0, 1),
                    shader(273, false, 2, 2, 0, 1),
                    shader(274, false, 3, 1, 1, 2)
                }
            },
            .is_fp16 = fp16,
            .is_perf = false
        };
    }

    return {
        .mipmaps = shader(255, false, 1, 7, 1, 1),
        .generate = lsvk::Shader(vk, generate_data, 5, 1, 1, 2),
        .active = {
            .alpha = {
                shader(267, true, 1, 1, 0, 1),
                shader(268, true, 1, 1, 0, 1),
                shader(269, true, 1, 2, 0, 1),
                shader(270, true, 2, 2, 0, 1)
            },
            .beta = {
                shader(275, true, 6, 2, 0, 1),
                shader(276, true, 2, 2, 0, 1),
                shader(277, true, 2, 2, 0, 1),
                shader(278, true, 2, 2, 0, 1),
                shader(279, true, 2, 6, 1, 1)
            },
            .gamma = {
                shader(257, true, 5, 3, 1, 2),
                shader(259, true, 3, 2, 0, 1),
                shader(260, true, 2, 2, 0, 1),
                shader(261, true, 2, 2, 0, 1),
                shader(262, true, 4, 1, 1, 2)
            },
            .delta = {
                shader(257, true, 5, 3, 1, 2),
                shader(263, true, 3, 2, 0, 1),
                shader(264, true, 2, 2, 0, 1),
                shader(265, true, 2, 2, 0, 1),
                shader(266, true, 4, 1, 1, 2),
                shader(258, true, 6, 1, 1, 2),
                shader(271, true, 1, 1, 0, 1),
                shader(272, true, 1, 1, 0, 1),
                shader(273, true, 1, 1, 0, 1),
                shader(274, true, 2, 1, 1, 2)
            }
        },
        .is_fp16 = fp16,
        .is_perf = true
    };
}
