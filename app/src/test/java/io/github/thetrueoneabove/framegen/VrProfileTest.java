// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.json.JSONObject;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;

import java.util.Map;

/** VR Boost profiles: the exact Quest properties they produce and the privileged allowlist. */
@RunWith(RobolectricTestRunner.class)
public class VrProfileTest {
    @Test
    public void defaultProfileSetsNothing() {
        VrProfile p = VrProfile.preset(0);
        assertTrue(p.isDefault());
        assertTrue(p.properties().isEmpty());
        assertEquals("Game defaults", p.summary());
    }

    @Test
    public void stopFrameDropsPreset() {
        Map<String, String> m = VrProfile.preset(1).properties();
        assertEquals("1424", m.get(VrProfile.TEX_W));   // 85% of 1680, multiple of 16
        assertEquals("1488", m.get(VrProfile.TEX_H));   // same aspect as 1680x1760, multiple of 8
        assertEquals("3", m.get(VrProfile.FOV_LEVEL));
        assertEquals("1", m.get(VrProfile.FOV_DYNAMIC));
        assertEquals("4", m.get(VrProfile.CPU));
        assertEquals("4", m.get(VrProfile.GPU));
        assertFalse(m.containsKey(VrProfile.REFRESH));
    }

    @Test
    public void resolutionKeepsTheStockAspect() {
        assertEquals(1680, VrProfile.textureWidth(100));
        assertEquals(1760, VrProfile.textureHeight(100));
        for (int pct = 50; pct <= 150; pct += 5) {
            int w = VrProfile.textureWidth(pct), h = VrProfile.textureHeight(pct);
            assertEquals(0, w % 16);
            assertEquals(0, h % 8);
            assertEquals(1760.0 / 1680.0, (double) h / w, 0.01);
        }
    }

    @Test
    public void everyPresetIsValid() {
        assertEquals(VrProfile.PRESET_NAMES.length, VrProfile.PRESET_DETAILS.length);
        assertEquals(VrProfile.PRESET_NAMES.length, VrProfile.PRESET_IDS.length);
        for (int i = 0; i < VrProfile.PRESET_NAMES.length; i++) {
            for (Map.Entry<String, String> e : VrProfile.preset(i).properties().entrySet()) {
                assertTrue(e.getKey(), VrProfile.allowedKey(e.getKey()));
                assertTrue(e.getValue(), VrProfile.allowedValue(e.getValue()));
            }
        }
    }

    @Test
    public void applyPlanClearsEverythingFirst() {
        String[][] plan = VrBoost.applyPlan(VrProfile.preset(3)); // 90 Hz, medium foveation
        String[] keys = plan[0], values = plan[1];
        assertEquals(VrProfile.KEYS.length + 2, keys.length);
        for (int i = 0; i < VrProfile.KEYS.length; i++) {
            assertEquals(VrProfile.KEYS[i], keys[i]);
            assertEquals("", values[i]); // "" restores the game's own value
        }
        assertArrayEquals(new String[] {VrProfile.REFRESH, VrProfile.FOV_LEVEL},
                new String[] {keys[VrProfile.KEYS.length], keys[VrProfile.KEYS.length + 1]});
        assertEquals("90", values[VrProfile.KEYS.length]);
        assertEquals("2", values[VrProfile.KEYS.length + 1]);
    }

    @Test
    public void sanitizeAndJsonRoundTrip() throws Exception {
        VrProfile p = new VrProfile();
        p.refreshHz = 100;      // unsupported -> game default
        p.resolutionPct = 400;  // clamped
        p.foveation = 9;
        p.dynamicFoveation = 7;
        p.cpuLevel = 12;
        p.gpuLevel = -5;
        p.sanitize();
        assertEquals(0, p.refreshHz);
        assertEquals(150, p.resolutionPct);
        assertEquals(4, p.foveation);
        assertEquals(1, p.dynamicFoveation);
        assertEquals(5, p.cpuLevel);
        assertEquals(-1, p.gpuLevel);
        VrProfile back = VrProfile.fromJson(new JSONObject(p.toJson().toString()));
        assertEquals(p.properties(), back.properties());
    }

    @Test
    public void allowlist() {
        assertTrue(VrProfile.allowedKey("debug.oculus.gpuLevel"));
        assertFalse(VrProfile.allowedKey("persist.sys.something"));
        assertFalse(VrProfile.allowedKey("debug.oculus.gpuLevel; reboot"));
        assertTrue(VrProfile.allowedValue(""));
        assertTrue(VrProfile.allowedValue("1680"));
        assertFalse(VrProfile.allowedValue("1680 && reboot"));
        assertFalse(VrProfile.allowedValue("-1"));
        assertFalse(VrProfile.allowedValue(null));
    }

    @Test
    public void privilegedServiceRejectsBeforeRunningAnything() {
        PrivilegedService s = new PrivilegedService();
        assertNotNull(s.setTuningProps(new String[] {"ro.secure"}, new String[] {"0"}));
        assertNotNull(s.setTuningProps(new String[] {VrProfile.GPU, "persist.x"}, new String[] {"4", "1"}));
        assertNotNull(s.setTuningProps(new String[] {VrProfile.GPU}, new String[] {"4; reboot"}));
        assertNotNull(s.setTuningProps(new String[] {VrProfile.GPU}, new String[] {}));
        assertNotNull(s.forceStop("com.game; reboot"));
        assertNotNull(s.forceStop(""));
        assertEquals("", s.getTuningProps(new String[] {"ro.secure"}));
    }
}
