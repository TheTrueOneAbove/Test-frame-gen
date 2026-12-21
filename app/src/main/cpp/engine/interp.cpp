// SPDX-License-Identifier: GPL-3.0-or-later
#include "interp.hpp"
#include "../common/log.hpp"
#include "../generated/shaders_spv.hpp"

#include <algorithm>
#include <cmath>

namespace fg {

namespace {

struct LumaPush {
    int32_t dstW, dstH;
    int32_t tapsX, tapsY;
};
struct DownPush {
    int32_t srcW, srcH;
    int32_t dstW, dstH;
};
struct SearchPush {
    int32_t w, h;
    int32_t flags;
    int32_t radius;
    float coarseScaleX, coarseScaleY;
    float temporalScaleX, temporalScaleY;
    float lambda;
    float pad0, pad1, pad2;
};
static_assert(sizeof(SearchPush) == 48, "push layout");
struct SmoothPush {
    int32_t w, h;
};
struct ScenePush {
    int32_t w, h;
    float badCost; ///< best-match cost above which a texel found no match
    float lo, hi;  ///< share of such texels where confidence starts to drop / reaches 0
};

constexpr int kFlagCoarse = 1;
constexpr int kFlagTemporal = 2;
constexpr int kFlagWindow = 4;
constexpr int kFlagQuarter = 8;
constexpr int kCoarseRadius = 4; // window radius on the coarsest level
constexpr int kMidRadius = 2;    // window radius on intermediate levels
constexpr int kFineRadius = 5;   // window radius on the level above the finest
constexpr float kLambda = 0.004F;

} // namespace

bool FlowInterp::makePipe(Pipe& pipe, const uint32_t* code, size_t bytes,
                          const std::vector<VkDescriptorType>& bindings, uint32_t pushSize,
                          VkPipelineCache cache, std::string& err) {
    std::vector<VkDescriptorSetLayoutBinding> b(bindings.size());
    for (size_t i = 0; i < bindings.size(); i++) {
        b[i] = VkDescriptorSetLayoutBinding{
            .binding = static_cast<uint32_t>(i),
            .descriptorType = bindings[i],
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        };
    }
    const VkDescriptorSetLayoutCreateInfo dl{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(b.size()),
        .pBindings = b.data(),
    };
    if (vkCreateDescriptorSetLayout(device_, &dl, nullptr, &pipe.setLayout) != VK_SUCCESS) {
        err = "interp: descriptor set layout";
        return false;
    }
    const VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, pushSize};
    const VkPipelineLayoutCreateInfo pl{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &pipe.setLayout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pcr,
    };
    if (vkCreatePipelineLayout(device_, &pl, nullptr, &pipe.layout) != VK_SUCCESS) {
        err = "interp: pipeline layout";
        return false;
    }
    VkShaderModule mod = makeShaderModule(device_, code, bytes);
    if (!mod) {
        err = "interp: shader module";
        return false;
    }
    const VkComputePipelineCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = mod,
            .pName = "main",
        },
        .layout = pipe.layout,
    };
    const VkResult r = vkCreateComputePipelines(device_, cache, 1, &ci, nullptr, &pipe.pipeline);
    vkDestroyShaderModule(device_, mod, nullptr);
    if (r != VK_SUCCESS) {
        err = "interp: compute pipeline (" + std::to_string(r) + ")";
        return false;
    }
    return true;
}

void FlowInterp::destroyPipe(Pipe& pipe) {
    if (pipe.pipeline) vkDestroyPipeline(device_, pipe.pipeline, nullptr);
    if (pipe.layout) vkDestroyPipelineLayout(device_, pipe.layout, nullptr);
    if (pipe.setLayout) vkDestroyDescriptorSetLayout(device_, pipe.setLayout, nullptr);
    pipe = Pipe{};
}

bool FlowInterp::init(const VkCtx& ctx, VkPipelineCache cache, uint32_t width, uint32_t height,
                      float flowScale, std::string& err) {
    destroy();
    device_ = ctx.device;
    width_ = width;
    height_ = height;
    flowScale = std::clamp(flowScale, 0.1F, 0.5F);

    // Motion grid pyramid.
    VkExtent2D l0{
        std::max<uint32_t>(16, static_cast<uint32_t>(std::lround(width * flowScale))),
        std::max<uint32_t>(16, static_cast<uint32_t>(std::lround(height * flowScale))),
    };
    levels_.clear();
    levels_.push_back(l0);
    while (static_cast<int>(levels_.size()) < kMaxLevels) {
        const VkExtent2D prev = levels_.back();
        const VkExtent2D next{(prev.width + 1) / 2, (prev.height + 1) / 2};
        if (std::min(next.width, next.height) < 12)
            break;
        levels_.push_back(next);
    }
    const float rx = static_cast<float>(width) / static_cast<float>(l0.width);
    const float ry = static_cast<float>(height) / static_cast<float>(l0.height);
    tapsX_ = static_cast<uint32_t>(std::clamp(std::ceil(rx / 2.0F), 1.0F, 4.0F));
    tapsY_ = static_cast<uint32_t>(std::clamp(std::ceil(ry / 2.0F), 1.0F, 4.0F));

    sampler_ = makeLinearClampSampler(device_);
    if (!sampler_) {
        err = "interp: sampler";
        destroy();
        return false;
    }

    const auto CIS = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    const auto SI = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    if (!makePipe(luma_, spv::luma_comp, sizeof(spv::luma_comp), {CIS, SI}, sizeof(LumaPush), cache, err) ||
        !makePipe(down_, spv::down_comp, sizeof(spv::down_comp), {CIS, SI}, sizeof(DownPush), cache, err) ||
        !makePipe(search_, spv::search_comp, sizeof(spv::search_comp), {CIS, CIS, CIS, CIS, SI},
                  sizeof(SearchPush), cache, err) ||
        !makePipe(smooth_, spv::smooth_comp, sizeof(spv::smooth_comp), {SI, SI}, sizeof(SmoothPush), cache, err) ||
        !makePipe(scene_, spv::scene_comp, sizeof(spv::scene_comp), {SI}, sizeof(ScenePush), cache, err)) {
        destroy();
        return false;
    }

    // Images.
    const VkImageUsageFlags hist = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const VkImageUsageFlags work = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    for (auto& h : history_) {
        if (!h.create(ctx, width, height, VK_FORMAT_R8G8B8A8_UNORM, hist, err)) {
            destroy();
            return false;
        }
    }
    const size_t n = levels_.size();
    for (int c = 0; c < 2; c++) {
        for (size_t l = 0; l < n; l++) {
            if (!pyramid_[c][l].create(ctx, levels_[l].width, levels_[l].height,
                                       VK_FORMAT_R8G8B8A8_UNORM, work, err)) {
                destroy();
                return false;
            }
        }
    }
    for (size_t l = 0; l < n; l++) {
        if (!flow_[l].create(ctx, levels_[l].width, levels_[l].height,
                             VK_FORMAT_R16G16B16A16_SFLOAT, work, err)) {
            destroy();
            return false;
        }
    }
    for (auto& f : final_) {
        if (!f.create(ctx, l0.width, l0.height, VK_FORMAT_R16G16B16A16_SFLOAT,
                      work | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err)) {
            destroy();
            return false;
        }
    }
    if (!dummy_.create(ctx, 1, 1, VK_FORMAT_R16G16B16A16_SFLOAT,
                       work | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err)) {
        destroy();
        return false;
    }

    // Descriptor sets.
    // per frame slot: luma, downsamples, searches, smooth, scene
    const uint32_t setCount = static_cast<uint32_t>(2 * (1 + (n - 1) + n + 1 + 1));
    const VkDescriptorPoolSize sizes[] = {
        {CIS, setCount * 4},
        {SI, setCount * 2},
    };
    const VkDescriptorPoolCreateInfo pci{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = setCount,
        .poolSizeCount = 2,
        .pPoolSizes = sizes,
    };
    if (vkCreateDescriptorPool(device_, &pci, nullptr, &pool_) != VK_SUCCESS) {
        err = "interp: descriptor pool";
        destroy();
        return false;
    }
    auto alloc = [&](VkDescriptorSetLayout layout) {
        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkDescriptorSetAllocateInfo ai{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool_,
            .descriptorSetCount = 1,
            .pSetLayouts = &layout,
        };
        if (vkAllocateDescriptorSets(device_, &ai, &set) != VK_SUCCESS)
            return static_cast<VkDescriptorSet>(VK_NULL_HANDLE);
        return set;
    };
    auto sampled = [&](const GpuImage& img) {
        return VkDescriptorImageInfo{sampler_, img.view, VK_IMAGE_LAYOUT_GENERAL};
    };
    auto storage = [&](const GpuImage& img) {
        return VkDescriptorImageInfo{VK_NULL_HANDLE, img.view, VK_IMAGE_LAYOUT_GENERAL};
    };

    for (int c = 0; c < 2; c++) {
        const int p = 1 - c;
        lumaSet_[c] = alloc(luma_.setLayout);
        smoothSet_[c] = alloc(smooth_.setLayout);
        sceneSet_[c] = alloc(scene_.setLayout);
        if (!lumaSet_[c] || !smoothSet_[c] || !sceneSet_[c]) {
            err = "interp: descriptor allocation";
            destroy();
            return false;
        }
        {
            const VkDescriptorImageInfo i0 = sampled(history_[c]);
            const VkDescriptorImageInfo i1 = storage(pyramid_[c][0]);
            const VkWriteDescriptorSet w[] = {writeSampled(lumaSet_[c], 0, &i0),
                                              writeStorage(lumaSet_[c], 1, &i1)};
            vkUpdateDescriptorSets(device_, 2, w, 0, nullptr);
        }
        {
            const VkDescriptorImageInfo i0 = storage(flow_[0]);
            const VkDescriptorImageInfo i1 = storage(final_[c]);
            const VkWriteDescriptorSet w[] = {writeStorage(smoothSet_[c], 0, &i0),
                                              writeStorage(smoothSet_[c], 1, &i1)};
            vkUpdateDescriptorSets(device_, 2, w, 0, nullptr);
            const VkWriteDescriptorSet ws = writeStorage(sceneSet_[c], 0, &i1);
            vkUpdateDescriptorSets(device_, 1, &ws, 0, nullptr);
        }
        for (size_t l = 0; l + 1 < n; l++) {
            downSet_[c][l] = alloc(down_.setLayout);
            if (!downSet_[c][l]) {
                err = "interp: descriptor allocation";
                destroy();
                return false;
            }
            const VkDescriptorImageInfo i0 = sampled(pyramid_[c][l]);
            const VkDescriptorImageInfo i1 = storage(pyramid_[c][l + 1]);
            const VkWriteDescriptorSet w[] = {writeSampled(downSet_[c][l], 0, &i0),
                                              writeStorage(downSet_[c][l], 1, &i1)};
            vkUpdateDescriptorSets(device_, 2, w, 0, nullptr);
        }
        for (size_t l = 0; l < n; l++) {
            searchSet_[c][l] = alloc(search_.setLayout);
            if (!searchSet_[c][l]) {
                err = "interp: descriptor allocation";
                destroy();
                return false;
            }
            const VkDescriptorImageInfo i0 = sampled(pyramid_[p][l]);
            const VkDescriptorImageInfo i1 = sampled(pyramid_[c][l]);
            const VkDescriptorImageInfo i2 = sampled(l + 1 < n ? flow_[l + 1] : dummy_);
            const VkDescriptorImageInfo i3 = sampled(final_[p]);
            const VkDescriptorImageInfo i4 = storage(flow_[l]);
            const VkWriteDescriptorSet w[] = {
                writeSampled(searchSet_[c][l], 0, &i0), writeSampled(searchSet_[c][l], 1, &i1),
                writeSampled(searchSet_[c][l], 2, &i2), writeSampled(searchSet_[c][l], 3, &i3),
                writeStorage(searchSet_[c][l], 4, &i4)};
            vkUpdateDescriptorSets(device_, 5, w, 0, nullptr);
        }
    }

    LOGI("FlowInterp %ux%u grid %ux%u levels=%zu taps=%ux%u", width, height, l0.width,
         l0.height, n, tapsX_, tapsY_);
    return true;
}

void FlowInterp::destroy() {
    if (device_ == VK_NULL_HANDLE)
        return;
    if (pool_) vkDestroyDescriptorPool(device_, pool_, nullptr);
    pool_ = VK_NULL_HANDLE;
    for (auto& h : history_) h.destroy(device_);
    for (auto& c : pyramid_)
        for (auto& l : c) l.destroy(device_);
    for (auto& f : flow_) f.destroy(device_);
    for (auto& f : final_) f.destroy(device_);
    dummy_.destroy(device_);
    destroyPipe(luma_);
    destroyPipe(down_);
    destroyPipe(search_);
    destroyPipe(smooth_);
    destroyPipe(scene_);
    if (sampler_) vkDestroySampler(device_, sampler_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    lumaSet_ = {};
    downSet_ = {};
    searchSet_ = {};
    smoothSet_ = {};
    sceneSet_ = {};
    levels_.clear();
    device_ = VK_NULL_HANDLE;
}

void FlowInterp::recordInit(VkCommandBuffer cmd) {
    std::vector<VkImage> all;
    all.reserve(history_.size() + levels_.size() * 3);
    for (auto& h : history_) all.push_back(h.image);
    for (size_t l = 0; l < levels_.size(); l++) {
        all.push_back(pyramid_[0][l].image);
        all.push_back(pyramid_[1][l].image);
        all.push_back(flow_[l].image);
    }
    for (auto& f : final_) all.push_back(f.image);
    all.push_back(dummy_.image);
    for (VkImage img : all) {
        imageBarrier(cmd, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                     VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_ACCESS_TRANSFER_WRITE_BIT);
    }
    const VkClearColorValue zero{};
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (auto& f : final_)
        vkCmdClearColorImage(cmd, f.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
    vkCmdClearColorImage(cmd, dummy_.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                      VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                      VK_ACCESS_TRANSFER_WRITE_BIT);
}

void FlowInterp::dispatch(VkCommandBuffer cmd, const Pipe& pipe, VkDescriptorSet set,
                          const void* push, uint32_t pushSize, VkExtent2D size) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, pipe.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, pushSize, push);
    vkCmdDispatch(cmd, (size.width + 7) / 8, (size.height + 7) / 8, 1);
}

void FlowInterp::recordAnalysis(VkCommandBuffer cmd, int cur, bool hasPrev) {
    const int c = cur & 1;
    const size_t n = levels_.size();
    auto computeBarrier = [cmd] {
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    };

    // luma pyramid of the new frame
    const LumaPush lp{static_cast<int32_t>(levels_[0].width), static_cast<int32_t>(levels_[0].height),
                      static_cast<int32_t>(tapsX_), static_cast<int32_t>(tapsY_)};
    dispatch(cmd, luma_, lumaSet_[c], &lp, sizeof(lp), levels_[0]);
    for (size_t l = 0; l + 1 < n; l++) {
        computeBarrier();
        const DownPush dp{static_cast<int32_t>(levels_[l].width), static_cast<int32_t>(levels_[l].height),
                          static_cast<int32_t>(levels_[l + 1].width),
                          static_cast<int32_t>(levels_[l + 1].height)};
        dispatch(cmd, down_, downSet_[c][l], &dp, sizeof(dp), levels_[l + 1]);
    }
    if (!hasPrev)
        return;

    // coarse-to-fine motion search
    for (size_t li = n; li-- > 0;) {
        computeBarrier();
        const bool coarsest = (li + 1 == n);
        const bool finest = (li == 0);
        SearchPush sp{};
        sp.w = static_cast<int32_t>(levels_[li].width);
        sp.h = static_cast<int32_t>(levels_[li].height);
        sp.flags = kFlagTemporal;
        if (coarsest) {
            sp.flags |= kFlagWindow;
            sp.radius = kCoarseRadius;
        } else {
            sp.flags |= kFlagCoarse;
            if (!finest) {
                sp.flags |= kFlagWindow;
                // the level above the finest still resolves small fast objects (enemies,
                // projectiles) that vanish on the coarser levels: search it widely
                sp.radius = li == 1 ? kFineRadius : kMidRadius;
            }
        }
        if (finest)
            sp.flags |= kFlagQuarter;
        if (!coarsest) {
            sp.coarseScaleX = static_cast<float>(levels_[li].width) / static_cast<float>(levels_[li + 1].width);
            sp.coarseScaleY = static_cast<float>(levels_[li].height) / static_cast<float>(levels_[li + 1].height);
        }
        sp.temporalScaleX = static_cast<float>(levels_[li].width) / static_cast<float>(levels_[0].width);
        sp.temporalScaleY = static_cast<float>(levels_[li].height) / static_cast<float>(levels_[0].height);
        sp.lambda = kLambda;
        dispatch(cmd, search_, searchSet_[c][li], &sp, sizeof(sp), levels_[li]);
    }

    computeBarrier();
    const SmoothPush smp{static_cast<int32_t>(levels_[0].width), static_cast<int32_t>(levels_[0].height)};
    dispatch(cmd, smooth_, smoothSet_[c], &smp, sizeof(smp), levels_[0]);

    // scene change: how much of the frame found a match (one workgroup)
    computeBarrier();
    const ScenePush scp{static_cast<int32_t>(levels_[0].width), static_cast<int32_t>(levels_[0].height),
                        sceneBadCost, sceneLo, sceneHi};
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, scene_.pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, scene_.layout, 0, 1, &sceneSet_[c], 0, nullptr);
    vkCmdPushConstants(cmd, scene_.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(scp), &scp);
    vkCmdDispatch(cmd, 1, 1, 1);
}

} // namespace fg
