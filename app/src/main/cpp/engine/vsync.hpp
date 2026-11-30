// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <android/choreographer.h>
#include <android/looper.h>

#include <atomic>
#include <cstdint>
#include <thread>

namespace fg {

/// Tracks display vsync timestamps and period via AChoreographer on a
/// dedicated looper thread, so generated frames can be submitted at a stable
/// phase relative to vsync.
class VsyncTracker {
public:
    VsyncTracker() = default;
    VsyncTracker(const VsyncTracker&) = delete;
    VsyncTracker& operator=(const VsyncTracker&) = delete;
    ~VsyncTracker() { stop(); }

    void start();
    void stop();

    /// @return false until at least two vsyncs were observed
    bool get(int64_t& lastVsyncNs, int64_t& periodNs) const;

private:
    void run();
    static void onFrame(int64_t frameTimeNanos, void* data);
    static void onRefreshRate(int64_t vsyncPeriodNanos, void* data);

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<ALooper*> looper_{nullptr};
    std::atomic<int64_t> last_{0};
    std::atomic<int64_t> period_{0};     ///< from refresh-rate callback
    std::atomic<int64_t> estimated_{0};  ///< from frame deltas
    int64_t prevFrame_ = 0;
};

} // namespace fg
