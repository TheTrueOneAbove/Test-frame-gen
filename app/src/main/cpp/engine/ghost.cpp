// SPDX-License-Identifier: GPL-3.0-or-later
// Host side of the ghostframe port; the schedule follows upstream src/engine.rs.
#include "ghost.hpp"
#include "../common/log.hpp"
#include "../generated/shaders_spv.hpp"

#include <algorithm>
#include <deque>
#include <vector>

namespace fg {

namespace {

struct MotionPush {
    int32_t lw, lh;
    int32_t gw, gh;
    int32_t cgw, cgh;
    int32_t mode;
    int32_t fine;
    float lambda;
    int32_t range;
    int32_t sparse;
};
struct ComposePush {
    int32_t w, h;
    int32_t gw, gh;
    float t;
    float block;
    float vscale;
    int32_t mode;
};

struct PanPush {
    int32_t lw, lh;
    int32_t range;
    int32_t seeded;
    int32_t step;
};

constexpr uint32_t kBlock = 8;
constexpr uint32_t kMinLevel = 48;   // no pyramid level with a short side under 2x this
constexpr int32_t kCoarseRange = 6;  // exhaustive radius on the coarsest level
constexpr float kLambda = 0.002F;
constexpr int32_t kPanRange = 8;     // Pan: radius on the coarsest level (+-8 px there, ~+-256 px at 1080p)
constexpr int32_t kPanRefine = 2;    // Pan: radius around the doubled shift on finer levels
int32_t panRange(int l, int coarsest) { return l == coarsest ? kPanRange : kPanRefine; }

uint32_t divUp(uint32_t a, uint32_t b) { return (a + b - 1) / b; }

} // namespace

bool GhostFrame::makePipe(Pipe& pipe, const uint32_t* code, size_t bytes,
                          std::initializer_list<VkDescriptorType> bindings, uint32_t pushSize,
                          VkPipelineCache cache, std::string& err) {
    std::vector<VkDescriptorSetLayoutBinding> b;
    for (VkDescriptorType t : bindings)
        b.push_back({static_cast<uint32_t>(b.size()), t, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    const VkDescriptorSetLayoutCreateInfo dl{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                             .bindingCount = static_cast<uint32_t>(b.size()),
                                             .pBindings = b.data()};
    const VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, pushSize};
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(device_, &dl, nullptr, &pipe.setLayout) == VK_SUCCESS) {
        const VkPipelineLayoutCreateInfo pl{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                            .setLayoutCount = 1,
                                            .pSetLayouts = &pipe.setLayout,
                                            .pushConstantRangeCount = pushSize ? 1U : 0U,
                                            .pPushConstantRanges = &pcr};
        if (vkCreatePipelineLayout(device_, &pl, nullptr, &pipe.layout) == VK_SUCCESS)
            mod = makeShaderModule(device_, code, bytes);
    }
    if (!mod) {
        err = "ghost: pipeline setup";
        return false;
    }
    const VkComputePipelineCreateInfo ci{
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                  .module = mod,
                  .pName = "main"},
        .layout = pipe.layout,
    };
    const VkResult r = vkCreateComputePipelines(device_, cache, 1, &ci, nullptr, &pipe.pipeline);
    vkDestroyShaderModule(device_, mod, nullptr);
    if (r != VK_SUCCESS) {
        err = "ghost: compute pipeline (" + std::to_string(r) + ")";
        return false;
    }
    return true;
}

void GhostFrame::destroyPipe(Pipe& pipe) {
    if (pipe.pipeline) vkDestroyPipeline(device_, pipe.pipeline, nullptr);
    if (pipe.layout) vkDestroyPipelineLayout(device_, pipe.layout, nullptr);
    if (pipe.setLayout) vkDestroyDescriptorSetLayout(device_, pipe.setLayout, nullptr);
    pipe = Pipe{};
}

VkDescriptorSet GhostFrame::alloc(const Pipe& pipe) {
    VkDescriptorSet set = VK_NULL_HANDLE;
    const VkDescriptorSetAllocateInfo ai{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                         .descriptorPool = pool_,
                                         .descriptorSetCount = 1,
                                         .pSetLayouts = &pipe.setLayout};
    return vkAllocateDescriptorSets(device_, &ai, &set) == VK_SUCCESS ? set : VK_NULL_HANDLE;
}

bool GhostFrame::init(const VkCtx& ctx, VkPipelineCache cache, uint32_t width, uint32_t height,
                      std::string& err, bool pan) {
    destroy();
    pan_ = pan;
    if (!ctx.caps.extFormats) { // r16f storage images
        err = "ghost: needs shaderStorageImageExtendedFormats";
        return false;
    }
    device_ = ctx.device;

    // pyramid (upstream pyramid_levels) and search level (upstream search_level)
    uint32_t lw = width, lh = height;
    levels_ = 0;
    for (;;) {
        size_[levels_] = {lw, lh};
        grid_[levels_] = {divUp(lw, kBlock), divUp(lh, kBlock)};
        levels_++;
        if (std::min(lw, lh) / 2 < kMinLevel || levels_ == kMaxLevels)
            break;
        lw = divUp(lw, 2);
        lh = divUp(lh, 2);
    }
    const uint32_t need = std::max(180U, std::min(width, height) / 6);
    fine_ = 0;
    for (int l = 0; l < levels_; l++)
        if (std::min(size_[l].width, size_[l].height) >= need) fine_ = l;
    fine_ = std::min(fine_, std::max(0, levels_ - 2));

    sampler_ = makeLinearClampSampler(device_);
    const auto CIS = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    const auto SI = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    if (!sampler_) {
        err = "ghost: sampler";
        destroy();
        return false;
    }
    if (!makePipe(luma_, spv::ghost_luma_comp, sizeof(spv::ghost_luma_comp), {CIS, SI}, 0, cache, err) ||
        !makePipe(down_, spv::ghost_down_comp, sizeof(spv::ghost_down_comp), {CIS, SI}, 0, cache, err) ||
        !makePipe(motion_, spv::ghost_motion_comp, sizeof(spv::ghost_motion_comp), {CIS, CIS, SI, SI, SI},
                  sizeof(MotionPush), cache, err) ||
        !makePipe(median_, spv::ghost_median_comp, sizeof(spv::ghost_median_comp), {SI, SI}, 0, cache, err) ||
        !makePipe(compose_, spv::ghost_compose_comp, sizeof(spv::ghost_compose_comp), {CIS, CIS, CIS, CIS, SI, SI},
                  sizeof(ComposePush), cache, err) ||
        (pan && !makePipe(pan_search_, spv::ghost_pan_comp, sizeof(spv::ghost_pan_comp), {CIS, CIS, SI, SI},
                          sizeof(PanPush), cache, err)) ||
        (pan && !makePipe(pan_fill_, spv::ghost_pan_fill_comp, sizeof(spv::ghost_pan_fill_comp), {SI, SI}, 0, cache,
                          err))) {
        destroy();
        return false;
    }

    const VkImageUsageFlags st = VK_IMAGE_USAGE_STORAGE_BIT;
    bool ok = dummy_.create(ctx, 1, 1, VK_FORMAT_R16G16B16A16_SFLOAT, st | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err);
    for (int c = 0; c < 2 && ok; c++) {
        ok = history_[c].create(ctx, width, height, VK_FORMAT_R8G8B8A8_UNORM,
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err);
        for (int l = 0; l < levels_ && ok; l++)
            ok = luma_img_[c][l].create(ctx, size_[l].width, size_[l].height, VK_FORMAT_R16_SFLOAT,
                                        st | VK_IMAGE_USAGE_SAMPLED_BIT, err);
        for (int k = 0; k < kMaxOut && ok; k++)
            ok = out_[c][k].create(ctx, width, height, VK_FORMAT_R8G8B8A8_UNORM, st | VK_IMAGE_USAGE_SAMPLED_BIT, err);
    }
    for (int l = fine_; l < levels_ && ok; l++)
        for (int i = 0; i < 2 && ok; i++)
            ok = field_[l][i].create(ctx, grid_[l].width, grid_[l].height, VK_FORMAT_R16G16B16A16_SFLOAT, st, err);
    for (int l = fine_; l < levels_ && ok && pan; l++) {
        const uint32_t n = static_cast<uint32_t>(2 * panRange(l, levels_ - 1) + 1);
        ok = pan_cost_[l].create(ctx, n, n, VK_FORMAT_R32G32B32A32_SFLOAT, st, err);
    }
    if (!ok) {
        destroy();
        return false;
    }

    const uint32_t nl = static_cast<uint32_t>(levels_);
    const uint32_t sets = 2 * (1 + (nl - 1) + 3 * nl) + 1 + 2 * 2 * kMaxOut + (pan ? 2 * nl + 1 : 0);
    const VkDescriptorPoolSize sizes[] = {{CIS, sets * 4}, {SI, sets * 3}};
    const VkDescriptorPoolCreateInfo pci{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                         .maxSets = sets,
                                         .poolSizeCount = 2,
                                         .pPoolSizes = sizes};
    if (vkCreateDescriptorPool(device_, &pci, nullptr, &pool_) != VK_SUCCESS) {
        err = "ghost: descriptor pool";
        destroy();
        return false;
    }

    std::deque<VkDescriptorImageInfo> infos; // stable addresses for the writes
    std::vector<VkWriteDescriptorSet> writes;
    // set with one image per binding; a sampler marks a combined image sampler
    auto bind = [&](VkDescriptorSet set, std::initializer_list<std::pair<const GpuImage*, bool>> imgs) {
        if (!set) ok = false;
        uint32_t i = 0;
        for (auto [img, sampled] : imgs) {
            infos.push_back({sampled ? sampler_ : VK_NULL_HANDLE, img->view, VK_IMAGE_LAYOUT_GENERAL});
            writes.push_back(sampled ? writeSampled(set, i, &infos.back()) : writeStorage(set, i, &infos.back()));
            i++;
        }
    };
    for (int c = 0; c < 2; c++) {
        const int p = 1 - c;
        lumaSet_[c] = alloc(luma_);
        bind(lumaSet_[c], {{&history_[c], true}, {&luma_img_[c][0], false}});
        for (int l = 0; l + 1 < levels_; l++) {
            downSet_[c][l] = alloc(down_);
            bind(downSet_[c][l], {{&luma_img_[c][l], true}, {&luma_img_[c][l + 1], false}});
        }
        for (int l = fine_; l < levels_; l++) {
            const GpuImage* coarse = l + 1 < levels_ ? &field_[l + 1][0] : &dummy_;
            const GpuImage* prev[3] = {&dummy_, &field_[l][0], &field_[l][1]};
            const GpuImage* dst[3] = {&field_[l][0], &field_[l][1], &field_[l][0]};
            for (int pass = 0; pass < 3; pass++) {
                motionSet_[c][l][pass] = alloc(motion_);
                bind(motionSet_[c][l][pass], {{&luma_img_[p][l], true}, {&luma_img_[c][l], true},
                                              {prev[pass], false}, {coarse, false}, {dst[pass], false}});
            }
        }
        for (int s = 0; s < 2; s++)
            for (int k = 0; k < kMaxOut; k++) {
                composeSet_[c][s][k] = alloc(compose_);
                bind(composeSet_[c][s][k], {{&history_[p], true}, {&history_[c], true}, {&luma_img_[p][0], true},
                                            {&luma_img_[c][0], true}, {&field_[fine_][1], false}, {&out_[s][k], false}});
            }
    }
    for (int c = 0; c < 2 && pan; c++)
        for (int l = fine_; l < levels_; l++) {
            // the coarsest level reads no previous cost (seeded = 0); bind its own image there
            const GpuImage* prevCost = l + 1 < levels_ ? &pan_cost_[l + 1] : &pan_cost_[l];
            panSet_[c][l] = alloc(pan_search_);
            bind(panSet_[c][l], {{&luma_img_[1 - c][l], true}, {&luma_img_[c][l], true}, {prevCost, false},
                                 {&pan_cost_[l], false}});
        }
    if (pan) {
        panFillSet_ = alloc(pan_fill_);
        bind(panFillSet_, {{&pan_cost_[fine_], false}, {&field_[fine_][1], false}});
    }
    medianSet_ = alloc(median_);
    bind(medianSet_, {{&field_[fine_][0], false}, {&field_[fine_][1], false}});
    if (!ok) {
        err = "ghost: descriptor allocation";
        destroy();
        return false;
    }
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

    LOGI("GhostFrame%s %ux%u levels=%d search level %d (grid %ux%u)", pan ? " (pan)" : "", width, height, levels_, fine_,
         grid_[fine_].width, grid_[fine_].height);
    return true;
}

void GhostFrame::destroy() {
    if (device_ == VK_NULL_HANDLE)
        return;
    if (pool_) vkDestroyDescriptorPool(device_, pool_, nullptr);
    pool_ = VK_NULL_HANDLE;
    for (auto& h : history_) h.destroy(device_);
    for (auto& c : luma_img_)
        for (auto& l : c) l.destroy(device_);
    for (auto& l : field_)
        for (auto& f : l) f.destroy(device_);
    for (auto& pc : pan_cost_) pc.destroy(device_);
    for (auto& s : out_)
        for (auto& o : s) o.destroy(device_);
    dummy_.destroy(device_);
    destroyPipe(luma_);
    destroyPipe(down_);
    destroyPipe(motion_);
    destroyPipe(median_);
    destroyPipe(compose_);
    destroyPipe(pan_search_);
    destroyPipe(pan_fill_);
    if (sampler_) vkDestroySampler(device_, sampler_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    lumaSet_ = {};
    downSet_ = {};
    motionSet_ = {};
    medianSet_ = VK_NULL_HANDLE;
    panSet_ = {};
    panFillSet_ = VK_NULL_HANDLE;
    composeSet_ = {};
    levels_ = 0;
    device_ = VK_NULL_HANDLE;
}

void GhostFrame::recordInit(VkCommandBuffer cmd) {
    std::vector<const GpuImage*> all{&dummy_};
    for (int c = 0; c < 2; c++) {
        all.push_back(&history_[c]);
        for (int l = 0; l < levels_; l++) all.push_back(&luma_img_[c][l]);
        for (auto& o : out_[c]) all.push_back(&o);
    }
    for (int l = fine_; l < levels_; l++)
        for (auto& f : field_[l]) all.push_back(&f);
    for (int l = fine_; l < levels_ && pan_; l++) all.push_back(&pan_cost_[l]);
    for (const GpuImage* img : all)
        imageBarrier(cmd, img->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_ACCESS_TRANSFER_WRITE_BIT);
    const VkClearColorValue zero{};
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd, dummy_.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
    memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
}

void GhostFrame::recordMotion(VkCommandBuffer cmd, int cur, bool hasPrev) {
    const int c = cur & 1;
    auto barrier = [cmd] {
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    };
    auto run = [&](const Pipe& p, VkDescriptorSet set, const void* push, uint32_t pushSize, uint32_t gx,
                   uint32_t gy) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, 1, &set, 0, nullptr);
        if (pushSize) vkCmdPushConstants(cmd, p.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, pushSize, push);
        vkCmdDispatch(cmd, gx, gy, 1);
    };

    run(luma_, lumaSet_[c], nullptr, 0, divUp(size_[0].width, 8), divUp(size_[0].height, 8));
    // levels under the search level only feed the coarser ones
    for (int l = 0; l + 1 < levels_; l++) {
        barrier();
        run(down_, downSet_[c][l], nullptr, 0, divUp(size_[l + 1].width, 8), divUp(size_[l + 1].height, 8));
    }
    if (!hasPrev)
        return;

    if (pan_) {
        for (int l = levels_ - 1; l >= fine_; l--) {
            const int32_t r = panRange(l, levels_ - 1);
            // sparser sampling on big levels: few candidates there, the shift is already close
            const int32_t step = size_[l].width * size_[l].height > 40000 ? 2 : 1;
            const PanPush pp{static_cast<int32_t>(size_[l].width), static_cast<int32_t>(size_[l].height), r,
                             l + 1 < levels_ ? 1 : 0, step};
            barrier();
            run(pan_search_, panSet_[c][l], &pp, sizeof(pp), static_cast<uint32_t>(2 * r + 1),
                static_cast<uint32_t>(2 * r + 1));
        }
        barrier();
        run(pan_fill_, panFillSet_, nullptr, 0, divUp(grid_[fine_].width, 8), divUp(grid_[fine_].height, 8));
        barrier();
        return;
    }

    for (int l = levels_ - 1; l >= fine_; l--) {
        const VkExtent2D cg = l + 1 < levels_ ? grid_[l + 1] : VkExtent2D{1, 1};
        MotionPush mp{static_cast<int32_t>(size_[l].width), static_cast<int32_t>(size_[l].height),
                      static_cast<int32_t>(grid_[l].width), static_cast<int32_t>(grid_[l].height),
                      static_cast<int32_t>(cg.width), static_cast<int32_t>(cg.height),
                      l + 1 == levels_ ? 0 : 1, l == fine_ ? 1 : 0, kLambda, kCoarseRange,
                      l <= fine_ + 1 ? 1 : 0};
        for (int pass = 0; pass < 3; pass++) {
            barrier();
            if (pass > 0) mp.mode = 2;
            run(motion_, motionSet_[c][l][pass], &mp, sizeof(mp), grid_[l].width, grid_[l].height);
        }
    }
    barrier();
    run(median_, medianSet_, nullptr, 0, divUp(grid_[fine_].width, 8), divUp(grid_[fine_].height, 8));
    barrier();
}

void GhostFrame::recordCompose(VkCommandBuffer cmd, int cur, int slot, int k, float t, bool extrapolate) {
    const float scale = static_cast<float>(1U << fine_);
    const ComposePush cp{static_cast<int32_t>(size_[0].width), static_cast<int32_t>(size_[0].height),
                         static_cast<int32_t>(grid_[fine_].width), static_cast<int32_t>(grid_[fine_].height),
                         t, static_cast<float>(kBlock) * scale, scale, extrapolate ? 1 : pan_ ? 2 : 0};
    const VkDescriptorSet set = composeSet_[cur & 1][slot & 1][k];
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, compose_.pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, compose_.layout, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, compose_.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(cp), &cp);
    vkCmdDispatch(cmd, divUp(size_[0].width, 8), divUp(size_[0].height, 8), 1);
}

} // namespace fg
