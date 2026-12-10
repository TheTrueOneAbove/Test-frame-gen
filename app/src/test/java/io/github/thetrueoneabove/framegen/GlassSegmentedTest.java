// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertEquals;

import org.junit.Test;

/** Where a released drag of the segmented thumb lands: the nearest option, thrown on by a flick. */
public class GlassSegmentedTest {

    @Test
    public void slowReleaseLandsOnTheNearestOption() {
        assertEquals(1, GlassSegmented.landing(1.2f, 0f));
        assertEquals(2, GlassSegmented.landing(1.6f, 0f));
        // an ordinary slow drag (about 100 px/s on 100 px options) must not skip an option
        assertEquals(1, GlassSegmented.landing(1.2f, 1f));
        assertEquals(1, GlassSegmented.landing(1.2f, -1f));
    }

    @Test
    public void flickCarriesPastTheNearestOptionInItsDirection() {
        // 1000 px/s on 100 px options is 10 options/s: about one option further
        assertEquals(2, GlassSegmented.landing(1.1f, 10f));
        assertEquals(0, GlassSegmented.landing(1.1f, -10f));
    }
}
