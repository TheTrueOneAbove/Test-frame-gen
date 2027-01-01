// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.content.res.Configuration;
import android.hardware.display.DisplayManager;
import android.view.Display;
import android.view.InputDevice;
import android.view.MotionEvent;

import org.json.JSONObject;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.shadows.ShadowDisplay;
import org.robolectric.shadows.ShadowDisplayManager;

import java.util.List;

/** FSR settings, the DeX preset, DeX detection, monitor sizing and mouse-to-touch input. */
@RunWith(RobolectricTestRunner.class)
public class DexFsrTest {

    /** Stands in for Samsung's Configuration with the DeX fields (Configuration is final). */
    public static final class SamsungConfiguration {
        public static final int SEM_DESKTOP_MODE_ENABLED = 1;
        public int semDesktopModeEnabled;
    }

    @Test
    public void presetsTurnOnFsrBelowFullResolution() {
        Prefs.vulkan = true; // Robolectric's device reports no Vulkan
        Prefs p = new Prefs(RuntimeEnvironment.getApplication());
        assertEquals(0, p.upscaler());
        assertEquals(80, p.sharpnessPercent());

        p.applyPreset(Prefs.PRESET_DEX);
        assertEquals(Prefs.PRESET_DEX, p.preset());
        assertEquals(67, p.renderScalePercent());
        assertEquals(2, p.upscaler()); // SGSR
        assertEquals(0.8f, p.sharpness(), 1e-6);
        assertEquals(2, p.multiplier());
        assertEquals(60, p.lsfgFlowPercent());
        assertTrue(p.lsfgPerformance());
        assertEquals(NativeEngine.PROCESSOR_GPU, p.processor());
        assertTrue(p.protectGame());
        assertTrue(p.adaptive());

        p.applyPreset(Prefs.PRESET_QUALITY);
        assertEquals(100, p.renderScalePercent());
        assertEquals(0, p.upscaler()); // nothing to upscale at 100 %
        p.applyPreset(Prefs.PRESET_ELITE);
        assertEquals(2, p.upscaler());
        // 8 Elite+ and DeX mode replace any other upscaler with SGSR
        p.putInt("upscaler", 4);
        p.applyPreset(Prefs.PRESET_ELITE);
        assertEquals(2, p.upscaler());
        p.putInt("upscaler", 3);
        p.applyPreset(Prefs.PRESET_DEX);
        assertEquals(2, p.upscaler());
        assertTrue(Prefs.upscalerSupported(1, NativeEngine.PROCESSOR_CPU));
        assertFalse(Prefs.upscalerSupported(2, NativeEngine.PROCESSOR_CPU));
        assertFalse(Prefs.upscalerSupported(4, NativeEngine.PROCESSOR_CPU));
        assertTrue(Prefs.upscalerSupported(4, NativeEngine.PROCESSOR_GPU));

        assertEquals(Prefs.PRESET_NAMES.length, Prefs.PRESET_DETAILS.length);
        assertEquals(Prefs.PRESET_NAMES.length, AiTools.PRESET_IDS.length);
        assertEquals(!BuildConfig.QUEST, Prefs.presetVisible(Prefs.PRESET_DEX));
    }

    @Test
    public void chipNames() {
        assertEquals("8 Elite", DeviceCard.marketing("SM8750-AC")[1]);
        assertEquals("8 Elite Gen 5", DeviceCard.marketing("SM8850")[1]);
        assertEquals("Exynos", DeviceCard.marketing("s5e9945")[0]);
        assertEquals(null, DeviceCard.marketing("SM0000"));
    }

    @Test
    public void hudShowsFsr() {
        float[] s = {60, 120, 1.2f, 1, 2, 1280, 720, 2.5f, 0, 1};
        assertTrue(Hud.format(s, "ok"), Hud.format(s, "ok").contains("1280x720 FSR 1"));
        s[9] = 0;
        assertFalse(Hud.format(s, "ok").contains("FSR"));
        // older stats arrays (no FSR slot) still format
        assertFalse(Hud.format(new float[9], "ok").contains("FSR"));
        assertTrue(Hud.format(new float[9], "ok").contains("waiting for motion"));
        float[] p = {120, 120, 1, 1, 1, 1280, 720, 2, 0, 0, 1};
        assertTrue(Hud.format(p, "ok").contains("LSFG paused"));
        p[10] = 2;
        assertTrue(Hud.format(p, "ok").contains("the GPU is too busy"));
        p[10] = 3;
        assertTrue(Hud.format(p, "ok").contains("paused (by you)"));
        p[10] = 0;
        assertTrue(Hud.format(p, "ok").contains("LSFG x1"));
    }

    @Test
    public void perfGraphScaleAndThermals() {
        float[] g = new float[Hud.Graph.N], o = new float[Hud.Graph.N];
        assertEquals(60f, Hud.Graph.fpsScale(g, o, 0), 0f);
        g[0] = 58; o[0] = 117;
        assertEquals(120f, Hud.Graph.fpsScale(g, o, 1), 0f);
        o[1] = 121;
        assertEquals(150f, Hud.Graph.fpsScale(g, o, 2), 0f);
        assertTrue(Hud.thermalLine(38.5f, 0.6f).contains("38.5\u00b0C"));
        assertTrue(Hud.thermalLine(38.5f, 0.6f).contains("headroom 40%"));
        assertTrue(Hud.thermalLine(45f, 1.1f).contains("throttling"));
        assertTrue(Hud.thermalLine(Float.NaN, Float.NaN).contains("battery -"));
    }

    @Test
    public void assistantChangesFsr() throws Exception {
        AiClientTest.FakeHost host = new AiClientTest.FakeHost();
        AiTools tools = new AiTools(host);
        AiClient.ToolOutcome r = tools.run("update_settings", new JSONObject()
                .put("upscaler", "fsr1").put("sharpness_percent", 40));
        assertFalse(r.error);
        assertEquals(1, host.prefs.upscaler());
        assertEquals(40, host.prefs.sharpnessPercent());
        assertTrue(tools.run("update_settings", new JSONObject().put("sharpness_percent", 150)).error);
        assertEquals(40, host.prefs.sharpnessPercent());

        JSONObject st = new JSONObject(tools.run("get_status", new JSONObject()).json).getJSONObject("settings");
        assertEquals("fsr1", st.getString("upscaler"));
        assertEquals(40, st.getInt("sharpness_percent"));

        if (!BuildConfig.QUEST) {
            tools.run("apply_preset", new JSONObject().put("preset", "dex_mode"));
            assertEquals(Prefs.PRESET_DEX, host.prefs.preset());
            assertEquals(67, host.prefs.renderScalePercent());
        }
    }

    @Test
    public void dexDetection() {
        assertFalse(DexSupport.isDexMode(new Configuration())); // not a Samsung phone
        SamsungConfiguration c = new SamsungConfiguration();
        c.semDesktopModeEnabled = 0;
        assertFalse(DexSupport.isDexMode(c));
        c.semDesktopModeEnabled = SamsungConfiguration.SEM_DESKTOP_MODE_ENABLED;
        assertTrue(DexSupport.isDexMode(c));
        assertFalse(DexSupport.isDexMode(RuntimeEnvironment.getApplication()));
    }

    @Test
    public void monitorsAndVirtualDisplaySize() {
        int id = ShadowDisplayManager.addDisplay("w1920dp-h1080dp-mdpi");
        DisplayManager dm = RuntimeEnvironment.getApplication().getSystemService(DisplayManager.class);
        Display monitor = dm.getDisplay(id);
        ShadowDisplay sd = org.robolectric.Shadows.shadowOf(monitor);
        sd.setName("DeX monitor");
        sd.setRefreshRate(60f);

        List<Display> ext = DexSupport.externalDisplays(RuntimeEnvironment.getApplication());
        assertEquals(1, ext.size());
        assertEquals(id, ext.get(0).getDisplayId());

        int[] size = DexSupport.virtualSizeForMonitor(monitor, 0.67f);
        assertEquals(1286, size[0]); // 1920 * 0.67, even
        assertEquals(724, size[1]);
        int[] full = DexSupport.virtualSizeForMonitor(monitor, 1f);
        assertEquals(1920, full[0]);
        assertEquals(1080, full[1]);

        String d = DexSupport.describe(monitor);
        assertEquals("1920 × 1080 at 60 Hz · offered: 60 Hz", d);
        assertEquals(60f, DexSupport.maxOffered(monitor), 0.01f);
        assertEquals("120 Hz", DexSupport.hz(120f));
        assertEquals("59.94 Hz", DexSupport.hz(59.94f));
        ShadowDisplayManager.removeDisplay(id);
    }

    @Test
    public void mouseClicksBecomeTouches() {
        MotionEvent.PointerProperties pp = new MotionEvent.PointerProperties();
        pp.id = 0;
        pp.toolType = MotionEvent.TOOL_TYPE_MOUSE;
        MotionEvent.PointerCoords pc = new MotionEvent.PointerCoords();
        pc.x = 640;
        pc.y = 360;
        MotionEvent mouse = MotionEvent.obtain(100, 120, MotionEvent.ACTION_DOWN, 1,
                new MotionEvent.PointerProperties[] {pp}, new MotionEvent.PointerCoords[] {pc}, 0,
                MotionEvent.BUTTON_PRIMARY, 1f, 1f, 7, 0, InputDevice.SOURCE_MOUSE, 0);
        assertTrue(VirtualDisplayActivity.isMouse(mouse));

        MotionEvent touch = VirtualDisplayActivity.asTouch(mouse);
        assertFalse(VirtualDisplayActivity.isMouse(touch));
        assertEquals(InputDevice.SOURCE_TOUCHSCREEN, touch.getSource());
        assertEquals(MotionEvent.TOOL_TYPE_FINGER, touch.getToolType(0));
        assertEquals(MotionEvent.ACTION_DOWN, touch.getActionMasked());
        assertEquals(0, touch.getButtonState());
        assertEquals(640f, touch.getX(), 0.01f);
        assertEquals(360f, touch.getY(), 0.01f);
        assertEquals(100, touch.getDownTime());
        assertEquals(120, touch.getEventTime());
        touch.recycle();
        mouse.recycle();
    }
}
