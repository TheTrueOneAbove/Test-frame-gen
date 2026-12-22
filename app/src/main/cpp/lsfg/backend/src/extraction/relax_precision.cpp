/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "relax_precision.hpp"

#include <cstddef>
#include <unordered_map>
#include <unordered_set>
#include <utility>

using namespace lsfgvk;

namespace {
    enum Op : uint32_t {
        OpExtInst = 12, OpTypeFloat = 22, OpTypeVector = 23, OpConstant = 43, OpConstantComposite = 44,
        OpConstantNull = 46, OpFunction = 54, OpFunctionParameter = 55, OpVariable = 59, OpLoad = 61,
        OpStore = 62, OpAccessChain = 65, OpDecorate = 71, OpVectorShuffle = 79, OpCompositeConstruct = 80,
        OpCompositeExtract = 81, OpCompositeInsert = 82, OpSampledImage = 86, OpImageSampleImplicitLod = 87,
        OpImageSampleExplicitLod = 88, OpImageSampleDrefImplicitLod = 89, OpImageSampleDrefExplicitLod = 90,
        OpImageFetch = 95, OpImageGather = 96, OpImageDrefGather = 97, OpImageRead = 98, OpImageWrite = 99,
        OpImageQuerySizeLod = 103, OpImageQueryLevels = 106, OpConvertFToU = 109, OpConvertFToS = 110,
        OpConvertSToF = 111, OpConvertUToF = 112, OpBitcast = 124, OpFNegate = 127, OpFAdd = 129,
        OpFSub = 131, OpFMul = 133, OpFDiv = 136, OpPhi = 245, OpLoopMerge = 246, OpSelectionMerge = 247,
        OpLabel = 248, OpBranch = 249, OpBranchConditional = 250, OpSwitch = 251, OpReturn = 253,
    };
    constexpr uint32_t DecorationRelaxedPrecision = 0, DecorationNoContraction = 42;
    constexpr uint32_t StorageClassInput = 1, StorageClassUniform = 2, StorageClassPrivate = 6;
    constexpr uint8_t ALL = 0xF; // one bit per vector component

    bool samples(uint32_t op) { return op >= OpImageSampleImplicitLod && op <= OpImageRead; }
    bool moves(uint32_t op) { return op >= OpVectorShuffle && op <= OpCompositeInsert; }

    /// GLSL.std.450 operations that work per component: FAbs, F/U/SMin/Max/Clamp, Fma, NMin/NMax/NClamp
    bool perComponent(uint32_t ext) {
        return ext == 4 || (ext >= 37 && ext <= 45) || ext == 50 || (ext >= 79 && ext <= 81);
    }

    struct Ins { uint32_t op; const uint32_t* w; uint32_t n; bool conditional; };
}

std::vector<uint32_t> backend::relaxPrecision(const std::vector<uint32_t>& m) {
    // --- parse ---------------------------------------------------------------
    std::unordered_set<uint32_t> floats, constants;
    std::unordered_map<uint32_t, uint32_t> storage; // variable -> storage class
    std::unordered_map<uint32_t, uint32_t> components; // vector type or value -> size
    std::vector<Ins> body;
    std::unordered_set<uint32_t> merges; // open selections
    bool inFunction = false, supported = true;
    size_t firstDecoration = 0;
    for (size_t i = 5; i < m.size();) {
        const uint32_t n = m[i] >> 16, op = m[i] & 0xFFFF;
        const uint32_t* w = &m[i];
        if (n == 0 || i + n > m.size())
            return m;
        switch (op) {
            case OpTypeFloat: if (w[2] == 32) floats.insert(w[1]); break;
            case OpTypeVector:
                components[w[1]] = w[3];
                if (floats.count(w[2])) floats.insert(w[1]);
                break;
            case OpConstant: case OpConstantComposite: case OpConstantNull: constants.insert(w[2]); break;
            case OpDecorate: if (!firstDecoration) firstDecoration = i; break;
            case OpVariable: storage[w[2]] = w[3]; break;
            case OpFunction: inFunction = true; break;
            case OpPhi: case OpLoopMerge: case OpSwitch: case OpFunctionParameter: supported = false; break;
            case OpSelectionMerge: merges.insert(w[1]); break;
            case OpLabel: merges.erase(w[1]); break;
            default: break;
        }
        if (n >= 3 && components.count(w[1]))
            components[w[2]] = components[w[1]];
        if (inFunction)
            body.push_back({ op, w, n, !merges.empty() });
        i += n;
    }

    // --- values that depend on a position (forward) and values a coordinate depends on (backward) --
    std::unordered_map<uint32_t, uint8_t> position, wanted;       // by value id, per component
    std::unordered_map<uint32_t, uint8_t> positionVar, wantedVar; // by private variable
    const auto get = [](const std::unordered_map<uint32_t, uint8_t>& map, uint32_t id) -> uint8_t {
        const auto it = map.find(id);
        return it == map.end() ? 0 : it->second;
    };
    const auto isPrivate = [&](uint32_t id) {
        const auto it = storage.find(id);
        return it != storage.end() && it->second == StorageClassPrivate;
    };
    const auto componentwise = [](const Ins& in) {
        return in.op == OpBitcast || in.op == OpFNegate || in.op == OpFAdd || in.op == OpFSub ||
            in.op == OpFMul || (in.op == OpExtInst && perComponent(in.w[4]));
    };
    // source value and component of a shuffle's literal k
    const auto shuffled = [&](const Ins& in, uint32_t k) {
        const auto it = components.find(in.w[3]);
        const uint32_t size = it == components.end() ? 4 : it->second;
        return in.w[k] < size ? std::pair{ in.w[3], in.w[k] & 3 } : std::pair{ in.w[4], (in.w[k] - size) & 3 };
    };
    const auto firstOperand = [](const Ins& in) -> uint32_t { return in.op == OpExtInst ? 5 : 3; };

    if (supported) {
        for (const Ins& in : body) {
            const uint32_t* w = in.w;
            uint8_t p = 0;
            if (in.op == OpStore) {
                if (isPrivate(w[1])) {
                    uint8_t& v = positionVar[w[1]];
                    v = static_cast<uint8_t>(get(position, w[2]) | (in.conditional ? v : 0));
                }
                continue;
            }
            if (in.n < 3 || in.op == OpImageWrite || in.op == OpVariable || in.op == OpFunction ||
                    in.op == OpSelectionMerge || in.op == OpBranchConditional)
                continue;
            if (in.op == OpLoad) {
                const auto s = storage.find(w[3]);
                if (isPrivate(w[3])) p = get(positionVar, w[3]);
                else if (s != storage.end()) p = s->second == StorageClassInput ? ALL : 0;
                else p = get(position, w[3]); // through an access chain
            } else if (in.op == OpAccessChain) {
                const auto s = storage.find(w[3]);
                p = s != storage.end() && s->second == StorageClassUniform ? 0 : ALL;
            } else if (samples(in.op)) {
                p = 0; // image contents
            } else if (in.op >= OpImageQuerySizeLod && in.op <= OpImageQueryLevels) {
                p = ALL;
            } else if (in.op == OpConvertSToF || in.op == OpConvertUToF) {
                p = constants.count(w[3]) ? 0 : ALL;
            } else if (in.op == OpVectorShuffle) {
                for (uint32_t k = 5; k < in.n; k++) {
                    const auto [id, c] = shuffled(in, k);
                    if (get(position, id) >> c & 1) p |= static_cast<uint8_t>(1U << (k - 5));
                }
            } else if (in.op == OpCompositeExtract && in.n == 5) {
                p = get(position, w[3]) >> (w[4] & 3) & 1;
            } else if (in.op == OpCompositeInsert && in.n == 6) {
                const auto bit = static_cast<uint8_t>(1U << (w[5] & 3));
                p = static_cast<uint8_t>((get(position, w[4]) & ~bit) | (get(position, w[3]) ? bit : 0));
            } else {
                bool constant = in.op == OpBitcast;
                for (uint32_t k = firstOperand(in); k < in.n; k++) {
                    p |= get(position, w[k]);
                    constant = constant && constants.count(w[k]);
                }
                if (constant) constants.insert(w[2]);
                if (!componentwise(in) && p) p = ALL;
            }
            position[w[2]] = p;
        }

        for (size_t b = body.size(); b-- > 0;) {
            const Ins& in = body[b];
            const uint32_t* w = in.w;
            const auto want = [&](uint32_t id, uint8_t mask) { wanted[id] |= mask; };
            if (in.op == OpStore) {
                if (isPrivate(w[1])) {
                    uint8_t& v = wantedVar[w[1]];
                    if (v) want(w[2], v);
                    if (!in.conditional) v = 0;
                } else {
                    want(w[2], ALL);
                }
                continue;
            }
            if (in.op == OpImageWrite) {
                want(w[2], ALL);
                continue;
            }
            if (in.n < 4 || in.op == OpVariable || in.op == OpFunction || in.op == OpBranchConditional)
                continue;
            if (samples(in.op)) {
                for (uint32_t k = 4; k < in.n; k++) want(w[k], ALL);
                continue;
            }
            const bool exact = in.op == OpFDiv || in.op == OpConvertFToU || in.op == OpConvertFToS ||
                (in.op == OpExtInst && !perComponent(w[4]));
            const uint8_t r = get(wanted, w[2]);
            if (!r && !exact)
                continue;
            if (in.op == OpLoad) {
                if (isPrivate(w[3])) wantedVar[w[3]] |= r;
            } else if (in.op == OpVectorShuffle) {
                for (uint32_t k = 5; k < in.n; k++) {
                    if (!(r >> (k - 5) & 1)) continue;
                    const auto [id, c] = shuffled(in, k);
                    want(id, static_cast<uint8_t>(1U << c));
                }
            } else if (in.op == OpCompositeExtract && in.n == 5) {
                want(w[3], static_cast<uint8_t>(1U << (w[4] & 3)));
            } else if (in.op == OpCompositeInsert && in.n == 6) {
                const auto bit = static_cast<uint8_t>(1U << (w[5] & 3));
                if (r & bit) want(w[3], ALL);
                want(w[4], static_cast<uint8_t>(r & ~bit));
            } else {
                for (uint32_t k = firstOperand(in); k < in.n; k++)
                    want(w[k], componentwise(in) ? r : ALL);
            }
        }
    }

    // --- write ---------------------------------------------------------------
    std::vector<uint32_t> relaxed;
    if (supported && firstDecoration)
        for (const Ins& in : body) {
            const bool op = moves(in.op) || in.op == OpFNegate || in.op == OpFAdd || in.op == OpFSub ||
                in.op == OpFMul || (in.op == OpExtInst && perComponent(in.w[4])) || in.op == OpImageFetch ||
                in.op == OpImageSampleExplicitLod || (in.op == OpLoad && isPrivate(in.w[3]));
            if (op && floats.count(in.w[1]) && !get(position, in.w[2]) && !get(wanted, in.w[2]))
                relaxed.insert(relaxed.end(), { (3U << 16) | OpDecorate, in.w[2], DecorationRelaxedPrecision });
        }
    std::vector<uint32_t> out(m.begin(), m.begin() + 5);
    out.reserve(m.size() + relaxed.size());
    for (size_t i = 5; i < m.size(); i += m[i] >> 16) {
        if (i == firstDecoration)
            out.insert(out.end(), relaxed.begin(), relaxed.end());
        if ((m[i] & 0xFFFF) == OpDecorate && m[i + 2] == DecorationNoContraction)
            continue;
        out.insert(out.end(), &m[i], &m[i] + (m[i] >> 16));
    }
    return out;
}
