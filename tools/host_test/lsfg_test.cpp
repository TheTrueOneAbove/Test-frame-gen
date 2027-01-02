// SPDX-License-Identifier: GPL-3.0-or-later
// Host test for the LSFG backend: imports a real Lossless.dll (SPIR-V or the
// DXBC-only variant), builds the shader pipelines on a desktop Vulkan driver
// (e.g. lavapipe), feeds synthetic moving frames and checks that the
// generated frame is a real interpolation (closer to the true midpoint than
// a 50% blend or a repeated frame).
// Usage: lsfg_test /path/to/Lossless.dll
#include "../../app/src/main/cpp/engine/gfx.hpp"
#include "../../app/src/main/cpp/engine/gpu.hpp"
#include "../../app/src/main/cpp/engine/vkctx.hpp"

#include <lsfg-vk-backend/lsfgvk.hpp>
#include "extraction/shader_registry.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace fg;

namespace {

constexpr uint32_t W = 640;
constexpr uint32_t H = 360;

float lattice(int x, int y, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393U + static_cast<uint32_t>(y) * 668265263U +
                 static_cast<uint32_t>(seed) * 2246822519U;
    h = (h ^ (h >> 13)) * 1274126177U;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFF) / 65535.0F;
}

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

std::vector<uint8_t> render(float time) {
    std::vector<uint8_t> img(W * H * 4);
    const float bx = 2.0F * time, by = 1.0F * time;
    const float sx = 150.0F + 16.0F * time, sy = 120.0F + 5.0F * time, size = 110.0F;
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) {
            const float fx = float(x) + 0.5F, fy = float(y) + 0.5F;
            const bool sq = fx >= sx && fx < sx + size && fy >= sy && fy < sy + size;
            for (int c = 0; c < 3; c++) {
                const float v = sq ? 0.1F + 0.5F * valueNoise(fx - sx, fy - sy, 13.0F, 30 + c) +
                                         0.35F * valueNoise(fx - sx, fy - sy, 5.0F, 40 + c)
                                   : 0.15F + 0.4F * valueNoise(fx - bx, fy - by, 23.0F, 10 + c) +
                                         0.3F * valueNoise(fx - bx, fy - by, 9.0F, 20 + c);
                img[(y * W + x) * 4 + c] = uint8_t(std::lround(std::clamp(v, 0.0F, 1.0F) * 255.0F));
            }
            img[(y * W + x) * 4 + 3] = 255;
        }
    return img;
}

double psnr(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    double se = 0;
    size_t n = 0;
    for (uint32_t y = 8; y < H - 8; y++)
        for (uint32_t x = 8; x < W - 8; x++)
            for (int c = 0; c < 3; c++) {
                const double d = double(a[(y * W + x) * 4 + c]) - double(b[(y * W + x) * 4 + c]);
                se += d * d;
                n++;
            }
    return 10.0 * std::log10(255.0 * 255.0 / std::max(se / double(n), 1e-9));
}

std::map<uint32_t, int> capabilities(const lsfgvk::backend::ResourceMap& r) {
    std::map<uint32_t, int> caps;
    for (const auto& [id, d] : r) {
        const auto* w = reinterpret_cast<const uint32_t*>(d.data());
        const size_t n = d.size() / 4;
        for (size_t i = 5; i < n;) {
            const uint32_t wc = w[i] >> 16, op = w[i] & 0xFFFF;
            if (wc == 0) break;
            if (op == 17) caps[w[i + 1]]++;
            if (op == 54) break;
            i += wc;
        }
    }
    return caps;
}

struct Host {
    VkCtx ctx;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void* mapped = nullptr;

    bool init(std::string& err) {
        if (!ctx.init(true, err)) return false;
        const VkCommandPoolCreateInfo pci{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                          .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                          .queueFamilyIndex = ctx.family};
        vkCreateCommandPool(ctx.device, &pci, nullptr, &pool);
        const VkBufferCreateInfo bci{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = W * H * 4,
                                     .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        vkCreateBuffer(ctx.device, &bci, nullptr, &staging);
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(ctx.device, staging, &req);
        const VkMemoryAllocateInfo mai{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size,
            .memoryTypeIndex = uint32_t(ctx.findMemoryType(req.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))};
        vkAllocateMemory(ctx.device, &mai, nullptr, &mem);
        vkBindBufferMemory(ctx.device, staging, mem, 0);
        vkMapMemory(ctx.device, mem, 0, req.size, 0, &mapped);
        return true;
    }

    void submit(const std::function<void(VkCommandBuffer)>& rec) {
        VkCommandBuffer cmd;
        const VkCommandBufferAllocateInfo ai{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                             .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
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
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s Lossless.dll\n", argv[0]);
        return 1;
    }
    lsfgvk::backend::ResourceMap resources;
    auto t0 = std::chrono::steady_clock::now();
    try {
        resources = lsfgvk::backend::extractShaderResources(argv[1]);
    } catch (const std::exception& e) {
        std::printf("IMPORT FAILED: %s\n", e.what());
        return 2;
    }
    const double importMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("import OK: %zu shaders in %.0f ms (fp32 set=%d, fp16 set=%d)\n", resources.size(), importMs,
                lsfgvk::backend::hasShaderSet(resources, false), lsfgvk::backend::hasShaderSet(resources, true));
    std::printf("SPIR-V capabilities used:");
    for (const auto& [cap, n] : capabilities(resources)) std::printf(" %u(x%d)", cap, n);
    std::printf("\n");

    // round trip through the on-disk cache format
    const char* cachePath = "/tmp/framegen_lsfg_test_cache.bin";
    lsfgvk::backend::saveResources(resources, cachePath);
    resources = lsfgvk::backend::loadResources(cachePath);
    std::remove(cachePath);

    std::string err;
    Host host;
    if (!host.init(err)) {
        std::printf("vulkan init failed: %s\n", err.c_str());
        return 1;
    }
    VkCtx& ctx = host.ctx;
    lsfgvk::backend::DeviceFeatures f{};
    f.maxSpirv = ctx.caps.maxSpirv;
    f.fp16 = ctx.caps.fp16; f.float64 = ctx.caps.float64; f.int64 = ctx.caps.int64;
    f.int16 = ctx.caps.int16; f.int8 = ctx.caps.int8; f.extFormats = ctx.caps.extFormats;
    f.readNoFormat = ctx.caps.readNoFormat; f.writeNoFormat = ctx.caps.writeNoFormat;
    f.storage16 = ctx.caps.storage16; f.uniformStorage16 = ctx.caps.uniformStorage16;
    f.pushConstant16 = ctx.caps.pushConstant16; f.inputOutput16 = ctx.caps.inputOutput16;
    f.memoryModel = ctx.caps.memoryModel; f.memoryModelDeviceScope = ctx.caps.memoryModelDeviceScope;
    f.subgroupCompute = ctx.caps.subgroupCompute; f.subgroupOps = ctx.caps.subgroupOps;
    if (std::getenv("FG_NO_VMM")) {
        // simulate a GPU without vulkanMemoryModel (e.g. Vulkan 1.1 Mali): shaders
        // are converted to the GLSL450 memory model and capped to SPIR-V 1.3
        f.memoryModel = false;
        f.memoryModelDeviceScope = false;
        std::printf("simulating a GPU without vulkanMemoryModel\n");
    }
    if (std::getenv("FG_NO_WRITE_NO_FORMAT")) {
        f.writeNoFormat = false;
        std::printf("simulating a GPU without shaderStorageImageWriteWithoutFormat\n");
    }
    if (const char* v = std::getenv("FG_MAX_SPIRV")) {
        f.maxSpirv = static_cast<uint32_t>(std::strtoul(v, nullptr, 16));
        std::printf("limiting SPIR-V to 0x%x\n", f.maxSpirv);
    }
    if (const char* dumpDir = std::getenv("FG_DUMP_PREPARED")) {
        f.relaxed = std::getenv("FG_FP32") == nullptr;
        for (const auto& [id, code] : resources) {
            try {
                // the registry passes base shader ids: fp32 resource = base (+23 perf) + 98
                uint32_t base = id >= 353 ? id - 98 : id - 49;
                if (base >= 280) base -= 23;
                const auto prepared = lsfgvk::backend::prepareShaderForDevice(code, base, f);
                const std::string path = std::string(dumpDir) + "/" + std::to_string(id) + ".spv";
                FILE* out = std::fopen(path.c_str(), "wb");
                if (out) {
                    std::fwrite(prepared.data(), 1, prepared.size(), out);
                    std::fclose(out);
                }
            } catch (const std::exception& e) {
                std::printf("prepare %u failed: %s\n", id, e.what());
            }
        }
    }

    VkRenderPass rp = makeColorRenderPass(ctx.device, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_GENERAL);
    GfxPipelines gfx;
    if (!gfx.init(ctx.device, VK_NULL_HANDLE, rp, err)) {
        std::printf("gfx init failed: %s\n", err.c_str());
        return 1;
    }
    GpuImage target;
    target.create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, err);
    VkFramebuffer fb;
    const VkFramebufferCreateInfo fci{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp,
                                      .attachmentCount = 1, .pAttachments = &target.view,
                                      .width = W, .height = H, .layers = 1};
    vkCreateFramebuffer(ctx.device, &fci, nullptr, &fb);
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8};
    const VkDescriptorPoolCreateInfo dpci{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                          .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
                                          .maxSets = 8, .poolSizeCount = 1, .pPoolSizes = &ps};
    VkDescriptorPool dpool;
    vkCreateDescriptorPool(ctx.device, &dpci, nullptr, &dpool);

    auto readback = [&](VkImageView view) {
        VkDescriptorSet set = gfx.makeBlitSet(dpool, view, VK_IMAGE_LAYOUT_GENERAL);
        host.submit([&](VkCommandBuffer cmd) {
            memoryBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            const VkClearValue clear{};
            const VkRenderPassBeginInfo rbi{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = rp,
                                            .framebuffer = fb, .renderArea = {{0, 0}, {W, H}},
                                            .clearValueCount = 1, .pClearValues = &clear};
            vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
            const VkViewport vp{0, 0, float(W), float(H), 0, 1};
            const VkRect2D sc{{0, 0}, {W, H}};
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdSetScissor(cmd, 0, 1, &sc);
            PresentPush pc{};
            pc.rect[2] = 1; pc.rect[3] = 1;
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfx.blit);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfx.blitLayout, 0, 1, &set, 0, nullptr);
            vkCmdPushConstants(cmd, gfx.blitLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdEndRenderPass(cmd);
            memoryBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
            vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_GENERAL, host.staging, 1, &r);
        });
        vkFreeDescriptorSets(ctx.device, dpool, 1, &set);
        std::vector<uint8_t> out(W * H * 4);
        std::memcpy(out.data(), host.mapped, out.size());
        return out;
    };

    bool ok = true;
    int ran = 0;
    for (const bool perf : {true, false}) {
        auto tb = std::chrono::steady_clock::now();
        std::unique_ptr<lsfgvk::backend::Instance> inst;
        try {
            inst = std::make_unique<lsfgvk::backend::Instance>(ctx.phys, ctx.device, ctx.queue, ctx.family, f,
                resources, std::getenv("FG_FP32") == nullptr, perf, std::nullopt);
        } catch (const std::exception& e) {
            std::printf("[%s] INSTANCE FAILED: %s\n", perf ? "performance" : "quality", e.what());
            ok = false;
            continue;
        }
        const double buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tb).count();
        std::printf("[%s] LSFG 4 shaders in DLL: %s\n", perf ? "performance" : "quality", inst->hasLsfg4() ? "yes" : "no");
        for (const bool m4 : {false, true}) {
        if (m4 && !inst->hasLsfg4()) continue;
        const float flow = std::getenv("FG_FLOW") ? float(std::atof(std::getenv("FG_FLOW"))) : 0.75F;
        const char* name = !m4 ? (perf ? "3.1 performance" : "3.1 quality")
                               : (perf ? "4 performance" : "4 quality");
        if (const char* only = std::getenv("FG_ONLY"); only && std::strcmp(only, name) != 0) continue; // run one mode
        ran++;
        auto& lctx = inst->openContext(W, H, flow, 1, m4);
        if (m4 && !inst->isLsfg4(lctx)) {
            std::printf("[%s] LSFG 4 context failed, fell back to 3.1\n", name);
            ok = false;
        }
        auto tf = std::chrono::steady_clock::now();
        double last = 0, lastBlend = 0, lastRepeat = 0;
        // frame 4 is skipped (engine: game fills the display); frame 7 is the first one the engine
        // draws after a skip, so it must be as good as before: checks the source parity stays in step
        constexpr int kSkip = 4;
        for (int fidx = 0; fidx < 8; fidx++) {
            const auto px = render(float(fidx));
            std::memcpy(host.mapped, px.data(), px.size());
            const VkImage src = inst->sourceImage(lctx, size_t(fidx)).image;
            host.submit([&](VkCommandBuffer cmd) {
                memoryBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
                const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                          .imageExtent = {W, H, 1}};
                vkCmdCopyBufferToImage(cmd, host.staging, src, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
                memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            });
            if (fidx == 0 || fidx == kSkip) { // skipping a fresh context first: its fence was never submitted
                inst->skipFrame(lctx);
                std::printf("[%s] frame %d: skipped\n", name, fidx);
                continue;
            }
            tf = std::chrono::steady_clock::now();
            inst->scheduleFrames(lctx);
            vkQueueWaitIdle(ctx.queue);
            const double frameMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf).count();
            if (fidx >= 2 && fidx != kSkip + 1) { // the frame right after a skip reads stale history
                const auto gen = readback(inst->destImage(lctx, 0).view);
                const auto gt = render(float(fidx) - 0.5F);
                const auto prev = render(float(fidx - 1));
                std::vector<uint8_t> blend(gen.size());
                for (size_t i = 0; i < blend.size(); i++) blend[i] = uint8_t((int(prev[i]) + int(px[i]) + 1) / 2);
                last = psnr(gen, gt);
                lastBlend = psnr(blend, gt);
                lastRepeat = psnr(prev, gt);
                std::printf("[%s] frame %d: generated %.2f dB | blend %.2f dB | repeat %.2f dB | %.0f ms\n",
                            name, fidx, last, lastBlend, lastRepeat, frameMs);
            }
        }
        std::printf("[%s] pipelines built in %.0f ms (%s)\n", perf ? "performance" : "quality", buildMs, inst->usesFp16() ? "fp16" : "fp32");
        if (inst->isLsfg4(lctx)) {
            const auto t = inst->stageTimes(lctx); // the second-to-last batch: read when the last one was scheduled
            std::printf("[%s] LSFG 4 GPU ms: pyramid %.2f features %.2f ui %.2f flow %.2f merge %.2f generate %.2f\n",
                        name, t[0], t[1], t[2], t[3], t[4], t[5]);
        }
        ok &= last > lastBlend + 2.0 && last > lastRepeat + 3.0;
        inst->closeContext(lctx);
        }
    }

    vkDestroyDescriptorPool(ctx.device, dpool, nullptr);
    vkDestroyFramebuffer(ctx.device, fb, nullptr);
    target.destroy(ctx.device);
    gfx.destroy();
    vkDestroyRenderPass(ctx.device, rp, nullptr);
    ok &= ran > 0; // a mistyped FG_ONLY must not pass
    std::printf("%s\n", ok ? "LSFG HOST TEST PASSED" : "LSFG HOST TEST FAILED");
    return ok ? 0 : 3;
}
