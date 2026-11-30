// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.hardware.display.DisplayManager;
import android.view.Display;

final class DisplayUtil {
    private DisplayUtil() {}

    static Display defaultDisplay(Context ctx) {
        return ctx.getSystemService(DisplayManager.class).getDisplay(Display.DEFAULT_DISPLAY);
    }

    /** Highest refresh mode with the current resolution. */
    static Display.Mode bestMode(Display d) {
        Display.Mode cur = d.getMode();
        Display.Mode best = cur;
        for (Display.Mode m : d.getSupportedModes()) {
            if (m.getPhysicalWidth() == cur.getPhysicalWidth()
                    && m.getPhysicalHeight() == cur.getPhysicalHeight()
                    && m.getRefreshRate() > best.getRefreshRate()) {
                best = m;
            }
        }
        return best;
    }

    static float maxRefreshRate(Display d) {
        return Math.max(d.getRefreshRate(), bestMode(d).getRefreshRate());
    }

    /** Rounds down to an even value (video buffers prefer even sizes). */
    static int even(int v) {
        return Math.max(2, v & ~1);
    }
}
