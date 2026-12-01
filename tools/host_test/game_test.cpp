// SPDX-License-Identifier: GPL-3.0-or-later
// Built-in frame generation on game-like content, run on a desktop Vulkan driver
// (lavapipe): a textured world with hard-edged buildings, a static HUD (health
// bar, minimap, crosshair, text), fast enemies, parallax, lighting flicker with
// grain, a turning camera and a scene cut. The generated midpoint is compared
// with the analytic ground truth, with a 50 % blend and with repeating the frame,
// overall, on the HUD only, and as the share of badly wrong pixels.
#include "../../app/src/main/cpp/engine/gfx.hpp"
#include "../../app/src/main/cpp/engine/gpu.hpp"
#include "../../app/src/main/cpp/engine/interp.hpp"
#include "../../app/src/main/cpp/engine/vkctx.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace fg;

namespace {

constexpr uint32_t W = 640;
constexpr uint32_t H = 360;

float hash2(int x, int y, int seed) {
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
    const float a = hash2(ix, iy, seed), b = hash2(ix + 1, iy, seed);
    const float c = hash2(ix, iy + 1, seed), d = hash2(ix + 1, iy + 1, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

struct Rgb {
    float r, g, b;
};

// The game world at world coordinates (x, y): ground texture with buildings and lit windows.
Rgb world(float x, float y, int seed) {
    Rgb c{0.18F + 0.25F * noise(x, y, 37, seed) + 0.08F * noise(x, y, 7, seed + 1),
          0.22F + 0.22F * noise(x, y, 41, seed + 2) + 0.08F * noise(x, y, 6, seed + 3),
          0.20F + 0.18F * noise(x, y, 33, seed + 4)};
    const int cx = static_cast<int>(std::floor(x / 90)), cy = static_cast<int>(std::floor(y / 70));
    if (hash2(cx, cy, seed + 9) > 0.45F) {
        const float lx = x - cx * 90.0F, ly = y - cy * 70.0F;
        const float x0 = 8 + 20 * hash2(cx, cy, seed + 10), x1 = 60 + 22 * hash2(cx, cy, seed + 11);
        const float y0 = 6 + 18 * hash2(cx, cy, seed + 12), y1 = 50 + 16 * hash2(cx, cy, seed + 13);
        if (lx > x0 && lx < x1 && ly > y0 && ly < y1) {
            const float shade = 0.35F + 0.4F * hash2(cx, cy, seed + 14);
            c = {shade * 0.9F, shade * 0.85F, shade};
            const float wx = std::fmod(lx - x0, 10.0F), wy = std::fmod(ly - y0, 12.0F);
            if (wx > 3 && wx < 7 && wy > 3 && wy < 8 &&
                hash2(static_cast<int>((lx - x0) / 10), static_cast<int>((ly - y0) / 12), seed + 15) > 0.4F)
                c = {0.95F, 0.85F, 0.45F};
        }
    }
    return c;
}

struct Scene {
    const char* name;
    float panX = 0, panY = 0;        ///< camera motion in px per frame
    float farX = 0;                   ///< far parallax layer (px per frame), 0 = no layer
    float turn = 0;                   ///< camera rotation in radians per frame
    float flicker = 0;                ///< brightness change per frame (alternating)
    float grain = 0;                  ///< per-frame noise amplitude (0..1)
    bool hud = true;
    bool cut = false;                 ///< frame 2 shows a different place
    int enemies = 2;
};

/// HUD alpha and colour at screen position (x, y).
bool hudAt(float x, float y, Rgb& c) {
    // health bar
    if (x >= 20 && x < 182 && y >= 18 && y < 34) {
        const bool border = x < 22 || x >= 180 || y < 20 || y >= 32;
        c = border ? Rgb{0.95F, 0.95F, 0.95F} : (x < 130 ? Rgb{0.85F, 0.12F, 0.12F} : Rgb{0.15F, 0.05F, 0.05F});
        return true;
    }
    // minimap with dots
    if (x >= 520 && x < 620 && y >= 18 && y < 118) {
        const bool border = x < 522 || x >= 618 || y < 20 || y >= 116;
        c = border ? Rgb{0.9F, 0.9F, 0.9F} : Rgb{0.06F, 0.1F, 0.12F};
        const float dx = std::fmod(x - 520, 23.0F), dy = std::fmod(y - 18, 19.0F);
        if (!border && dx < 3 && dy < 3) c = Rgb{0.2F, 0.9F, 0.4F};
        return true;
    }
    // crosshair
    const float cx = W / 2.0F, cy = H / 2.0F;
    if ((std::fabs(x - cx) < 1.0F && std::fabs(y - cy) < 10 && std::fabs(y - cy) > 3) ||
        (std::fabs(y - cy) < 1.0F && std::fabs(x - cx) < 10 && std::fabs(x - cx) > 3)) {
        c = Rgb{1, 1, 1};
        return true;
    }
    // text-like line at the bottom left
    if (y >= 318 && y < 332 && x >= 20 && x < 260) {
        const int g = static_cast<int>((x - 20) / 8);
        if (std::fmod(x - 20, 8.0F) < 6 && hash2(g, 3, 77) > 0.25F &&
            hash2(g * 7 + static_cast<int>((y - 318) / 3.5F), 5, 78) > 0.3F) {
            c = Rgb{0.96F, 0.96F, 0.9F};
            return true;
        }
    }
    return false;
}

Rgb sample(const Scene& s, float x, float y, float time, int frame) {
    if (s.hud) {
        Rgb h{};
        if (hudAt(x, y, h)) return h;
    }
    const int seed = (s.cut && time > 1.5F) ? 500 : 1;
    // enemies: discs moving fast, independently of the camera
    for (int e = 0; e < s.enemies; e++) {
        const float ex = 150 + 260 * e + (e == 0 ? 28.0F : -22.0F) * time;
        const float ey = 210 - 50 * e + (e == 0 ? 6.0F : 9.0F) * time;
        const float r = 16 + 6 * e;
        if ((x - ex) * (x - ex) + (y - ey) * (y - ey) < r * r) {
            const float shade = 0.6F + 0.3F * noise(x - ex, y - ey, 6, 40 + e);
            return e == 0 ? Rgb{shade, 0.25F, 0.2F} : Rgb{0.2F, 0.3F * shade + 0.2F, shade};
        }
    }
    // camera: pan (+ rotation about the screen centre)
    float wx = x - W / 2.0F, wy = y - H / 2.0F;
    if (s.turn != 0) {
        const float a = s.turn * time;
        const float ca = std::cos(a), sa = std::sin(a);
        const float rx = wx * ca - wy * sa, ry = wx * sa + wy * ca;
        wx = rx;
        wy = ry;
    }
    wx += W / 2.0F + s.panX * time;
    wy += H / 2.0F + s.panY * time;
    Rgb c = world(wx, wy, seed);
    if (s.farX != 0 && y < 120) {
        // sky band with slow far mountains (parallax)
        const float fx = x + s.farX * time;
        const float ridge = 70 + 30 * noise(fx, 0, 60, 90);
        if (y < ridge) c = {0.35F + 0.1F * noise(fx, y, 50, 91), 0.5F, 0.75F};
        else if (y < ridge + 20) c = {0.25F, 0.3F + 0.1F * noise(fx, y, 12, 92), 0.28F};
    }
    float gain = 1.0F;
    if (s.flicker != 0) gain += s.flicker * ((frame & 1) ? 1.0F : -1.0F);
    c.r *= gain;
    c.g *= gain;
    c.b *= gain;
    if (s.grain > 0 && frame >= 0) {
        const float n = (hash2(static_cast<int>(x), static_cast<int>(y), 1000 + frame) - 0.5F) * 2 * s.grain;
        c.r += n;
        c.g += n;
        c.b += n;
    }
    return c;
}

/// Renders the frame at time t (frame index for flicker / grain; -1 = none, for ground truth).
std::vector<uint8_t> render(const Scene& s, float time, int frame) {
    std::vector<uint8_t> img(W * H * 4);
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) {
            Rgb acc{0, 0, 0};
            for (int j = 0; j < 2; j++)
                for (int i = 0; i < 2; i++) {
                    Rgb c = sample(s, x + 0.25F + 0.5F * i, y + 0.25F + 0.5F * j, time, frame);
                    acc.r += c.r;
                    acc.g += c.g;
                    acc.b += c.b;
                }
            uint8_t* p = &img[(y * W + x) * 4];
            p[0] = static_cast<uint8_t>(std::lround(std::clamp(acc.r / 4, 0.0F, 1.0F) * 255));
            p[1] = static_cast<uint8_t>(std::lround(std::clamp(acc.g / 4, 0.0F, 1.0F) * 255));
            p[2] = static_cast<uint8_t>(std::lround(std::clamp(acc.b / 4, 0.0F, 1.0F) * 255));
            p[3] = 255;
        }
    return img;
}

struct Score {
    double psnr = 0, hud = 0;
    double bad = 0; ///< % of pixels off by more than 48 in some channel
};

Score score(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, bool hudOnly = false) {
    double se = 0, seHud = 0;
    size_t n = 0, nHud = 0, bad = 0;
    const uint32_t border = 8;
    for (uint32_t y = border; y < H - border; y++)
        for (uint32_t x = border; x < W - border; x++) {
            Rgb tmp{};
            const bool inHud = hudAt(x + 0.5F, y + 0.5F, tmp);
            int worst = 0;
            for (int c = 0; c < 3; c++) {
                const int d = int(a[(y * W + x) * 4 + c]) - int(b[(y * W + x) * 4 + c]);
                se += double(d) * d;
                if (inHud) seHud += double(d) * d;
                worst = std::max(worst, std::abs(d));
            }
            n += 3;
            if (inHud) nHud += 3;
            if (worst > 48) bad++;
        }
    (void)hudOnly;
    Score s;
    s.psnr = 10.0 * std::log10(255.0 * 255.0 / std::max(se / double(n), 1e-9));
    s.hud = nHud ? 10.0 * std::log10(255.0 * 255.0 / std::max(seHud / double(nHud), 1e-9)) : 0;
    s.bad = 100.0 * double(bad) / double(n / 3);
    return s;
}

struct Host {
    VkCtx ctx;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    void* mapped = nullptr;
    const size_t stagingSize = W * H * 8;

    bool init(std::string& err) {
        if (!ctx.init(true, err)) return false;
        const VkCommandPoolCreateInfo pci{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                          .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                          .queueFamilyIndex = ctx.family};
        vkCreateCommandPool(ctx.device, &pci, nullptr, &pool);
        const VkBufferCreateInfo bci{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = stagingSize,
                                     .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        vkCreateBuffer(ctx.device, &bci, nullptr, &staging);
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(ctx.device, staging, &req);
        const int32_t t = ctx.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        const VkMemoryAllocateInfo mai{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                       .allocationSize = req.size, .memoryTypeIndex = static_cast<uint32_t>(t)};
        vkAllocateMemory(ctx.device, &mai, nullptr, &stagingMem);
        vkBindBufferMemory(ctx.device, staging, stagingMem, 0);
        vkMapMemory(ctx.device, stagingMem, 0, stagingSize, 0, &mapped);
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

void savePpm(const std::string& path, const std::vector<uint8_t>& px) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "P6\n%u %u\n255\n", W, H);
    for (size_t i = 0; i < W * H; i++) std::fwrite(&px[i * 4], 1, 3, f);
    std::fclose(f);
}

} // namespace

int main(int argc, char** argv) {
    const char* dump = std::getenv("FG_DUMP"); // directory for PPM images of each scene
    float flowScale = 0.25F;
    if (const char* fs = std::getenv("FG_FLOW_SCALE")) flowScale = std::strtof(fs, nullptr);
    std::string err;
    Host host;
    if (!host.init(err)) {
        std::fprintf(stderr, "init failed: %s\n", err.c_str());
        return 1;
    }
    VkCtx& ctx = host.ctx;
    FlowInterp interp;
    if (!interp.init(ctx, VK_NULL_HANDLE, W, H, flowScale, err)) {
        std::fprintf(stderr, "interp init failed: %s\n", err.c_str());
        return 1;
    }
    host.submit([&](VkCommandBuffer cmd) { interp.recordInit(cmd); });
    VkRenderPass rp = makeColorRenderPass(ctx.device, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_GENERAL);
    GfxPipelines gfx;
    if (!rp || !gfx.init(ctx.device, VK_NULL_HANDLE, rp, err)) {
        std::fprintf(stderr, "gfx init failed: %s\n", err.c_str());
        return 1;
    }
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
    const VkDescriptorPoolCreateInfo dpci{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                          .maxSets = 4, .poolSizeCount = 1, .pPoolSizes = &ps};
    VkDescriptorPool dpool;
    vkCreateDescriptorPool(ctx.device, &dpci, nullptr, &dpool);
    // history(0) = f2 (current), history(1) = f1 (previous) after three analyses 0,1,0
    VkDescriptorSet warpSet = gfx.makeWarpSet(dpool, interp.history(1).view, interp.history(0).view,
                                              interp.finalFlow(0).view);
    GpuImage target;
    target.create(ctx, W, H, VK_FORMAT_R8G8B8A8_UNORM,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, err);
    VkFramebuffer fb;
    const VkFramebufferCreateInfo fci{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = rp,
                                      .attachmentCount = 1, .pAttachments = &target.view,
                                      .width = W, .height = H, .layers = 1};
    vkCreateFramebuffer(ctx.device, &fci, nullptr, &fb);
    const VkExtent2D fe = interp.flowExtent();

    auto generate = [&](float t) {
        host.submit([&](VkCommandBuffer cmd) {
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
            pc.rect[2] = pc.rect[3] = 1;
            pc.t = t;
            pc.flowSize[0] = float(fe.width);
            pc.flowSize[1] = float(fe.height);
            defaultWarpParams(pc.params);
            for (int k = 0; k < 4; k++) {
                const char* e = std::getenv(("FG_P" + std::to_string(k)).c_str());
                if (e) pc.params[k] = std::strtof(e, nullptr);
            }
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfx.warp);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gfx.warpLayout, 0, 1, &warpSet, 0, nullptr);
            vkCmdPushConstants(cmd, gfx.warpLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdEndRenderPass(cmd);
            memoryBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                      .imageExtent = {W, H, 1}};
            vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_GENERAL, host.staging, 1, &r);
        });
        std::vector<uint8_t> out(W * H * 4);
        std::memcpy(out.data(), host.mapped, out.size());
        return out;
    };

    std::vector<Scene> scenes;
    {
        Scene s{"pan + HUD + enemies"};
        s.panX = 12;
        s.panY = 2;
        scenes.push_back(s);
        Scene f{"fast pan (36 px/frame)"};
        f.panX = 36;
        scenes.push_back(f);
        Scene p{"parallax"};
        p.panX = 14;
        p.farX = 3;
        scenes.push_back(p);
        Scene l{"lighting flicker + grain"};
        l.panX = 10;
        l.flicker = 0.05F;
        l.grain = 0.025F;
        scenes.push_back(l);
        Scene fo{"flicker only"};
        fo.panX = 10;
        fo.flicker = 0.05F;
        scenes.push_back(fo);
        Scene go{"grain only"};
        go.panX = 10;
        go.grain = 0.025F;
        scenes.push_back(go);
        Scene r{"camera turn (2 deg/frame)"};
        r.turn = 0.035F;
        r.panX = 4;
        scenes.push_back(r);
        Scene c{"scene cut"};
        c.panX = 10;
        c.cut = true;
        scenes.push_back(c);
    }
    if (argc > 1) {
        // run a single scene by index
        const int k = std::atoi(argv[1]);
        if (k >= 0 && k < static_cast<int>(scenes.size())) scenes = {scenes[static_cast<size_t>(k)]};
    }

    bool ok = true;
    std::printf("%-28s %8s %8s %8s | %7s %7s | %6s %6s\n", "scene (PSNR dB)", "interp", "blend", "repeat",
                "HUD int", "HUD blnd", "bad%", "bad%rep");
    for (const Scene& s : scenes) {
        const auto f0 = render(s, 0, 0), f1 = render(s, 1, 1), f2 = render(s, 2, 2);
        auto analyze = [&](const std::vector<uint8_t>& px, int cur, bool hasPrev) {
            host.upload(px, interp.history(cur).image);
            host.submit([&](VkCommandBuffer cmd) { interp.recordAnalysis(cmd, cur, hasPrev); });
        };
        analyze(f0, 0, false);
        analyze(f1, 1, true);
        analyze(f2, 0, true);
        // calibration of the scene-change detector: share of texels whose normalised
        // cost exceeds T, read back through scene.comp with an identity curve
        if (std::getenv("FG_STATS")) {
            auto half = [](uint16_t h) {
                const uint32_t e = (h >> 10) & 31, m = h & 1023;
                float v = e == 0 ? std::ldexp(float(m), -24) : std::ldexp(float(m | 1024), int(e) - 25);
                return (h >> 15) ? -v : v;
            };
            const float keep[3] = {interp.sceneBadCost, interp.sceneLo, interp.sceneHi};
            std::printf("   [share above normalised cost:");
            for (float T : {0.3F, 0.5F, 0.7F, 0.9F, 1.2F}) {
                interp.sceneBadCost = T;
                interp.sceneLo = 0.0F;
                interp.sceneHi = 1.0F;
                analyze(f2, 0, true);
                host.submit([&](VkCommandBuffer cmd) {
                    memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                    const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                              .imageExtent = {1, 1, 1}};
                    vkCmdCopyImageToBuffer(cmd, interp.finalFlow(0).image, VK_IMAGE_LAYOUT_GENERAL, host.staging, 1, &r);
                });
                const float conf = half(static_cast<const uint16_t*>(host.mapped)[3]);
                float lo = 0, hi = 1; // invert 1 - smoothstep(0, 1, x)
                for (int it = 0; it < 30; it++) {
                    const float m = (lo + hi) / 2;
                    if (1 - m * m * (3 - 2 * m) > conf) lo = m; else hi = m;
                }
                std::printf(" >%.1f %2.0f%%", T, 100 * lo);
            }
            std::printf("]\n");
            interp.sceneBadCost = keep[0];
            interp.sceneLo = keep[1];
            interp.sceneHi = keep[2];
            analyze(f2, 0, true);
        }
        if (const char* probe = std::getenv("FG_PROBE")) {
            // print the final motion vector (in pixels) around a screen position
            host.submit([&](VkCommandBuffer cmd) {
                memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                const VkBufferImageCopy r{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                          .imageExtent = {fe.width, fe.height, 1}};
                vkCmdCopyImageToBuffer(cmd, interp.finalFlow(0).image, VK_IMAGE_LAYOUT_GENERAL, host.staging, 1, &r);
            });
            auto half = [](uint16_t h) {
                const uint32_t e = (h >> 10) & 31, m = h & 1023;
                float v = e == 0 ? std::ldexp(float(m), -24) : std::ldexp(float(m | 1024), int(e) - 25);
                return (h >> 15) ? -v : v;
            };
            float px = 0, py = 0;
            std::sscanf(probe, "%f,%f", &px, &py);
            const auto* f = static_cast<const uint16_t*>(host.mapped);
            const float sx = float(W) / fe.width, sy = float(H) / fe.height;
            for (int dy = -2; dy <= 2; dy++) {
                std::printf("   ");
                for (int dx = -3; dx <= 3; dx++) {
                    const int gx = std::clamp(int(px / sx) + dx * 2, 0, int(fe.width) - 1);
                    const int gy = std::clamp(int(py / sy) + dy * 2, 0, int(fe.height) - 1);
                    const uint16_t* t = f + (size_t(gy) * fe.width + gx) * 4;
                    std::printf("(%5.1f,%5.1f) ", half(t[0]) * sx, half(t[1]) * sy);
                }
                std::printf("\n");
            }
        }
        const auto mid = generate(0.5F);
        // ground truth: the scene halfway, flicker / grain halfway too (average of the two frames)
        std::vector<uint8_t> gt;
        if (s.cut) {
            gt = f2; // after a cut either real frame is right; scored against the nearer one below
        } else if (s.flicker != 0 || s.grain != 0) {
            const auto g1 = render(s, 1.5F, 1), g2 = render(s, 1.5F, 2);
            gt.resize(g1.size());
            for (size_t i = 0; i < gt.size(); i++) gt[i] = static_cast<uint8_t>((int(g1[i]) + int(g2[i]) + 1) / 2);
        } else {
            gt = render(s, 1.5F, -1);
        }
        std::vector<uint8_t> blend(W * H * 4);
        for (size_t i = 0; i < blend.size(); i++) blend[i] = static_cast<uint8_t>((int(f1[i]) + int(f2[i]) + 1) / 2);
        Score si = score(mid, gt), sb = score(blend, gt), sr = score(f1, gt);
        if (s.cut) {
            // no ghost: the generated frame must be one of the two places, not a mix
            const Score a = score(mid, f1), b = score(mid, f2);
            si = a.psnr > b.psnr ? a : b;
            sb = score(blend, f2);
            sr = score(f1, f1);
        }
        std::printf("%-28s %8.2f %8.2f %8.2f | %7.2f %7.2f | %6.2f %6.2f\n", s.name, si.psnr, sb.psnr,
                    s.cut ? 0.0 : sr.psnr, si.hud, sb.hud, si.bad, s.cut ? 0.0 : sr.bad);
        // quality bars: clearly better than blending, few broken pixels, an intact HUD,
        // and after a cut a real frame rather than a ghost
        bool pass;
        if (s.cut) {
            pass = si.psnr > 60.0;
        } else {
            pass = si.psnr > sb.psnr + 4.0 && si.psnr > sr.psnr + 6.0 && si.bad < 1.5 && si.bad < sr.bad / 4.0 &&
                   si.hud > 33.0;
        }
        if (!pass) std::printf("   FAIL: %s\n", s.name);
        ok &= pass;
        if (dump) {
            const std::string base = std::string(dump) + "/" + std::to_string(&s - scenes.data());
            savePpm(base + "_gen.ppm", mid);
            savePpm(base + "_gt.ppm", gt);
            savePpm(base + "_f1.ppm", f1);
            savePpm(base + "_f2.ppm", f2);
        }
    }
    std::printf(ok ? "GAME TEST PASSED\n" : "GAME TEST FAILED\n");
    vkDestroyFramebuffer(ctx.device, fb, nullptr);
    target.destroy(ctx.device);
    vkDestroyDescriptorPool(ctx.device, dpool, nullptr);
    gfx.destroy();
    vkDestroyRenderPass(ctx.device, rp, nullptr);
    interp.destroy();
    return ok ? 0 : 2;
}
