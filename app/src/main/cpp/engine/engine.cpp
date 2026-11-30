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

Engine::Engine(std::string filesDir, std::string cacheDir)
    : filesDir_(std::move(filesDir)), cacheDir_(std::move(cacheDir)) {}

Engine::~Engine() {
    stop();
    if (ctx_.device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(ctx_.device);
        releaseFinished(true);
        destroyBackends();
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
                std::vector<uint8_t> data(size);
                if (vkGetPipelineCacheData(ctx_.device, cache_, &size, data.data()) == VK_SUCCESS) {
                    std::ofstream f(cacheDir_ + kPipelineCacheName, std::ios::binary | std::ios::trunc);
                    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(size));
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
            fn();
            done.set_value();
        });
    }
    cv_.notify_all();
    fut.wait();
}

ANativeWindow* Engine::createInput(int32_t width, int32_t height, std::string& err) {
    std::lock_guard<std::mutex> api(apiMtx_);
    ANativeWindow* window = nullptr;
    runOnRender([&] {
        vkQueueWaitIdle(ctx_.queue);
        releaseFinished(true);
        importer_->clear();
        reader_.destroy();
        const bool ok = reader_.create(width, height, [this] {
            {
                std::lock_guard<std::mutex> lk(mtx_);
                frameReady_ = true;
            }
            cv_.notify_all();
        }, err);
        if (ok)
            window = reader_.window();
        lastArrival_ = {};
        intervalNs_ = 0;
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
        if (window != nullptr) {
            if (frameRate > 0.0F)
                ANativeWindow_setFrameRate(window, frameRate,
                                           ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT);
            ok = presenter_->attach(window, preRotate, err);
            if (!ok)
                setStatus("Output error: " + err);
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
            const Config& o = active_;
            const bool rebuild = cfg.backend != o.backend || cfg.multiplier != o.multiplier ||
                                 cfg.lsfgFlowScale != o.lsfgFlowScale ||
                                 cfg.lsfgPerformance != o.lsfgPerformance ||
                                 cfg.allowFp16 != o.allowFp16 ||
                                 cfg.builtinFlowScale != o.builtinFlowScale;
            if (rebuild) {
                destroyBackends();
                lsfgGenTarget_ = 0;
                genCandidate_ = 0;
            }
            // retry LSFG on every settings change (e.g. after importing the DLL)
            if (lsfgFailed_ && activeBackend_ != 1) {
                lsfgFailed_ = false;
                lsfgError_.clear();
            }
            presenter_->setPreRotate(cfg.preRotate);
            active_ = cfg;
        }
        if (frame)
            processFrame();

        const auto now = Clock::now();
        const double elapsed = std::chrono::duration<double>(now - statsStart_).count();
        if (elapsed >= 0.5) {
            std::lock_guard<std::mutex> lk(statsMtx_);
            stats_.realFps = static_cast<float>(realCount_ / elapsed);
            stats_.outputFps = static_cast<float>(outCount_ / elapsed);
            stats_.processMs = realCount_ > 0 ? static_cast<float>(procAccumMs_ / realCount_) : 0.0F;
            stats_.gpuMs = static_cast<float>(gpuMsEma_);
            stats_.activeBackend = activeBackend_;
            stats_.width = static_cast<int32_t>(backendW_);
            stats_.height = static_cast<int32_t>(backendH_);
            realCount_ = 0;
            outCount_ = 0;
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

Engine::InFlight& Engine::nextSlot() {
    const uint32_t index = slotIndex_++ % static_cast<uint32_t>(slots_.size());
    InFlight& s = slots_[index];
    if (s.pending) {
        vkWaitForFences(ctx_.device, 1, &s.fence, VK_TRUE, 2'000'000'000ULL);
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
    return s;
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
        lsfg_.perf == cfg.lsfgPerformance && lsfg_.fp16 == cfg.allowFp16)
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
            lsfg_.context = &lsfg_.instance->openContext(width, height, cfg.lsfgFlowScale, generated);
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
        lsfg_.context = &lsfg_.instance->openContext(width, height, cfg.lsfgFlowScale, generated);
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
    backendW_ = width;
    backendH_ = height;
    frameIndex_ = 0;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "LSFG x%zu (%s, %s)", generated + 1,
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

bool Engine::ensureBackend(uint32_t width, uint32_t height) {
    const Config& cfg = active_;
    std::string err;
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
        if (wantLsfg && lsfgFailed_)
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
    const int64_t target = intervalNs_ > 0 ? static_cast<int64_t>(intervalNs_) : 16'666'667;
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
    if (fatal_ || !presenter_->attached()) {
        AImage_delete(image);
        return;
    }
    AHardwareBuffer* buffer = nullptr;
    if (AImage_getHardwareBuffer(image, &buffer) != AMEDIA_OK || buffer == nullptr) {
        AImage_delete(image);
        return;
    }

    // real frame interval (EMA, ignoring pauses)
    if (lastArrival_.time_since_epoch().count() != 0) {
        const double dt = static_cast<double>(ns(t0 - lastArrival_));
        if (dt > 1e6 && dt < 250e6) {
            if (intervalNs_ <= 0)
                intervalNs_ = dt;
            else if (dt < intervalNs_ * 2.5)
                intervalNs_ += (dt - intervalNs_) * 0.1;
        }
    }
    lastArrival_ = t0;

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
    const Config& cfg = active_;
    const bool useLsfg = activeBackend_ == 1;

    InFlight& slot = nextSlot();
    const uint32_t queryBase = static_cast<uint32_t>(&slot - slots_.data()) * 2;
    slot.image = image;
    VkCommandBuffer cmd = slot.cmd;
    const VkCommandBufferBeginInfo bi{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(cmd, &bi);
    if (queryPool_ != VK_NULL_HANDLE) {
        vkCmdResetQueryPool(cmd, queryPool_, queryBase, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queryPool_, queryBase);
    }

    const int cur = static_cast<int>(frameIndex_ & 1);
    if (!useLsfg && !builtin_.initRecorded) {
        builtin_.interp->recordInit(cmd);
        builtin_.initRecorded = true;
    }
    VkImage dst = useLsfg ? lsfg_.instance->sourceImage(*lsfg_.context, frameIndex_).image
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
    if (src->format == VK_FORMAT_R8G8B8A8_UNORM || src->format == VK_FORMAT_R8G8B8A8_SRGB) {
        const VkImageCopy region{
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .extent = {src->width, src->height, 1},
        };
        vkCmdCopyImage(cmd, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst,
                       VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    } else {
        // other channel orders (e.g. BGRA): convert with a blit
        const VkImageBlit region{
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets = {{0, 0, 0}, {static_cast<int32_t>(src->width), static_cast<int32_t>(src->height), 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets = {{0, 0, 0}, {static_cast<int32_t>(src->width), static_cast<int32_t>(src->height), 1}},
        };
        vkCmdBlitImage(cmd, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst,
                       VK_IMAGE_LAYOUT_GENERAL, 1, &region, VK_FILTER_NEAREST);
    }
    memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                  VK_ACCESS_SHADER_READ_BIT);
    if (!useLsfg) {
        builtin_.interp->recordAnalysis(cmd, cur, frameIndex_ > 0);
        if (queryPool_ != VK_NULL_HANDLE)
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queryPool_, queryBase + 1);
    }
    vkEndCommandBuffer(cmd);

    const VkSubmitInfo si{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
                          .pCommandBuffers = &cmd};
    VkResult r = vkQueueSubmit(ctx_.queue, 1, &si, slot.fence);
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
        try {
            lsfg_.instance->scheduleFrames(*lsfg_.context);
        } catch (const std::exception& e) {
            LOGE("LSFG failed: %s", e.what());
            lsfgFailed_ = true;
            lsfgError_ = e.what();
            destroyBackends();
            return;
        }
        if (queryPool_ != VK_NULL_HANDLE) {
            // close the timing after the last LSFG pass (same queue, submission order)
            vkBeginCommandBuffer(slot.endCmd, &bi);
            vkCmdWriteTimestamp(slot.endCmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queryPool_, queryBase + 1);
            vkEndCommandBuffer(slot.endCmd);
            const VkSubmitInfo esi{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
                                   .pCommandBuffers = &slot.endCmd};
            slot.timed = vkQueueSubmit(ctx_.queue, 1, &esi, VK_NULL_HANDLE) == VK_SUCCESS;
        }
    }

    // Build the output sequence: generated frames, then the real frame.
    // With "adaptive" on, never queue more frames per real frame than the
    // display can show in one real-frame interval (extra frames would only
    // pile up in the swapchain and add latency / judder).
    int64_t vsyncTs = 0, periodNs = 0;
    if (!vsync_.get(vsyncTs, periodNs))
        periodNs = static_cast<int64_t>(1e9 / std::max(1.0F, displayHz_.load()));
    auto displayable = [&](int n) {
        if (!cfg.adaptive || intervalNs_ <= 0 || periodNs <= 0)
            return n;
        return std::clamp(static_cast<int>(std::lround(intervalNs_ / static_cast<double>(periodNs))), 1, n);
    };

    if (useLsfg && cfg.adaptive && intervalNs_ > 0) {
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

    std::vector<Presenter::Draw> draws;
    const uint32_t w = backendW_, h = backendH_;
    if (!cfg.bypass && useLsfg && frameIndex_ >= 3) {
        // LSFG generated frame i sits at t = (i + 1) / n; pick m evenly spaced ones
        const int n = static_cast<int>(lsfg_.destSets.size()) + 1;
        const int m = displayable(n);
        for (int j = 1; j < m; j++) {
            const int k = static_cast<int>(std::lround(static_cast<double>(j) * n / m)); // 1..n-1
            if (k >= 1 && k < n)
                draws.push_back({.warp = false, .set = lsfg_.destSets[static_cast<size_t>(k - 1)],
                                 .contentW = w, .contentH = h});
        }
    } else if (!cfg.bypass && !useLsfg && frameIndex_ >= 1) {
        const int n = displayable(std::clamp(cfg.multiplier, 2, 8));
        const VkExtent2D fe = builtin_.interp->flowExtent();
        for (int k = 1; k < n; k++) {
            draws.push_back({.warp = true, .set = builtin_.warpSets[cur],
                             .t = static_cast<float>(k) / static_cast<float>(n),
                             .flowW = static_cast<float>(fe.width), .flowH = static_cast<float>(fe.height),
                             .contentW = w, .contentH = h});
        }
    }
    const VkDescriptorSet realSet = useLsfg ? lsfg_.sourceSets[frameIndex_ & 1] : builtin_.blitSets[cur];
    draws.push_back({.warp = false, .set = realSet, .contentW = w, .contentH = h});
    frameIndex_++;

    {
        std::lock_guard<std::mutex> lk(statsMtx_);
        stats_.multiplier = static_cast<int32_t>(draws.size());
    }
    const int64_t workNs = ns(Clock::now() - t0);
    realCount_++;
    procAccumMs_ += static_cast<double>(workNs) / 1e6;
    updateHint(workNs);

    pace(draws);
}

void Engine::pace(const std::vector<Presenter::Draw>& draws) {
    const Config& cfg = active_;
    countPresent(presenter_->present(draws[0]));
    if (draws.size() == 1 || fatal_)
        return;

    int64_t vsyncTs = 0, periodNs = 0;
    const bool haveVsync = vsync_.get(vsyncTs, periodNs);
    if (!haveVsync)
        periodNs = static_cast<int64_t>(1e9 / std::max(1.0F, displayHz_.load()));
    const double n = static_cast<double>(draws.size());
    const double interval = intervalNs_ > 0 ? intervalNs_ : static_cast<double>(periodNs) * n;
    const double spacing = std::max(interval / n, static_cast<double>(periodNs) * 0.9);

    const auto start = Clock::now();
    const int64_t startNs = ns(start.time_since_epoch());
    int64_t lastSubmitNs = startNs;
    for (size_t k = 1; k < draws.size(); k++) {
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
        countPresent(presenter_->present(draws[k]));
        if (fatal_)
            return;
    }
}

} // namespace fg
