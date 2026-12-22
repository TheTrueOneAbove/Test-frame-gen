/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk (lsfg-vk-backend/src/extraction/shader_registry.cpp).

#include "shader_registry.hpp"
#include "relax_precision.hpp"
#include "lsfg-vk-common/helpers/errors.hpp"
#include "lsfg-vk-common/vulkan/shader.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <array>
#include <cstddef>
#include <exception>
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

    /// descriptor counts of every shader (sampled, storage, buffers, samplers),
    /// single source of truth for pipeline layouts and import validation
    struct Info { uint32_t id; bool perf; uint32_t sampled, storage, buffers, samplers; };
    constexpr Info INFOS[] = {
        {255, false, 1, 7, 1, 1}, {256, false, 5, 1, 1, 2},
        // quality
        {267, false, 1, 2, 0, 1}, {268, false, 2, 2, 0, 1}, {269, false, 2, 4, 0, 1},
        {270, false, 4, 4, 0, 1}, {275, false, 12, 2, 0, 1}, {276, false, 2, 2, 0, 1},
        {277, false, 2, 2, 0, 1}, {278, false, 2, 2, 0, 1}, {279, false, 2, 6, 1, 1},
        {257, false, 9, 3, 1, 2}, {259, false, 3, 4, 0, 1}, {260, false, 4, 4, 0, 1},
        {261, false, 4, 4, 0, 1}, {262, false, 6, 1, 1, 2}, {263, false, 3, 4, 0, 1},
        {264, false, 4, 4, 0, 1}, {265, false, 4, 4, 0, 1}, {266, false, 6, 1, 1, 2},
        {258, false, 10, 2, 1, 2}, {271, false, 2, 2, 0, 1}, {272, false, 2, 2, 0, 1},
        {273, false, 2, 2, 0, 1}, {274, false, 3, 1, 1, 2},
        // performance
        {267, true, 1, 1, 0, 1}, {268, true, 1, 1, 0, 1}, {269, true, 1, 2, 0, 1},
        {270, true, 2, 2, 0, 1}, {275, true, 6, 2, 0, 1}, {276, true, 2, 2, 0, 1},
        {277, true, 2, 2, 0, 1}, {278, true, 2, 2, 0, 1}, {279, true, 2, 6, 1, 1},
        {257, true, 5, 3, 1, 2}, {259, true, 3, 2, 0, 1}, {260, true, 2, 2, 0, 1},
        {261, true, 2, 2, 0, 1}, {262, true, 4, 1, 1, 2}, {263, true, 3, 2, 0, 1},
        {264, true, 2, 2, 0, 1}, {265, true, 2, 2, 0, 1}, {266, true, 4, 1, 1, 2},
        {258, true, 6, 1, 1, 2}, {271, true, 1, 1, 0, 1}, {272, true, 1, 1, 0, 1},
        {273, true, 1, 1, 0, 1}, {274, true, 2, 1, 1, 2},
    };

    const Info& info(uint32_t id, bool perf) {
        for (const auto& i : INFOS)
            if (i.id == id && i.perf == perf)
                return i;
        throw ls::error("unknown shader id " + std::to_string(id));
    }


    /// get the source code for a shader
    const std::vector<uint8_t>& getShaderSource(uint32_t id, bool fp16, bool perf,
            const ResourceMap& resources) {
        auto it = resources.find(resourceId(id, fp16, perf));
        if (it == resources.end())
            throw ls::error("unable to find shader with id: " + std::to_string(id));
        return it->second;
    }

    /// Rewrite a module that uses the Vulkan memory model (as DXVK's DXBC
    /// compiler emits) to the GLSL450 memory model, for GPUs without the
    /// vulkanMemoryModel feature. Handles exactly the constructs that need
    /// changing (capability, memory model, NonPrivate* operand flags, barrier
    /// semantics); anything else that depends on the Vulkan memory model is
    /// rejected so a module is never silently mistranslated.
    std::vector<uint32_t> toGlslMemoryModel(const std::vector<uint32_t>& w, uint32_t id) {
        const auto fail = [id](const char* what) {
            return ls::error("shader " + std::to_string(id) +
                " needs the Vulkan memory model (" + what + "), which this GPU lacks");
        };
        constexpr uint32_t OpExtension = 10, OpMemoryModel = 14, OpCapability = 17, OpConstant = 43,
            OpLoad = 61, OpStore = 62, OpCopyMemory = 63, OpCopyMemorySized = 64,
            OpImageRead = 98, OpImageWrite = 99, OpControlBarrier = 224, OpMemoryBarrier = 225;
        constexpr uint32_t AccessMakeAvailVis = 0x8 | 0x10, AccessNonPrivate = 0x20;
        constexpr uint32_t TexelMakeAvailVis = 0x100 | 0x200, TexelNonPrivate = 0x400;
        constexpr uint32_t SemanticsVmmOnly = 0x2000 | 0x4000 | 0x8000; // MakeAvailable|MakeVisible|Volatile

        // pass 1: barrier semantics ids, constants, atomics
        std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> constants; // id -> (type, value)
        std::unordered_map<uint32_t, uint32_t> semantics;                     // old id -> new id
        for (size_t i = 5; i < w.size();) {
            const uint32_t wc = w[i] >> 16, op = w[i] & 0xFFFF;
            if (wc == 0 || i + wc > w.size()) throw fail("malformed");
            if (op >= 227 && op <= 242) throw fail("atomics");
            if (op == OpConstant && wc == 4) constants[w[i + 2]] = { w[i + 1], w[i + 3] };
            if (op == OpControlBarrier && wc == 4) semantics[w[i + 3]] = 0;
            if (op == OpMemoryBarrier && wc == 3) semantics[w[i + 2]] = 0;
            i += wc;
        }

        uint32_t bound = w[3];
        std::vector<uint32_t> out(w.begin(), w.begin() + 5);
        out.reserve(w.size() + 8);
        for (size_t i = 5; i < w.size();) {
            const uint32_t wc = w[i] >> 16, op = w[i] & 0xFFFF;
            std::vector<uint32_t> ins(w.begin() + static_cast<std::ptrdiff_t>(i),
                                      w.begin() + static_cast<std::ptrdiff_t>(i + wc));
            i += wc;
            switch (op) {
                case OpCapability:
                    if (ins[1] == 5345 || ins[1] == 5346) continue; // VulkanMemoryModel(DeviceScope)
                    break;
                case OpExtension: {
                    const char* name = reinterpret_cast<const char*>(&ins[1]);
                    if (std::strncmp(name, "SPV_KHR_vulkan_memory_model", (wc - 1) * 4) == 0) continue;
                    break;
                }
                case OpMemoryModel:
                    if (wc == 3) ins[2] = 1; // GLSL450
                    break;
                case OpLoad:
                    if (wc >= 5) {
                        if (ins[4] & AccessMakeAvailVis) throw fail("availability operands");
                        ins[4] &= ~AccessNonPrivate;
                    }
                    break;
                case OpStore:
                    if (wc >= 4) {
                        if (ins[3] & AccessMakeAvailVis) throw fail("availability operands");
                        ins[3] &= ~AccessNonPrivate;
                    }
                    break;
                case OpCopyMemory:
                case OpCopyMemorySized:
                    throw fail("memory copies");
                case OpImageRead:
                    if (wc >= 6) {
                        if (ins[5] & TexelMakeAvailVis) throw fail("texel availability operands");
                        ins[5] &= ~TexelNonPrivate;
                    }
                    break;
                case OpImageWrite:
                    if (wc >= 5) {
                        if (ins[4] & TexelMakeAvailVis) throw fail("texel availability operands");
                        ins[4] &= ~TexelNonPrivate;
                    }
                    break;
                case OpControlBarrier:
                    if (wc == 4 && semantics.count(ins[3]) && semantics[ins[3]]) ins[3] = semantics[ins[3]];
                    break;
                case OpMemoryBarrier:
                    if (wc == 3 && semantics.count(ins[2]) && semantics[ins[2]]) ins[2] = semantics[ins[2]];
                    break;
                default:
                    break;
            }
            out.insert(out.end(), ins.begin(), ins.end());
            // barrier semantics: emit a cleaned copy of the constant right after it
            if (op == OpConstant && wc == 4) {
                auto it = semantics.find(ins[2]);
                if (it != semantics.end() && (ins[3] & SemanticsVmmOnly)) {
                    const uint32_t newId = bound++;
                    it->second = newId;
                    out.insert(out.end(), { (4U << 16) | OpConstant, ins[1], newId, ins[3] & ~SemanticsVmmOnly });
                }
            }
        }
        out[3] = bound;
        return out;
    }

    /// Storage image format each shader writes (all storage images of one
    /// shader share it, see the shaderchains): R8 for the mipmap and beta
    /// luminance pyramids, RGBA16F for the gamma/delta flow outputs, RGBA8
    /// otherwise. Keyed by base shader id (performance variants share it).
    uint32_t storageFormat(uint32_t id) {
        constexpr uint32_t ImageFormatRgba16f = 2, ImageFormatRgba8 = 4, ImageFormatR8 = 15;
        switch (id) {
            case 255: case 279: return ImageFormatR8;
            case 262: case 266: case 274: return ImageFormatRgba16f;
            default: return ImageFormatRgba8;
        }
    }

    /// Declare explicit storage image formats so the module no longer needs
    /// shaderStorageImageWriteWithoutFormat.
    void setStorageFormats(std::vector<uint8_t>& data, uint32_t id) {
        const uint32_t format = storageFormat(id);
        const uint32_t newCap = format == 15 ? 49 : 1; // R8 needs StorageImageExtendedFormats
        const size_t words = data.size() / 4;
        auto rd = [&data](size_t i) { uint32_t w{}; std::memcpy(&w, data.data() + i * 4, 4); return w; };
        auto wr = [&data](size_t i, uint32_t v) { std::memcpy(data.data() + i * 4, &v, 4); };
        for (size_t i = 5; i < words;) {
            const uint32_t w = rd(i);
            const uint32_t wc = w >> 16, op = w & 0xFFFF;
            if (wc == 0 || i + wc > words) break;
            if (op == 17 && wc >= 2 && rd(i + 1) == 56) wr(i + 1, newCap);
            if (op == 25 && wc >= 9 && rd(i + 7) == 2 && rd(i + 8) == 0) wr(i + 8, format);
            if (op == 54) break;
            i += wc;
        }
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

        // SPIR-V version: Vulkan 1.1 accepts up to 1.3 (1.4 with VK_KHR_spirv_1_4),
        // 1.2 up to 1.5, 1.3 up to 1.6. Modules built for 1.4+ rely on 1.4 rules
        // (e.g. scalar OpSelect conditions on vectors) and cannot be lowered to
        // 1.3; newer ones are lowered to the device version (validated for the
        // LSFG shaders with spirv-val).
        const uint32_t version = word(1);
        if (version > f.maxSpirv) {
            if (version >= 0x10400 && f.maxSpirv < 0x10400)
                throw ls::error("this GPU driver is too old for the LSFG shaders "
                    "(needs Vulkan 1.2 or VK_KHR_spirv_1_4)");
            const uint32_t capped = f.maxSpirv;
            std::memcpy(data.data() + 4, &capped, 4);
        }

        // Vulkan memory model module on a GPU without it (or below SPIR-V 1.5,
        // where it is not core): convert to the GLSL450 memory model.
        if (!f.memoryModel || f.maxSpirv < 0x10500) {
            std::vector<uint32_t> w(data.size() / 4);
            std::memcpy(w.data(), data.data(), data.size());
            bool usesVmm = false;
            for (size_t i = 5; i < w.size();) {
                const uint32_t wc = w[i] >> 16;
                if (wc == 0 || i + wc > w.size()) break;
                if ((w[i] & 0xFFFF) == 17 && wc >= 2 && w[i + 1] == 5345) usesVmm = true;
                if ((w[i] & 0xFFFF) == 54) break;
                i += wc;
            }
            if (usesVmm) {
                w = toGlslMemoryModel(w, id);
                data.resize(w.size() * 4);
                std::memcpy(data.data(), w.data(), data.size());
            }
        }

        if (!f.writeNoFormat && id < LSFG4_FIRST) // LSFG 4 mixes formats: needs writeNoFormat
            setStorageFormats(data, id);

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
                    case 5346: ok = f.memoryModelDeviceScope; name = "vulkanMemoryModelDeviceScope"; break;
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

        if (f.relaxed) {
            std::vector<uint32_t> w(data.size() / 4);
            std::memcpy(w.data(), data.data(), data.size());
            w = relaxPrecision(w);
            data.resize(w.size() * 4);
            std::memcpy(data.data(), w.data(), data.size());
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

std::vector<uint8_t> backend::prepareShaderForDevice(const std::vector<uint8_t>& code, uint32_t id,
        const DeviceFeatures& features) {
    return prepareSpirv(code, id, features);
}

bool backend::hasShaderSet(const ResourceMap& resources, bool fp16) {
    for (const auto& i : INFOS)
        if (resources.find(resourceId(i.id, fp16, i.perf)) == resources.end())
            return false;
    return true;
}

bool backend::expectedDxbcBindings(uint32_t dxbcId, BindingCounts& out) {
    // DXBC ids: 255 mipmaps, 256 generate, 257..279 quality, 280..302 performance
    const bool perf = dxbcId >= 280;
    const uint32_t id = perf ? dxbcId - 23 : dxbcId;
    for (const auto& i : INFOS) {
        if (i.id == id && i.perf == perf) {
            out = { i.buffers, i.samplers, i.sampled, i.storage };
            return true;
        }
    }
    return false;
}

namespace {
    // Derived from ARMSX3's Lsfg4Chain (GPL-2.0-or-later, Eden PR #4263).
    constexpr std::array<Lsfg4Layout, LSFG4_LAST - LSFG4_FIRST + 1> LSFG4_LAYOUTS{{
        {true, false, true, 1, 8},   // 401
        {false, false, true, 1, 3},  // 402
        {false, true, true, 4, 2},   // 403
        {true, true, true, 13, 1},   // 404
        {false, true, true, 9, 3},   // 405
        {false, true, false, 3, 4},  // 406
        {false, true, false, 4, 4},  // 407
        {false, true, false, 4, 4},  // 408
        {false, true, false, 4, 4},  // 409
        {false, true, true, 5, 1},   // 410
        {false, true, true, 9, 4},   // 411
        {false, true, false, 4, 4},  // 412
        {false, true, false, 4, 4},  // 413
        {false, true, false, 4, 4},  // 414
        {false, true, true, 5, 1},   // 415
        {false, true, false, 1, 2},  // 416
        {false, true, false, 2, 2},  // 417
        {false, true, false, 4, 2},  // 418
        {false, true, false, 2, 4},  // 419
        {false, true, false, 6, 4},  // 420
        {false, true, false, 4, 4},  // 421
        {false, true, true, 10, 2},  // 422
        {false, true, false, 2, 2},  // 423
        {false, true, false, 2, 2},  // 424
        {false, true, false, 2, 2},  // 425
        {false, true, true, 4, 2},   // 426
        {false, true, false, 4, 2},  // 427
        {false, true, false, 3, 2},  // 428
        {false, true, false, 2, 2},  // 429
        {false, true, false, 2, 2},  // 430
        {false, true, false, 2, 2},  // 431
        {false, false, true, 4, 4},  // 432
    }};

    std::vector<lsvk::Shader> buildLsfg4(const lsvk::Vulkan& vk,
            const ResourceMap& resources, const DeviceFeatures& features) {
        std::vector<lsvk::Shader> out;
        if (!features.writeNoFormat || !hasLsfg4(resources))
            return out;
        try {
            out.reserve(LSFG4_LAYOUTS.size());
            for (uint32_t id = LSFG4_FIRST; id <= LSFG4_LAST; id++) {
                const Lsfg4Layout& l = lsfg4Layout(id);
                out.emplace_back(vk, prepareSpirv(resources.at(id), id, features),
                    l.sampled, l.storage, l.uniform ? 1U : 0U,
                    (l.border ? 1U : 0U) + (l.clamp ? 1U : 0U));
            }
        } catch (const std::exception&) {
            out.clear(); // LSFG 4 is optional: keep 3.1 working
        }
        return out;
    }
}

const Lsfg4Layout& backend::lsfg4Layout(uint32_t id) {
    return LSFG4_LAYOUTS.at(id - LSFG4_FIRST);
}

bool backend::hasLsfg4(const ResourceMap& resources) {
    for (uint32_t id = LSFG4_FIRST; id <= LSFG4_LAST; id++)
        if (resources.find(id) == resources.end())
            return false;
    return true;
}

ShaderRegistry backend::buildShaderRegistry(const lsvk::Vulkan& vk, bool fp16, bool perf,
        const ResourceMap& resources, const DeviceFeatures& features) {
    // patch the generate shader (patch first: it removes a capability)
    std::vector<uint8_t> generate_data = getShaderSource(256, fp16, false, resources);
    patchGenerateShader(generate_data, false);
    generate_data = prepareSpirv(generate_data, 256, features);

    const auto shader = [&](uint32_t id, bool p) {
        const Info& i = info(id, p);
        return lsvk::Shader(vk,
            prepareSpirv(getShaderSource(id, fp16, p, resources), id, features),
            i.sampled, i.storage, i.buffers, i.samplers);
    };
    const Info& gen = info(256, false);

    if (!perf) {
        return ShaderRegistry{
            .mipmaps = shader(255, false),
            .generate = lsvk::Shader(vk, generate_data, gen.sampled, gen.storage, gen.buffers, gen.samplers),
            .active = {
                .alpha = {
                    shader(267, false),
                    shader(268, false),
                    shader(269, false),
                    shader(270, false)
                },
                .beta = {
                    shader(275, false),
                    shader(276, false),
                    shader(277, false),
                    shader(278, false),
                    shader(279, false)
                },
                .gamma = {
                    shader(257, false),
                    shader(259, false),
                    shader(260, false),
                    shader(261, false),
                    shader(262, false)
                },
                .delta = {
                    shader(257, false),
                    shader(263, false),
                    shader(264, false),
                    shader(265, false),
                    shader(266, false),
                    shader(258, false),
                    shader(271, false),
                    shader(272, false),
                    shader(273, false),
                    shader(274, false)
                }
            },
            .lsfg4 = buildLsfg4(vk, resources, features),
            .is_fp16 = fp16 || features.relaxed,
            .is_perf = false
        };
    }

    return ShaderRegistry{
        .mipmaps = shader(255, false),
        .generate = lsvk::Shader(vk, generate_data, gen.sampled, gen.storage, gen.buffers, gen.samplers),
        .active = {
            .alpha = {
                shader(267, true),
                shader(268, true),
                shader(269, true),
                shader(270, true)
            },
            .beta = {
                shader(275, true),
                shader(276, true),
                shader(277, true),
                shader(278, true),
                shader(279, true)
            },
            .gamma = {
                shader(257, true),
                shader(259, true),
                shader(260, true),
                shader(261, true),
                shader(262, true)
            },
            .delta = {
                shader(257, true),
                shader(263, true),
                shader(264, true),
                shader(265, true),
                shader(266, true),
                shader(258, true),
                shader(271, true),
                shader(272, true),
                shader(273, true),
                shader(274, true)
            }
        },
        .lsfg4 = buildLsfg4(vk, resources, features),
        .is_fp16 = fp16 || features.relaxed,
        .is_perf = true
    };
}
