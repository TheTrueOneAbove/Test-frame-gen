// SPDX-License-Identifier: GPL-3.0-or-later
#include "vsync.hpp"
#include "../common/log.hpp"

#include <algorithm>
#include <chrono>

namespace fg {

void VsyncTracker::start() {
    if (running_.exchange(true))
        return;
    thread_ = std::thread([this] { run(); });
}

void VsyncTracker::stop() {
    if (!running_.exchange(false))
        return;
    ALooper* looper = looper_.load();
    if (looper != nullptr)
        ALooper_wake(looper);
    if (thread_.joinable())
        thread_.join();
}

bool VsyncTracker::get(int64_t& lastVsyncNs, int64_t& periodNs) const {
    lastVsyncNs = last_.load();
    int64_t p = period_.load();
    if (p <= 0)
        p = estimated_.load();
    periodNs = p;
    return lastVsyncNs > 0 && p > 0;
}

void VsyncTracker::onFrame(int64_t frameTimeNanos, void* data) {
    auto* self = static_cast<VsyncTracker*>(data);
    if (self->prevFrame_ > 0) {
        const int64_t d = frameTimeNanos - self->prevFrame_;
        // ignore skipped vsyncs (d spans several periods) and noise
        if (d > 3'000'000 && d < 50'000'000) {
            const int64_t e = self->estimated_.load();
            if (e == 0 || d < e * 3 / 2)
                self->estimated_.store(e == 0 ? d : (e * 7 + d) / 8);
        }
    }
    self->prevFrame_ = frameTimeNanos;
    self->last_.store(frameTimeNanos);
    if (self->running_.load()) {
        AChoreographer* ch = AChoreographer_getInstance();
        // once the display reports its exact period, ~20 looks a second keep the phase: no need to
        // wake up for every vsync
        if (ch != nullptr)
            AChoreographer_postFrameCallbackDelayed64(ch, &VsyncTracker::onFrame, self,
                                                      self->period_.load() > 0 ? 45 : 0);
    }
}

void VsyncTracker::onRefreshRate(int64_t vsyncPeriodNanos, void* data) {
    auto* self = static_cast<VsyncTracker*>(data);
    if (vsyncPeriodNanos > 0)
        self->period_.store(vsyncPeriodNanos);
}

void VsyncTracker::run() {
    ALooper* looper = ALooper_prepare(0);
    looper_.store(looper);
    AChoreographer* ch = AChoreographer_getInstance();
    if (ch == nullptr) {
        LOGW("AChoreographer unavailable; vsync alignment disabled");
        looper_.store(nullptr);
        return;
    }
    AChoreographer_registerRefreshRateCallback(ch, &VsyncTracker::onRefreshRate, this);
    AChoreographer_postFrameCallback64(ch, &VsyncTracker::onFrame, this);
    while (running_.load())
        ALooper_pollOnce(250, nullptr, nullptr, nullptr);
    AChoreographer_unregisterRefreshRateCallback(ch, &VsyncTracker::onRefreshRate, this);
    // drain a pending frame callback so it does not fire after we return
    ALooper_pollOnce(0, nullptr, nullptr, nullptr);
    looper_.store(nullptr);
}

} // namespace fg
