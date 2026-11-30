/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dxbc_translate.hpp"
#include "lsfg-vk-common/helpers/errors.hpp"

#include <dxbc_modinfo.h>
#include <dxbc_module.h>
#include <dxbc_reader.h>

#include <algorithm>
#include <cstring>
#include <exception>
#include <string>
#include <unordered_map>

using namespace lsfgvk;
using namespace lsfgvk::backend;

namespace {
    constexpr uint32_t OpTypeImage = 25;
    constexpr uint32_t OpTypeSampler = 26;
    constexpr uint32_t OpTypeSampledImage = 27;
    constexpr uint32_t OpTypeStruct = 30;
    constexpr uint32_t OpTypePointer = 32;
    constexpr uint32_t OpFunction = 54;
    constexpr uint32_t OpVariable = 59;
    constexpr uint32_t OpDecorate = 71;
    constexpr uint32_t DecorationBinding = 33;
    constexpr uint32_t DecorationDescriptorSet = 34;
    constexpr uint32_t StorageClassUniformConstant = 0;
    constexpr uint32_t StorageClassUniform = 2;

    enum Kind : int { Buffer = 0, Sampler = 1, Sampled = 2, Storage = 3, Unknown = 4 };
    constexpr uint32_t BASE[4] = { 0, 16, 32, 48 };

    /// renumber Binding decorations by descriptor class, force set 0
    BindingCounts rebind(std::vector<uint32_t>& w) {
        if (w.size() < 5 || w[0] != 0x07230203U)
            throw ls::error("translated shader is not SPIR-V");

        std::unordered_map<uint32_t, Kind> typeKind;      // type id -> kind
        std::unordered_map<uint32_t, uint32_t> ptrType;    // pointer id -> pointee
        std::unordered_map<uint32_t, uint32_t> ptrClass;   // pointer id -> storage class
        std::unordered_map<uint32_t, uint32_t> varPtr;     // variable id -> pointer type
        struct Site { size_t word; uint32_t var; uint32_t binding; Kind kind; };
        std::vector<Site> sites;
        std::vector<size_t> setWords;

        for (size_t i = 5; i < w.size();) {
            const uint32_t wc = w[i] >> 16;
            const uint32_t op = w[i] & 0xFFFF;
            if (wc == 0 || i + wc > w.size())
                throw ls::error("translated shader is malformed");
            if (op == OpFunction)
                break;
            switch (op) {
                case OpTypeImage:
                    if (wc >= 8) typeKind[w[i + 1]] = w[i + 7] == 2 ? Storage : Sampled;
                    break;
                case OpTypeSampler:
                    typeKind[w[i + 1]] = Sampler;
                    break;
                case OpTypeSampledImage:
                    typeKind[w[i + 1]] = Unknown; // combined samplers are not expected
                    break;
                case OpTypeStruct:
                    typeKind[w[i + 1]] = Buffer;
                    break;
                case OpTypePointer:
                    if (wc == 4) {
                        ptrClass[w[i + 1]] = w[i + 2];
                        ptrType[w[i + 1]] = w[i + 3];
                    }
                    break;
                case OpVariable:
                    if (wc >= 4) varPtr[w[i + 2]] = w[i + 1];
                    break;
                case OpDecorate:
                    if (wc == 4 && w[i + 2] == DecorationBinding)
                        sites.push_back({ i + 3, w[i + 1], w[i + 3], Unknown });
                    if (wc == 4 && w[i + 2] == DecorationDescriptorSet)
                        setWords.push_back(i + 3);
                    break;
                default:
                    break;
            }
            i += wc;
        }

        for (auto& s : sites) {
            const auto v = varPtr.find(s.var);
            if (v == varPtr.end()) continue;
            const auto p = ptrType.find(v->second);
            const auto c = ptrClass.find(v->second);
            if (p == ptrType.end() || c == ptrClass.end()) continue;
            const auto k = typeKind.find(p->second);
            if (k == typeKind.end()) continue;
            const bool okClass = (k->second == Buffer) ? c->second == StorageClassUniform
                                                       : c->second == StorageClassUniformConstant;
            if (okClass) s.kind = k->second;
        }
        for (const auto& s : sites)
            if (s.kind == Unknown)
                throw ls::error("translated shader uses an unsupported descriptor type");

        std::stable_sort(sites.begin(), sites.end(), [](const Site& a, const Site& b) {
            return a.kind != b.kind ? a.kind < b.kind : a.binding < b.binding;
        });
        BindingCounts counts{};
        uint32_t rank[4] = {};
        for (const auto& s : sites) {
            w[s.word] = BASE[s.kind] + rank[s.kind]++;
        }
        for (const size_t word : setWords)
            w[word] = 0;
        counts.buffers = rank[Buffer];
        counts.samplers = rank[Sampler];
        counts.sampledImages = rank[Sampled];
        counts.storageImages = rank[Storage];
        if (counts.buffers > 16 || counts.samplers > 16 || counts.sampledImages > 16)
            throw ls::error("translated shader uses too many descriptors");
        return counts;
    }
}

bool backend::isDxbc(const std::vector<uint8_t>& data) {
    return data.size() >= 32 && data[0] == 'D' && data[1] == 'X' && data[2] == 'B' && data[3] == 'C';
}

std::vector<uint8_t> backend::translateDxbc(const std::vector<uint8_t>& dxbc, BindingCounts* counts) {
    if (!isDxbc(dxbc))
        throw ls::error("not a DXBC shader");

    std::vector<uint32_t> words;
    try {
        dxvk::DxbcReader reader(reinterpret_cast<const char*>(dxbc.data()), dxbc.size());
        dxvk::DxbcModule module(reader);
        const dxvk::DxbcModuleInfo info{};
        dxvk::SpirvCodeBuffer code = module.compile(info, "CS");
        words.assign(code.data(), code.data() + code.dwords());
    } catch (const dxvk::DxvkError& e) {
        throw ls::error("DXBC translation failed: " + e.message());
    } catch (const std::exception& e) {
        throw ls::error("DXBC translation failed", e);
    } catch (...) {
        throw ls::error("DXBC translation failed");
    }

    const BindingCounts c = rebind(words);
    if (counts)
        *counts = c;

    std::vector<uint8_t> out(words.size() * sizeof(uint32_t));
    std::memcpy(out.data(), words.data(), out.size());
    return out;
}
