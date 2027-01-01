/* SPDX-License-Identifier: GPL-3.0-or-later */
// FrameGen: LSFG 4 (Lossless Scaling 3.3+) frame generation context.
//
// The pass graph, image sizes, dispatch sizes and constant layout follow
// ARMSX3's Lsfg4Chain.cpp (GPL-2.0-or-later, from Eden PR #4263 by Camille
// LaVey). Re-written here against the lsfg-vk-common Vulkan wrappers.

#include "../context.hpp"
#include "../extraction/shader_registry.hpp"
#include "lsfg-vk-backend/lsfgvk.hpp"
#include "lsfg-vk-common/helpers/errors.hpp"
#include "lsfg-vk-common/helpers/pointers.hpp"
#include "lsfg-vk-common/vulkan/buffer.hpp"
#include "lsfg-vk-common/vulkan/command_buffer.hpp"
#include "lsfg-vk-common/vulkan/descriptor_pool.hpp"
#include "lsfg-vk-common/vulkan/descriptor_set.hpp"
#include "lsfg-vk-common/vulkan/fence.hpp"
#include "lsfg-vk-common/vulkan/image.hpp"
#include "lsfg-vk-common/vulkan/sampler.hpp"
#include "lsfg-vk-common/vulkan/shader.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <vulkan/vulkan_core.h>

using namespace lsfgvk::backend;

namespace {

    /// constant buffer layout the LSFG 4 shaders declare (32 bytes)
    struct Constants {
        std::array<uint32_t, 2> input_offset{0, 0};
        uint32_t advanced_color_kind{0};
        uint32_t hdr_support{0};
        float resolution_inv_scale{1.0F};
        float timestamp{0.0F};
        std::array<uint32_t, 2> padding{0, 0};
    };
    static_assert(sizeof(Constants) == 32);

    constexpr uint32_t MAX_LEVELS = 10;
    constexpr uint32_t MIP_IMAGES = 10;
    constexpr uint32_t B_LEVELS = 3;
    constexpr VkFormat RGBA8 = VK_FORMAT_R8G8B8A8_UNORM;
    constexpr VkFormat RG16F = VK_FORMAT_R16G16_SFLOAT;
    constexpr VkFormat R16F = VK_FORMAT_R16_SFLOAT;
    constexpr VkFormat R8 = VK_FORMAT_R8_UNORM;
    constexpr VkImageUsageFlags USAGE = VK_IMAGE_USAGE_STORAGE_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    uint32_t divCeil(uint32_t v, uint32_t d) { return (v + d - 1) / d; }
    uint32_t shiftCeil(uint32_t v, uint32_t s) {
        return std::max(1U, (v + (1U << s) - 1) >> s);
    }

    void memoryBarrier(const lsvk::Vulkan& vk, VkCommandBuffer cb,
            VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
            VkPipelineStageFlags dstStage, VkAccessFlags dstAccess) {
        const VkMemoryBarrier barrier{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = srcAccess,
            .dstAccessMask = dstAccess
        };
        vk.df().CmdPipelineBarrier(cb, srcStage, dstStage, 0,
            1, &barrier, 0, nullptr, 0, nullptr);
    }

    using Images = std::vector<const lsvk::Image*>;
    struct StepImages { Images sampled; Images storage; };

    Images cat(std::initializer_list<Images> parts) {
        Images out;
        for (const auto& part : parts)
            out.insert(out.end(), part.begin(), part.end());
        return out;
    }

    class Lsfg4Context final : public ContextImpl {
    public:
        Lsfg4Context(const lsvk::Vulkan& vk, const std::vector<lsvk::Shader>& shaders,
                VkExtent2D extent, float flowScale, bool perf, size_t count);

        void scheduleFrames() override;
        void skipFrame() override { this->fidx++; }

        [[nodiscard]] ImageRef source(size_t frameIndex) const override {
            const auto& img = *this->frames.at(frameIndex % 2);
            return { img.handle(), img.imageview() };
        }
        [[nodiscard]] ImageRef dest(size_t i) const override {
            const auto& img = *this->dests.at(i);
            return { img.handle(), img.imageview() };
        }
        [[nodiscard]] bool isLsfg4() const override { return true; }
        [[nodiscard]] StageTimes stageTimes() const override { return this->times; }

        Lsfg4Context(const Lsfg4Context&) = delete;
        Lsfg4Context& operator=(const Lsfg4Context&) = delete;
        Lsfg4Context(Lsfg4Context&&) = delete;
        Lsfg4Context& operator=(Lsfg4Context&&) = delete;
        ~Lsfg4Context() override {
            if (this->queries != VK_NULL_HANDLE) // closeContext waited for the device to go idle
                this->vk.df().DestroyQueryPool(this->vk.dev(), this->queries, nullptr);
        }
    private:
        struct Step {
            uint32_t id{};
            uint32_t gx{}, gy{};
            std::array<std::optional<lsvk::DescriptorSet>, 2> sets;
            std::array<std::vector<lsvk::ImageAccess>, 2> images; // what the pass reads and writes
        };

        const lsvk::Vulkan& vk;
        const std::vector<lsvk::Shader>& shaders;

        std::deque<lsvk::Image> images;
        lsvk::Sampler border;
        lsvk::Sampler clamp;
        std::deque<lsvk::Buffer> buffers; // [0] shared, [1 + i] generation slot i

        std::array<const lsvk::Image*, 2> frames{};
        Images dests;

        std::optional<lsvk::DescriptorPool> pool;
        std::deque<Step> steps;
        std::deque<Step> generation; // one 404 step per slot

        // command buffers per frame parity, recorded at first use
        std::array<std::vector<lsvk::CommandBuffer>, 2> batches;
        [[nodiscard]] std::vector<lsvk::CommandBuffer> record() const;
        lsvk::Fence fence;
        size_t fidx{0};
        bool submitted{false};

        // one timestamp before the batch, one after each stage (pyramid, features, UI, flow, 403, generation)
        static constexpr uint32_t kQueries = 7;
        VkQueryPool queries{VK_NULL_HANDLE};
        double tickNs{0};
        StageTimes times{};
        void readTimes();

        [[nodiscard]] const lsvk::Shader& shader(uint32_t id) const {
            return this->shaders.at(id - LSFG4_FIRST);
        }
    };

    Lsfg4Context::Lsfg4Context(const lsvk::Vulkan& vk, const std::vector<lsvk::Shader>& shaders,
            VkExtent2D extent, float flowScale, bool perf, size_t count) :
            vk(vk), shaders(shaders),
            border(vk, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_COMPARE_OP_NEVER, false),
            clamp(vk, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_COMPARE_OP_NEVER, false),
            fence(vk) {
        if (shaders.size() != LSFG4_LAST - LSFG4_FIRST + 1)
            throw ls::error("LSFG 4 shaders missing");

        // --- sizes -----------------------------------------------------------
        const VkExtent2D flow{
            std::max(1U, static_cast<uint32_t>(std::floor(static_cast<float>(extent.width) * flowScale))),
            std::max(1U, static_cast<uint32_t>(std::floor(static_cast<float>(extent.height) * flowScale)))
        };
        const auto flowSize = [&](uint32_t s) {
            return VkExtent2D{ shiftCeil(flow.width, s), shiftCeil(flow.height, s) };
        };
        const auto flowScaled = [&](float f) {
            return VkExtent2D{
                std::max(1U, static_cast<uint32_t>(std::ceil(static_cast<float>(flow.width) * f))),
                std::max(1U, static_cast<uint32_t>(std::ceil(static_cast<float>(flow.height) * f)))
            };
        };
        uint32_t levels = MAX_LEVELS;
        while (levels > 1 && shiftCeil(std::min(flow.width, flow.height), levels + 1) < 2)
            levels--;
        if (perf && levels > 2)
            levels--; // the coarsest level is a few pixels across: ~37 passes for little gain

        // --- constant buffers ------------------------------------------------
        Constants constants{};
        constants.resolution_inv_scale = 1.0F / flowScale;
        this->buffers.emplace_back(vk, constants);
        for (size_t i = 0; i < count; i++) {
            constants.timestamp = static_cast<float>(i + 1) / static_cast<float>(count + 1);
            this->buffers.emplace_back(vk, constants);
        }

        // --- images ----------------------------------------------------------
        const auto img = [&](VkExtent2D size, VkFormat format) {
            return &this->images.emplace_back(vk, size, format, USAGE);
        };
        // The host writes straight into the frame history, so the first pass only
        // builds the pyramid; its copy stores go to a 1x1 sink (as in ARMSX3).
        // shortcut: relies on out-of-bounds storage writes being discarded, as ARMSX3 does on Android.
        const lsvk::Image* sink = img({1, 1}, RGBA8);
        for (auto& frame : this->frames)
            frame = img(extent, RGBA8);
        for (size_t i = 0; i < count; i++)
            this->dests.push_back(img(extent, RGBA8));
        const lsvk::Image* zeroSampled = img(flowSize(2), RGBA8);
        const lsvk::Image* zeroStorage = img(flowSize(2), RGBA8);

        std::array<const lsvk::Image*, MIP_IMAGES> mip{};
        for (uint32_t l = 0; l < MIP_IMAGES; l++)
            mip.at(l) = img(flowSize(l), RGBA8);

        std::array<std::vector<std::array<const lsvk::Image*, 4>>, 2> feat;
        for (auto& history : feat) {
            history.resize(levels);
            for (uint32_t l = 0; l < levels; l++)
                for (auto& image : history.at(l))
                    image = img(flowSize(l + 2), RGBA8);
        }
        std::array<std::array<const lsvk::Image*, 2>, 2> uip{};
        for (auto& pair : uip)
            for (auto& image : pair)
                image = img(flowSize(1), RGBA8);

        // scratch images, created at first use. Each flow chain (3 stages, 2 directions) has its own
        // set, so chains that don't need each other's results can run at the same time.
        std::array<std::vector<std::array<const lsvk::Image*, 8>>, 6> scratch;
        for (auto& set : scratch)
            set.resize(levels + 2);
        const auto scr = [&](uint32_t chain, uint32_t s, uint32_t k) {
            auto& image = scratch.at(chain).at(s).at(k);
            if (!image)
                image = img(flowSize(s + 1), RGBA8);
            return image;
        };

        std::vector<const lsvk::Image*> af(levels), ab(levels),
            c1f(levels), c1b(levels), c2f(levels), c2b(levels);
        std::array<const lsvk::Image*, B_LEVELS> bf{}, bb{};
        for (uint32_t l = 0; l < levels; l++) {
            af.at(l) = img(flowSize(l + 2), RG16F);
            ab.at(l) = img(flowSize(l + 2), RG16F);
        }
        for (uint32_t l = 0; l < B_LEVELS; l++) {
            bf.at(l) = img(flowSize(l + 2), RG16F);
            bb.at(l) = img(flowSize(l + 2), RG16F);
        }
        for (uint32_t l = 0; l < levels; l++) {
            c1f.at(l) = img(flowSize(l + 2), R16F);
            c1b.at(l) = img(flowSize(l + 2), R16F);
            c2f.at(l) = img(flowSize(l + 2), R16F);
            c2b.at(l) = img(flowSize(l + 2), R16F);
        }
        const lsvk::Image* d1 = img(flowScaled(0.25F), R16F);
        const lsvk::Image* d2 = img(flowScaled(0.25F), R16F);
        const lsvk::Image* uiMask = img(flowScaled(0.5F), R8);
        const lsvk::Image* uiState = img(flowScaled(0.5F), R16F);

        // --- dispatch sizes and image groups ---------------------------------
        const auto sq = [&](uint32_t s) {
            const VkExtent2D e = flowSize(s);
            return std::array{ divCeil(e.width, 8), divCeil(e.height, 8) };
        };
        const auto wide = [&](uint32_t s) {
            const VkExtent2D e = flowSize(s);
            return std::array{ divCeil(e.width, 8), divCeil(e.height, 4) };
        };
        const auto scaledSq = [&](float f) {
            const VkExtent2D e = flowScaled(f);
            return std::array{ divCeil(e.width, 8), divCeil(e.height, 8) };
        };
        const auto s4 = [&](uint32_t s, uint32_t k, uint32_t chain = 0) {
            return Images{ scr(chain, s, k), scr(chain, s, k + 1), scr(chain, s, k + 2), scr(chain, s, k + 3) };
        };
        const auto s2 = [&](uint32_t s, uint32_t k, uint32_t chain = 0) {
            return Images{ scr(chain, s, k), scr(chain, s, k + 1) };
        };
        const auto f4 = [&](uint32_t p, uint32_t l) {
            const auto& f = feat.at(p).at(l);
            return Images{ f[0], f[1], f[2], f[3] };
        };
        const auto u2 = [&](uint32_t p) { return Images{ uip.at(p)[0], uip.at(p)[1] }; };

        // --- pass graph ------------------------------------------------------
        struct Desc { uint32_t id, gx, gy; std::array<StepImages, 2> bound; };
        std::vector<Desc> descs;
        const auto add = [&](uint32_t id, std::array<uint32_t, 2> g,
                const std::function<StepImages(uint32_t)>& fn) {
            descs.push_back({ id, g[0], g[1], { fn(0), fn(1) } });
        };

        // prep: pyramid
        add(401, { divCeil(flow.width, 64), divCeil(flow.height, 64) }, [&](uint32_t cur) {
            return StepImages{ { this->frames.at(cur) },
                { sink, mip[0], mip[1], mip[2], mip[3], mip[4], mip[5], mip[6] } };
        });
        if (levels > 7)
            add(402, { divCeil(flow.width, 512), divCeil(flow.height, 512) }, [&](uint32_t) {
                return StepImages{ { mip[6] }, { mip[7], mip[8], mip[9] } };
            });

        // features, coarse to fine
        for (uint32_t n = 0; n < levels; n++) {
            const uint32_t i = levels - 1 - n;
            const auto fi = [&, i](uint32_t cur) { return i == 0 ? u2(cur) : s2(i, 4); };
            add(416, sq(i + 1), [&, i](uint32_t) { return StepImages{ { mip.at(i) }, s2(i, 0) }; });
            add(417, sq(i + 1), [&, i](uint32_t) { return StepImages{ s2(i, 0), s2(i, 2) }; });
            add(418, sq(i + 1), [&, i](uint32_t cur) { return StepImages{ s4(i, 0), fi(cur) }; });
            add(419, sq(i + 2), [&, i](uint32_t cur) { return StepImages{ fi(cur), s4(i + 1, 0) }; });
            add(420, sq(i + 2), [&, i](uint32_t cur) {
                return StepImages{ cat({ fi(cur), s4(i + 1, 0) }), s4(i + 1, 4) };
            });
            add(421, sq(i + 2), [&, i](uint32_t cur) { return StepImages{ s4(i + 1, 4), f4(cur, i) }; });
        }

        // UI detection
        add(427, scaledSq(0.5F), [&](uint32_t cur) {
            return StepImages{ cat({ u2(cur ^ 1), u2(cur) }), s2(0, 0) };
        });
        add(428, scaledSq(0.25F), [&](uint32_t) {
            return StepImages{ cat({ s2(0, 0), { uiState } }), s2(1, 2) };
        });
        add(429, scaledSq(0.25F), [&](uint32_t) { return StepImages{ s2(1, 2), s2(1, 0) }; });
        add(430, scaledSq(0.25F), [&](uint32_t) { return StepImages{ s2(1, 0), s2(1, 2) }; });
        add(431, scaledSq(0.5F), [&](uint32_t) { return StepImages{ s2(1, 2), { uiMask, uiState } }; });

        // flow, coarse to fine, both directions (forward reads previous then current)
        for (uint32_t n = 0; n < levels; n++) {
            const uint32_t i = levels - 1 - n;
            const bool coarser = i + 1 < levels;
            const auto ax = wide(i + 2);
            const auto bx = wide(i + 3);
            for (uint32_t dir = 0; dir < 2; dir++) {
                const auto xy = [&, i, dir](uint32_t cur) {
                    const uint32_t x = dir == 0 ? (cur ^ 1) : cur;
                    return cat({ f4(x, i), f4(x ^ 1, i) });
                };
                const auto& aOut = dir == 0 ? af : ab;
                const lsvk::Image* aCoarse = coarser ? aOut.at(i + 1) : nullptr;
                const Images s3{ scr(dir, i + 1, 0), scr(dir, i + 1, 1), scr(dir, i + 1, 2) };
                add(405, ax, [&](uint32_t cur) { return StepImages{ cat({ xy(cur), { aCoarse } }), s3 }; });
                add(406, bx, [&](uint32_t) { return StepImages{ s3, s4(i + 2, 0, dir) }; });
                add(407, bx, [&](uint32_t) { return StepImages{ s4(i + 2, 0, dir), s4(i + 2, 4, dir) }; });
                add(408, bx, [&](uint32_t) { return StepImages{ s4(i + 2, 4, dir), s4(i + 2, 0, dir) }; });
                add(409, bx, [&](uint32_t) { return StepImages{ s4(i + 2, 0, dir), s4(i + 2, 4, dir) }; });
                add(432, ax, [&](uint32_t) { return StepImages{ s4(i + 2, 4, dir), s4(i + 1, 0, dir) }; });
                add(410, ax, [&](uint32_t) {
                    return StepImages{ cat({ s4(i + 1, 0, dir), { aCoarse } }), { aOut.at(i) } };
                });
            }
            if (i < B_LEVELS) {
                for (uint32_t dir = 0; dir < 2; dir++) {
                    const auto xy = [&, i, dir](uint32_t cur) {
                        const uint32_t x = dir == 0 ? (cur ^ 1) : cur;
                        return cat({ f4(x, i), f4(x ^ 1, i) });
                    };
                    const auto& bOut = dir == 0 ? bf : bb;
                    const lsvk::Image* bCoarse = i + 1 < B_LEVELS ? bOut.at(i + 1) : nullptr;
                    add(411, ax, [&](uint32_t cur) {
                        return StepImages{ cat({ xy(cur), { bCoarse } }), s4(i + 1, 0, 2 + dir) };
                    });
                    add(412, bx, [&](uint32_t) { return StepImages{ s4(i + 1, 0, 2 + dir), s4(i + 2, 0, 2 + dir) }; });
                    add(413, bx, [&](uint32_t) { return StepImages{ s4(i + 2, 0, 2 + dir), s4(i + 2, 4, 2 + dir) }; });
                    add(414, bx, [&](uint32_t) { return StepImages{ s4(i + 2, 4, 2 + dir), s4(i + 2, 0, 2 + dir) }; });
                    add(432, ax, [&](uint32_t) { return StepImages{ s4(i + 2, 0, 2 + dir), s4(i + 1, 0, 2 + dir) }; });
                    add(415, ax, [&](uint32_t) {
                        return StepImages{ cat({ s4(i + 1, 0, 2 + dir), { bCoarse } }), { bOut.at(i) } };
                    });
                }
            }
            for (uint32_t dir = 0; dir < 2; dir++) {
                const auto xy = [&, i, dir](uint32_t cur) {
                    const uint32_t x = dir == 0 ? (cur ^ 1) : cur;
                    return cat({ f4(x, i), f4(x ^ 1, i) });
                };
                const auto& aOut = dir == 0 ? af : ab;
                const auto& bOut = dir == 0 ? bf : bb;
                const auto& c1Out = dir == 0 ? c1f : c1b;
                const auto& c2Out = dir == 0 ? c2f : c2b;
                const lsvk::Image* bHere = i < B_LEVELS ? bOut.at(i) : nullptr;
                const lsvk::Image* c1Coarse = coarser ? c1Out.at(i + 1) : nullptr;
                const lsvk::Image* c2Coarse = coarser ? c2Out.at(i + 1) : nullptr;
                add(422, ax, [&](uint32_t cur) {
                    return StepImages{ cat({ xy(cur), { aOut.at(i), bHere } }), s2(i + 1, 0, 4 + dir) };
                });
                add(423, bx, [&](uint32_t) { return StepImages{ s2(i + 1, 0, 4 + dir), s2(i + 2, 0, 4 + dir) }; });
                add(424, bx, [&](uint32_t) { return StepImages{ s2(i + 2, 0, 4 + dir), s2(i + 2, 2, 4 + dir) }; });
                add(425, bx, [&](uint32_t) { return StepImages{ s2(i + 2, 2, 4 + dir), s2(i + 2, 0, 4 + dir) }; });
                add(432, ax, [&](uint32_t) {
                    return StepImages{ { scr(4 + dir, i + 2, 0), scr(4 + dir, i + 2, 1), nullptr, nullptr },
                                       { scr(4 + dir, i + 1, 0), scr(4 + dir, i + 1, 1), nullptr, nullptr } };
                });
                add(426, ax, [&](uint32_t) {
                    return StepImages{ cat({ s2(i + 1, 0, 4 + dir), { c1Coarse, c2Coarse } }),
                                       { c1Out.at(i), c2Out.at(i) } };
                });
            }
        }

        add(403, { divCeil(extent.width, 64), divCeil(extent.height, 64) }, [&](uint32_t) {
            return StepImages{ { bf[0], bb[0], c2f[0], c2b[0] }, { d1, d2 } };
        });

        // generation, one per slot
        std::vector<Desc> gen;
        for (size_t s = 0; s < count; s++) {
            const auto bound = [&, s](uint32_t p) {
                return StepImages{
                    { this->frames.at(p ^ 1), this->frames.at(p), af[0], ab[0], bf[0], bb[0],
                      c1f[0], c1b[0], c2f[0], c2b[0], d1, d2, uiMask },
                    { this->dests.at(s) } };
            };
            gen.push_back({ 404, divCeil(extent.width, 16), divCeil(extent.height, 16),
                { bound(0), bound(1) } });
        }

        // --- pad to the declared layouts, count, allocate --------------------
        lsvk::Limits limits{};
        const auto pad = [&](Desc& d) {
            const Lsfg4Layout& l = lsfg4Layout(d.id);
            for (auto& b : d.bound) {
                if (b.sampled.size() > l.sampled || b.storage.size() > l.storage)
                    throw ls::error("LSFG 4 pass " + std::to_string(d.id) + " binds too many images");
                b.sampled.resize(l.sampled, nullptr);
                b.storage.resize(l.storage, nullptr);
                for (auto& im : b.sampled) if (!im) im = zeroSampled;
                for (auto& im : b.storage) if (!im) im = zeroStorage;
            }
            limits.sets += 2;
            limits.uniform_buffers += 2 * (l.uniform ? 1U : 0U);
            limits.samplers += 2 * ((l.border ? 1U : 0U) + (l.clamp ? 1U : 0U));
            limits.sampled_images += 2 * l.sampled;
            limits.storage_images += 2 * l.storage;
        };
        for (auto& d : descs) pad(d);
        for (auto& d : gen) pad(d);
        this->pool.emplace(vk, limits);

        const auto build = [&](std::deque<Step>& out, const Desc& d, const lsvk::Buffer& ubo) {
            const Lsfg4Layout& l = lsfg4Layout(d.id);
            std::vector<ls::R<const lsvk::Sampler>> samplers;
            if (l.border) samplers.emplace_back(this->border);
            if (l.clamp) samplers.emplace_back(this->clamp);
            std::vector<ls::R<const lsvk::Buffer>> ubos;
            if (l.uniform) ubos.emplace_back(ubo);
            Step& step = out.emplace_back();
            step.id = d.id; step.gx = d.gx; step.gy = d.gy;
            for (size_t p = 0; p < 2; p++) {
                std::vector<ls::R<const lsvk::Image>> sampled, storage;
                for (const auto* im : d.bound.at(p).sampled) sampled.emplace_back(*im);
                for (const auto* im : d.bound.at(p).storage) storage.emplace_back(*im);
                for (const auto* im : d.bound.at(p).sampled)
                    step.images.at(p).push_back({ .image = im->handle(), .write = false });
                for (const auto* im : d.bound.at(p).storage)
                    if (im != zeroStorage) // unused outputs land there: nobody reads it
                        step.images.at(p).push_back({ .image = im->handle(), .write = true });
                step.sets.at(p).emplace(vk, *this->pool, this->shader(d.id),
                    sampled, storage, samplers, ubos);
            }
        };
        for (const auto& d : descs) build(this->steps, d, this->buffers.front());
        for (size_t s = 0; s < count; s++) build(this->generation, gen.at(s), this->buffers.at(s + 1));

        // --- initialize every image to zero in GENERAL layout ------------------
        std::vector<lsvk::Barrier> barriers;
        barriers.reserve(this->images.size());
        for (const auto& image : this->images)
            barriers.push_back(lsvk::Barrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .srcAccessMask = 0,
                .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image.handle(),
                .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 }
            });
        const lsvk::CommandBuffer init{vk};
        init.begin(vk);
        vk.df().CmdPipelineBarrier(init.handle(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
            static_cast<uint32_t>(barriers.size()), barriers.data());
        const VkClearColorValue zero{};
        const VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        for (const auto& image : this->images)
            vk.df().CmdClearColorImage(init.handle(), image.handle(),
                VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
        memoryBarrier(vk, init.handle(),
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        init.end(vk);
        init.submit(vk); // wait for completion

        // per-stage GPU timing, skipped where the queue has no timestamps
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(vk.physdev(), &props);
        if (props.limits.timestampComputeAndGraphics) {
            const VkQueryPoolCreateInfo qi{ .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = kQueries };
            if (vk.df().CreateQueryPool(vk.dev(), &qi, nullptr, &this->queries) != VK_SUCCESS)
                this->queries = VK_NULL_HANDLE;
            this->tickNs = props.limits.timestampPeriod;
        }
    }

    void Lsfg4Context::readTimes() {
        std::array<uint64_t, kQueries> t{};
        if (this->vk.df().GetQueryPoolResults(this->vk.dev(), this->queries, 0, kQueries, sizeof(t), t.data(),
                sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
            return;
        for (size_t i = 0; i < this->times.size(); i++)
            this->times.at(i) = static_cast<float>(static_cast<double>(t.at(i + 1) - t.at(i)) * this->tickNs / 1e6);
    }

    std::vector<lsvk::CommandBuffer> Lsfg4Context::record() const {
        std::vector<lsvk::CommandBuffer> cmdbufs;
        cmdbufs.reserve(this->generation.size() + 1);
        for (size_t i = 0; i < this->generation.size() + 1; i++)
            cmdbufs.emplace_back(this->vk);

        const auto stamp = [&](VkCommandBuffer cb, uint32_t q) {
            if (this->queries != VK_NULL_HANDLE)
                this->vk.df().CmdWriteTimestamp(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, this->queries, q);
        };
        // stage of a pre-pass shader: 0 pyramid, 1 features, 2 UI mask, 3 flow, 4 the 403 merge
        const auto stage = [](uint32_t id) -> uint32_t {
            if (id <= 402) return 0;
            if (id == 403) return 4;
            if (id >= 416 && id <= 421) return 1;
            if (id >= 427 && id <= 431) return 2;
            return 3;
        };

        const auto cur = static_cast<size_t>(this->fidx & 1);
        const auto dispatch = [&](const lsvk::CommandBuffer& cb, const Step& step) {
            cb.dispatch(this->shader(step.id), *step.sets.at(cur), step.images.at(cur), step.gx, step.gy, 1);
        };

        // pre-pass: pyramid, features, UI mask, flow
        const auto& pre = cmdbufs.at(0);
        pre.begin(this->vk);
        // the host's copy into the source image happened in an earlier submission
        memoryBarrier(this->vk, pre.handle(),
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        if (this->queries != VK_NULL_HANDLE)
            this->vk.df().CmdResetQueryPool(pre.handle(), this->queries, 0, kQueries);
        stamp(pre.handle(), 0);
        for (size_t i = 0; i < this->steps.size(); i++) {
            const auto& step = this->steps.at(i);
            dispatch(pre, step);
            const bool end = i + 1 == this->steps.size() || stage(this->steps.at(i + 1).id) != stage(step.id);
            if (end) { // stages run in order, each once
                pre.flush(this->vk);
                stamp(pre.handle(), stage(step.id) + 1);
            }
        }
        pre.end(this->vk);

        // one generation pass per generated frame
        for (size_t i = 0; i < this->generation.size(); i++) {
            const auto& cmdbuf = cmdbufs.at(i + 1);
            cmdbuf.begin(this->vk);
            dispatch(cmdbuf, this->generation.at(i));
            cmdbuf.flush(this->vk);
            if (i == this->generation.size() - 1) {
                stamp(cmdbuf.handle(), kQueries - 1);
                // make the outputs visible to whatever the host does next
                memoryBarrier(this->vk, cmdbuf.handle(),
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                    VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                    VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            }
            cmdbuf.end(this->vk);
        }
        return cmdbufs;
    }

    void Lsfg4Context::scheduleFrames() {
        // wait for the previous batch (its images are written again below)
        if (this->submitted && !this->fence.wait(this->vk, 2'000'000'000ULL)) // see Lsfg31Context::waitLast
            throw timeout_error("Timeout waiting for LSFG 4 frame generation");
        if (this->submitted && this->queries != VK_NULL_HANDLE)
            this->readTimes();
        this->fence.reset(this->vk);

        auto& batch = this->batches.at(this->fidx % this->batches.size());
        if (batch.empty())
            batch = this->record();
        lsvk::CommandBuffer::submit(this->vk, batch, this->fence.handle());

        this->submitted = true;
        this->fidx++;
    }

}

std::unique_ptr<ContextImpl> lsfgvk::backend::createLsfg4Context(const lsvk::Vulkan& vk,
        const std::vector<lsvk::Shader>& shaders, VkExtent2D extent,
        float flowScale, bool perf, size_t count) {
    return std::make_unique<Lsfg4Context>(vk, shaders, extent, flowScale, perf, count);
}
