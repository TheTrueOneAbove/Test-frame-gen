// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace fg {

/// Smoothed time between real frames. One long gap is a pause or a hitch and is ignored; several in a
/// row mean the game really slowed down (e.g. 120 fps menu, 15 fps world), so the average jumps there.
struct FrameInterval {
    double ns = 0; ///< 0 until the first frame pair
    int slow = 0;  ///< long gaps in a row

    void add(double dt) {
        if (dt <= 1e6 || dt >= 250e6)
            return;
        if (ns > 0 && dt < ns * 2.5) {
            ns += (dt - ns) * 0.1;
            slow = 0;
        } else if (ns <= 0 || ++slow >= 4) {
            ns = dt;
            slow = 0;
        }
    }
};

} // namespace fg
