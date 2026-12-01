// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the built-in interpolator: runs the real compute + warp
// shaders on a desktop Vulkan driver (e.g. lavapipe) with synthetic motion and
// compares the generated midpoint frame with the analytic ground truth.
#include "../../app/src/main/cpp/engine/gfx.hpp"
#include "../../app/src/main/cpp/engine/gpu.hpp"
#include "../../app/src/main/cpp/engine/interp.hpp"
#include "../../app/src/main/cpp/engine/vkctx.hpp"

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace fg;

namespace {

constexpr uint32_t W = 640;
constexpr uint32_t H = 360;

struct Scene {
    float bgVx = 2.0F, bgVy = 1.0F;
    float sqVx = 20.0F, sqVy = 6.0F;
    float sqX0 = 150.0F, sqY0 = 120.0F, sqSize = 110.0F;
};

float lattice(int x, int y, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393U + static_cast<uint32_t>(y) * 668265263U +
                 static_cast<uint32_t>(seed) * 2246822519U;
    h = (h ^ (h >> 13)) * 1274126177U;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0F;
}

// smooth, non-periodic value noise
float valueNoise(float x, float y, float cell, int seed) {
    const float fx = x / cell, fy = y / cell;
    const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
    float tx = fx - static_cast<float>(ix), ty = fy - static_cast<float>(iy);
    tx = tx * tx * (3.0F - 2.0F * tx);
    ty = ty * ty * (3.0F - 2.0F * ty);
    const float a = lattice(ix, iy, seed), b = lattice(ix + 1, iy, seed);
    const float c = lattice(ix, iy + 1, seed), d = lattice(ix + 1, iy + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

float bgTex(float x, float y, int ch) {
    return 0.15F + 0.4F * valueNoise(x, y, 23.0F, 10 + ch) + 0.3F * valueNoise(x, y, 9.0F, 20 + ch);
}

float sqTex(float x, float y, int ch) {
    return 0.1F + 0.5F * valueNoise(x, y, 13.0F, 30 + ch) + 0.35F * valueNoise(x, y, 5.0F, 40 + ch);
}

std::vector<uint8_t> render(const Scene& s, float time) {
    std::vector<uint8_t> img(W * H * 4);
    const float bx = s.bgVx * time, by = s.bgVy * time;
    const float sx = s.sqX0 + s.sqVx * time, sy = s.sqY0 + s.sqVy * time;
    for (uint32_t y = 0; y < H; y++) {
        for (uint32_t x = 0; x < W; x++) {
            const float fx = static_cast<float>(x) + 0.5F, fy = static_cast<float>(y) + 0.5F;
            const bool inSq = fx >= sx && fx < sx + s.sqSize && fy >= sy && fy < sy + s.sqSize;
            for (int c = 0; c < 3; c++) {
                const float v = inSq ? sqTex(fx - sx, fy - sy, c) : bgTex(fx - bx, fy - by, c);
                img[(y * W + x) * 4 + c] = static_cast<uint8_t>(std::lround(std::clamp(v, 0.0F, 1.0F) * 255.0F));
            }
            img[(y * W + x) * 4 + 3] = 255;
        }
    }
    return img;
}

double psnr(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t border) {
    double se = 0;
    size_t n = 0;
    for (uint32_t y = border; y < H - border; y++)
        for (uint32_t x = border; x < W - border; x++)
            for (int c = 0; c < 3; c++) {
                const double d = double(a[(y * W + x) * 4 + c]) - double(b[(y * W + x) * 4 + c]);
                se += d * d;
                n++;
            }
    const double mse = se / double(n);
    return 10.0 * std::log10(255.0 * 255.0 / std::max(mse, 1e-9));
}

float halfToFloat(uint16_t h) {
    const uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
    float v;
    if (e == 0) v = std::ldexp(float(m), -24);
    else if (e == 31) v = m ? NAN : INFINITY;
    else v = std::ldexp(float(m | 1024), int(e) - 25);
    return s ? -v : v;
}

struct Host {
    VkCtx ctx;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    void* mapped = nullptr;
    size_t stagingSize = 0;

    bool init(std::string& err) {
        ctx.wantLowPriority = std::getenv("FG_LOW_PRIORITY") != nullptr;
    if (!ctx.init(true, err)) return false;
        const VkCommandPoolCreateInfo pci{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                          .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                          .queueFamilyIndex = ctx.family};
        vkCreateCommandPool(ctx.device, &pci, nullptr, &pool);
        stagingSize = W * H * 8;
        const VkBufferCreateInfo bci{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                     .size = stagingSize,
                                     .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        vkCreateBuffer(ctx.device, &bci, nullptr, &staging);
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(ctx.device, staging, &req);
        const int32_t t = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        const VkMemoryAllocateInfo mai{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                       .allocationSize = req.size,
                                       .memoryTypeIndex = static_cast<uint32_t>(t)};
        vkAllocateMemory(ctx.device, &mai, nullptr, &stagingMem);
        vkBindBufferMemory(ctx.device, staging, stagingMem, 0);
        vkMapMemory(ctx.device, stagingMem, 0, stagingSize, 0, &mapped);
        return true;
    }

    void submit(const std::function<void(VkCommandBuffer)>& rec) {
        VkCommandBuffer cmd;
        const VkCommandBufferAllocateInfo ai{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                             .commandPool = pool,
                                             .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                             .commandBufferCount = 1};
        vkAllocateCommandBuffers(ctx.device, &ai, &cmd);
        const VkCommandBufferBeginInfo bi{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        vkBeginCommandBuffer(cmd, &bi);
        rec(cmd);
        vkEndCommandBuffer(cmd);
        const VkSubmitInfo si{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
        vkQueueSubmit(ctx.queue, 1, &si, VK_NULL_HANDLE);
        vkQueueWaitIdle(ctx.queue);
        vkFreeCommandBuffers(ctx.device, pool, 1, &cmd);
    }

    void upload(const std::vector<uint8_t>& px, VkImage image) {
        std::memcpy(mapped, px.data(), px.size());
        submit([&](VkCommandBuffer cmd) {
            memoryBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                      .imageExtent = {W, H, 1}};
            vkCmdCopyBufferToImage(cmd, staging, image, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
            memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_SHADER_READ_BIT);
        });
    }
};

} // namespace

int main() {
    std::string err;
    Host host;
    if (!host.init(err)) {
        std::fprintf(stderr, "init failed: %s\n", err.c_str());
        return 1;
    }
    VkCtx& ctx = host.ctx;

    FlowInterp interp;
    const float flowScale = 0.25F;
    if (!interp.init(ctx, VK_NULL_HANDLE, W, H, flowScale, err)) {
        std::fprintf(stderr, "interp init failed: %s\n", err.c_str());
        return 1;
    }
    host.submit([&](VkCommandBuffer cmd) { interp.recordInit(cmd); });

    bool ok = true;
    Scene scenes[2];
    scenes[1].sqVx = 36.0F; scenes[1].sqVy = -10.0F; scenes[1].bgVx = -3.0F; scenes[1].bgVy = 2.0F;
    scenes[1].sqY0 = 180.0F;
    VkRenderPass rp = makeColorRenderPass(ctx.device, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_GENERAL);
    GfxPipelines gfx;
    if (!rp || !gfx.init(ctx.device, VK_NULL_HANDLE, rp, err)) {
        std::fprintf(stderr, "gfx init failed: %s\n", err.c_str());
        return 1;
    }
    for (int si = 0; si < 2; si++) {
    const Scene& scene = scenes[si];
    std::printf("--- scenario %d: square v=(%.0f,%.0f) background v=(%.0f,%.0f)\n", si,
                scene.sqVx, scene.sqVy, scene.bgVx, scene.bgVy);
    const auto f0 = render(scene, 0.0F);
    const auto f1 = render(scene, 1.0F);
    const auto f2 = render(scene, 2.0F);
    const auto gt = render(scene, 1.5F);

    auto analyze = [&](const std::vector<uint8_t>& px, int cur, bool hasPrev) {
        host.upload(px, interp.history(cur).image);
        host.submit([&](VkCommandBuffer cmd) { interp.recordAnalysis(cmd, cur, hasPrev); });
    };
    analyze(f0, 0, false);
    analyze(f1, 1, true);
    analyze(f2, 0, true); // pair (f1 -> f2), temporal candidate from (f0 -> f1)

    // Read back the flow at the square centre (time 1.5).
    const VkExtent2D fe = interp.flowExtent();
    host.submit([&](VkCommandBuffer cmd) {
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                  .imageExtent = {fe.width, fe.height, 1}};
        vkCmdCopyImageToBuffer(cmd, interp.finalFlow(0).image, VK_IMAGE_LAYOUT_GENERAL, host.staging, 1, &r);
    });
    auto flowAt = [&](float px, float py) {
        const uint32_t fx = static_cast<uint32_t>(px * fe.width / W);
        const uint32_t fy = static_cast<uint32_t>(py * fe.height / H);
        const auto* h = static_cast<const uint16_t*>(host.mapped) + (fy * fe.width + fx) * 4;
        return std::pair<float, float>{halfToFloat(h[0]) * W / fe.width, halfToFloat(h[1]) * H / fe.height};
    };
    const float cx = scene.sqX0 + scene.sqVx * 1.5F + scene.sqSize / 2;
    const float cy = scene.sqY0 + scene.sqVy * 1.5F + scene.sqSize / 2;
    const auto sqFlow = flowAt(cx, cy);
    const auto bgFlow = flowAt(500.0F, 300.0F);
    std::printf("flow square  = (%.2f, %.2f) px, expected (%.1f, %.1f)\n", sqFlow.first, sqFlow.second,
                scene.sqVx, scene.sqVy);
    std::printf("flow backgr. = (%.2f, %.2f) px, expected (%.1f, %.1f)\n", bgFlow.first, bgFlow.second,
                scene.bgVx, scene.bgVy);

    // Render the warp at t = 0.5 (and a rotated variant) offscreen.
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
    const VkDescriptorPoolCreateInfo dpci{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                          .maxSets = 8, .poolSizeCount = 1, .pPoolSizes = &ps};
    VkDescriptorPool dpool;
    vkCreateDescriptorPool(ctx.device, &dpci, nullptr, &dpool);
    VkDescriptorSet warpSet = gfx.makeWarpSet(dpool, interp.history(1).view, interp.history(0).view,
                                              interp.finalFlow(0).view);
    VkDescriptorSet blitSet = gfx.makeBlitSet(dpool, interp.history(0).view, VK_IMAGE_LAYOUT_GENERAL);

    auto draw = [&](bool warp, float t, int transform, uint32_t tw, uint32_t th) {
        GpuImage target;
        if (!target.create(ctx, tw, th, VK_FORMAT_R8G8B8A8_UNORM,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, err))
            std::abort();
        VkFramebuffer fb;
        const VkFramebufferCreateInfo fci{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                          .renderPass = rp, .attachmentCount = 1, .pAttachments = &target.view,
                                          .width = tw, .height = th, .layers = 1};
        vkCreateFramebuffer(ctx.device, &fci, nullptr, &fb);
        host.submit([&](VkCommandBuffer cmd) {
            const VkClearValue clear{};
            const VkRenderPassBeginInfo rbi{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                            .renderPass = rp, .framebuffer = fb,
                                            .renderArea = {{0, 0}, {tw, th}},
                                            .clearValueCount = 1, .pClearValues = &clear};
            vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
            const VkViewport vp{0, 0, float(tw), float(th), 0, 1};
            const VkRect2D sc{{0, 0}, {tw, th}};
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);
            PresentPush pc{};
            pc.rect[0] = 0; pc.rect[1] = 0; pc.rect[2] = 1; pc.rect[3] = 1;
            pc.transform = transform;
            pc.t = t;
            pc.flowSize[0] = float(fe.width);
            pc.flowSize[1] = float(fe.height);
            defaultWarpParams(pc.params);
            for (int k = 0; k < 4; k++) {
                const char* e = std::getenv(("FG_P" + std::to_string(k)).c_str());
                if (e) pc.params[k] = std::strtof(e, nullptr);
            }
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, warp ? gfx.warp : gfx.blit);
            VkPipelineLayout layout = warp ? gfx.warpLayout : gfx.blitLayout;
            VkDescriptorSet set = warp ? warpSet : blitSet;
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
            vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdEndRenderPass(cmd);
            memoryBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                      .imageExtent = {tw, th, 1}};
            vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_GENERAL, host.staging, 1, &r);
        });
        std::vector<uint8_t> out(tw * th * 4);
        std::memcpy(out.data(), host.mapped, out.size());
        vkDestroyFramebuffer(ctx.device, fb, nullptr);
        target.destroy(ctx.device);
        return out;
    };

    const auto mid = draw(true, 0.5F, 0, W, H);
    std::vector<uint8_t> blend(W * H * 4);
    for (size_t i = 0; i < blend.size(); i++)
        blend[i] = static_cast<uint8_t>((int(f1[i]) + int(f2[i]) + 1) / 2);

    const double pInterp = psnr(mid, gt, 8);
    const double pBlend = psnr(blend, gt, 8);
    const double pRepeat = psnr(f1, gt, 8);
    std::printf("PSNR vs ground truth: interpolated %.2f dB | 50%% blend %.2f dB | repeat frame %.2f dB\n",
                pInterp, pBlend, pRepeat);

    // Real frame blit must be exact; rotated blit must be the rotated image.
    const auto real = draw(false, 0.0F, 0, W, H);
    const double pReal = psnr(real, f2, 0);
    const auto rot = draw(false, 0.0F, 1, H, W); // native image is the logical one rotated 90 deg clockwise
    size_t rotBad = 0;
    for (uint32_t y = 0; y < W; y++)       // native height = W
        for (uint32_t x = 0; x < H; x++) { // native width = H
            // clockwise: logical (lx, ly) -> native (H-1-ly, lx)  => lx = y, ly = H-1-x
            const uint32_t lx = y, ly = H - 1 - x;
            for (int c = 0; c < 3; c++)
                if (std::abs(int(rot[(y * H + x) * 4 + c]) - int(f2[(ly * W + lx) * 4 + c])) > 2) rotBad++;
        }
    std::printf("blit exactness PSNR %.2f dB, rotated-blit mismatches: %zu\n", pReal, rotBad);

    for (float tq : {0.25F, 0.75F}) {
        const auto q = draw(true, tq, 0, W, H);
        const auto gq = render(scene, 1.0F + tq);
        std::vector<uint8_t> bq(W * H * 4);
        for (size_t i = 0; i < bq.size(); i++)
            bq[i] = static_cast<uint8_t>(std::lround(f1[i] * (1.0F - tq) + f2[i] * tq));
        const double pi = psnr(q, gq, 8), pb = psnr(bq, gq, 8);
        std::printf("t=%.2f: interpolated %.2f dB | linear blend %.2f dB\n", tq, pi, pb);
        ok &= pi > pb + 2.0;
    }

    ok &= std::fabs(sqFlow.first - scene.sqVx) < 2.0F && std::fabs(sqFlow.second - scene.sqVy) < 2.0F;
    ok &= std::fabs(bgFlow.first - scene.bgVx) < 1.0F && std::fabs(bgFlow.second - scene.bgVy) < 1.0F;
    ok &= pInterp > pBlend + 2.5 && pInterp > pRepeat + 4.0;
    ok &= pReal > 40.0 && rotBad == 0;

    vkDestroyDescriptorPool(ctx.device, dpool, nullptr);
    }
    gfx.destroy();
    vkDestroyRenderPass(ctx.device, rp, nullptr);
    interp.destroy();
    std::printf("%s\n", ok ? "HOST TEST PASSED" : "HOST TEST FAILED");
    return ok ? 0 : 2;
}
