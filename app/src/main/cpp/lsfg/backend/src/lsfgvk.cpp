/* SPDX-License-Identifier: GPL-3.0-or-later */
// Ported from lsfg-vk (lsfg-vk-backend/src/lsfgvk.cpp). See lsfgvk.hpp for the
// list of FrameGen changes. The shader graph (mipmaps -> alpha -> beta ->
// gamma -> delta -> generate) is unchanged from upstream.

#include "lsfg-vk-backend/lsfgvk.hpp"
#include "context.hpp"
#include "extraction/dll_reader.hpp"
#include "extraction/dxbc_translate.hpp"
#include "extraction/shader_registry.hpp"
#include "helpers/limits.hpp"
#include "helpers/utils.hpp"
#include "lsfg-vk-common/helpers/errors.hpp"
#include "lsfg-vk-common/helpers/pointers.hpp"
#include "lsfg-vk-common/vulkan/buffer.hpp"
#include "lsfg-vk-common/vulkan/command_buffer.hpp"
#include "lsfg-vk-common/vulkan/fence.hpp"
#include "lsfg-vk-common/vulkan/image.hpp"
#include "lsfg-vk-common/vulkan/vulkan.hpp"
#include "shaderchains/alpha0.hpp"
#include "shaderchains/alpha1.hpp"
#include "shaderchains/beta0.hpp"
#include "shaderchains/beta1.hpp"
#include "shaderchains/delta0.hpp"
#include "shaderchains/delta1.hpp"
#include "shaderchains/gamma0.hpp"
#include "shaderchains/gamma1.hpp"
#include "shaderchains/generate.hpp"
#include "shaderchains/mipmaps.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <vulkan/vulkan_core.h>

using namespace lsfgvk;
using namespace lsfgvk::backend;

namespace lsfgvk::backend {
    error::error(const std::string& msg, const std::exception& inner)
        : std::runtime_error(msg + "\n- " + inner.what()) {}
    error::error(const std::string& msg)
        : std::runtime_error(msg) {}

    /// instance class
    class InstanceImpl {
    public:
        InstanceImpl(VkPhysicalDevice physdev, VkDevice device, VkQueue queue,
                uint32_t queueFamily, const DeviceFeatures& features,
                const ResourceMap& resources, bool fp16, bool perf,
                const std::optional<std::filesystem::path>& cacheFile) :
            vk(physdev, device, queue, queueFamily, fp16, cacheFile),
            shaders(buildShaderRegistry(this->vk, fp16, perf, resources, features)) {
            this->vk.persistPipelineCache(); // silently fails
        }

        [[nodiscard]] const auto& getVulkan() const { return this->vk; }
        [[nodiscard]] const auto& getShaderRegistry() const { return this->shaders; }

        InstanceImpl(const InstanceImpl&) = delete;
        InstanceImpl& operator=(const InstanceImpl&) = delete;
        InstanceImpl(InstanceImpl&&) = delete;
        InstanceImpl& operator=(InstanceImpl&&) = delete;
        ~InstanceImpl() = default;
    private:
        lsvk::Vulkan vk;
        ShaderRegistry shaders;
    };

    /// context class
    class Lsfg31Context final : public ContextImpl {
    public:
        Lsfg31Context(const InstanceImpl& instance,
            VkExtent2D extent, float flow, bool perf, size_t count);

        void scheduleFrames() override;
        void skipFrame() override { this->fidx++; }

        [[nodiscard]] ImageRef source(size_t frameIndex) const override {
            const auto& img = (frameIndex % 2 == 0) ? sourceImages.first : sourceImages.second;
            return { img.handle(), img.imageview() };
        }
        [[nodiscard]] ImageRef dest(size_t i) const override {
            const auto& img = destImages.at(i);
            return { img.handle(), img.imageview() };
        }

        /// wait for the last submitted batch
        void waitLast() const {
            // only a submitted batch signals the fence: skipFrame() advances fidx without one.
            // Bounded so a GPU stall surfaces as an error instead of freezing the render thread.
            if (this->submitted && !this->cmdbufFence.wait(this->ctx.vk, 2'000'000'000ULL))
                throw backend::timeout_error("Timeout waiting for frame generation");
        }
    private:
        std::pair<lsvk::Image, lsvk::Image> sourceImages;
        std::vector<lsvk::Image> destImages;
        lsvk::Image blackImage;

        size_t fidx{0}; // real frame index
        bool submitted{false}; // the fence has a batch to signal

        // command buffers per frame index, recorded at first use: the frame history has 2 images,
        // the feature histories 2 or 3, so the bindings repeat every 6 frames
        std::array<std::vector<lsvk::CommandBuffer>, 6> batches;
        [[nodiscard]] std::vector<lsvk::CommandBuffer> record() const;
        lsvk::Fence cmdbufFence;

        Ctx ctx;

        Mipmaps mipmaps;
        std::array<Alpha0, 7> alpha0;
        std::array<Alpha1, 7> alpha1;
        Beta0 beta0;
        Beta1 beta1;
        struct Pass {
            std::vector<Gamma0> gamma0;
            std::vector<Gamma1> gamma1;

            std::vector<Delta0> delta0;
            std::vector<Delta1> delta1;
            ls::lazy<Generate> generate;
        };
        std::vector<Pass> passes;
    };
}

// --- resources -------------------------------------------------------------

namespace {
    constexpr uint32_t MIN_RESOURCE_ID = 304; // first fp16 SPIR-V shader
    constexpr uint32_t MAX_RESOURCE_ID = 400; // last fp32 performance shader
    constexpr std::array<char, 4> CACHE_MAGIC{'F', 'G', 'L', 'S'};
    constexpr uint32_t CACHE_VERSION = 1;
}

namespace {
    /// Lossless Scaling 3.3+ ships LSFG 4 as DXBC at ids 401..432: translate
    /// all of them or none (LSFG 4 is optional, 3.1 keeps working without it).
    void addLsfg4(const ResourceMap& all, ResourceMap& kept) {
        ResourceMap out;
        try {
            for (uint32_t id = LSFG4_FIRST; id <= LSFG4_LAST; id++) {
                auto it = all.find(id);
                if (it == all.end() || !backend::isDxbc(it->second))
                    return;
                BindingCounts got{};
                auto spirv = backend::translateDxbc(it->second, &got);
                const Lsfg4Layout& l = backend::lsfg4Layout(id);
                if (got.buffers != (l.uniform ? 1U : 0U) ||
                        got.samplers != (l.border ? 1U : 0U) + (l.clamp ? 1U : 0U) ||
                        got.sampledImages != l.sampled || got.storageImages != l.storage)
                    return;
                out[id] = std::move(spirv);
            }
        } catch (const std::exception&) {
            return;
        }
        kept.merge(out);
    }
}

ResourceMap backend::extractShaderResources(const std::filesystem::path& dll) {
    ResourceMap all;
    try {
        all = backend::extractResourcesFromDLL(dll);
    } catch (const std::exception& e) {
        throw backend::error("Unable to parse Lossless.dll", e);
    }

    // Newer Lossless Scaling builds embed SPIR-V shaders (ids 304..400).
    ResourceMap kept;
    for (auto& [id, data] : all)
        if (id >= MIN_RESOURCE_ID && id <= MAX_RESOURCE_ID && data.size() >= 4 &&
                data[0] == 0x03 && data[1] == 0x02 && data[2] == 0x23 && data[3] == 0x07)
            kept.emplace(id, data);
    if (backend::hasShaderSet(kept, false) || backend::hasShaderSet(kept, true)) {
        addLsfg4(all, kept);
        return kept;
    }

    // Older builds only ship the DXBC (Direct3D) originals at ids 255..302:
    // translate them with DXVK's compiler into the fp32 SPIR-V slots
    // (DXBC id + 98), checking each against the bindings the backend uses.
    for (uint32_t id = 255; id <= 302; id++) {
        BindingCounts expected{};
        if (!backend::expectedDxbcBindings(id, expected))
            continue;
        auto it = all.find(id);
        if (it == all.end())
            throw backend::error("This Lossless.dll has no frame generation shader " +
                std::to_string(id) + " (unsupported Lossless Scaling version)");
        if (!backend::isDxbc(it->second))
            throw backend::error("Shader " + std::to_string(id) + " in Lossless.dll has an unknown format");
        BindingCounts got{};
        std::vector<uint8_t> spirv;
        try {
            spirv = backend::translateDxbc(it->second, &got);
        } catch (const std::exception& e) {
            throw backend::error("Unable to convert shader " + std::to_string(id), e);
        }
        if (got.buffers != expected.buffers || got.samplers != expected.samplers ||
                got.sampledImages != expected.sampledImages ||
                got.storageImages != expected.storageImages)
            throw backend::error("Shader " + std::to_string(id) +
                " does not match the expected LSFG 3.1 layout (unsupported Lossless Scaling version)");
        kept[id + 98] = std::move(spirv);
    }
    if (!backend::hasShaderSet(kept, false))
        throw backend::error("This Lossless.dll does not contain the LSFG 3.1 frame generation "
            "shaders (Lossless Scaling 3.x is required)");
    addLsfg4(all, kept);
    return kept;
}

void backend::saveResources(const ResourceMap& resources, const std::filesystem::path& file) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        throw backend::error("Unable to write shader cache");

    std::vector<uint32_t> ids;
    ids.reserve(resources.size());
    for (const auto& [id, _] : resources)
        ids.push_back(id);
    std::sort(ids.begin(), ids.end());

    out.write(CACHE_MAGIC.data(), CACHE_MAGIC.size());
    const uint32_t header[2] = { CACHE_VERSION, static_cast<uint32_t>(ids.size()) };
    out.write(reinterpret_cast<const char*>(header), sizeof(header));
    for (const uint32_t id : ids) {
        const auto& data = resources.at(id);
        const uint32_t entry[2] = { id, static_cast<uint32_t>(data.size()) };
        out.write(reinterpret_cast<const char*>(entry), sizeof(entry));
        out.write(reinterpret_cast<const char*>(data.data()),
            static_cast<std::streamsize>(data.size()));
    }
    if (!out.good())
        throw backend::error("Unable to write shader cache");
}

ResourceMap backend::loadResources(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in.is_open())
        throw backend::error("Shader cache not found - import Lossless.dll first");

    std::array<char, 4> magic{};
    uint32_t header[2]{};
    in.read(magic.data(), magic.size());
    in.read(reinterpret_cast<char*>(header), sizeof(header));
    if (!in.good() || magic != CACHE_MAGIC || header[0] != CACHE_VERSION || header[1] > 1024)
        throw backend::error("Shader cache is corrupt - import Lossless.dll again");

    ResourceMap resources;
    for (uint32_t i = 0; i < header[1]; i++) {
        uint32_t entry[2]{};
        in.read(reinterpret_cast<char*>(entry), sizeof(entry));
        if (!in.good() || entry[1] > (16U << 20))
            throw backend::error("Shader cache is corrupt - import Lossless.dll again");
        std::vector<uint8_t> data(entry[1]);
        in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!in.good())
            throw backend::error("Shader cache is truncated - import Lossless.dll again");
        resources.emplace(entry[0], std::move(data));
    }
    return resources;
}

// --- instance --------------------------------------------------------------

Instance::Instance(VkPhysicalDevice physdev, VkDevice device, VkQueue queue,
        uint32_t queueFamily, const DeviceFeatures& features,
        const ResourceMap& resources, bool allowLowPrecision, bool performance,
        const std::optional<std::filesystem::path>& cacheFile) {
    bool fp16 = allowLowPrecision && features.fp16 && backend::hasShaderSet(resources, true);
    if (!fp16 && !backend::hasShaderSet(resources, false))
        throw backend::error("The imported shaders need FP16 support, which this GPU lacks");

    DeviceFeatures wanted = features;
    wanted.relaxed = allowLowPrecision && features.fp16;
    try {
        this->m_impl = std::make_unique<InstanceImpl>(physdev, device, queue, queueFamily,
            wanted, resources, fp16, performance, cacheFile);
    } catch (const std::exception& e) {
        if (!fp16)
            throw backend::error("Unable to build LSFG shaders", e);
        // fp16 shaders rejected: retry with the fp32 set when available
        if (!backend::hasShaderSet(resources, false))
            throw backend::error("Unable to build LSFG shaders", e);
        try {
            this->m_impl = std::make_unique<InstanceImpl>(physdev, device, queue, queueFamily,
                features, resources, false, performance, cacheFile);
        } catch (const std::exception& e2) {
            throw backend::error("Unable to build LSFG shaders", e2);
        }
    }
}

bool Instance::usesFp16() const {
    return this->m_impl->getShaderRegistry().is_fp16;
}

bool Instance::isLsfg4(const Context& context) const { // NOLINT (static)
    return context.isLsfg4();
}

StageTimes Instance::stageTimes(const Context& context) const { // NOLINT (static)
    return context.stageTimes();
}

bool Instance::hasLsfg4() const {
    return !this->m_impl->getShaderRegistry().lsfg4.empty();
}

bool Instance::isPerformance() const {
    return this->m_impl->getShaderRegistry().is_perf;
}

Context& Instance::openContext(uint32_t width, uint32_t height, float flowScale,
        size_t generated, bool lsfg4) {
    if (generated < 1)
        throw backend::error("at least one generated frame is required");
    flowScale = std::clamp(flowScale, 0.25F, 1.0F);
    const VkExtent2D extent{ width, height };
    const auto& lsfg4Shaders = this->m_impl->getShaderRegistry().lsfg4;
    if (lsfg4 && !lsfg4Shaders.empty()) {
        try {
            return *this->m_contexts.emplace_back(createLsfg4Context(this->m_impl->getVulkan(),
                lsfg4Shaders, extent, flowScale, this->isPerformance(), generated)).get();
        } catch (const std::exception&) {} // fall back to LSFG 3.1 below
    }
    try {
        return *this->m_contexts.emplace_back(std::make_unique<Lsfg31Context>(*this->m_impl,
            extent, 1.0F / flowScale, this->isPerformance(), generated)).get();
    } catch (const std::exception& e) {
        throw backend::error("Unable to create LSFG context", e);
    }
}

ImageRef Instance::sourceImage(const Context& context, size_t frameIndex) const {
    return context.source(frameIndex);
}

ImageRef Instance::destImage(const Context& context, size_t i) const {
    return context.dest(i);
}

namespace {
    /// create internal source images
    std::pair<lsvk::Image, lsvk::Image> createSourceImages(const lsvk::Vulkan& vk,
            VkExtent2D extent) {
        const VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT |
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        return {
            lsvk::Image(vk, extent, VK_FORMAT_R8G8B8A8_UNORM, usage),
            lsvk::Image(vk, extent, VK_FORMAT_R8G8B8A8_UNORM, usage)
        };
    }
    /// create internal destination images
    std::vector<lsvk::Image> createDestImages(const lsvk::Vulkan& vk,
            VkExtent2D extent, size_t count) {
        std::vector<lsvk::Image> destImages;
        destImages.reserve(count);
        for (size_t i = 0; i < count; i++)
            destImages.emplace_back(vk, extent, VK_FORMAT_R8G8B8A8_UNORM,
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        return destImages;
    }
    /// create command buffers
    std::vector<lsvk::CommandBuffer> createCommandBuffers(const lsvk::Vulkan& vk, size_t count) {
        std::vector<lsvk::CommandBuffer> cmdbufs;
        cmdbufs.reserve(count);
        for (size_t i = 0; i < count; ++i)
            cmdbufs.emplace_back(vk);
        return cmdbufs;
    }
    /// create context data
    Ctx createCtx(const InstanceImpl& instance, VkExtent2D extent,
            float flow, bool perf, size_t count) {
        const auto& vk = instance.getVulkan();
        const auto& shaders = instance.getShaderRegistry();

        std::vector<lsvk::Buffer> constantBuffers{};
        constantBuffers.reserve(count);
        for (size_t i = 0; i < count; ++i)
            constantBuffers.emplace_back(vk,
                backend::getDefaultConstantBuffer(i, count, flow));

        return {
            .vk = std::ref(vk),
            .shaders = std::ref(shaders),
            .pool{vk, backend::calculateDescriptorPoolLimits(count, perf)},
            .constantBuffer{vk, backend::getDefaultConstantBuffer(0, 1, flow)},
            .constantBuffers{std::move(constantBuffers)},
            .bnbSampler{vk, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_COMPARE_OP_NEVER, false},
            .bnwSampler{vk, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_COMPARE_OP_NEVER, true},
            .eabSampler{vk, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_COMPARE_OP_ALWAYS, false},
            .sourceExtent = extent,
            .flowExtent = VkExtent2D {
                .width = static_cast<uint32_t>(static_cast<float>(extent.width) / flow),
                .height = static_cast<uint32_t>(static_cast<float>(extent.height) / flow)
            },
            .hdr = false,
            .flow = flow,
            .perf = perf,
            .count = count
        };
    }
}

Lsfg31Context::Lsfg31Context(const InstanceImpl& instance,
            VkExtent2D extent, float flow, bool perf, size_t count) :
        sourceImages(createSourceImages(instance.getVulkan(), extent)),
        destImages(createDestImages(instance.getVulkan(), extent, count)),
        blackImage(instance.getVulkan(), VkExtent2D{ .width = 4, .height = 4 }),
        cmdbufFence(instance.getVulkan()),
        ctx(createCtx(instance, extent, flow, perf, count)),
        mipmaps(ctx, sourceImages),
        alpha0{
            Alpha0(ctx, mipmaps.getImages().at(0)),
            Alpha0(ctx, mipmaps.getImages().at(1)),
            Alpha0(ctx, mipmaps.getImages().at(2)),
            Alpha0(ctx, mipmaps.getImages().at(3)),
            Alpha0(ctx, mipmaps.getImages().at(4)),
            Alpha0(ctx, mipmaps.getImages().at(5)),
            Alpha0(ctx, mipmaps.getImages().at(6))
        },
        alpha1{
            Alpha1(ctx, 3, alpha0.at(0).getImages()),
            Alpha1(ctx, 2, alpha0.at(1).getImages()),
            Alpha1(ctx, 2, alpha0.at(2).getImages()),
            Alpha1(ctx, 2, alpha0.at(3).getImages()),
            Alpha1(ctx, 2, alpha0.at(4).getImages()),
            Alpha1(ctx, 2, alpha0.at(5).getImages()),
            Alpha1(ctx, 2, alpha0.at(6).getImages())
        },
        beta0(ctx, alpha1.at(0).getImages()),
        beta1(ctx, beta0.getImages()) {
    // build main passes
    for (size_t i = 0; i < destImages.size(); ++i) {
        auto& pass = this->passes.emplace_back();

        pass.gamma0.reserve(7);
        pass.gamma1.reserve(7);
        pass.delta0.reserve(3);
        pass.delta1.reserve(3);
        for (size_t j = 0; j < 7; j++) {
            if (j == 0) { // first pass has no prior data
                pass.gamma0.emplace_back(ctx, i,
                    this->alpha1.at(6 - j).getImages(),
                    this->blackImage
                );
                pass.gamma1.emplace_back(ctx, i,
                    pass.gamma0.at(j).getImages(),
                    this->blackImage,
                    this->beta1.getImages().at(5)
                );
            } else { // other passes use prior data
                pass.gamma0.emplace_back(ctx, i,
                    this->alpha1.at(6 - j).getImages(),
                    pass.gamma1.at(j - 1).getImage()
                );
                pass.gamma1.emplace_back(ctx, i,
                    pass.gamma0.at(j).getImages(),
                    pass.gamma1.at(j - 1).getImage(),
                    this->beta1.getImages().at(6 - j)
                );
            }

            if (j == 4) { // first special pass has no prior data
                pass.delta0.emplace_back(ctx, i,
                    this->alpha1.at(6 - j).getImages(),
                    this->blackImage,
                    pass.gamma1.at(j - 1).getImage()
                );
                pass.delta1.emplace_back(ctx, i,
                    pass.delta0.at(j - 4).getImages0(),
                    pass.delta0.at(j - 4).getImages1(),
                    this->blackImage,
                    this->beta1.getImages().at(6 - j),
                    this->blackImage
                );
            } else if (j > 4) { // further passes do
                pass.delta0.emplace_back(ctx, i,
                    this->alpha1.at(6 - j).getImages(),
                    pass.delta1.at(j - 5).getImage0(),
                    pass.gamma1.at(j - 1).getImage()
                );
                pass.delta1.emplace_back(ctx, i,
                    pass.delta0.at(j - 4).getImages0(),
                    pass.delta0.at(j - 4).getImages1(),
                    pass.delta1.at(j - 5).getImage0(),
                    this->beta1.getImages().at(6 - j),
                    pass.delta1.at(j - 5).getImage1()
                );
            }
        }

        pass.generate.emplace(ctx, i,
            this->sourceImages,
            pass.gamma1.at(6).getImage(),
            pass.delta1.at(2).getImage0(),
            pass.delta1.at(2).getImage1(),
            this->destImages.at(i)
        );
    }

    // initialize all images (including the host-facing source/dest images)
    std::vector<VkImage> images{};
    images.push_back(this->blackImage.handle());
    images.push_back(this->sourceImages.first.handle());
    images.push_back(this->sourceImages.second.handle());
    for (const auto& img : this->destImages)
        images.push_back(img.handle());
    mipmaps.prepare(images);
    for (size_t i = 0; i < 7; ++i) {
        alpha0.at(i).prepare(images);
        alpha1.at(i).prepare(images);
    }
    beta0.prepare(images);
    beta1.prepare(images);
    for (const auto& pass : this->passes) {
        for (size_t i = 0; i < 7; ++i) {
            pass.gamma0.at(i).prepare(images);
            pass.gamma1.at(i).prepare(images);

            if (i < 4) continue;
            pass.delta0.at(i - 4).prepare(images);
            pass.delta1.at(i - 4).prepare(images);
        }
    }

    std::vector<lsvk::Barrier> barriers{};
    barriers.reserve(images.size());
    for (const auto& image : images) {
        barriers.emplace_back(lsvk::Barrier {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1
            }
        });
    }

    const lsvk::CommandBuffer cmdbuf{ctx.vk};
    cmdbuf.begin(ctx.vk);
    ctx.vk.get().df().CmdPipelineBarrier(cmdbuf.handle(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
        static_cast<uint32_t>(barriers.size()), barriers.data());
    // zero everything: temporal feedback would otherwise start from stale memory
    // (e.g. reused from a previous LSFG 4 context) and never recover
    const VkClearColorValue zero{};
    const VkImageSubresourceRange range{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    for (const auto& image : images)
        ctx.vk.get().df().CmdClearColorImage(cmdbuf.handle(), image,
            VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
    const VkMemoryBarrier mb{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
    };
    ctx.vk.get().df().CmdPipelineBarrier(cmdbuf.handle(), VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    cmdbuf.end(ctx.vk);
    cmdbuf.submit(ctx.vk); // wait for completion
}

void Instance::scheduleFrames(Context& context) { // NOLINT (static)
    try {
        context.scheduleFrames();
    } catch (const backend::timeout_error&) {
        throw;
    } catch (const std::exception& e) {
        throw backend::error("Unable to schedule frames", e);
    }
}

void Instance::skipFrame(Context& context) { // NOLINT (static)
    context.skipFrame();
}

std::vector<lsvk::CommandBuffer> Lsfg31Context::record() const {
    auto cmdbufs = createCommandBuffers(this->ctx.vk, this->destImages.size() + 1);

    // pre-pass
    const auto& pre = cmdbufs.at(0);
    pre.begin(ctx.vk);
    this->mipmaps.render(pre, this->fidx);
    for (size_t i = 0; i < 7; ++i) {
        this->alpha0.at(6 - i).render(pre);
        this->alpha1.at(6 - i).render(pre, this->fidx);
    }
    this->beta0.render(pre, this->fidx);
    this->beta1.render(pre);
    pre.end(ctx.vk);

    // main passes, one per generated frame
    for (size_t i = 0; i < this->destImages.size(); i++) {
        const auto& cmdbuf = cmdbufs.at(i + 1);
        cmdbuf.begin(ctx.vk);

        const auto& pass = this->passes.at(i);
        for (size_t j = 0; j < 7; j++) {
            pass.gamma0.at(j).render(cmdbuf, this->fidx);
            pass.gamma1.at(j).render(cmdbuf);

            if (j < 4) continue;
            pass.delta0.at(j - 4).render(cmdbuf, this->fidx);
            pass.delta1.at(j - 4).render(cmdbuf);
        }
        pass.generate->render(cmdbuf, this->fidx);
        cmdbuf.end(ctx.vk);
    }
    return cmdbufs;
}

void Lsfg31Context::scheduleFrames() {
    // wait for the previous batch (its images are written again below)
    this->waitLast();
    this->cmdbufFence.reset(this->ctx.vk);

    // the passes only depend on which history images hold the last frames: record each case once
    auto& batch = this->batches.at(this->fidx % this->batches.size());
    if (batch.empty())
        batch = this->record();
    lsvk::CommandBuffer::submit(this->ctx.vk, batch, this->cmdbufFence.handle());

    this->submitted = true;
    this->fidx++;
}

void Instance::closeContext(const Context& context) {
    auto it = std::find_if(this->m_contexts.begin(), this->m_contexts.end(),
        [ptr = &context](const std::unique_ptr<ContextImpl>& ctx) {
            return ctx.get() == ptr;
        });
    if (it == this->m_contexts.end())
        return;

    const auto& vk = this->m_impl->getVulkan();
    vk.df().DeviceWaitIdle(vk.dev());
    this->m_contexts.erase(it);
}

Instance::~Instance() {
    if (this->m_impl) {
        const auto& vk = this->m_impl->getVulkan();
        vk.df().DeviceWaitIdle(vk.dev());
        this->m_contexts.clear();
        vk.persistPipelineCache();
    }
}
