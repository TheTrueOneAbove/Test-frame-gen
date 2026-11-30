// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "capture.hpp"
#include "interp.hpp"
#include "presenter.hpp"
#include "vkctx.hpp"
#include "vsync.hpp"

#include <lsfg-vk-backend/lsfgvk.hpp>

#include <android/native_window.h>
#include <android/performance_hint.h>
#include <media/NdkImage.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fg {

enum class Backend : int32_t { Auto = 0, Lsfg = 1, Builtin = 2 };

struct Config {
    Backend backend = Backend::Auto;
    int32_t multiplier = 2;        ///< output frames per real frame (2..8)
    float lsfgFlowScale = 0.75F;   ///< LSFG flow resolution (0.25 .. 1)
    bool lsfgPerformance = true;   ///< LSFG performance shader set
    bool allowFp16 = true;         ///< LSFG fp16 shaders when supported
    float builtinFlowScale = 0.25F;///< built-in motion grid scale (0.1 .. 0.5)
    bool adaptive = true;          ///< built-in: limit multiplier to display rate
    bool preRotate = true;         ///< swapchain pre-rotation
    bool vsyncAlign = true;        ///< align submits to vsync phase
    bool bypass = false;           ///< show real frames only
};

struct Stats {
    float realFps = 0;
    float outputFps = 0;
    float processMs = 0;
    float gpuMs = 0;               ///< GPU time from capture copy to end of generation
    int32_t activeBackend = 0;     ///< 0 none, 1 LSFG, 2 built-in
    int32_t multiplier = 1;
    int32_t width = 0;
    int32_t height = 0;
};

class Engine {
public:
    Engine(std::string filesDir, std::string cacheDir);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    bool init(std::string& err);

    /// create (or replace) the capture surface; returns the producer window
    ANativeWindow* createInput(int32_t width, int32_t height, std::string& err);
    /// attach (window != nullptr) or detach the output surface; blocks until applied
    bool setOutput(ANativeWindow* window, float frameRate, std::string& err);
    void setConfig(const Config& config);
    void setDisplayRefresh(float hz);
    void start();
    void stop();

    Stats stats() const;
    std::string status() const;

private:
    struct InFlight {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkCommandBuffer endCmd = VK_NULL_HANDLE; ///< closes the GPU timing after LSFG
        VkFence fence = VK_NULL_HANDLE;
        AImage* image = nullptr; ///< capture frame read by this submission
        bool pending = false;
        bool timed = false;      ///< timestamps written for this submission
    };
    struct LsfgState {
        std::unique_ptr<lsfgvk::backend::Instance> instance;
        lsfgvk::backend::Context* context = nullptr;
        std::array<VkDescriptorSet, 2> sourceSets{};
        std::vector<VkDescriptorSet> destSets;
        uint32_t width = 0, height = 0;
        size_t generated = 0;
        float flowScale = 0;
        bool perf = false, fp16 = false;
    };
    struct BuiltinState {
        std::unique_ptr<FlowInterp> interp;
        std::array<VkDescriptorSet, 2> blitSets{};
        std::array<VkDescriptorSet, 2> warpSets{};
        bool initRecorded = false;
        float flowScale = 0;
    };

    void renderLoop();
    void runOnRender(const std::function<void()>& fn);
    void processFrame();
    bool waitUntil(std::chrono::steady_clock::time_point deadline);
    void releaseFinished(bool waitAll);
    InFlight& nextSlot();
    void destroyBackends();
    bool ensureBackend(uint32_t width, uint32_t height);
    bool ensureLsfg(uint32_t width, uint32_t height, const Config& cfg, std::string& err);
    bool ensureBuiltin(uint32_t width, uint32_t height, const Config& cfg, std::string& err);
    bool finishLsfg(uint32_t width, uint32_t height, size_t generated, const Config& cfg, std::string& err);
    void pace(const std::vector<Presenter::Draw>& draws);
    void countPresent(VkResult r);
    void setStatus(const std::string& s);
    void updateHint(int64_t workNs);

    std::string filesDir_;
    std::string cacheDir_;

    VkCtx ctx_;
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    std::unique_ptr<Presenter> presenter_;
    std::unique_ptr<AhbImporter> importer_;
    FrameReader reader_;
    VsyncTracker vsync_;
    VkCommandPool cmdPool_ = VK_NULL_HANDLE;
    VkDescriptorPool setPool_ = VK_NULL_HANDLE;
    std::array<InFlight, 2> slots_{};
    uint32_t slotIndex_ = 0;
    VkQueryPool queryPool_ = VK_NULL_HANDLE;
    double gpuMsEma_ = 0;

    // adaptive LSFG generation count (only generate frames the display can show)
    size_t lsfgGenTarget_ = 0;    ///< 0 = multiplier - 1
    size_t genCandidate_ = 0;
    std::chrono::steady_clock::time_point genCandidateSince_{};

    LsfgState lsfg_;
    BuiltinState builtin_;
    bool lsfgFailed_ = false;     ///< sticky until config changes
    std::string lsfgError_;
    int32_t activeBackend_ = 0;
    uint64_t frameIndex_ = 0;     ///< frames fed to the active backend
    uint32_t backendW_ = 0, backendH_ = 0;
    bool fatal_ = false;

    // pacing
    std::chrono::steady_clock::time_point lastArrival_{};
    double intervalNs_ = 0;       ///< EMA of real frame interval
    std::atomic<float> displayHz_{60.0F};

    // ADPF
    APerformanceHintManager* hintManager_ = nullptr;
    APerformanceHintSession* hintSession_ = nullptr;
    int64_t hintTargetNs_ = 0;

    // threading
    std::thread thread_;
    mutable std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> cmds_;
    bool running_ = false;
    bool stopRequested_ = false;
    bool frameReady_ = false;
    std::mutex apiMtx_;

    // config (guarded by mtx_)
    Config config_{};
    bool configDirty_ = true;
    Config active_{};             ///< render thread copy

    // stats
    mutable std::mutex statsMtx_;
    Stats stats_{};
    std::string status_ = "Idle";
    uint32_t realCount_ = 0, outCount_ = 0;
    double procAccumMs_ = 0;
    std::chrono::steady_clock::time_point statsStart_{};
};

} // namespace fg
