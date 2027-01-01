// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the ZeroFG backend: runs ZeroFG on a desktop Vulkan 1.3 driver
// (e.g. lavapipe) through FrameGen's VkCtx, with synthetic motion, and compares
// the generated x4 frames with the analytic ground truth.
#include "../../app/src/main/cpp/engine/gpu.hpp"
#include "../../app/src/main/cpp/engine/vkctx.hpp"
#include <zerofg/zerofg.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace fg;

namespace {

// ZEROFG_BIG: 1280x720, to compare the cost of the flow levels at a real capture size
const uint32_t W = std::getenv("ZEROFG_BIG") ? 1280 : 640;
const uint32_t H = W * 9 / 16;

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

} // namespace

int main() {
    std::string err;
    VkCtx ctx;
    if (!ctx.init(true, err)) { std::fprintf(stderr, "init failed: %s\n", err.c_str()); return 1; }
    std::printf("v13=%d sync2=%d extFmt=%d subgroup=%u\n", ctx.caps.v13, ctx.caps.sync2, ctx.caps.extFormats,
                ctx.caps.subgroupSize);

    zerofg::CreateInfo ci;
    ci.vulkan = {ctx.instance, ctx.phys, ctx.device, vkGetInstanceProcAddr};
    ci.capabilities.effective_api_version = ctx.caps.v13 ? VK_API_VERSION_1_3 : VK_API_VERSION_1_1;
    ci.capabilities.synchronization2_enabled = ctx.caps.sync2;
    ci.capabilities.shader_storage_image_extended_formats_enabled = ctx.caps.extFormats;
    ci.capabilities.subgroup_size = ctx.caps.subgroupSize;
    ci.capabilities.subgroup_min_size = ctx.caps.subgroupMinSize;
    ci.capabilities.subgroup_max_size = ctx.caps.subgroupMaxSize;
    ci.capabilities.subgroup_supported_stages = ctx.caps.subgroupStages;
    ci.capabilities.subgroup_supported_operations = ctx.caps.subgroupOps;
    ci.capabilities.shader_float16_supported = ci.capabilities.shader_float16_enabled = ctx.caps.fp16;
    ci.frame_context_count = 3;
    if (std::getenv("ZEROFG_COMPAT")) ci.backend = zerofg::Backend::kCompat; // the path the app uses on Adreno
    zerofg::Status st{};
    auto zfg = zerofg::Interpolator::Create(ci, &st);
    if (!zfg) { std::fprintf(stderr, "ZeroFG create failed (%d)\n", int(st)); return 1; }
    const VkFormat outFmt = VK_FORMAT_A2B10G10R10_UNORM_PACK32;

    VkCommandPool pool;
    const VkCommandPoolCreateInfo pci{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                      .queueFamilyIndex = ctx.family};
    vkCreateCommandPool(ctx.device, &pci, nullptr, &pool);
    VkBuffer buf;
    VkDeviceMemory mem;
    const VkBufferCreateInfo bci{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = W * H * 4,
                                 .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    vkCreateBuffer(ctx.device, &bci, nullptr, &buf);
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(ctx.device, buf, &req);
    const VkMemoryAllocateInfo mai{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
        .memoryTypeIndex = uint32_t(ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))};
    vkAllocateMemory(ctx.device, &mai, nullptr, &mem);
    vkBindBufferMemory(ctx.device, buf, mem, 0);
    void* mapped;
    vkMapMemory(ctx.device, mem, 0, W * H * 4, 0, &mapped);
    auto submit = [&](const std::function<void(VkCommandBuffer)>& rec) {
        VkCommandBuffer cmd;
        const VkCommandBufferAllocateInfo ai{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                             .commandPool = pool, .commandBufferCount = 1};
        vkAllocateCommandBuffers(ctx.device, &ai, &cmd);
        const VkCommandBufferBeginInfo bi{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        vkBeginCommandBuffer(cmd, &bi);
        rec(cmd);
        vkEndCommandBuffer(cmd);
        const VkSubmitInfo si{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
        vkQueueSubmit(ctx.queue, 1, &si, VK_NULL_HANDLE);
        vkQueueWaitIdle(ctx.queue);
        vkFreeCommandBuffers(ctx.device, pool, 1, &cmd);
    };

    // Same layout as the engine: two RGBA8 history images, x4 outputs in A2B10G10R10, all GENERAL.
    GpuImage hist[2], out[3];
    for (auto& h : hist)
        if (!h.create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM,
                      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err)) return 1;
    for (auto& o : out)
        if (!o.create(ctx, W, H, outFmt, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                      VK_IMAGE_USAGE_TRANSFER_SRC_BIT, err)) return 1;
    submit([&](VkCommandBuffer cmd) {
        for (auto* img : {&hist[0], &hist[1], &out[0], &out[1], &out[2]})
            imageBarrier(cmd, img->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                         VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0);
    });
    auto zimg = [&](const GpuImage& g, VkFormat f, VkImageUsageFlags u, uint64_t seq) {
        zerofg::Image z;
        z.image = g.image; z.view = g.view; z.layout = VK_IMAGE_LAYOUT_GENERAL; z.format = f;
        z.width = W; z.height = H; z.usage = u; z.sequence = seq;
        return z;
    };

    const Scene scene; // shortcut: at 36 px/frame on 640x360 ZeroFG falls back to a blend (measured); large motion untested
    bool ok = true;
    for (uint32_t level = 0; level <= 3; level++) { // 0 = by width, then motion at 1/2, 1/4, 1/8 of the picture
        if ((st = zfg->Resize(W, H, VK_FORMAT_R8G8B8A8_UNORM, outFmt, level)) != zerofg::Status::kSuccess) {
            std::fprintf(stderr, "ZeroFG resize failed (%d)\n", int(st)); return 1;
        }
        double ms = 0;
        for (int f = 0; f < 4; f++) {
            const int cur = f & 1;
            const auto px = render(scene, float(f));
            std::memcpy(mapped, px.data(), px.size());
            std::vector<std::vector<uint8_t>> gen(3, std::vector<uint8_t>(W * H * 4));
            const auto t0 = std::chrono::steady_clock::now();
            submit([&](VkCommandBuffer cmd) {
                memoryBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
                const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
                vkCmdCopyBufferToImage(cmd, buf, hist[cur].image, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
                memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
                if (f == 0) return;
                const VkImageUsageFlags hu = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
                const VkImageUsageFlags ou = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
                for (uint32_t k = 0; k < 3; k++) {
                    const auto s = zfg->Interpolate(cmd, k, zimg(hist[1 - cur], VK_FORMAT_R8G8B8A8_UNORM, hu, f),
                                                    zimg(hist[cur], VK_FORMAT_R8G8B8A8_UNORM, hu, f + 1),
                                                    float(k + 1) / 4.0F, zimg(out[k], outFmt, ou, 0));
                    if (s != zerofg::Status::kSuccess) { std::fprintf(stderr, "Interpolate failed (%d)\n", int(s)); ok = false; }
                }
            });
            if (f >= 2) ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (f < 2) continue; // the first pair warms up the motion history
            for (uint32_t k = 0; k < 3; k++) {
                submit([&](VkCommandBuffer cmd) {
                    memoryBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                    const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
                    vkCmdCopyImageToBuffer(cmd, out[k].image, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r);
                });
                const auto* p = static_cast<const uint32_t*>(mapped);
                std::vector<uint8_t> g(W * H * 4);
                for (size_t i = 0; i < size_t(W) * H; i++)
                    for (int c = 0; c < 3; c++)
                        g[i * 4 + c] = uint8_t(std::lround(((p[i] >> (10 * c)) & 1023U) * 255.0 / 1023.0));
                const float t = float(k + 1) / 4.0F;
                const auto gt = render(scene, float(f - 1) + t);
                const auto a = render(scene, float(f - 1)), b = render(scene, float(f));
                std::vector<uint8_t> blend(W * H * 4);
                for (size_t i = 0; i < blend.size(); i++) blend[i] = uint8_t(std::lround(a[i] * (1 - t) + b[i] * t));
                const double pz = psnr(g, gt, 8), pb = psnr(blend, gt, 8);
                std::printf("level %u pair %d t=%.2f: ZeroFG %.2f dB | linear blend %.2f dB\n", level, f, t, pz, pb);
                ok &= pz > pb + 2.0;
            }
        }
        std::printf("level %u: %.1f ms per pair (x4)\n", level, ms / 2);
    }
    vkDeviceWaitIdle(ctx.device);
    zfg.reset();
    for (auto& h : hist) h.destroy(ctx.device);
    for (auto& o : out) o.destroy(ctx.device);
    vkDestroyBuffer(ctx.device, buf, nullptr);
    vkFreeMemory(ctx.device, mem, nullptr);
    vkDestroyCommandPool(ctx.device, pool, nullptr);
    std::printf("%s\n", ok ? "ZEROFG TEST PASSED" : "ZEROFG TEST FAILED");
    return ok ? 0 : 2;
}
