// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine.hpp"
#include "gpu.hpp"
#include "../common/log.hpp"

#include <android/native_window.h>
#include <pthread.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <future>
#include <iterator>

namespace fg {

using Clock = std::chrono::steady_clock;

namespace {

constexpr const char* kShaderCacheName = "/lsfg_shaders.bin";
constexpr const char* kPipelineCacheName = "/fg_pipelines.bin";
constexpr const char* kLsfgPipelineCacheName = "/lsfg_pipelines.bin";

// Status suffix when the chosen generator is skipped because it only runs on the GPU processor.
const char* gpuOnlyNote(Backend b) {
    switch (b) {
    case Backend::Lsfg: return " (LSFG needs the GPU processor)";
    case Backend::ZeroFg: return " (ZeroFG needs the GPU processor)";
    case Backend::Ghost: return " (Ghost needs the GPU processor)";
    case Backend::Extrap: return " (Low latency needs the GPU processor)";
    case Backend::Pan: return " (Pan needs the GPU processor)";
    default: return "";
    }
}

std::vector<uint8_t> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return {};
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

bool fileExists(const std::string& path) {
    return access(path.c_str(), R_OK) == 0;
}

int64_t ns(Clock::duration d) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();
}

} // namespace

Engine::Engine(std::string filesDir, std::string cacheDir, bool lowPriority)
    : filesDir_(std::move(filesDir)), cacheDir_(std::move(cacheDir)) {
    ctx_.wantLowPriority = lowPriority;
}

Engine::~Engine() {
    try {
        stop();
    } catch (...) {
        LOGE("stop failed during teardown");
    }
    if (ctx_.device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(ctx_.device);
        releaseFinished(true);
        destroyBackends();
        cpuOut_.detach();
        importer_.reset();
        reader_.destroy();
        presenter_.reset();
        for (auto& s : slots_) {
            if (s.fence) vkDestroyFence(ctx_.device, s.fence, nullptr);
        }
        if (cmdPool_) vkDestroyCommandPool(ctx_.device, cmdPool_, nullptr);
        if (setPool_) vkDestroyDescriptorPool(ctx_.device, setPool_, nullptr);
        if (queryPool_) vkDestroyQueryPool(ctx_.device, queryPool_, nullptr);
        if (cache_) {
            size_t size = 0;
            if (vkGetPipelineCacheData(ctx_.device, cache_, &size, nullptr) == VK_SUCCESS && size > 0) {
                try {
                    std::vector<uint8_t> data(size);
                    if (vkGetPipelineCacheData(ctx_.device, cache_, &size, data.data()) == VK_SUCCESS) {
                        std::ofstream f(cacheDir_ + kPipelineCacheName, std::ios::binary | std::ios::trunc);
                        f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(size));
                    }
                } catch (...) {
                    LOGW("pipeline cache not saved");
                }
            }
            vkDestroyPipelineCache(ctx_.device, cache_, nullptr);
        }
    }
    if (hintSession_ != nullptr)
        APerformanceHint_closeSession(hintSession_);
    ctx_.destroy();
}

bool Engine::init(std::string& err) {
    if (!ctx_.init(true, err))
        return false;

    std::vector<uint8_t> data = readFile(cacheDir_ + kPipelineCacheName);
    VkPipelineCacheCreateInfo pci{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
        .initialDataSize = data.size(),
        .pInitialData = data.empty() ? nullptr : data.data(),
    };
    if (vkCreatePipelineCache(ctx_.device, &pci, nullptr, &cache_) != VK_SUCCESS) {
        pci.initialDataSize = 0;
        pci.pInitialData = nullptr;
        if (vkCreatePipelineCache(ctx_.device, &pci, nullptr, &cache_) != VK_SUCCESS) {
            err = "vkCreatePipelineCache failed";
            return false;
        }
    }

    presenter_ = std::make_unique<Presenter>(ctx_);
    if (!presenter_->init(cache_, err))
        return false;
    importer_ = std::make_unique<AhbImporter>(ctx_);

    const VkCommandPoolCreateInfo cpi{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = ctx_.family,
    };
    if (vkCreateCommandPool(ctx_.device, &cpi, nullptr, &cmdPool_) != VK_SUCCESS) {
        err = "command pool";
        return false;
    }
    for (auto& s : slots_) {
        const VkCommandBufferAllocateInfo ai{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = cmdPool_,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        const VkFenceCreateInfo fi{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkAllocateCommandBuffers(ctx_.device, &ai, &s.cmd) != VK_SUCCESS ||
            vkAllocateCommandBuffers(ctx_.device, &ai, &s.endCmd) != VK_SUCCESS ||
            vkCreateFence(ctx_.device, &fi, nullptr, &s.fence) != VK_SUCCESS) {
            err = "frame command buffers";
            return false;
        }
    }
    if (ctx_.caps.timestamps) {
        const VkQueryPoolCreateInfo qpi{
            .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
            .queryType = VK_QUERY_TYPE_TIMESTAMP,
            .queryCount = static_cast<uint32_t>(slots_.size() * 2),
        };
        if (vkCreateQueryPool(ctx_.device, &qpi, nullptr, &queryPool_) != VK_SUCCESS)
            queryPool_ = VK_NULL_HANDLE; // timing is optional
    }
    for (uint32_t i = 0; queryPool_ != VK_NULL_HANDLE && i < slots_.size(); ++i) {
        // recorded once: no fence covers it, so it may still be pending when its slot is reused
        const VkCommandBufferBeginInfo bi{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                          .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT};
        vkBeginCommandBuffer(slots_[i].endCmd, &bi);
        vkCmdWriteTimestamp(slots_[i].endCmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queryPool_, i * 2 + 1);
        vkEndCommandBuffer(slots_[i].endCmd);
    }
    const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64};
    const VkDescriptorPoolCreateInfo dpi{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 32,
        .poolSizeCount = 1,
        .pPoolSizes = &ps,
    };
    if (vkCreateDescriptorPool(ctx_.device, &dpi, nullptr, &setPool_) != VK_SUCCESS) {
        err = "descriptor pool";
        return false;
    }
    hintManager_ = APerformanceHint_getManager();
    setStatus("Ready");
    return true;
}

// --- public API ------------------------------------------------------------

void Engine::runOnRender(const std::function<void()>& fn) {
    bool inlineCall = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        inlineCall = !running_;
    }
    if (inlineCall) {
        fn();
        return;
    }
    std::promise<void> done;
    auto fut = done.get_future();
    {
        std::lock_guard<std::mutex> lk(mtx_);
        cmds_.emplace_back([&fn, &done] {
            // the promise is always fulfilled, so the caller never waits forever; it rethrows there
            try {
                fn();
                done.set_value();
            } catch (...) {
                done.set_exception(std::current_exception());
            }
        });
    }
    cv_.notify_all();
    fut.get();
}

ANativeWindow* Engine::createInput(int32_t width, int32_t height, std::string& err) {
    std::lock_guard<std::mutex> api(apiMtx_);
    ANativeWindow* window = nullptr;
    Processor processor;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        processor = config_.processor;
    }
    runOnRender([&] {
        vkQueueWaitIdle(ctx_.queue);
        releaseFinished(true);
        importer_->clear();
        reader_.destroy();
        if (processor != sessionProcessor_) {
            destroyBackends();
            if (processor == Processor::Cpu) presenter_->detach();
            else cpuOut_.detach();
            sessionProcessor_ = processor;
            protectLevel_ = 0; // the governor does not run on the CPU, so it could never lower it
            updateEffective();
        }
        if (processor != Processor::Gpu && !pool_) {
            // CPU frame generation: 3 workers + the render thread
            pool_ = std::make_unique<cpu::Pool>(3);
        }
        cpuW_ = cpuH_ = 0; // re-setup the CPU path for the new size
        uint64_t usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
        if (processor == Processor::Hybrid || processor == Processor::LsfgCpu)
            usage |= AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN; // the CPU reads the frames for its motion search
        else if (processor == Processor::Cpu)
            usage = AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN;
        const bool ok = reader_.create(width, height, usage, [this] {
            {
                std::lock_guard<std::mutex> lk(mtx_);
                frameReady_ = true;
            }
            cv_.notify_all();
        }, err);
        if (ok)
            window = reader_.window();
        lastArrival_ = {};
        interval_ = {};
    });
    return window;
}

bool Engine::setOutput(ANativeWindow* window, float frameRate, std::string& err) {
    std::lock_guard<std::mutex> api(apiMtx_);
    bool preRotate = true;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        preRotate = config_.preRotate;
    }
    bool ok = true;
    runOnRender([&] {
        presenter_->detach();
        cpuOut_.detach();
        if (window != nullptr) {
            if (frameRate > 0.0F)
                ANativeWindow_setFrameRate(window, frameRate,
                                           ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT);
            if (sessionProcessor_ == Processor::Cpu) {
                cpuOut_.attach(window); // CPU writes the frames itself: no swapchain, no GPU
            } else {
                ok = presenter_->attach(window, preRotate, err);
                if (!ok)
                    setStatus("Output error: " + err);
            }
        }
    });
    return ok;
}

void Engine::setConfig(const Config& config) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        config_ = config;
        configDirty_ = true;
    }
    cv_.notify_all();
}

void Engine::setDisplayRefresh(float hz) {
    if (hz > 1.0F)
        displayHz_.store(hz);
}

void Engine::start() {
    std::lock_guard<std::mutex> api(apiMtx_);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (running_)
            return;
        running_ = true;
        stopRequested_ = false;
    }
    vsync_.start();
    thread_ = std::thread([this] { renderLoop(); });
}

void Engine::stop() {
    std::lock_guard<std::mutex> api(apiMtx_);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!running_)
            return;
        stopRequested_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
    {
        std::lock_guard<std::mutex> lk(mtx_);
        running_ = false;
    }
    vsync_.stop();
    if (ctx_.device != VK_NULL_HANDLE) {
        vkQueueWaitIdle(ctx_.queue);
        releaseFinished(true);
    }
    setStatus("Stopped");
}

Stats Engine::stats() const {
    std::lock_guard<std::mutex> lk(statsMtx_);
    return stats_;
}

std::string Engine::status() const {
    std::lock_guard<std::mutex> lk(statsMtx_);
    return status_;
}

void Engine::setStatus(const std::string& s) {
    std::lock_guard<std::mutex> lk(statsMtx_);
    if (status_ != s) {
        status_ = s;
        LOGI("status: %s", s.c_str());
    }
}

// --- render thread -----------------------------------------------------------

void Engine::renderLoop() {
    pthread_setname_np(pthread_self(), "fg-render");
    // Display-critical thread: ask for a higher scheduling priority.
    setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), -10);
    if (hintManager_ != nullptr) {
        const int32_t tid = gettid();
        hintTargetNs_ = 16'666'667;
        hintSession_ = APerformanceHint_createSession(hintManager_, &tid, 1, hintTargetNs_);
    }
    statsStart_ = Clock::now();

    while (true) {
        std::deque<std::function<void()>> cmds;
        bool frame = false;
        bool dirty = false;
        Config cfg;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait_for(lk, std::chrono::milliseconds(100), [this] {
                return stopRequested_ || !cmds_.empty() || frameReady_ || configDirty_;
            });
            if (stopRequested_)
                break;
            cmds.swap(cmds_);
            frame = frameReady_;
            frameReady_ = false;
            if (configDirty_) {
                cfg = config_;
                dirty = true;
                configDirty_ = false;
            }
        }
        for (auto& c : cmds)
            c();
        if (dirty) {
            // retry LSFG on every settings change (e.g. after importing the DLL)
            if (lsfgFailed_ && activeBackend_ != 1) {
                lsfgFailed_ = false;
                lsfgError_.clear();
            }
            zerofgError_.clear();
            ghostError_.clear();
            if (cfg.bypass == active_.bypass) { // pausing and resuming keeps what was learned about this game
                fullResDemoted_ = false;
                lsfgStep_ = 0;
                lsfgUpBlockedUntil_ = {};
                lsfgLate_.until = {};
                lsfgStepAt_ = Clock::now(); // a pause had moved it into the future
            }
            presenter_->setPreRotate(cfg.preRotate);
            if (cfg.protectGame != active_.protectGame && !cfg.protectGame)
                protectLevel_ = 0;
            active_ = cfg;
            updateEffective();
        }
        if (frame) {
            // a throw here would kill the render thread through std::terminate; drop the frame instead
            try {
                processFrame();
            } catch (const std::exception& e) {
                setStatus(std::string("Frame error: ") + e.what());
            } catch (...) {
                setStatus("Frame error");
            }
        }

        const auto now = Clock::now();
        const double elapsed = std::chrono::duration<double>(now - statsStart_).count();
        if (elapsed >= 0.5) {
            std::lock_guard<std::mutex> lk(statsMtx_);
            stats_.realFps = static_cast<float>(realCount_ / elapsed);
            stats_.outputFps = static_cast<float>(outCount_ / elapsed);
            stats_.avgFps = frameStats_.average();
            stats_.low1Fps = frameStats_.low1();
            stats_.processMs = realCount_ > 0 ? static_cast<float>(procAccumMs_ / realCount_) : 0.0F;
            stats_.gpuMs = static_cast<float>(gpuMsEma_);
            stats_.activeBackend = activeBackend_;
            stats_.protectLevel = protectLevel_;
            stats_.lsfgPaused = active_.bypass ? 3 : activeBackend_ != 1 || !lsfgSkip_ ? 0 : lsfgLate_.active(Clock::now()) ? 2 : 1;
            stats_.width = static_cast<int32_t>(backendW_);
            stats_.height = static_cast<int32_t>(backendH_);
            stats_.upscaled = sessionProcessor_ != Processor::Cpu ? presenter_->lastFrameUpscaled() : 0;
            if (++statsLogTick_ % 20 == 0) // every ~10 s, so a shared log shows what each generator costs
                LOGI("perf: backend %d %dx%d real %.1f fps out %.1f fps cpu %.2f ms gpu %.2f ms protect %d behind %u "
                     "lsfg step %d paused %d",
                     activeBackend_, stats_.width, stats_.height, stats_.realFps, stats_.outputFps, stats_.processMs,
                     stats_.gpuMs, protectLevel_, behindCount_, lsfgStep_, stats_.lsfgPaused);
            if (statsLogTick_ % 20 == 0 && activeBackend_ == 1 && lsfg_.context != nullptr &&
                lsfg_.instance->isLsfg4(*lsfg_.context)) {
                const auto t = lsfg_.instance->stageTimes(*lsfg_.context);
                LOGI("LSFG 4 GPU ms: pyramid %.2f features %.2f ui %.2f flow %.2f merge %.2f generate %.2f",
                     t[0], t[1], t[2], t[3], t[4], t[5]);
            }
            realCount_ = 0;
            outCount_ = 0;
            if (statsLogTick_ % 20 == 0)
                behindCount_ = 0;
            procAccumMs_ = 0;
            statsStart_ = now;
        }
    }

    // run commands queued while stopping so callers never block forever
    std::deque<std::function<void()>> rest;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        rest.swap(cmds_);
    }
    for (auto& c : rest)
        c();
    if (hintSession_ != nullptr) {
        APerformanceHint_closeSession(hintSession_);
        hintSession_ = nullptr;
    }
}

bool Engine::waitUntil(Clock::time_point deadline) {
    std::unique_lock<std::mutex> lk(mtx_);
    const bool interrupted = cv_.wait_until(lk, deadline, [this] {
        return stopRequested_ || !cmds_.empty() || frameReady_ || configDirty_;
    });
    return !interrupted;
}

void Engine::releaseFinished(bool waitAll) {
    for (auto& s : slots_) {
        if (!s.pending)
            continue;
        const VkResult r = waitAll ? vkWaitForFences(ctx_.device, 1, &s.fence, VK_TRUE, 2'000'000'000ULL)
                                   : vkGetFenceStatus(ctx_.device, s.fence);
        if (r != VK_SUCCESS && !(waitAll && r != VK_TIMEOUT))
            continue;
        if (s.image != nullptr)
            AImage_delete(s.image);
        s.image = nullptr;
        s.pending = false;
    }
}

Engine::InFlight* Engine::nextSlot() {
    const uint32_t index = slotIndex_++ % static_cast<uint32_t>(slots_.size());
    InFlight& s = slots_[index];
    if (s.pending) {
        if (vkWaitForFences(ctx_.device, 1, &s.fence, VK_TRUE, 2'000'000'000ULL) == VK_TIMEOUT) {
            slotIndex_--; // still in use by the GPU: try the same slot again with the next frame
            return nullptr;
        }
        if (s.image != nullptr)
            AImage_delete(s.image);
        s.image = nullptr;
        s.pending = false;
    }
    if (s.timed && queryPool_ != VK_NULL_HANDLE) {
        // two frames old, normally complete; skipped (not waited for) if not
        uint64_t r[4] = {};
        const VkResult qr = vkGetQueryPoolResults(ctx_.device, queryPool_, index * 2, 2, sizeof(r), r,
            2 * sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (qr == VK_SUCCESS && r[1] != 0 && r[3] != 0 && r[2] >= r[0]) {
            const double ms = static_cast<double>(r[2] - r[0]) * ctx_.caps.timestampPeriod / 1e6;
            if (ms < 1000.0)
                gpuMsEma_ = gpuMsEma_ <= 0 ? ms : gpuMsEma_ + (ms - gpuMsEma_) * 0.1;
        }
        s.timed = false;
    }
    vkResetFences(ctx_.device, 1, &s.fence);
    return &s;
}

void Engine::destroyBackends() {
    if (ctx_.device == VK_NULL_HANDLE)
        return;
    vkQueueWaitIdle(ctx_.queue);
    if (lsfg_.instance) {
        if (lsfg_.context != nullptr)
            lsfg_.instance->closeContext(*lsfg_.context);
        lsfg_.instance.reset();
    }
    lsfg_ = LsfgState{};
    builtin_.interp.reset();
    builtin_ = BuiltinState{};
    destroyHybrid();
    if (zerofg_.interp)
        unlink((filesDir_ + "/zerofg_running").c_str()); // clean shutdown
    zerofg_.interp.reset();
    for (int c = 0; c < 2; c++) {
        zerofg_.history[c].destroy(ctx_.device);
        for (GpuImage& o : zerofg_.out[c])
            o.destroy(ctx_.device);
    }
    zerofg_ = ZeroFgState{};
    ghost_ = GhostState{}; // GhostFrame frees its own images
    if (presenter_) // the upscaler samples these flow fields
        presenter_->setMotion(VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 0);
    gsrFlow_.reset();
    if (setPool_ != VK_NULL_HANDLE)
        vkResetDescriptorPool(ctx_.device, setPool_, 0);
    activeBackend_ = 0;
    frameIndex_ = 0;
    backendW_ = backendH_ = 0;
}

bool Engine::ensureLsfg(uint32_t width, uint32_t height, const Config& cfg, std::string& err) {
    const size_t maxGenerated = static_cast<size_t>(std::clamp(cfg.multiplier, 2, 8) - 1);
    const size_t generated = lsfgGenTarget_ > 0 ? std::min(lsfgGenTarget_, maxGenerated) : maxGenerated;
    if (lsfg_.context != nullptr && lsfg_.width == width && lsfg_.height == height &&
        lsfg_.generated == generated && lsfg_.flowScale == cfg.lsfgFlowScale &&
        lsfg_.perf == cfg.lsfgPerformance && lsfg_.fp16 == cfg.allowFp16 && lsfg_.model4 == cfg.lsfgModel4)
        return true;

    // Same shader set: keep the compiled pipelines, only rebuild the context.
    if (lsfg_.instance && lsfg_.perf == cfg.lsfgPerformance && lsfg_.fp16 == cfg.allowFp16) {
        vkQueueWaitIdle(ctx_.queue);
        if (lsfg_.context != nullptr)
            lsfg_.instance->closeContext(*lsfg_.context);
        lsfg_.context = nullptr;
        lsfg_.sourceSets = {};
        lsfg_.destSets.clear();
        vkResetDescriptorPool(ctx_.device, setPool_, 0);
        try {
            lsfg_.context = &lsfg_.instance->openContext(width, height, cfg.lsfgFlowScale, generated, cfg.lsfgModel4);
        } catch (const std::exception& e) {
            err = e.what();
            destroyBackends();
            return false;
        }
        return finishLsfg(width, height, generated, cfg, err);
    }

    destroyBackends();
    setStatus("Preparing LSFG shaders...");
    try {
        const auto resources = lsfgvk::backend::loadResources(filesDir_ + kShaderCacheName);
        lsfgvk::backend::DeviceFeatures f{};
        f.maxSpirv = ctx_.caps.maxSpirv;
        f.fp16 = ctx_.caps.fp16;
        f.float64 = ctx_.caps.float64;
        f.int64 = ctx_.caps.int64;
        f.int16 = ctx_.caps.int16;
        f.int8 = ctx_.caps.int8;
        f.extFormats = ctx_.caps.extFormats;
        f.readNoFormat = ctx_.caps.readNoFormat;
        f.writeNoFormat = ctx_.caps.writeNoFormat;
        f.storage16 = ctx_.caps.storage16;
        f.uniformStorage16 = ctx_.caps.uniformStorage16;
        f.pushConstant16 = ctx_.caps.pushConstant16;
        f.inputOutput16 = ctx_.caps.inputOutput16;
        f.memoryModel = ctx_.caps.memoryModel;
        f.memoryModelDeviceScope = ctx_.caps.memoryModelDeviceScope;
        f.subgroupCompute = ctx_.caps.subgroupCompute;
        f.subgroupOps = ctx_.caps.subgroupOps;

        // Internal LSFG images: R8 and RGBA16F storage must be supported.
        const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
                                          VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if (!ctx_.formatHas(VK_FORMAT_R8_UNORM, need) ||
            !ctx_.formatHas(VK_FORMAT_R16G16B16A16_SFLOAT, need) ||
            !ctx_.formatHas(VK_FORMAT_R8G8B8A8_UNORM, need)) {
            err = "GPU lacks storage support for R8/RGBA16F images";
            return false;
        }

        lsfg_.instance = std::make_unique<lsfgvk::backend::Instance>(
            ctx_.phys, ctx_.device, ctx_.queue, ctx_.family, f, resources, cfg.allowFp16,
            cfg.lsfgPerformance, cacheDir_ + kLsfgPipelineCacheName);
        lsfg_.context = &lsfg_.instance->openContext(width, height, cfg.lsfgFlowScale, generated, cfg.lsfgModel4);
    } catch (const std::exception& e) {
        lsfg_.instance.reset();
        lsfg_ = LsfgState{};
        err = e.what();
        return false;
    }

    return finishLsfg(width, height, generated, cfg, err);
}

bool Engine::finishLsfg(uint32_t width, uint32_t height, size_t generated, const Config& cfg,
                        std::string& err) {
    const GfxPipelines& gfx = presenter_->gfx();
    for (int i = 0; i < 2; i++) {
        lsfg_.sourceSets[i] = gfx.makeBlitSet(setPool_,
            lsfg_.instance->sourceImage(*lsfg_.context, static_cast<size_t>(i)).view,
            VK_IMAGE_LAYOUT_GENERAL);
    }
    for (size_t i = 0; i < generated; i++) {
        lsfg_.destSets.push_back(gfx.makeBlitSet(setPool_,
            lsfg_.instance->destImage(*lsfg_.context, i).view, VK_IMAGE_LAYOUT_GENERAL));
    }
    const bool setsOk = lsfg_.sourceSets[0] && lsfg_.sourceSets[1] &&
        std::all_of(lsfg_.destSets.begin(), lsfg_.destSets.end(), [](VkDescriptorSet s) { return s != VK_NULL_HANDLE; });
    if (!setsOk) {
        err = "descriptor allocation";
        destroyBackends();
        return false;
    }
    lsfg_.width = width;
    lsfg_.height = height;
    lsfg_.generated = generated;
    lsfg_.flowScale = cfg.lsfgFlowScale;
    lsfg_.perf = cfg.lsfgPerformance;
    lsfg_.fp16 = cfg.allowFp16;
    lsfg_.model4 = cfg.lsfgModel4;
    backendW_ = width;
    backendH_ = height;
    frameIndex_ = 0;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "LSFG %s x%zu (%s, %s)",
                  lsfg_.instance->isLsfg4(*lsfg_.context) ? "4" : "3.1", generated + 1,
                  cfg.lsfgPerformance ? "performance" : "quality",
                  lsfg_.instance->usesFp16() ? "fp16" : "fp32");
    setStatus(buf);
    return true;
}

bool Engine::ensureBuiltin(uint32_t width, uint32_t height, const Config& cfg, std::string& err) {
    if (builtin_.interp && builtin_.interp->width() == width && builtin_.interp->height() == height &&
        builtin_.flowScale == cfg.builtinFlowScale)
        return true;

    destroyBackends();
    auto interp = std::make_unique<FlowInterp>();
    if (!interp->init(ctx_, cache_, width, height, cfg.builtinFlowScale, err))
        return false;
    const GfxPipelines& gfx = presenter_->gfx();
    for (int c = 0; c < 2; c++) {
        builtin_.blitSets[c] = gfx.makeBlitSet(setPool_, interp->history(c).view, VK_IMAGE_LAYOUT_GENERAL);
        builtin_.warpSets[c] = gfx.makeWarpSet(setPool_, interp->history(1 - c).view,
                                               interp->history(c).view, interp->finalFlow(c).view);
        if (!builtin_.blitSets[c] || !builtin_.warpSets[c]) {
            err = "descriptor allocation";
            vkResetDescriptorPool(ctx_.device, setPool_, 0);
            builtin_ = BuiltinState{};
            return false;
        }
    }
    builtin_.interp = std::move(interp);
    builtin_.initRecorded = false;
    builtin_.flowScale = cfg.builtinFlowScale;
    backendW_ = width;
    backendH_ = height;
    frameIndex_ = 0;
    return true;
}

bool Engine::ensureZeroFg(uint32_t width, uint32_t height, std::string& err) {
    if (zerofg_.interp && backendW_ == width && backendH_ == height)
        return true;
    destroyBackends();
    const DeviceCaps& caps = ctx_.caps;
    if (!caps.v13 || !caps.sync2) {
        err = "ZeroFG needs Vulkan 1.3";
        return false;
    }
    zerofg::CreateInfo ci;
    ci.vulkan = {ctx_.instance, ctx_.phys, ctx_.device, vkGetInstanceProcAddr};
    ci.capabilities.effective_api_version = VK_API_VERSION_1_3;
    ci.capabilities.synchronization2_enabled = caps.sync2;
    ci.capabilities.shader_storage_image_extended_formats_enabled = caps.extFormats;
    ci.capabilities.subgroup_size = caps.subgroupSize;
    ci.capabilities.subgroup_min_size = caps.subgroupMinSize;
    ci.capabilities.subgroup_max_size = caps.subgroupMaxSize;
    ci.capabilities.subgroup_supported_stages = caps.subgroupStages;
    ci.capabilities.subgroup_supported_operations = caps.subgroupOps;
    ci.capabilities.shader_float16_supported = ci.capabilities.shader_float16_enabled = caps.fp16;
    ci.frame_context_count = 6; // 3 generated frames x 2 in-flight slots
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(ctx_.phys, &props);
    // Adreno (S25 / 8 Elite): the Modern path's subgroup-shuffle patch shader hung the whole device.
    // Compat uses the shared-memory shader instead: slower, but no subgroup ops.
    const bool qcom = props.vendorID == 0x5143;
    ci.backend = qcom ? zerofg::Backend::kCompat : zerofg::Backend::kAuto;
    LOGI("ZeroFG init %ux%u on %s (vendor 0x%x driver 0x%x api %u.%u) subgroup=%u [%u..%u] ops=0x%x fp16=%d backend=%s",
         width, height, props.deviceName, props.vendorID, props.driverVersion, VK_API_VERSION_MAJOR(props.apiVersion),
         VK_API_VERSION_MINOR(props.apiVersion), caps.subgroupSize, caps.subgroupMinSize, caps.subgroupMaxSize,
         caps.subgroupOps, caps.fp16, qcom ? "compat" : "auto");
    zerofg::Status st{};
    auto interp = zerofg::Interpolator::Create(ci, &st);
    if (interp)
        st = interp->Resize(width, height, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                            static_cast<uint32_t>(effective_.zeroFgFlow));
    LOGI("ZeroFG create/resize: %d (flow level %d)", static_cast<int>(st), effective_.zeroFgFlow);
    if (!interp || st != zerofg::Status::kSuccess) {
        err = st == zerofg::Status::kUnsupported ? "ZeroFG unsupported on this GPU"
                                                 : "ZeroFG error " + std::to_string(static_cast<int>(st));
        return false;
    }
    const GfxPipelines& gfx = presenter_->gfx();
    for (int c = 0; c < 2; c++) {
        if (!zerofg_.history[c].create(ctx_, width, height, VK_FORMAT_R8G8B8A8_UNORM,
                                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, err))
            return false;
        zerofg_.blitSets[c] = gfx.makeBlitSet(setPool_, zerofg_.history[c].view, VK_IMAGE_LAYOUT_GENERAL);
        bool ok = zerofg_.blitSets[c] != VK_NULL_HANDLE;
        for (int k = 0; k < 3 && ok; k++) {
            GpuImage& o = zerofg_.out[c][k];
            if (!o.create(ctx_, width, height, VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                          VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, err))
                return false;
            zerofg_.outSets[c][k] = gfx.makeBlitSet(setPool_, o.view, VK_IMAGE_LAYOUT_GENERAL);
            ok = zerofg_.outSets[c][k] != VK_NULL_HANDLE;
        }
        if (!ok) {
            err = "descriptor allocation";
            return false;
        }
    }
    zerofg_.interp = std::move(interp);
    // crash marker: still there at next app start means ZeroFG took the device down; the app turns it off
    std::ofstream(filesDir_ + "/zerofg_running") << width << 'x' << height << '\n';
    backendW_ = width;
    backendH_ = height;
    frameIndex_ = 0;
    return true;
}

bool Engine::ensureGhost(uint32_t width, uint32_t height, bool pan, std::string& err) {
    if (ghost_.gen && ghost_.gen->pan() == pan && backendW_ == width && backendH_ == height)
        return true;
    destroyBackends();
    auto gen = std::make_unique<GhostFrame>();
    if (!gen->init(ctx_, cache_, width, height, err, pan))
        return false;
    const GfxPipelines& gfx = presenter_->gfx();
    for (int c = 0; c < 2; c++) {
        ghost_.blitSets[c] = gfx.makeBlitSet(setPool_, gen->history(c).view, VK_IMAGE_LAYOUT_GENERAL);
        bool ok = ghost_.blitSets[c] != VK_NULL_HANDLE;
        for (int k = 0; k < GhostFrame::kMaxOut && ok; k++) {
            ghost_.outSets[c][k] = gfx.makeBlitSet(setPool_, gen->out(c, k).view, VK_IMAGE_LAYOUT_GENERAL);
            ok = ghost_.outSets[c][k] != VK_NULL_HANDLE;
        }
        if (!ok) {
            err = "descriptor allocation";
            return false;
        }
    }
    ghost_.gen = std::move(gen);
    backendW_ = width;
    backendH_ = height;
    frameIndex_ = 0;
    return true;
}

bool Engine::ensureBackend(uint32_t width, uint32_t height) {
    const Config& cfg = effective_;
    std::string err;
    if (sessionProcessor_ == Processor::LsfgCpu) {
        // LSFG while the game has GPU headroom; once "protect game FPS" steps in
        // (effective backend Built-in), the CPU takes over the motion search
        const bool haveShaders = fileExists(filesDir_ + kShaderCacheName);
        if (haveShaders && cfg.backend != Backend::Builtin && !lsfgFailed_) {
            if (ensureLsfg(width, height, cfg, err)) {
                activeBackend_ = 1;
                return true;
            }
            lsfgFailed_ = true;
            lsfgError_ = err;
            LOGE("LSFG unavailable: %s", err.c_str());
        }
        if (ensureHybrid(width, height, err)) {
            activeBackend_ = 3;
            const std::string why = !haveShaders ? " (import Lossless.dll for LSFG)"
                                    : lsfgFailed_ ? " (LSFG unavailable: " + lsfgError_ + ")"
                                                  : " (LSFG paused: the game needs the GPU)";
            setStatus("CPU + GPU x" + std::to_string(cfg.multiplier) + why);
            return true;
        }
        activeBackend_ = 0;
        setStatus("CPU + GPU unavailable: " + err);
        return false;
    }
    if (sessionProcessor_ == Processor::Hybrid) {
        if (ensureHybrid(width, height, err)) {
            activeBackend_ = 3;
            setStatus("CPU + GPU x" + std::to_string(cfg.multiplier) +
                      gpuOnlyNote(cfg.backend));
            return true;
        }
        activeBackend_ = 0;
        setStatus("CPU + GPU unavailable: " + err);
        return false;
    }
    if (cfg.backend == Backend::ZeroFg && zerofgError_.empty()) {
        if (ensureZeroFg(width, height, err)) {
            activeBackend_ = 5;
            setStatus("ZeroFG x" + std::to_string(std::clamp(cfg.multiplier, 2, 4)));
            return true;
        }
        zerofgError_ = err;
        LOGE("ZeroFG unavailable: %s", err.c_str());
        destroyBackends(); // drop whatever a failed ensureZeroFg created
    }
    const bool ghostWanted = cfg.backend == Backend::Ghost || cfg.backend == Backend::Extrap || cfg.backend == Backend::Pan;
    if (ghostWanted && ghostError_.empty()) {
        if (ensureGhost(width, height, cfg.backend == Backend::Pan, err)) {
            activeBackend_ = cfg.backend == Backend::Ghost ? 6 : cfg.backend == Backend::Extrap ? 7 : 8;
            setStatus(std::string(cfg.backend == Backend::Ghost    ? "Ghostframe x"
                                  : cfg.backend == Backend::Extrap ? "Extrapolate x"
                                                                   : "Pan x") +
                      std::to_string(std::clamp(cfg.multiplier, 2, 4)));
            return true;
        }
        ghostError_ = err;
        LOGE("Ghostframe unavailable: %s", err.c_str());
        destroyBackends();
    }
    const bool haveShaders = fileExists(filesDir_ + kShaderCacheName);
    const bool wantLsfg = cfg.backend == Backend::Lsfg || (cfg.backend == Backend::Auto && haveShaders);
    if (wantLsfg && !lsfgFailed_) {
        if (!haveShaders) {
            lsfgFailed_ = true;
            lsfgError_ = "Lossless.dll not imported";
        } else if (ensureLsfg(width, height, cfg, err)) {
            activeBackend_ = 1;
            return true;
        } else {
            lsfgFailed_ = true;
            lsfgError_ = err;
            LOGE("LSFG unavailable: %s", err.c_str());
        }
    }
    if (ensureBuiltin(width, height, cfg, err)) {
        activeBackend_ = 2;
        if (cfg.backend == Backend::ZeroFg)
            setStatus("Built-in x" + std::to_string(cfg.multiplier) + " (" + zerofgError_ + ")");
        else if (ghostWanted)
            setStatus("Built-in x" + std::to_string(cfg.multiplier) + " (" + ghostError_ + ")");
        else if (wantLsfg && lsfgFailed_)
            setStatus("Built-in x" + std::to_string(cfg.multiplier) + " (LSFG unavailable: " + lsfgError_ + ")");
        else
            setStatus("Built-in x" + std::to_string(cfg.multiplier));
        return true;
    }
    activeBackend_ = 0;
    setStatus("Frame generation unavailable: " + err);
    return false;
}

void Engine::updateHint(int64_t workNs) {
    if (hintSession_ == nullptr || workNs <= 0)
        return;
    const int64_t target = interval_.ns > 0 ? static_cast<int64_t>(interval_.ns) : 16'666'667;
    if (std::llabs(target - hintTargetNs_) > hintTargetNs_ / 10) {
        hintTargetNs_ = target;
        APerformanceHint_updateTargetWorkDuration(hintSession_, hintTargetNs_);
    }
    APerformanceHint_reportActualWorkDuration(hintSession_, workNs);
}

void Engine::countPresent(VkResult r) {
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
        outCount_++;
    } else if (r == VK_ERROR_DEVICE_LOST) {
        fatal_ = true;
        setStatus("GPU device lost - restart frame generation");
    } else if (r != VK_ERROR_OUT_OF_DATE_KHR && r != VK_TIMEOUT && r != VK_NOT_READY) {
        LOGW("present failed: %d", static_cast<int>(r));
    }
}

void Engine::processFrame() {
    const auto t0 = Clock::now();
    AImage* image = reader_.acquireLatest();
    if (image == nullptr)
        return;
    if (fatal_ || !outputAttached()) {
        AImage_delete(image);
        return;
    }

    // real frame interval
    if (lastArrival_.time_since_epoch().count() != 0) {
        const double dt = static_cast<double>(ns(t0 - lastArrival_));
        interval_.add(dt);
    }
    lastArrival_ = t0;
    // the capture's own clock: t0 also contains our delays
    int64_t frameNs = 0;
    if (AImage_getTimestamp(image, &frameNs) == AMEDIA_OK) {
        if (lastFrameNs_ != 0)
            frameStats_.add(static_cast<double>(frameNs - lastFrameNs_) / 1e6);
        lastFrameNs_ = frameNs;
    }

    if (sessionProcessor_ == Processor::Cpu) {
        processFrameCpu(image);
        return;
    }
    governor();
    zeroFgHeat();
    lsfgBudget();

    AHardwareBuffer* buffer = nullptr;
    if (AImage_getHardwareBuffer(image, &buffer) != AMEDIA_OK || buffer == nullptr) {
        AImage_delete(image);
        return;
    }

    releaseFinished(false);
    if (importer_->size() > 8) {
        vkQueueWaitIdle(ctx_.queue);
        releaseFinished(true);
        importer_->clear();
    }
    std::string err;
    const AhbImporter::Entry* src = importer_->get(buffer, err);
    if (src == nullptr) {
        setStatus("Capture import failed: " + err);
        AImage_delete(image);
        return;
    }
    const bool rgba = src->format == VK_FORMAT_R8G8B8A8_UNORM || src->format == VK_FORMAT_R8G8B8A8_SRGB;
    if (!rgba && !src->blitSource) {
        setStatus("Unsupported capture format " + std::to_string(static_cast<int>(src->format)));
        AImage_delete(image);
        return;
    }
    if (!ensureBackend(src->width, src->height)) {
        AImage_delete(image);
        return;
    }
    const Config& cfg = effective_;
    const bool useLsfg = activeBackend_ == 1;
    const bool hybrid = activeBackend_ == 3;
    const bool zfg = activeBackend_ == 5;
    const bool ghost = activeBackend_ >= 6 && activeBackend_ <= 8;
    const bool extrap = activeBackend_ == 7;
    const bool builtin = !useLsfg && !hybrid && !zfg && !ghost;

    // Output sequence: generated frames, then the real frame. With "adaptive"
    // on, never queue more frames per real frame than the display can show in
    // one real-frame interval (extra frames would only pile up in the
    // swapchain and add latency / judder).
    int64_t vsyncTs = 0, periodNs = 0;
    if (!vsync_.get(vsyncTs, periodNs))
        periodNs = static_cast<int64_t>(1e9 / std::max(1.0F, displayHz_.load()));
    auto displayable = [&](int n) {
        if (!cfg.adaptive || interval_.ns <= 0 || periodNs <= 0)
            return n;
        return std::clamp(static_cast<int>(std::lround(interval_.ns / static_cast<double>(periodNs))), 1, n);
    };

    InFlight* const freeSlot = nextSlot();
    if (freeSlot == nullptr) {
        LOGW("frame dropped: the GPU has been busy for 2 s");
        AImage_delete(image);
        return;
    }
    InFlight& slot = *freeSlot;
    const uint32_t slotIndex = static_cast<uint32_t>(&slot - slots_.data());
    const uint32_t queryBase = slotIndex * 2;
    slot.image = image;

    // CPU + GPU: motion is estimated on the CPU from the captured buffer while
    // the GPU only copies it; the motion grid is uploaded with the frame.
    bool hybridFlow = false;
    if (hybrid) {
        void* ptr = nullptr;
        AHardwareBuffer_Desc desc{};
        AHardwareBuffer_describe(buffer, &desc);
        if (static_cast<uint32_t>(motion_.width()) != src->width ||
            static_cast<uint32_t>(motion_.height()) != src->height)
            motion_.setup(static_cast<int>(src->width), static_cast<int>(src->height), 16);
        if (AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, nullptr, &ptr) == 0 && ptr) {
            motion_.push(static_cast<const uint8_t*>(ptr), static_cast<int>(desc.stride), *pool_);
            AHardwareBuffer_unlock(buffer, nullptr);
            if (motion_.ready()) {
                motion_.estimate(*pool_);
                const cpu::Field& f = motion_.field();
                auto* out = static_cast<uint16_t*>(hybrid_.mapped[slotIndex]);
                const float inv = 1.0F / static_cast<float>(f.cell); // grid texels
                // scene change: the same rule as the GPU path (scene.comp)
                size_t bad = 0;
                for (float c : f.cost) bad += c > 0.06F ? 1 : 0;
                const float share = f.cost.empty() ? 0.0F : static_cast<float>(bad) / static_cast<float>(f.cost.size());
                const float x = std::clamp((share - 0.35F) / (0.6F - 0.35F), 0.0F, 1.0F);
                const uint16_t conf = cpu::toHalf(1.0F - x * x * (3.0F - 2.0F * x));
                for (size_t k = 0; k < f.dx.size(); k++) {
                    out[k * 4 + 0] = cpu::toHalf(f.dx[k] * inv);
                    out[k * 4 + 1] = cpu::toHalf(f.dy[k] * inv);
                    out[k * 4 + 2] = cpu::toHalf(f.cost[k]);
                    out[k * 4 + 3] = conf;
                }
                hybridFlow = true;
            }
        }
    }

    // GSR 2 reprojects its history with motion: the built-in and CPU + GPU generators
    // have a flow field already, the others get a small one of their own (1/4 scale)
    const bool gsr = cfg.upscaler == 4;
    const bool ownFlow = gsr && !builtin && !hybrid;
    if (ownFlow && (!gsrFlow_ || gsrFlow_->width() != backendW_ || gsrFlow_->height() != backendH_)) {
        presenter_->setMotion(VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 0);
        gsrFlow_.reset();
        auto f = std::make_unique<FlowInterp>();
        std::string ferr;
        if (f->init(ctx_, cache_, backendW_, backendH_, 0.25F, ferr)) {
            gsrFlow_ = std::move(f);
            gsrFlowInit_ = false;
        } else if (!gsrFlowWarned_) {
            LOGW("GSR 2 motion off: %s", ferr.c_str());
            gsrFlowWarned_ = true;
        }
    } else if (!ownFlow && gsrFlow_) {
        presenter_->setMotion(VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 0);
        gsrFlow_.reset();
    }
    if (gsr) {
        if (builtin) {
            const VkExtent2D fe = builtin_.interp->flowExtent();
            presenter_->setMotion(builtin_.interp->finalFlow(0).view, builtin_.interp->finalFlow(1).view,
                                  fe.width, fe.height);
        } else if (hybrid) {
            presenter_->setMotion(hybrid_.flow[0].view, hybrid_.flow[1].view, hybrid_.flow[0].width,
                                  hybrid_.flow[0].height);
        } else if (gsrFlow_) {
            const VkExtent2D fe = gsrFlow_->flowExtent();
            presenter_->setMotion(gsrFlow_->finalFlow(0).view, gsrFlow_->finalFlow(1).view, fe.width,
                                  fe.height);
        }
    }

    VkCommandBuffer cmd = slot.cmd;
    const VkCommandBufferBeginInfo bi{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &bi);
    if (queryPool_ != VK_NULL_HANDLE) {
        vkCmdResetQueryPool(cmd, queryPool_, queryBase, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queryPool_, queryBase);
    }

    const int cur = static_cast<int>(frameIndex_ & 1);
    if (builtin && !builtin_.initRecorded) {
        builtin_.interp->recordInit(cmd);
        builtin_.initRecorded = true;
    }
    if (hybrid && !hybrid_.initRecorded) {
        for (int c = 0; c < 2; c++) {
            imageBarrier(cmd, hybrid_.history[c].image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                         VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_ACCESS_TRANSFER_WRITE_BIT);
            imageBarrier(cmd, hybrid_.flow[c].image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                         VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_ACCESS_TRANSFER_WRITE_BIT);
        }
        hybrid_.initRecorded = true;
    }
    if (zfg && !zerofg_.initRecorded) {
        for (int c = 0; c < 2; c++) {
            imageBarrier(cmd, zerofg_.history[c].image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                         VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_ACCESS_TRANSFER_WRITE_BIT);
            for (const GpuImage& o : zerofg_.out[c])
                imageBarrier(cmd, o.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_ACCESS_SHADER_WRITE_BIT);
        }
        zerofg_.initRecorded = true;
    }
    if (gsrFlow_ && !gsrFlowInit_) {
        gsrFlow_->recordInit(cmd);
        gsrFlowInit_ = true;
    }
    if (ghost && !ghost_.initRecorded) {
        ghost_.gen->recordInit(cmd);
        ghost_.initRecorded = true;
    }
    VkImage dst = useLsfg ? lsfg_.instance->sourceImage(*lsfg_.context, frameIndex_).image
                : zfg ? zerofg_.history[cur].image
                : ghost ? ghost_.gen->history(cur).image
                : hybrid ? hybrid_.history[cur].image
                         : builtin_.interp->history(cur).image;

    // previous reads/writes of the destination must finish before the copy
    memoryBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                  VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
                      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    // acquire the capture buffer from the producer (foreign queue)
    imageBarrier(cmd, src->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                 VK_ACCESS_TRANSFER_READ_BIT, VK_QUEUE_FAMILY_FOREIGN_EXT, ctx_.family);
    for (VkImage to : {dst, gsrFlow_ ? gsrFlow_->history(cur).image : VK_NULL_HANDLE}) {
        if (to == VK_NULL_HANDLE)
            continue;
        if (rgba) {
            const VkImageCopy region{
                .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .extent = {src->width, src->height, 1},
            };
            vkCmdCopyImage(cmd, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to,
                           VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        } else {
            // other channel orders (e.g. BGRA): convert with a blit
            const VkImageBlit region{
                .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .srcOffsets = {{0, 0, 0}, {static_cast<int32_t>(src->width), static_cast<int32_t>(src->height), 1}},
                .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .dstOffsets = {{0, 0, 0}, {static_cast<int32_t>(src->width), static_cast<int32_t>(src->height), 1}},
            };
            vkCmdBlitImage(cmd, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to,
                           VK_IMAGE_LAYOUT_GENERAL, 1, &region, VK_FILTER_NEAREST);
        }
    }
    if (hybridFlow) {
        const cpu::Field& f = motion_.field();
        const VkBufferImageCopy up{
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageExtent = {static_cast<uint32_t>(f.w), static_cast<uint32_t>(f.h), 1},
        };
        vkCmdCopyBufferToImage(cmd, hybrid_.staging[slotIndex], hybrid_.flow[cur].image,
                               VK_IMAGE_LAYOUT_GENERAL, 1, &up);
    }
    memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                  VK_ACCESS_SHADER_READ_BIT);
    if (builtin)
        builtin_.interp->recordAnalysis(cmd, cur, frameIndex_ > 0);
    if (gsrFlow_)
        gsrFlow_->recordAnalysis(cmd, cur, frameIndex_ > 0);
    int ghostFrames = 0;
    if (ghost) {
        const bool gen = !cfg.bypass && frameIndex_ >= 1;
        ghost_.gen->recordMotion(cmd, cur, gen);
        if (gen) {
            // interpolate at k/n between the last two frames, or push the newest one k/n frames ahead
            const int n = displayable(std::clamp(cfg.multiplier, 2, GhostFrame::kMaxOut + 1));
            for (int k = 1; k < n; k++)
                ghost_.gen->recordCompose(cmd, cur, static_cast<int>(slotIndex), k - 1,
                                          static_cast<float>(k) / static_cast<float>(n), extrap);
            ghostFrames = n - 1;
            memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        }
    }
    int zfgFrames = 0; // generated frames recorded this frame
    if (zfg && !cfg.bypass && frameIndex_ >= 1) {
        const int n = displayable(std::clamp(cfg.multiplier, 2, 4));
        auto zimg = [&](const GpuImage& g, VkImageUsageFlags usage, uint64_t seq) {
            zerofg::Image z;
            z.image = g.image;
            z.view = g.view;
            z.layout = VK_IMAGE_LAYOUT_GENERAL;
            z.format = g.format;
            z.width = g.width;
            z.height = g.height;
            z.usage = usage;
            z.sequence = seq;
            return z;
        };
        const VkImageUsageFlags hu = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        const VkImageUsageFlags ou = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        for (int k = 1; k < n; k++) {
            const zerofg::Status st = zerofg_.interp->Interpolate(
                cmd, slotIndex * 3 + static_cast<uint32_t>(k - 1), zimg(zerofg_.history[1 - cur], hu, frameIndex_),
                zimg(zerofg_.history[cur], hu, frameIndex_ + 1), static_cast<float>(k) / static_cast<float>(n),
                zimg(zerofg_.out[slotIndex][k - 1], ou, 0));
            if (st != zerofg::Status::kSuccess) {
                // fall back to the built-in generator from the next frame
                zerofgError_ = "ZeroFG error " + std::to_string(static_cast<int>(st));
                LOGE("%s", zerofgError_.c_str());
                break;
            }
            zfgFrames = k;
        }
        memoryBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    if (!useLsfg && queryPool_ != VK_NULL_HANDLE)
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queryPool_, queryBase + 1);
    vkEndCommandBuffer(cmd);

    const VkSubmitInfo si{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
                          .pCommandBuffers = &cmd};
    VkResult r = vkQueueSubmit(ctx_.queue, 1, &si, slot.fence);
    if (zfgFrames > 0 && zfgLogged_ < 5) // first few ZeroFG frames: the last line before a hang shows how far it got
        LOGI("ZeroFG frame %u: %d generated, submit=%d", zfgLogged_++, zfgFrames, static_cast<int>(r));
    else if (r != VK_SUCCESS)
        LOGE("vkQueueSubmit failed: %d", static_cast<int>(r));
    if (r != VK_SUCCESS) {
        // nothing was submitted: return the frame now
        AImage_delete(slot.image);
        slot.image = nullptr;
        if (r == VK_ERROR_DEVICE_LOST) {
            fatal_ = true;
            setStatus("GPU device lost - restart frame generation");
        }
        return;
    }
    slot.pending = true;
    slot.timed = queryPool_ != VK_NULL_HANDLE && !useLsfg;

    if (useLsfg) {
        // the display can't show a generated frame (game near the refresh rate, or bypass): make none.
        // Pause after 1 s of that, resume at once.
        const bool idle = cfg.bypass || displayable(static_cast<int>(lsfg_.destSets.size()) + 1) <= 1;
        const auto nowIdle = Clock::now();
        if (lsfgLate_.active(nowIdle)) {
            lsfgIdleSince_ = {};
            lsfgSkip_ = true;
        } else if (!idle) {
            lsfgIdleSince_ = {};
            lsfgSkip_ = false;
        } else if (lsfgIdleSince_.time_since_epoch().count() == 0) {
            lsfgIdleSince_ = nowIdle;
        } else if (nowIdle - lsfgIdleSince_ > std::chrono::seconds(1)) {
            lsfgSkip_ = true;
        }
        try {
            if (lsfgSkip_) {
                lsfg_.instance->skipFrame(*lsfg_.context); // keeps the source parity in step
                lsfgRun_ = 0;
            } else {
                lsfg_.instance->scheduleFrames(*lsfg_.context);
                lsfgRun_++;
            }
        } catch (const lsfgvk::backend::timeout_error&) {
            // the game has the GPU to itself; LSFG is fine, so pause it instead of rebuilding another generator
            lsfg_.instance->skipFrame(*lsfg_.context);
            lsfgRun_ = 0;
            lsfgSkip_ = true;
            pauseLsfg();
        } catch (const std::exception& e) {
            LOGE("LSFG failed: %s", e.what());
            lsfgFailed_ = true;
            lsfgError_ = e.what();
            destroyBackends();
            return;
        }
        if (queryPool_ != VK_NULL_HANDLE) {
            // close the timing after the last LSFG pass (same queue, submission order)
            const VkSubmitInfo esi{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
                                   .pCommandBuffers = &slot.endCmd};
            slot.timed = vkQueueSubmit(ctx_.queue, 1, &esi, VK_NULL_HANDLE) == VK_SUCCESS;
        }
    }


    if (useLsfg && cfg.adaptive && interval_.ns > 0) {
        // Generate only as many frames as the display can show; change the
        // context only after the need has been stable for 1.5 s.
        const size_t want = static_cast<size_t>(std::max(1, displayable(std::clamp(cfg.multiplier, 2, 8)) - 1));
        const auto now = Clock::now();
        if (want == lsfg_.generated) {
            genCandidate_ = 0;
        } else if (want != genCandidate_) {
            genCandidate_ = want;
            genCandidateSince_ = now;
        } else if (now - genCandidateSince_ > std::chrono::milliseconds(1500)) {
            lsfgGenTarget_ = want; // applied by ensureLsfg on the next frame
            genCandidate_ = 0;
        }
    }

    std::vector<Presenter::Draw>& draws = draws_;
    draws.clear();
    const uint32_t w = backendW_, h = backendH_;
    // the first frame generated after a skip reads stale history (host test: the second is clean)
    if (!cfg.bypass && useLsfg && frameIndex_ >= 3 && lsfgRun_ >= 2) {
        // LSFG generated frame i sits at t = (i + 1) / n; pick m evenly spaced ones
        const int n = static_cast<int>(lsfg_.destSets.size()) + 1;
        const int m = displayable(n);
        for (int j = 1; j < m; j++) {
            const int k = static_cast<int>(std::lround(static_cast<double>(j) * n / m)); // 1..n-1
            if (k >= 1 && k < n)
                draws.push_back({.warp = false, .set = lsfg_.destSets[static_cast<size_t>(k - 1)],
                                 .contentW = w, .contentH = h});
        }
    } else if (!cfg.bypass && hybrid && hybridFlow && frameIndex_ >= 1) {
        const int n = displayable(std::clamp(cfg.multiplier, 2, 8));
        const cpu::Field& f = motion_.field();
        for (int k = 1; k < n; k++) {
            draws.push_back({.warp = true, .set = hybrid_.warpSets[cur],
                             .t = static_cast<float>(k) / static_cast<float>(n),
                             .flowW = static_cast<float>(f.w), .flowH = static_cast<float>(f.h),
                             .contentW = w, .contentH = h});
        }
    } else if (zfg) {
        for (int k = 0; k < zfgFrames; k++)
            draws.push_back({.warp = false, .set = zerofg_.outSets[slotIndex][k], .contentW = w, .contentH = h});
    } else if (ghost && !extrap) {
        for (int k = 0; k < ghostFrames; k++)
            draws.push_back({.warp = false, .set = ghost_.outSets[slotIndex][k], .contentW = w, .contentH = h});
    } else if (!cfg.bypass && builtin && frameIndex_ >= 1) {
        const int n = displayable(std::clamp(cfg.multiplier, 2, 8));
        const VkExtent2D fe = builtin_.interp->flowExtent();
        for (int k = 1; k < n; k++) {
            draws.push_back({.warp = true, .set = builtin_.warpSets[cur],
                             .t = static_cast<float>(k) / static_cast<float>(n),
                             .flowW = static_cast<float>(fe.width), .flowH = static_cast<float>(fe.height),
                             .contentW = w, .contentH = h});
        }
    }
    const VkDescriptorSet realSet = useLsfg ? lsfg_.sourceSets[frameIndex_ & 1]
                                    : zfg    ? zerofg_.blitSets[cur]
                                    : ghost  ? ghost_.blitSets[cur]
                                    : hybrid ? hybrid_.blitSets[cur]
                                             : builtin_.blitSets[cur];
    draws.push_back({.warp = false, .set = realSet, .contentW = w, .contentH = h});
    if (extrap) // the real frame goes out at once, the predicted ones after it: no frame is held back
        for (int k = 0; k < ghostFrames; k++)
            draws.push_back({.warp = false, .set = ghost_.outSets[slotIndex][k], .contentW = w, .contentH = h});
    if (gsr) { // every presented frame moves 1/n of the way from the last real frame to this one
        const int flowIdx = (builtin || gsrFlow_ || (hybrid && hybridFlow)) ? cur : -1;
        for (Presenter::Draw& d : draws) {
            d.flowIdx = flowIdx;
            d.motionStep = 1.0F / static_cast<float>(draws.size());
        }
    }
    frameIndex_++;

    {
        std::lock_guard<std::mutex> lk(statsMtx_);
        stats_.multiplier = static_cast<int32_t>(draws.size());
    }
    const int64_t workNs = ns(Clock::now() - t0);
    realCount_++;
    procAccumMs_ += static_cast<double>(workNs) / 1e6;
    updateHint(workNs);

    pace(draws.size(), [&](size_t i) { return presenter_->present(draws[i]); }, extrap ? 0 : draws.size() - 1);
}

void Engine::processFrameCpu(AImage* image) {
    const auto t0 = Clock::now();
    const Config& cfg = effective_;
    AHardwareBuffer* buffer = nullptr;
    if (AImage_getHardwareBuffer(image, &buffer) != AMEDIA_OK || buffer == nullptr) {
        AImage_delete(image);
        return;
    }
    AHardwareBuffer_Desc desc{};
    AHardwareBuffer_describe(buffer, &desc);
    const bool rgba = desc.format == AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM ||
                      desc.format == AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM;
    if (!rgba) {
        setStatus("CPU: unsupported capture format " + std::to_string(desc.format));
        AImage_delete(image);
        return;
    }
    const uint32_t w = desc.width, h = desc.height;
    if (w != cpuW_ || h != cpuH_) {
        for (auto& f : cpuFrames_)
            f.assign(static_cast<size_t>(w) * h * 4, 0);
        motion_.setup(static_cast<int>(w), static_cast<int>(h), 16);
        cpuW_ = w;
        cpuH_ = h;
        frameIndex_ = 0;
    }
    void* ptr = nullptr;
    if (AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, nullptr, &ptr) != 0 || !ptr) {
        setStatus("CPU: could not read the captured frame");
        AImage_delete(image);
        return;
    }
    // own copy of the frame (cached memory), then the capture buffer goes straight back
    cpuCur_ ^= 1;
    cpu::copy(static_cast<const uint8_t*>(ptr), static_cast<int>(desc.stride), static_cast<int>(w),
              static_cast<int>(h), cpuFrames_[cpuCur_].data(), static_cast<int>(w), *pool_);
    AHardwareBuffer_unlock(buffer, nullptr);
    AImage_delete(image);
    motion_.push(cpuFrames_[cpuCur_].data(), static_cast<int>(w), *pool_);
    const bool haveMotion = motion_.ready();
    if (haveMotion)
        motion_.estimate(*pool_);
    activeBackend_ = 4;
    backendW_ = w;
    backendH_ = h;
    setStatus("CPU x" + std::to_string(cfg.multiplier) +
              gpuOnlyNote(cfg.backend));

    int64_t vsyncTs = 0, periodNs = 0;
    if (!vsync_.get(vsyncTs, periodNs))
        periodNs = static_cast<int64_t>(1e9 / std::max(1.0F, displayHz_.load()));
    int n = std::clamp(cfg.multiplier, 2, 8);
    if (cfg.adaptive && interval_.ns > 0 && periodNs > 0)
        n = std::clamp(static_cast<int>(std::lround(interval_.ns / static_cast<double>(periodNs))), 1, n);
    std::vector<float> times;
    if (!cfg.bypass && haveMotion && frameIndex_ >= 1) {
        for (int k = 1; k < n; k++)
            times.push_back(static_cast<float>(k) / static_cast<float>(n));
    }
    times.push_back(1.0F); // the real frame
    frameIndex_++;
    {
        std::lock_guard<std::mutex> lk(statsMtx_);
        stats_.multiplier = static_cast<int32_t>(times.size());
    }
    const int64_t workNs = ns(Clock::now() - t0);
    realCount_++;
    procAccumMs_ += static_cast<double>(workNs) / 1e6;
    updateHint(workNs);

    const uint8_t* prevFrame = cpuFrames_[cpuCur_ ^ 1].data();
    const uint8_t* curFrame = cpuFrames_[cpuCur_].data();
    const int iw = static_cast<int>(w), ih = static_cast<int>(h);
    pace(times.size(), [&](size_t i) {
        const float t = times[i];
        return cpuOut_.present(iw, ih, [&](uint8_t* out, int stride) {
            if (t >= 1.0F)
                cpu::copy(curFrame, iw, iw, ih, out, stride, *pool_);
            else
                cpu::warp(prevFrame, iw, curFrame, iw, iw, ih, motion_.field(), t, out, stride, *pool_);
        });
    }, times.size() - 1);
}

void Engine::pace(size_t count, const std::function<VkResult(size_t)>& presentAt, size_t realIndex) {
    const Config& cfg = effective_;
    if (count == 0)
        return;
    bool behind = false;
    if (count > 1) {
        std::lock_guard<std::mutex> lk(mtx_);
        behind = frameReady_;
    }
    if (behind) {
        // processing already took the whole frame interval (the GPU is behind): the generated
        // frames are stale and the loop below would show one of them and drop the real frame
        behindCount_++;
        lsfgBehind_++;
        countPresent(presentAt(realIndex));
        return;
    }
    countPresent(presentAt(0));
    if (count == 1 || fatal_)
        return;

    int64_t vsyncTs = 0, periodNs = 0;
    const bool haveVsync = vsync_.get(vsyncTs, periodNs);
    if (!haveVsync)
        periodNs = static_cast<int64_t>(1e9 / std::max(1.0F, displayHz_.load()));
    const double n = static_cast<double>(count);
    const double interval = interval_.ns > 0 ? interval_.ns : static_cast<double>(periodNs) * n;
    const double spacing = std::max(interval / n, static_cast<double>(periodNs) * 0.9);

    const auto start = Clock::now();
    const int64_t startNs = ns(start.time_since_epoch());
    int64_t lastSubmitNs = startNs;
    for (size_t k = 1; k < count; k++) {
        int64_t target = startNs + static_cast<int64_t>(spacing * static_cast<double>(k));
        if (cfg.vsyncAlign && haveVsync && periodNs > 0) {
            // submit mid-way between vsyncs so each frame lands on its own vsync
            const int64_t m = (target - vsyncTs) / periodNs;
            int64_t aligned = vsyncTs + m * periodNs + periodNs / 2;
            if (aligned < lastSubmitNs + periodNs * 3 / 4)
                aligned += periodNs;
            target = aligned;
        }
        const auto deadline = start + std::chrono::nanoseconds(target - startNs);
        if (deadline > Clock::now() && !waitUntil(deadline))
            return; // a newer real frame (or a command) is waiting: drop the rest
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (frameReady_ || stopRequested_ || !cmds_.empty())
                return;
        }
        lastSubmitNs = ns(Clock::now().time_since_epoch());
        countPresent(presentAt(k));
        if (fatal_)
            return;
    }
}

// --- CPU output --------------------------------------------------------------------

void Engine::CpuPresenter::attach(ANativeWindow* window) {
    detach();
    window_ = window;
    ANativeWindow_acquire(window_);
    width_ = height_ = 0;
}

void Engine::CpuPresenter::detach() {
    if (window_ != nullptr)
        ANativeWindow_release(window_);
    window_ = nullptr;
}

VkResult Engine::CpuPresenter::present(int width, int height, const std::function<void(uint8_t*, int)>& fill) {
    if (window_ == nullptr)
        return VK_ERROR_OUT_OF_DATE_KHR;
    if (width != width_ || height != height_) {
        // buffers at the capture size; the compositor scales them to the window
        if (ANativeWindow_setBuffersGeometry(window_, width, height, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM) != 0)
            return VK_ERROR_OUT_OF_DATE_KHR;
        width_ = width;
        height_ = height;
    }
    ANativeWindow_Buffer buf{};
    if (ANativeWindow_lock(window_, &buf, nullptr) != 0)
        return VK_ERROR_OUT_OF_DATE_KHR;
    const bool ok = buf.bits != nullptr && buf.width >= width && buf.height >= height &&
                    (buf.format == AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM ||
                     buf.format == AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM);
    if (ok)
        fill(static_cast<uint8_t*>(buf.bits), buf.stride);
    ANativeWindow_unlockAndPost(window_);
    return ok ? VK_SUCCESS : VK_ERROR_OUT_OF_DATE_KHR;
}

bool Engine::outputAttached() const {
    return sessionProcessor_ == Processor::Cpu ? cpuOut_.attached() : presenter_->attached();
}

// --- CPU + GPU resources ----------------------------------------------------------------

bool Engine::ensureHybrid(uint32_t width, uint32_t height, std::string& err) {
    const int gw = static_cast<int>((width + 15) / 16), gh = static_cast<int>((height + 15) / 16);
    if (hybrid_.valid() && hybrid_.width == width && hybrid_.height == height)
        return true;
    destroyBackends();
    const VkImageUsageFlags u = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    for (int c = 0; c < 2; c++) {
        if (!hybrid_.history[c].create(ctx_, width, height, VK_FORMAT_R8G8B8A8_UNORM, u, err) ||
            !hybrid_.flow[c].create(ctx_, static_cast<uint32_t>(gw), static_cast<uint32_t>(gh),
                                    VK_FORMAT_R16G16B16A16_SFLOAT, u, err)) {
            destroyHybrid();
            return false;
        }
        const VkBufferCreateInfo bci{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = static_cast<VkDeviceSize>(gw) * gh * 8,
            .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        };
        if (vkCreateBuffer(ctx_.device, &bci, nullptr, &hybrid_.staging[c]) != VK_SUCCESS) {
            err = "staging buffer";
            destroyHybrid();
            return false;
        }
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(ctx_.device, hybrid_.staging[c], &req);
        const int32_t type = ctx_.findMemoryType(req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        const VkMemoryAllocateInfo mai{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                       .allocationSize = req.size,
                                       .memoryTypeIndex = static_cast<uint32_t>(type)};
        if (type < 0 || vkAllocateMemory(ctx_.device, &mai, nullptr, &hybrid_.stagingMem[c]) != VK_SUCCESS ||
            vkBindBufferMemory(ctx_.device, hybrid_.staging[c], hybrid_.stagingMem[c], 0) != VK_SUCCESS ||
            vkMapMemory(ctx_.device, hybrid_.stagingMem[c], 0, VK_WHOLE_SIZE, 0, &hybrid_.mapped[c]) != VK_SUCCESS) {
            err = "staging memory";
            destroyHybrid();
            return false;
        }
    }
    const GfxPipelines& gfx = presenter_->gfx();
    for (int c = 0; c < 2; c++) {
        hybrid_.blitSets[c] = gfx.makeBlitSet(setPool_, hybrid_.history[c].view, VK_IMAGE_LAYOUT_GENERAL);
        hybrid_.warpSets[c] = gfx.makeWarpSet(setPool_, hybrid_.history[1 - c].view, hybrid_.history[c].view,
                                              hybrid_.flow[c].view);
        if (!hybrid_.blitSets[c] || !hybrid_.warpSets[c]) {
            err = "descriptor allocation";
            destroyHybrid();
            return false;
        }
    }
    hybrid_.width = width;
    hybrid_.height = height;
    hybrid_.initRecorded = false;
    motion_.setup(static_cast<int>(width), static_cast<int>(height), 16);
    backendW_ = width;
    backendH_ = height;
    frameIndex_ = 0;
    return true;
}

void Engine::destroyHybrid() {
    if (ctx_.device == VK_NULL_HANDLE)
        return;
    for (int c = 0; c < 2; c++) {
        hybrid_.history[c].destroy(ctx_.device);
        hybrid_.flow[c].destroy(ctx_.device);
        if (hybrid_.mapped[c] != nullptr) vkUnmapMemory(ctx_.device, hybrid_.stagingMem[c]);
        if (hybrid_.staging[c]) vkDestroyBuffer(ctx_.device, hybrid_.staging[c], nullptr);
        if (hybrid_.stagingMem[c]) vkFreeMemory(ctx_.device, hybrid_.stagingMem[c], nullptr);
    }
    hybrid_ = HybridState{};
}

// --- protect game FPS --------------------------------------------------------------------

namespace {
constexpr int kMaxProtectLevel = 4;
constexpr double kLowFps = 24.0;     ///< below this the game is struggling
constexpr double kComfortFps = 36.0; ///< above this, try giving quality back
} // namespace

void Engine::updateEffective() {
    Config eff = active_;
    const int l = active_.protectGame ? protectLevel_ : 0;
    if (l >= 1) { // lighter shaders and motion search
        eff.lsfgModel4 = false; // LSFG 4 costs ~2.5x the GPU time of 3.1
        eff.lsfgPerformance = true;
        eff.lsfgFlowScale = std::min(eff.lsfgFlowScale, 0.5F);
        eff.builtinFlowScale = std::min(eff.builtinFlowScale, 0.15F);
    }
    if (l >= 2) { // smallest LSFG flow, one generated frame
        eff.lsfgFlowScale = 0.25F;
        eff.multiplier = std::min(eff.multiplier, 2);
    }
    if (l >= 1 && sessionProcessor_ == Processor::LsfgCpu)
        eff.backend = Backend::Builtin; // first step: the CPU takes over the motion search
    if (eff.zeroFgFlow == 0 && zeroFgHot_)
        eff.zeroFgFlow = 3;
    // the full-resolution generators have no setting light enough to free the game (ZeroFG's smallest flow
    // saves about a fifth): the first step is the built-in one
    const bool fullRes = eff.backend == Backend::ZeroFg || eff.backend == Backend::Ghost || eff.backend == Backend::Extrap;
    if (fullRes && l >= 1)
        fullResDemoted_ = true;
    // once dropped, stay on built-in until the settings change: each rebuild recompiles its pipelines
    // mid-game, so bouncing back every holdTime_ stalls the game again and again
    if (fullRes && fullResDemoted_)
        eff.backend = Backend::Builtin;
    if (l >= 3) { // the built-in generator is much cheaper than LSFG; plain bilinear scaling
        eff.backend = Backend::Builtin;
        eff.upscaler = 0;
        eff.aa = 0;
    }
    if (l >= 4) // last resort: show the game's own frames only
        eff.bypass = true;

    // LSFG GPU budget (lsfgBudget): shrink the flow first, drop model 4 only when even 35 % flow is late
    if (lsfgStep_ >= 1)
        eff.lsfgFlowScale = std::min(eff.lsfgFlowScale, 0.5F);
    if (lsfgStep_ >= 2)
        eff.lsfgFlowScale = std::min(eff.lsfgFlowScale, 0.35F);
    if (lsfgStep_ >= 3)
        eff.lsfgModel4 = false;

    const Config& o = effective_;
    const bool rebuild = eff.backend != o.backend || eff.multiplier != o.multiplier ||
                         eff.lsfgFlowScale != o.lsfgFlowScale || eff.lsfgPerformance != o.lsfgPerformance ||
                         eff.lsfgModel4 != o.lsfgModel4 ||
                         (eff.backend == Backend::ZeroFg && eff.zeroFgFlow != o.zeroFgFlow) ||
                         eff.allowFp16 != o.allowFp16 || eff.builtinFlowScale != o.builtinFlowScale;
    if (rebuild && (sessionProcessor_ == Processor::Gpu || sessionProcessor_ == Processor::LsfgCpu)) {
        // LSFG staying LSFG: ensureLsfg swaps only the context and keeps the compiled pipelines
        // (destroying them made every protect step recompile everything mid-game)
        if (activeBackend_ != 1 || eff.backend != o.backend)
            destroyBackends();
        lsfgGenTarget_ = 0;
        genCandidate_ = 0;
    }
    effective_ = eff;
    if (presenter_)
        presenter_->setUpscale(eff.upscaler, eff.aa, eff.sharpness, eff.vibrance);
}

void Engine::setProtectLevel(int level) {
    level = std::clamp(level, 0, kMaxProtectLevel);
    if (level == protectLevel_)
        return;
    LOGI("protect game FPS: level %d -> %d (game %.1f fps, FrameGen GPU %.1f ms)", protectLevel_, level,
         interval_.ns > 0 ? 1e9 / interval_.ns : 0.0, gpuMsEma_);
    protectLevel_ = level;
    levelChangedAt_ = Clock::now();
    updateEffective();
}

/// Watches the game's own frame rate. When it is low and FrameGen takes a
/// noticeable share of the GPU, ease off one step and check whether the game
/// sped up; undo steps that didn't help (the game is limited by something
/// else, e.g. the CPU) and give quality back once the game has headroom.
void Engine::governor() {
    if (!active_.protectGame || interval_.ns <= 0) {
        probing_ = false;
        if (protectLevel_ != 0)
            setProtectLevel(0);
        return;
    }
    const auto now = Clock::now();
    const double fps = 1e9 / interval_.ns;
    const double gpuShare = gpuMsEma_ / (interval_.ns / 1e6);

    if (probing_) {
        if (now - levelChangedAt_ < std::chrono::seconds(3))
            return;
        probing_ = false;
        if (fps < probeBaseFps_ * 1.12 && fps < kComfortFps) {
            // easing off did not speed the game up: it was not our fault
            setProtectLevel(protectLevel_ - 1);
            quietUntil_ = now + std::chrono::seconds(60);
        }
        return;
    }
    if (fps < kLowFps) {
        if (activeBackend_ == 1 && lsfgSkip_) { // LSFG is not running: nothing to ease off
            lowSince_ = {};
            return;
        }
        if (lowSince_.time_since_epoch().count() == 0)
            lowSince_ = now;
        // gave quality back and the game dropped again: return to the safer level, wait longer
        if (recoverWatchUntil_ > now && protectLevel_ < kMaxProtectLevel) {
            recoverWatchUntil_ = {};
            holdTime_ = std::min(holdTime_ * 2, std::chrono::seconds(300));
            setProtectLevel(protectLevel_ + 1);
            return;
        }
        if (now - lowSince_ > std::chrono::milliseconds(1500) && now > quietUntil_ &&
            protectLevel_ < kMaxProtectLevel && (gpuShare > 0.08 || gpuMsEma_ <= 0) &&
            now - levelChangedAt_ > std::chrono::seconds(2)) {
            probeBaseFps_ = fps;
            probing_ = true;
            setProtectLevel(protectLevel_ + 1);
        }
        return;
    }
    lowSince_ = {};
    if (protectLevel_ > 0 && fps > kComfortFps && now - levelChangedAt_ > holdTime_) {
        recoverWatchUntil_ = now + std::chrono::seconds(6);
        setProtectLevel(protectLevel_ - 1);
    }
}

/// ZeroFG with automatic flow: the smallest motion search while Android reports moderate throttling or
/// worse. Each change rebuilds the pipelines, so a change holds for at least a minute.
void Engine::zeroFgHeat() {
    const auto now = Clock::now();
    if (activeBackend_ != 5 || active_.zeroFgFlow != 0 || now < heatCheckAt_)
        return;
    heatCheckAt_ = now + std::chrono::seconds(5);
    if (thermal_ == nullptr && (thermal_ = AThermal_acquireManager()) == nullptr)
        return;
    const AThermalStatus status = AThermal_getCurrentThermalStatus(thermal_);
    const bool hot = status >= ATHERMAL_STATUS_MODERATE;
    if (status == ATHERMAL_STATUS_ERROR || hot == zeroFgHot_)
        return;
    LOGI("ZeroFG flow: thermal status %d, %s", static_cast<int>(status), hot ? "easing down" : "back to normal");
    zeroFgHot_ = hot;
    heatCheckAt_ = now + std::chrono::seconds(60);
    updateEffective();
}

/// Keeps generated frames on time. Over budget means LSFG's GPU time is above 40 % of the game's
/// frame interval (55 % at x2, which has one generated frame to fit, not several), or more than
/// 10 % of real frames in the last ~1 s were shown without their generated ones ("behind": the
/// direct symptom, which GPU timing misses when the game itself starves LSFG). Steps down after 2 s
/// over budget; steps back up after 10 s when the heavier setting is predicted to fit and nothing
/// was behind. A step up that is undone within 15 s blocks stepping up for 2 minutes.
void Engine::lsfgBudget() {
    // idle (game near the refresh rate): generated frames aren't shown, so their cost tells us nothing
    const bool idle = lsfgIdleSince_.time_since_epoch().count() != 0;
    if (activeBackend_ != 1 || lsfgSkip_ || idle || interval_.ns <= 0 || gpuMsEma_ <= 0) {
        lsfgOverSince_ = lsfgUnderSince_ = {};
        lsfgBehind_ = lsfgFrames_ = 0;
        lsfgBehindRate_ = 0;
        return;
    }
    const auto now = Clock::now();
    if (now - lsfgStepAt_ < std::chrono::seconds(4)) { // the rebuilt context's GPU time is still settling
        lsfgBehind_ = lsfgFrames_ = 0;
        return;
    }
    if (++lsfgFrames_ >= static_cast<uint32_t>(std::max(10.0, 1e9 / interval_.ns))) { // ~1 s window
        lsfgBehindRate_ = static_cast<double>(lsfgBehind_) / lsfgFrames_;
        lsfgBehind_ = lsfgFrames_ = 0;
    }
    const Config& c = active_;
    const double budgetMs = interval_.ns / 1e6 * (effective_.multiplier <= 2 ? 0.55 : 0.4);
    auto matters = [&](int s) {
        return s == 1 ? c.lsfgFlowScale > 0.5F : s == 2 ? c.lsfgFlowScale > 0.35F : s == 3 && c.lsfgModel4;
    };
    // GPU time of a step's heavier setting over its lighter one (host test, 1280x720)
    auto heavier = [](int s) { return s == 1 ? 1.7 : s == 2 ? 1.5 : 2.1; };
    if (gpuMsEma_ > budgetMs || lsfgBehindRate_ > 0.1) {
        lsfgUnderSince_ = {};
        int next = lsfgStep_ + 1;
        while (next <= 3 && !matters(next))
            next++;
        if (next > 3) {
            // Nothing lighter is left. While most real frames are shown without their generated ones,
            // LSFG only takes GPU time from the game: pause it, then try again.
            if (lsfgBehindRate_ <= 0.5) {
                lsfgOverSince_ = {};
            } else if (lsfgOverSince_.time_since_epoch().count() == 0) {
                lsfgOverSince_ = now;
            } else if (now - lsfgOverSince_ >= std::chrono::seconds(3)) {
                pauseLsfg();
            }
            return;
        }
        if (lsfgOverSince_.time_since_epoch().count() == 0)
            lsfgOverSince_ = now;
        if (now - lsfgOverSince_ < std::chrono::seconds(2))
            return;
        if (lsfgStepWasUp_ && now - lsfgStepAt_ < std::chrono::seconds(15))
            lsfgUpBlockedUntil_ = now + std::chrono::seconds(120);
        // far over: even the lighter setting would be late, so the game gets the GPU back first
        const bool hopeless = lsfgBehindRate_ > 0.5 && gpuMsEma_ / heavier(next) > budgetMs;
        if (hopeless)
            pauseLsfg();
        setLsfgStep(next, budgetMs);
        if (hopeless)
            lsfgStepAt_ = lsfgLate_.until;
        return;
    }
    lsfgOverSince_ = {};
    if (lsfgStep_ == 0 || now < lsfgUpBlockedUntil_)
        return;
    int prev = lsfgStep_ - 1;
    while (prev > 0 && !matters(prev))
        prev--;
    double predicted = gpuMsEma_;
    for (int s = prev + 1; s <= lsfgStep_; s++)
        if (matters(s))
            predicted *= heavier(s);
    if (predicted > budgetMs * 0.8 || lsfgBehindRate_ > 0.02) {
        lsfgUnderSince_ = {};
        return;
    }
    if (lsfgUnderSince_.time_since_epoch().count() == 0)
        lsfgUnderSince_ = now;
    if (now - lsfgUnderSince_ >= std::chrono::seconds(10))
        setLsfgStep(prev, budgetMs);
}

/// Stops generating for 10 s; twice as long each time it is needed again soon after, up to 60 s.
void Engine::pauseLsfg() {
    lsfgLate_.start(Clock::now());
    lsfgStepAt_ = lsfgLate_.until; // let the GPU time settle after the pause
    lsfgStepWasUp_ = false;
    LOGI("LSFG paused %d s: %.0f %% of generated frames came too late (GPU %.1f ms at %.0f fps)",
         static_cast<int>(lsfgLate_.length.count()), lsfgBehindRate_ * 100, gpuMsEma_, 1e9 / interval_.ns);
}

void Engine::setLsfgStep(int step, double budgetMs) {
    LOGI("LSFG budget: step %d -> %d (LSFG GPU %.1f ms, budget %.1f ms at %.0f fps, behind %.0f %%)", lsfgStep_,
         step, gpuMsEma_, budgetMs, 1e9 / interval_.ns, lsfgBehindRate_ * 100);
    lsfgStepWasUp_ = step < lsfgStep_;
    lsfgStep_ = step;
    lsfgStepAt_ = Clock::now();
    lsfgOverSince_ = lsfgUnderSince_ = {};
    lsfgBehindRate_ = 0;
    updateEffective();
}

} // namespace fg
