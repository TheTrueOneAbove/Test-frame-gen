// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the Ghost generator (ghostframe port): synthetic motion on
// lavapipe; interpolation must beat a linear blend and extrapolation must beat
// repeating the newest frame, both against the analytic ground truth.
// `ghost_test pan` runs Pan mode on a camera pan (fast background, small object).
#include "../../app/src/main/cpp/engine/ghost.hpp"
#include "../../app/src/main/cpp/engine/gpu.hpp"
#include "../../app/src/main/cpp/engine/vkctx.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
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

} // namespace

int main(int argc, char** argv) {
    const bool pan = argc > 1 && std::strcmp(argv[1], "pan") == 0;
    std::string err;
    VkCtx ctx;
    if (!ctx.init(true, err)) { std::fprintf(stderr, "init failed: %s\n", err.c_str()); return 1; }
    GhostFrame ghost;
    if (!ghost.init(ctx, VK_NULL_HANDLE, W, H, err, pan)) { std::fprintf(stderr, "ghost init: %s\n", err.c_str()); return 1; }
    std::printf("levels=%d search level=%d\n", ghost.levels(), ghost.searchLevel());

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
    auto readback = [&](const GpuImage& img) {
        submit([&](VkCommandBuffer cmd) {
            memoryBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
            vkCmdCopyImageToBuffer(cmd, img.image, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r);
        });
        const auto* p = static_cast<const uint8_t*>(mapped);
        return std::vector<uint8_t>(p, p + W * H * 4);
    };
    submit([&](VkCommandBuffer cmd) { ghost.recordInit(cmd); });

    Scene scene;
    if (pan) scene = Scene{.bgVx = 14.0F, .bgVy = -5.0F, .sqVx = 4.0F, .sqVy = 3.0F, .sqSize = 60.0F};
    bool ok = true;
    for (int f = 0; f < 3; f++) {
        const int cur = f & 1;
        const auto px = render(scene, float(f));
        std::memcpy(mapped, px.data(), px.size());
        const auto t0 = std::chrono::steady_clock::now();
        submit([&](VkCommandBuffer cmd) {
            memoryBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_READ_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
            vkCmdCopyBufferToImage(cmd, buf, ghost.history(cur).image, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
            memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            ghost.recordMotion(cmd, cur, f > 0);
            if (f == 0) return;
            for (int k = 0; k < 3; k++) ghost.recordCompose(cmd, cur, 0, k, float(k + 1) / 4.0F, false);
            for (int k = 0; k < 3; k++) ghost.recordCompose(cmd, cur, 1, k, float(k + 1) / 4.0F, true);
        });
        if (f == 0) continue;
        std::printf("pair %d: %.1f ms on lavapipe (motion + 6 composes)\n", f,
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        const auto a = render(scene, float(f - 1)), b = render(scene, float(f));
        for (int k = 0; k < 3; k++) {
            const float t = float(k + 1) / 4.0F;
            const auto gt = render(scene, float(f - 1) + t);
            std::vector<uint8_t> blend(W * H * 4);
            for (size_t i = 0; i < blend.size(); i++) blend[i] = uint8_t(std::lround(a[i] * (1 - t) + b[i] * t));
            const double pg = psnr(readback(ghost.out(0, k)), gt, 8), pb = psnr(blend, gt, 8);
            const auto gx = render(scene, float(f) + t);
            const double px2 = psnr(readback(ghost.out(1, k)), gx, 8), pr = psnr(b, gx, 8);
            std::printf("  t=%.2f interp %.2f dB (blend %.2f) | extrap %.2f dB (repeat %.2f)\n", t, pg, pb, px2, pr);
            ok &= pg > pb + 2.0 && px2 > pr + 2.0;
        }
    }
    vkDeviceWaitIdle(ctx.device);
    ghost.destroy();
    vkDestroyBuffer(ctx.device, buf, nullptr);
    vkFreeMemory(ctx.device, mem, nullptr);
    vkDestroyCommandPool(ctx.device, pool, nullptr);
    std::printf("%s%s\n", pan ? "PAN " : "", ok ? "GHOST TEST PASSED" : "GHOST TEST FAILED");
    return ok ? 0 : 2;
}
