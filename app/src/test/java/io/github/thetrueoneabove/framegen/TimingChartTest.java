// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import org.junit.Test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

public class TimingChartTest {
    @Test
    public void chartIsWholeCyclesWithOneKeyPerMultiplier() {
        for (int n = 2; n <= 6; n++) {
            int ticks = TimingChart.tickCount(n);
            assertEquals("ends on a key frame", 0, (ticks - 1) % n);
            assertTrue(TimingChart.isKey(0, n) && TimingChart.isKey(ticks - 1, n));
            int keys = 0;
            for (int i = 0; i < ticks; i++) if (TimingChart.isKey(i, n)) keys++;
            assertEquals((ticks - 1) / n + 1, keys);
        }
    }
}
