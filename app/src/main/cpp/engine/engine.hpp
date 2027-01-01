// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "capture.hpp"
#include "cpuframe.hpp"
#include "framestats.hpp"
#include "ghost.hpp"
#include "interp.hpp"
#include "interval.hpp"
#include "presenter.hpp"
#include "vkctx.hpp"
#include "vsync.hpp"

#include <lsfg-vk-backend/lsfgvk.hpp>
#include <android/thermal.h>
#include <zerofg/zerofg.h>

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

enum class Backend : int32_t { Auto = 0, Lsfg = 1, Builtin = 2, ZeroFg = 3, Ghost = 4, Extrap = 5, Pan = 6 };

/// Where frame generation runs.
enum class Processor : int32_t {
    Gpu = 0,    ///< everything on the GPU (LSFG or built-in)
    Hybrid = 1, ///< CPU motion estimation, GPU only draws the frames
    Cpu = 2,    ///< everything on the CPU; FrameGen uses no GPU time
    /// LSFG on the GPU while the game has headroom; when the game needs the GPU
    /// (protect game FPS), the CPU finds the motion instead (as Hybrid)
    LsfgCpu = 3,
};

struct Config {
    Backend backend = Backend::Auto;
    int32_t multiplier = 2;        ///< output frames per real frame (2..8)
    float lsfgFlowScale = 0.75F;   ///< LSFG flow resolution (0.25 .. 1)
    bool lsfgPerformance = true;   ///< LSFG performance shader set
    bool lsfgModel4 = false;       ///< LSFG 4 model (Lossless Scaling 3.3+), falls back to 3.1
    bool allowFp16 = true;         ///< LSFG fp16 shaders when supported
    float builtinFlowScale = 0.25F;///< built-in motion grid scale (0.1 .. 0.5)
    int32_t zeroFgFlow = 0;        ///< ZeroFG motion size: 0 auto (1/8 while the phone is hot), 1..3 = 1/2, 1/4, 1/8
    bool adaptive = true;          ///< built-in: limit multiplier to display rate
    bool preRotate = true;         ///< swapchain pre-rotation
    bool vsyncAlign = true;        ///< align submits to vsync phase
    bool bypass = false;           ///< show real frames only
    Processor processor = Processor::Gpu; ///< applied when the capture surface is created
    bool protectGame = true;       ///< back off automatically when the game loses frames
    int32_t upscaler = 0;          ///< 0 bilinear, 1 FSR 1, 2 SGSR 1, 3 Lanczos, 4 GSR 2 (frames smaller than the screen)
    int32_t aa = 0;                ///< 0 off, 1 FXAA, 2 TAA (at source resolution)
    float sharpness = 0.8F;        ///< RCAS sharpness 0 .. 1 after upscaling
    float vibrance = 0;            ///< 0 .. 1, stronger colours in the shown picture (GPU paths)
};

struct Stats {
    float realFps = 0;
    float outputFps = 0;
    float processMs = 0;
    float gpuMs = 0;               ///< GPU time from capture copy to end of generation
    int32_t activeBackend = 0;     ///< 0 none, 1 LSFG, 2 built-in (GPU), 3 CPU + GPU, 4 CPU, 5 ZeroFG
    int32_t protectLevel = 0;      ///< 0 = full settings, 1..4 = backing off for the game
    int32_t multiplier = 1;
    int32_t width = 0;
    int32_t height = 0;
    int32_t upscaled = 0;          ///< upscaler mode of the last frame (0: none)
    int32_t lsfgPaused = 0;        ///< 1: LSFG idle, the display can't show a generated frame; 2: paused, they come too late; 3: paused by the user (any generator)
    float avgFps = 0;              ///< game fps over the whole session
    float low1Fps = 0;             ///< 1 % low of the session, 0 until 100 frames
};

class Engine {
public:
    /// @param lowPriority run the GPU queue at LOW global priority (game first)
    Engine(std::string filesDir, std::string cacheDir, bool lowPriority = false);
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
        bool perf = false, fp16 = false, model4 = false;
    };
    struct BuiltinState {
        std::unique_ptr<FlowInterp> interp;
        std::array<VkDescriptorSet, 2> blitSets{};
        std::array<VkDescriptorSet, 2> warpSets{};
        bool initRecorded = false;
        float flowScale = 0;
    };

    /// ZeroFG (vendored library): RGBA8 history in, A2B10G10R10 frames out.
    struct ZeroFgState {
        std::unique_ptr<zerofg::Interpolator> interp;
        std::array<GpuImage, 2> history{};
        std::array<std::array<GpuImage, 3>, 2> out{};  ///< per in-flight slot, up to x4
        std::array<VkDescriptorSet, 2> blitSets{};
        std::array<std::array<VkDescriptorSet, 3>, 2> outSets{};
        bool initRecorded = false;
    };

    /// Ghostframe port: interpolation (Ghost), extrapolation (Extrap) or global shift (Pan); owns its images.
    struct GhostState {
        std::unique_ptr<GhostFrame> gen;
        std::array<VkDescriptorSet, 2> blitSets{};
        std::array<std::array<VkDescriptorSet, GhostFrame::kMaxOut>, 2> outSets{};
        bool initRecorded = false;
    };

    /// CPU output: frames written straight into the output window's buffers.
    class CpuPresenter {
    public:
        ~CpuPresenter() { detach(); }
        void attach(ANativeWindow* window);
        void detach();
        [[nodiscard]] bool attached() const { return window_ != nullptr; }
        /// lock a buffer of width x height, let fill() write it (stride in px), post it
        VkResult present(int width, int height, const std::function<void(uint8_t*, int)>& fill);

    private:
        ANativeWindow* window_ = nullptr;
        int width_ = 0, height_ = 0;
    };
    /// CPU + GPU: GPU images fed with CPU-estimated motion.
    struct HybridState {
        std::array<GpuImage, 2> history{};  ///< RGBA8 frames
        std::array<GpuImage, 2> flow{};     ///< RGBA16F motion grid
        std::array<VkBuffer, 2> staging{};  ///< per in-flight slot
        std::array<VkDeviceMemory, 2> stagingMem{};
        std::array<void*, 2> mapped{};
        std::array<VkDescriptorSet, 2> blitSets{};
        std::array<VkDescriptorSet, 2> warpSets{};
        uint32_t width = 0, height = 0;
        bool initRecorded = false;
        bool valid() const { return history[0].image != VK_NULL_HANDLE; }
    };

    void renderLoop();
    void processFrameCpu(AImage* image);
    bool ensureHybrid(uint32_t width, uint32_t height, std::string& err);
    void destroyHybrid();
    bool outputAttached() const;
    void updateEffective();
    void governor();
    void zeroFgHeat();
    void setProtectLevel(int level);
    void lsfgBudget();
    void pauseLsfg();
    void setLsfgStep(int step, double budgetMs);
    void runOnRender(const std::function<void()>& fn);
    void processFrame();
    bool waitUntil(std::chrono::steady_clock::time_point deadline);
    void releaseFinished(bool waitAll);
    InFlight* nextSlot(); ///< null: the GPU has not finished a slot within 2 s
    void destroyBackends();
    bool ensureBackend(uint32_t width, uint32_t height);
    bool ensureLsfg(uint32_t width, uint32_t height, const Config& cfg, std::string& err);
    bool ensureBuiltin(uint32_t width, uint32_t height, const Config& cfg, std::string& err);
    bool ensureZeroFg(uint32_t width, uint32_t height, std::string& err);
    bool ensureGhost(uint32_t width, uint32_t height, bool pan, std::string& err);
    bool finishLsfg(uint32_t width, uint32_t height, size_t generated, const Config& cfg, std::string& err);
    void pace(size_t count, const std::function<VkResult(size_t)>& presentAt, size_t realIndex);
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
    HybridState hybrid_;
    ZeroFgState zerofg_;
    GhostState ghost_;
    /// GSR 2 motion for backends without a flow field of their own (LSFG, ZeroFG, Ghost)
    std::unique_ptr<FlowInterp> gsrFlow_;
    bool gsrFlowInit_ = false;
    bool gsrFlowWarned_ = false;
    std::vector<Presenter::Draw> draws_; ///< reused every frame

    // processor (fixed for a capture session; chosen in createInput)
    Processor sessionProcessor_ = Processor::Gpu;
    std::unique_ptr<cpu::Pool> pool_;
    cpu::MotionEstimator motion_;
    std::array<std::vector<uint8_t>, 2> cpuFrames_{};
    int cpuCur_ = 0;
    uint32_t cpuW_ = 0, cpuH_ = 0;
    CpuPresenter cpuOut_;

    // "protect game FPS": effective settings = user settings eased by protectLevel_
    Config effective_{};
    int protectLevel_ = 0;
    bool probing_ = false;          ///< just eased off, checking whether it helped
    double probeBaseFps_ = 0;
    std::chrono::steady_clock::time_point levelChangedAt_{};
    std::chrono::steady_clock::time_point lowSince_{};
    std::chrono::steady_clock::time_point quietUntil_{};
    std::chrono::steady_clock::time_point recoverWatchUntil_{};
    std::chrono::seconds holdTime_{20};
    // LSFG GPU budget: 1 = flow <= 50 %, 2 = LSFG 3.1, 3 = flow <= 35 % (kept until settings change)
    int lsfgStep_ = 0;
    bool lsfgStepWasUp_ = false;
    uint32_t lsfgBehind_ = 0, lsfgFrames_ = 0; // behind real frames / real frames in the current ~1 s window
    double lsfgBehindRate_ = 0;               // behind share of the last finished window
    std::chrono::steady_clock::time_point lsfgStepAt_{}, lsfgOverSince_{}, lsfgUnderSince_{}, lsfgUpBlockedUntil_{};
    bool lsfgSkip_ = false;       ///< the display can't show a generated frame: LSFG not run
    int lsfgRun_ = 0;             ///< frames generated since the last skip
    std::chrono::steady_clock::time_point lsfgIdleSince_{};
    std::chrono::steady_clock::time_point lsfgLateUntil_{}; ///< generated frames come too late to be shown: LSFG not run
    std::chrono::seconds lsfgLatePause_{10};
    AThermalManager* thermal_ = nullptr;
    bool zeroFgHot_ = false;      ///< auto ZeroFG flow is eased to 1/8 until the phone cools
    std::chrono::steady_clock::time_point heatCheckAt_{};
    bool fullResDemoted_ = false; ///< the governor dropped ZeroFG/Ghost/Extrap this session
    bool lsfgFailed_ = false;     ///< sticky until config changes
    std::string lsfgError_;
    std::string zerofgError_;     ///< non-empty: ZeroFG failed, sticky until config changes
    uint32_t zfgLogged_ = 0;      ///< ZeroFG frames logged so far (first few only)
    uint32_t statsLogTick_ = 0;   ///< stats periods, for the periodic perf log line
    std::string ghostError_;      ///< same for Ghost / Extrap
    int32_t activeBackend_ = 0;
    uint64_t frameIndex_ = 0;     ///< frames fed to the active backend
    uint32_t backendW_ = 0, backendH_ = 0;
    bool fatal_ = false;

    // pacing
    std::chrono::steady_clock::time_point lastArrival_{};
    FrameInterval interval_;      ///< smoothed real frame interval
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
    uint32_t behindCount_ = 0; // real frames shown without their generated ones (GPU behind), per log line
    double procAccumMs_ = 0;
    FrameStats frameStats_;
    int64_t lastFrameNs_ = 0;    ///< capture timestamp of the previous game frame
    std::chrono::steady_clock::time_point statsStart_{};
};

} // namespace fg
