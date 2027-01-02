// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <chrono>

namespace fg {

/// Pause of a generator whose frames come too late: 10 s, twice as long each time it is needed
/// again within 20 s of the last one's end, up to 60 s.
struct LatePause {
    using Time = std::chrono::steady_clock::time_point;
    Time until{}; ///< zero: never paused
    std::chrono::seconds length{10};
    [[nodiscard]] bool active(Time now) const { return now < until; }
    void start(Time now) {
        const bool again = until != Time{} && now - until < std::chrono::seconds(20);
        length = again ? std::min(length * 2, std::chrono::seconds(60)) : std::chrono::seconds(10);
        until = now + length;
    }
};

} // namespace fg
