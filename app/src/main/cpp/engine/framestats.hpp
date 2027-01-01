// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace fg {

/// Average fps and 1 % low of a session, from the time between game frames.
/// A histogram, so an hour of play needs no more memory than a second.
class FrameStats {
public:
    void add(double ms) {
        if (ms < 1.0 || ms >= kMaxMs)
            return; // no new frame for that long: a still screen or a pause, not a slow frame
        bins_[static_cast<size_t>(ms / kBinMs)]++;
        count_++;
        sumMs_ += ms;
    }
    [[nodiscard]] float average() const { return count_ > 0 ? static_cast<float>(count_ * 1000.0 / sumMs_) : 0.0F; }
    /// Fps of the slowest 1 % of frames (their mean frame time); 0 until 100 frames were seen.
    [[nodiscard]] float low1() const {
        const uint64_t want = count_ / 100;
        if (want == 0)
            return 0.0F;
        uint64_t left = want;
        double sum = 0.0;
        for (size_t i = bins_.size(); i-- > 0 && left > 0;) {
            const uint64_t n = std::min<uint64_t>(bins_[i], left);
            sum += static_cast<double>(n) * (static_cast<double>(i) + 0.5) * kBinMs;
            left -= n;
        }
        return static_cast<float>(static_cast<double>(want) * 1000.0 / sum);
    }

private:
    static constexpr double kBinMs = 0.25, kMaxMs = 250.0;
    std::array<uint32_t, 1000> bins_{};
    uint64_t count_ = 0;
    double sumMs_ = 0.0;
};

} // namespace fg
