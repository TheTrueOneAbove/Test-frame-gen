// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for FSR 1 (EASU + RCAS) as used by the presenter: renders an
// analytic scene (sharp shapes, thin lines, texture) at a low and at the
// target resolution with supersampling, then compares FSR and bilinear
// upscales of the low resolution render against the real high resolution one.
// Also checks the generated-frame path (warp at source resolution first), the
// pre-rotated output and the letterbox.
#include "../../app/src/main/cpp/engine/gfx.hpp"
#include "../../app/src/main/cpp/engine/gpu.hpp"
#include "../../app/src/main/cpp/engine/upscaler.hpp"
#include "../../app/src/main/cpp/engine/vkctx.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace fg;

namespace {

constexpr uint32_t OW = 1440, OH = 810; // output (screen content) size

float lattice(int x, int y, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393U + static_cast<uint32_t>(y) * 668265263U +
                 static_cast<uint32_t>(seed) * 2246822519U;
    h = (h ^ (h >> 13)) * 1274126177U;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0F;
}

float noise(float x, float y, float cell, int seed) {
    const float fx = x / cell, fy = y / cell;
    const int ix = static_cast<int>(std::floor(fx)), iy = static_cast<int>(std::floor(fy));
    float tx = fx - float(ix), ty = fy - float(iy);
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    const float a = lattice(ix, iy, seed), b = lattice(ix + 1, iy, seed);
    const float c = lattice(ix, iy + 1, seed), d = lattice(ix + 1, iy + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

// Scene in "design" units (0..1440 x 0..810): game-like content with hard edges.
void scene(float x, float y, float rgb[3]) {
    for (int c = 0; c < 3; c++)
        rgb[c] = 0.25F + 0.25F * noise(x, y, 40.0F, c) + 0.1F * noise(x, y, 9.0F, 10 + c);
    // disks
    const float disks[3][4] = {{300, 260, 120, 0}, {760, 420, 70, 1}, {1150, 230, 160, 2}};
    for (const auto& d : disks) {
        const float dx = x - d[0], dy = y - d[1];
        if (dx * dx + dy * dy < d[2] * d[2]) {
            const int k = int(d[3]);
            rgb[0] = k == 0 ? 0.9F : 0.15F;
            rgb[1] = k == 1 ? 0.85F : 0.2F;
            rgb[2] = k == 2 ? 0.95F : 0.25F;
        }
    }
    // rotated square (30 degrees)
    {
        const float cx = 560, cy = 620, s = 110, a = 0.5235988F;
        const float u = (x - cx) * std::cos(a) + (y - cy) * std::sin(a);
        const float v = -(x - cx) * std::sin(a) + (y - cy) * std::cos(a);
        if (std::fabs(u) < s && std::fabs(v) < s) {
            rgb[0] = 0.95F;
            rgb[1] = 0.9F;
            rgb[2] = 0.2F;
        }
    }
    // thin dark lines at several angles (like wires / UI strokes)
    const float lines[4][3] = {{0.2F, 100, 2.5F}, {-0.6F, 1500, 3.0F}, {1.7F, -900, 2.0F}, {0.05F, 700, 4.0F}};
    for (const auto& l : lines) {
        // y = m x + b  -> distance = |m x - y + b| / sqrt(m^2 + 1)
        const float dist = std::fabs(l[0] * x - y + l[1]) / std::sqrt(l[0] * l[0] + 1);
        if (dist < l[2] * 0.5F) rgb[0] = rgb[1] = rgb[2] = 0.05F;
    }
    // text-like block of bars
    if (x > 900 && x < 1350 && y > 520 && y < 760) {
        const int row = int((y - 520) / 30), col = int((x - 900) / 18);
        const bool ink = std::fmod(y - 520, 30.0F) < 18 && std::fmod(x - 900, 18.0F) < 11 &&
                         lattice(col, row, 99) > 0.3F;
        if (ink) rgb[0] = rgb[1] = rgb[2] = 0.97F;
        else rgb[0] = rgb[1] = rgb[2] = 0.1F;
    }
}

// ox: scene shift in output pixels (a pan)
std::vector<uint8_t> render(uint32_t w, uint32_t h, float ox = 0.0F) {
    constexpr int SS = 4;
    std::vector<uint8_t> img(size_t(w) * h * 4);
    const float sx = float(OW) / float(w), sy = float(OH) / float(h);
    const uint32_t threads = std::max(1U, std::thread::hardware_concurrency());
    const auto rows = [&](uint32_t first) {
      for (uint32_t y = first; y < h; y += threads)
        for (uint32_t x = 0; x < w; x++) {
            float acc[3] = {0, 0, 0};
            for (int j = 0; j < SS; j++)
                for (int i = 0; i < SS; i++) {
                    float c[3];
                    scene((float(x) + (float(i) + 0.5F) / SS) * sx + ox, (float(y) + (float(j) + 0.5F) / SS) * sy, c);
                    for (int k = 0; k < 3; k++) acc[k] += c[k];
                }
            for (int k = 0; k < 3; k++)
                img[(size_t(y) * w + x) * 4 + k] =
                    uint8_t(std::lround(std::clamp(acc[k] / (SS * SS), 0.0F, 1.0F) * 255.0F));
            img[(size_t(y) * w + x) * 4 + 3] = 255;
        }
    };
    std::vector<std::thread> pool;
    for (uint32_t t = 0; t < threads; t++) pool.emplace_back(rows, t);
    for (auto& t : pool) t.join();
    return img;
}

double psnr(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t w, uint32_t h,
            uint32_t border) {
    double se = 0;
    size_t n = 0;
    for (uint32_t y = border; y < h - border; y++)
        for (uint32_t x = border; x < w - border; x++)
            for (int c = 0; c < 3; c++) {
                const double d = double(a[(size_t(y) * w + x) * 4 + c]) - double(b[(size_t(y) * w + x) * 4 + c]);
                se += d * d;
                n++;
            }
    return 10.0 * std::log10(255.0 * 255.0 / std::max(se / double(n), 1e-9));
}

// mean gradient magnitude: how sharp edges are (ground truth vs upscales)
double sharpness(const std::vector<uint8_t>& a, uint32_t w, uint32_t h) {
    double s = 0;
    for (uint32_t y = 1; y < h - 1; y++)
        for (uint32_t x = 1; x < w - 1; x++) {
            auto L = [&](uint32_t xx, uint32_t yy) {
                const uint8_t* p = &a[(size_t(yy) * w + xx) * 4];
                return 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
            };
            s += std::fabs(L(x + 1, y) - L(x - 1, y)) + std::fabs(L(x, y + 1) - L(x, y - 1));
        }
    return s / double((w - 2) * (h - 2));
}

struct Host {
    VkCtx ctx;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    void* mapped = nullptr;
    const size_t stagingSize = size_t(1600) * 1600 * 4;

    bool init(std::string& err) {
        if (!ctx.init(true, err)) return false;
        const VkCommandPoolCreateInfo pci{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                          .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                          .queueFamilyIndex = ctx.family};
        vkCreateCommandPool(ctx.device, &pci, nullptr, &pool);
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

    void upload(const std::vector<uint8_t>& px, const GpuImage& img) {
        std::memcpy(mapped, px.data(), px.size());
        submit([&](VkCommandBuffer cmd) {
            imageBarrier(cmd, img.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                         VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_ACCESS_TRANSFER_WRITE_BIT);
            const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                      .imageExtent = {img.width, img.height, 1}};
            vkCmdCopyBufferToImage(cmd, staging, img.image, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
            memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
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
    VkRenderPass rp = makeColorRenderPass(ctx.device, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_GENERAL);
    GfxPipelines gfx;
    Upscaler fsr;
    if (!rp || !gfx.init(ctx.device, VK_NULL_HANDLE, rp, err) ||
        !fsr.init(ctx, VK_NULL_HANDLE, gfx, rp, err)) {
        std::fprintf(stderr, "pipeline init failed: %s\n", err.c_str());
        return 1;
    }
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32};
    const VkDescriptorPoolCreateInfo dpci{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                          .maxSets = 16, .poolSizeCount = 1, .pPoolSizes = &ps};
    VkDescriptorPool dpool;
    vkCreateDescriptorPool(ctx.device, &dpci, nullptr, &dpool);

    // zero motion field for the generated-frame path
    GpuImage flow;
    if (!flow.create(ctx, 64, 36, VK_FORMAT_R16G16B16A16_SFLOAT,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err)) {
        std::fprintf(stderr, "flow image: %s\n", err.c_str());
        return 1;
    }
    host.submit([&](VkCommandBuffer cmd) {
        imageBarrier(cmd, flow.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                     VK_ACCESS_TRANSFER_WRITE_BIT);
        const VkClearColorValue zero{};
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, flow.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
        memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    });

    const auto gt = render(OW, OH);
    const double gtSharp = sharpness(gt, OW, OH);
    bool ok = true;

    struct Case { uint32_t w, h; const char* name; };
    for (const Case cs : {Case{960, 540, "67% (S25 DeX preset)"}, Case{720, 405, "50%"}}) {
        std::printf("--- %ux%u -> %ux%u, %s\n", cs.w, cs.h, OW, OH, cs.name);
        const auto low = render(cs.w, cs.h);
        GpuImage src;
        if (!src.create(ctx, cs.w, cs.h, VK_FORMAT_R8G8B8A8_UNORM,
                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err)) {
            std::fprintf(stderr, "src image: %s\n", err.c_str());
            return 1;
        }
        host.upload(low, src);
        VkDescriptorSet blitSet = gfx.makeBlitSet(dpool, src.view, VK_IMAGE_LAYOUT_GENERAL);
        VkDescriptorSet warpSet = gfx.makeWarpSet(dpool, src.view, src.view, flow.view);

        float vibrance = 0.0F;
        // Draws like Presenter::present into a tw x th "swapchain" image.
        // mode 0: bilinear blit, 1: FSR, 2: FSR on a generated (warped) frame
        auto draw = [&](int up, float sharp, int transform, uint32_t tw, uint32_t th, bool warp = false,
                        int aa = 0, int flowIdx = -1, float step = 0.0F) {
            GpuImage target;
            if (!target.create(ctx, tw, th, VK_FORMAT_R8G8B8A8_UNORM,
                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, err))
                std::abort();
            VkFramebuffer fb;
            const VkFramebufferCreateInfo fci{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                              .renderPass = rp, .attachmentCount = 1, .pAttachments = &target.view,
                                              .width = tw, .height = th, .layers = 1};
            vkCreateFramebuffer(ctx.device, &fci, nullptr, &fb);

            // content rect in logical uv (letterbox), as Presenter::computeRect
            float lw = float(tw), lh = float(th);
            if (transform == 1 || transform == 3) std::swap(lw, lh);
            PresentPush pc{};
            pc.rect[2] = pc.rect[3] = 1.0F;
            const float la = lw / lh, ca = float(cs.w) / float(cs.h);
            if (std::fabs(la / ca - 1.0F) >= 0.01F) {
                if (la > ca) { pc.rect[2] = ca / la; pc.rect[0] = (1 - pc.rect[2]) / 2; }
                else { pc.rect[3] = la / ca; pc.rect[1] = (1 - pc.rect[3]) / 2; }
            }
            pc.transform = transform;
            pc.t = 0.5F;
            pc.flowSize[0] = float(flow.width);
            pc.flowSize[1] = float(flow.height);
            defaultWarpParams(pc.params);
            const uint32_t outW = uint32_t(std::lround(pc.rect[2] * lw));
            const uint32_t outH = uint32_t(std::lround(pc.rect[3] * lh));
            const bool pre = up != 0 || aa != 0 || warp;
            if (pre && !fsr.prepare(cs.w, cs.h, up ? outW : 0, up ? outH : 0, warp, aa, up, err)) {
                std::fprintf(stderr, "fsr prepare: %s\n", err.c_str());
                std::abort();
            }
            host.submit([&](VkCommandBuffer cmd) {
                VkDescriptorSet shown = blitSet;
                if (pre) shown = fsr.recordPre(cmd, warp ? warpSet : blitSet, warp, pc, up, aa, flowIdx, step);
                pc.vibrance = vibrance;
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
                if (up != 0) {
                    PresentPush rpc = pc;
                    rpc.params[0] = sharp;
                    fsr.recordFinal(cmd, rpc);
                } else {
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfx.blit);
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfx.blitLayout, 0, 1,
                                            &shown, 0, nullptr);
                    vkCmdPushConstants(cmd, gfx.blitLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
                    vkCmdDraw(cmd, 3, 1, 0, 0);
                }
                vkCmdEndRenderPass(cmd);
                memoryBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                          .imageExtent = {tw, th, 1}};
                vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_GENERAL, host.staging, 1, &r);
            });
            std::vector<uint8_t> out(size_t(tw) * th * 4);
            std::memcpy(out.data(), host.mapped, out.size());
            vkDestroyFramebuffer(ctx.device, fb, nullptr);
            target.destroy(ctx.device);
            return out;
        };

        const auto bil = draw(0, 0, 0, OW, OH);
        const auto easu = draw(1, 0.0F, 0, OW, OH);
        const auto full = draw(1, 0.8F, 0, OW, OH);
        {
            auto colour = [](const std::vector<uint8_t>& p) { // mean max - min of a pixel
                double sum = 0;
                for (size_t i = 0; i < p.size(); i += 4)
                    sum += std::max({p[i], p[i + 1], p[i + 2]}) - std::min({p[i], p[i + 1], p[i + 2]});
                return sum / (double(p.size()) / 4);
            };
            vibrance = 0.5F;
            const double vb = colour(draw(0, 0, 0, OW, OH)), vf = colour(draw(1, 0.8F, 0, OW, OH));
            vibrance = 0.0F;
            std::printf("vivid colours 50%%: blit %.1f -> %.1f, FSR %.1f -> %.1f\n", colour(bil), vb, colour(full), vf);
            if (vb < colour(bil) * 1.05 || vf < colour(full) * 1.05 || draw(0, 0, 0, OW, OH) != bil) {
                std::printf("FAIL: vivid colours\n");
                ok = false;
            }
        }
        const double pB = psnr(bil, gt, OW, OH, 4), pE = psnr(easu, gt, OW, OH, 4), pF = psnr(full, gt, OW, OH, 4);
        const double sB = sharpness(bil, OW, OH), sE = sharpness(easu, OW, OH), sF = sharpness(full, OW, OH);
        std::printf("PSNR vs native render: bilinear %.2f dB | FSR EASU %.2f dB | FSR EASU+RCAS(0.8) %.2f dB\n",
                    pB, pE, pF);
        std::printf("edge sharpness (native %.2f): bilinear %.2f | EASU %.2f | EASU+RCAS %.2f\n",
                    gtSharp, sB, sE, sF);
        if (!(pE > pB + 0.2)) { std::printf("FAIL: EASU not better than bilinear\n"); ok = false; }
        if (!(pF > pB)) { std::printf("FAIL: FSR not better than bilinear\n"); ok = false; }
        if (!(sF > sE && sE > sB)) { std::printf("FAIL: sharpness order\n"); ok = false; }

        // other spatial upscalers, each with RCAS 0.8 like the app
        const char* upNames[] = {"", "FSR 1", "SGSR", "Lanczos", "GSR 2"};
        for (int m = 2; m <= 3; m++) {
            const auto o = draw(m, 0.8F, 0, OW, OH);
            const double p = psnr(o, gt, OW, OH, 4), sh = sharpness(o, OW, OH);
            std::printf("%s+RCAS: PSNR %.2f dB, sharpness %.2f\n", upNames[m], p, sh);
            if (!(p > pB)) { std::printf("FAIL: %s not better than bilinear\n", upNames[m]); ok = false; }
            if (!(sh > sB)) { std::printf("FAIL: %s not sharper than bilinear\n", upNames[m]); ok = false; }
        }

        // GSR 2: a 12-frame sub-pixel pan with its exact motion; the history gathers the
        // sub-pixel detail a single low-res frame lacks
        {
            const float dx = 0.37F * float(OW) / float(cs.w); // output pixels per frame
            GpuImage pan;
            if (!pan.create(ctx, 64, 36, VK_FORMAT_R16G16B16A16_SFLOAT,
                            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err))
                std::abort();
            host.submit([&](VkCommandBuffer cmd) {
                imageBarrier(cmd, pan.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_ACCESS_TRANSFER_WRITE_BIT);
                // content moves left by dx: previous -> current displacement -dx, in flow texels
                VkClearColorValue mv{};
                mv.float32[0] = -dx * 64.0F / float(OW);
                const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                vkCmdClearColorImage(cmd, pan.image, VK_IMAGE_LAYOUT_GENERAL, &mv, 1, &range);
                memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                              VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            });
            fsr.setMotion(pan.view, pan.view, 64, 36);
            // one mode per sequence: the presenter never mixes modes, and a non-GSR draw resets its history
            auto run = [&](int mode, double& p0, double& pLast, double& flick) {
                fsr.resetHistory();
                std::vector<uint8_t> prev, prevT;
                for (int k = 0; k < 12; k++) {
                    host.upload(render(cs.w, cs.h, float(k) * dx), src);
                    const auto g = mode == 4 ? draw(4, 0.8F, 0, OW, OH, false, 0, 0, 1.0F)
                                             : draw(mode, 0.8F, 0, OW, OH);
                    const auto t = render(OW, OH, float(k) * dx);
                    if (k == 0) p0 = psnr(g, t, OW, OH, 4);
                    if (k == 11) pLast = psnr(g, t, OW, OH, 4);
                    if (k >= 6) {
                        // flicker: frame-to-frame change beyond what the true image did (mean abs, 0..255)
                        double e = 0;
                        for (size_t i = 0; i < g.size(); i++)
                            if (i % 4 != 3)
                                e += std::abs(std::abs(int(g[i]) - int(prev[i])) - std::abs(int(t[i]) - int(prevT[i])));
                        flick += e / double(g.size() / 4 * 3) / 6.0;
                    }
                    prev = g; prevT = t;
                }
            };
            double pG0 = 0, pG = 0, pS0 = 0, pS = 0, flG = 0, flS = 0;
            run(4, pG0, pG, flG);
            run(2, pS0, pS, flS);
            std::printf("GSR 2 pan: PSNR reset frame %.2f dB, frame 12 %.2f dB (SGSR %.2f dB); "
                        "flicker %.3f (SGSR %.3f)\n", pG0, pG, pS, flG, flS);
            if (!(pG0 > pB - 1.0)) { std::printf("FAIL: GSR 2 reset frame\n"); ok = false; }
            // no jitter in captured frames: GSR 2 gains on 2x pans and must not fall far behind SGSR elsewhere
            if (!(pG > pS - 1.0)) { std::printf("FAIL: GSR 2 well below SGSR on the pan\n"); ok = false; }
            if (!(flG < flS * 1.05)) { std::printf("FAIL: GSR 2 flickers more than SGSR\n"); ok = false; }
            fsr.setMotion(VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 0);
            pan.destroy(ctx.device);
            host.upload(low, src);
        }

        // AA without upscaling (1:1 output) and before FSR
        for (int aa = 1; aa <= 2; aa++) {
            const char* an = aa == 1 ? "FXAA" : "TAA";
            fsr.resetHistory();
            draw(0, 0, 0, uint32_t(cs.w), uint32_t(cs.h), false, aa); // fills TAA history
            const auto o = draw(0, 0, 0, uint32_t(cs.w), uint32_t(cs.h), false, aa);
            const auto ref = draw(0, 0, 0, uint32_t(cs.w), uint32_t(cs.h));
            double err2 = 0;
            for (size_t i = 0; i < o.size(); i++) if (i % 4 != 3) err2 += std::abs(int(o[i]) - int(ref[i]));
            const double mad = err2 / double(o.size() / 4 * 3);
            const auto u = draw(1, 0.8F, 0, OW, OH, false, aa);
            const double pu = psnr(u, gt, OW, OH, 4);
            std::printf("%s: mean abs diff vs no-AA %.3f, %s+FSR PSNR %.2f dB\n", an, mad, an, pu);
            if (!(mad > 0.0 && mad < 4.0)) { std::printf("FAIL: %s output off\n", an); ok = false; }
            // FXAA blurs the source the scaler then enlarges: expect some loss vs FSR alone, not a collapse
            if (!(pu > pF - 2.5)) { std::printf("FAIL: %s+FSR far below FSR\n", an); ok = false; }
        }

        // generated frame path: zero motion -> identical to the real frame path
        const auto gen = draw(1, 0.8F, 0, OW, OH, true);
        int genDiff = 0;
        for (size_t i = 0; i < gen.size(); i++) genDiff = std::max(genDiff, std::abs(int(gen[i]) - int(full[i])));
        std::printf("generated-frame FSR path max diff vs real-frame path: %d\n", genDiff);
        if (genDiff > 1) { std::printf("FAIL: warp + FSR path\n"); ok = false; }

        // pre-rotation: native image = logical image rotated 90 degrees clockwise
        const auto rot = draw(1, 0.8F, 1, OH, OW);
        size_t rotBad = 0;
        for (uint32_t y = 0; y < OW; y++)
            for (uint32_t x = 0; x < OH; x++) {
                const uint32_t lx = y, ly = OH - 1 - x;
                for (int c = 0; c < 3; c++)
                    if (std::abs(int(rot[(size_t(y) * OH + x) * 4 + c]) - int(full[(size_t(ly) * OW + lx) * 4 + c])) > 1)
                        rotBad++;
            }
        std::printf("pre-rotated FSR mismatches: %zu\n", rotBad);
        if (rotBad != 0) { std::printf("FAIL: rotation\n"); ok = false; }

        // letterbox on a wider screen (e.g. 21:9 DeX monitor): black bars, FSR in the middle
        const uint32_t LW = 1890; // content 1440 wide, centred
        const auto lb = draw(1, 0.8F, 0, LW, OH);
        size_t barBad = 0, midBad = 0;
        const uint32_t x0 = (LW - OW) / 2;
        for (uint32_t y = 0; y < OH; y++)
            for (uint32_t x = 0; x < LW; x++) {
                const uint8_t* p = &lb[(size_t(y) * LW + x) * 4];
                if (x < x0 - 1 || x > x0 + OW) {
                    if (p[0] || p[1] || p[2]) barBad++;
                } else if (x >= x0 + 2 && x < x0 + OW - 2) {
                    const uint8_t* q = &full[(size_t(y) * OW + (x - x0)) * 4];
                    for (int c = 0; c < 3; c++)
                        if (std::abs(int(p[c]) - int(q[c])) > 1) midBad++;
                }
            }
        std::printf("letterbox: non-black bar pixels %zu, content mismatches %zu\n", barBad, midBad);
        if (barBad || midBad) { std::printf("FAIL: letterbox\n"); ok = false; }
        src.destroy(ctx.device);
    }

    flow.destroy(ctx.device);
    vkDestroyDescriptorPool(ctx.device, dpool, nullptr);
    fsr.destroy();
    gfx.destroy();
    vkDestroyRenderPass(ctx.device, rp, nullptr);
    std::printf(ok ? "FSR TEST PASSED\n" : "FSR TEST FAILED\n");
    return ok ? 0 : 1;
}
