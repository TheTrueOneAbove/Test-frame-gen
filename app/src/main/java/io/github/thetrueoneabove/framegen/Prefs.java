// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;

import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Persistent user settings. */
public final class Prefs {
    public static final int MODE_PROJECTION = 0;
    public static final int MODE_SHIZUKU = 1;

    public static final int ORIENT_LANDSCAPE = 0;
    public static final int ORIENT_PORTRAIT = 1;
    public static final int ORIENT_CURRENT = 2;

    static final float[] BUILTIN_QUALITY_SCALES = {0.15f, 0.25f, 0.35f};

    private final SharedPreferences sp;

    public Prefs(Context context) {
        sp = context.getSharedPreferences("settings", Context.MODE_PRIVATE);
    }

    public SharedPreferences raw() {
        return sp;
    }

    /** FrameGen VR only has Shizuku mode (nothing can be drawn over Quest apps). */
    public int mode() { return BuildConfig.QUEST ? MODE_SHIZUKU : sp.getInt("mode", MODE_PROJECTION); }
    public int backend() { return sp.getInt("backend", NativeEngine.BACKEND_AUTO); }
    /** output frames per real frame (2 = double the frame rate) */
    public int multiplier() { return clamp(sp.getInt("multiplier", 2), 2, 6); }
    public int lsfgFlowPercent() { return clamp(sp.getInt("lsfgFlow", 50), 25, 100); }
    public float lsfgFlowScale() { return lsfgFlowPercent() / 100f; }
    public boolean lsfgPerformance() { return sp.getBoolean("lsfgPerf", true); }
    public boolean lsfgModel4() { return sp.getBoolean("lsfg4", false); }
    public boolean allowFp16() { return sp.getBoolean("fp16", true); }
    public int builtinQuality() { return clamp(sp.getInt("builtinQuality", 1), 0, 2); }
    /** ZeroFG motion resolution: 0 auto, then 50, 25, 12 % of the picture (fg::Config::zeroFgFlow). */
    public int zerofgFlow() { return clamp(sp.getInt("zerofgFlow", 0), 0, 3); }
    public float builtinFlowScale() { return BUILTIN_QUALITY_SCALES[builtinQuality()]; }
    /** capture / virtual display resolution in percent of the screen */
    public int renderScalePercent() { return clamp(sp.getInt("renderScale", 100), 50, 100); }
    public boolean adaptive() { return sp.getBoolean("adaptive", true); }
    /** Upscaler for frames captured below the screen resolution: 0 bilinear, 1 FSR 1, 2 SGSR (GSR 1), 3 Lanczos, 4 GSR 2 (temporal, our own motion estimate). */
    public static final String[] UPSCALERS = {"Bilinear", "FSR 1", "SGSR", "Lanczos", "GSR 2"};
    public int upscaler() {
        if (!sp.contains("upscaler")) return sp.getBoolean("fsr", false) ? 1 : 0; // older "fsr" switch
        return clamp(sp.getInt("upscaler", 0), 0, UPSCALERS.length - 1);
    }
    /** Anti-aliasing at capture resolution: 0 off, 1 FXAA, 2 TAA. */
    public static final String[] AA_MODES = {"Off", "FXAA", "TAA"};
    public int aa() { return clamp(sp.getInt("aa", 0), 0, 2); }
    /** RCAS sharpening strength after upscaling, 0 .. 100 %. */
    public int sharpnessPercent() { return clamp(sp.getInt("sharpness", 80), 0, 100); }
    public float sharpness() { return sharpnessPercent() / 100f; }
    /** Stronger colours in the shown picture, 0 .. 100 %. */
    public int vibrancePercent() { return clamp(sp.getInt("vibrance", 0), 0, 100); }
    public float vibrance() { return vibrancePercent() / 100f; }
    /** Index into Crosshair.STYLES, 0 = off. */
    public int crosshair() { return clamp(sp.getInt("crosshair", 0), 0, 3); }
    public int crosshairColor() { return clamp(sp.getInt("crosshairColor", 1), 0, 3); }
    /** Width in dp. */
    public int crosshairSize() { return clamp(sp.getInt("crosshairSize", 24), 12, 64); }
    /** Shizuku mode: close cached background apps once the game has started. */
    public boolean freeMemory() { return sp.getBoolean("freeMemory", false); }
    /** Summary of the last finished session, or "". */
    public String lastSession() { return sp.getString("lastSession", ""); }
    /** NativeEngine.PROCESSOR_*: GPU, CPU + GPU, CPU or LSFG + CPU frame generation. */
    public int processor() { return clamp(sp.getInt("processor", NativeEngine.PROCESSOR_GPU), 0, 3); }
    /** Ease off automatically (and run the GPU at low priority) when the game loses frames. */
    public boolean protectGame() { return sp.getBoolean("protectGame", true); }
    public boolean vsyncAlign() { return sp.getBoolean("vsync", true); }
    public boolean preRotate() { return sp.getBoolean("preRotate", true); }
    public boolean showHud() { return sp.getBoolean("hud", true); }
    /** Fps and temperature graph under the overlay read-out. */
    public boolean showGraph() { return sp.getBoolean("hudGraph", false); }
    public int orientation() { return clamp(sp.getInt("orientation", ORIENT_LANDSCAPE), 0, 2); }
    public boolean restartApp() { return sp.getBoolean("restartApp", true); }
    /** Shizuku mode: mouse clicks reach the game as touches (right click = back). */
    public boolean mouseAsTouch() { return sp.getBoolean("mouseAsTouch", true); }
    public String targetPackage() { return sp.getString("targetPackage", ""); }
    public String targetActivity() { return sp.getString("targetActivity", ""); }
    public String targetLabel() { return sp.getString("targetLabel", ""); }

    public void putInt(String key, int v) { sp.edit().putInt(key, v).apply(); }
    public void putBool(String key, boolean v) { sp.edit().putBoolean(key, v).apply(); }

    // --- appearance ---------------------------------------------------------------
    public static final int THEME_GLASS = 0;
    public static final int THEME_AMOLED = 1;

    public int theme() { return clamp(sp.getInt("theme", THEME_GLASS), 0, 1); }

    /**
     * Real liquid glass: the dock and floating buttons refract the page under them. Off on
     * phones (flat light-table sheets), on in the headset where the glass reads as depth.
     */
    public boolean liquidGlass() { return sp.getBoolean("liquidGlass", BuildConfig.QUEST); }

    public static final int BG_AURORA = 0;
    public static final int BG_CUSTOM = 1;
    public static final int DEFAULT_BG_COLOR = 0xFF3B82F6;

    /** Liquid glass background: the multi-colour Aurora palette or one custom colour. */
    public int backgroundStyle() { return clamp(sp.getInt("bgStyle", BG_AURORA), 0, 1); }
    public int backgroundColor() { return sp.getInt("bgColor", DEFAULT_BG_COLOR) | 0xFF000000; }

    public void setBackground(int style, int color) {
        sp.edit().putInt("bgStyle", style).putInt("bgColor", color | 0xFF000000).apply();
    }

    // --- optimized presets ------------------------------------------------------------
    public static final int PRESET_ELITE = 0;    // Snapdragon 8 Elite and newer
    public static final int PRESET_BALANCED = 1;
    public static final int PRESET_SMOOTH = 2;
    public static final int PRESET_QUALITY = 3;
    public static final int PRESET_BATTERY = 4;
    public static final int PRESET_HEAVY = 5;
    public static final int PRESET_QUEST = 6;
    public static final int PRESET_DEX = 7;      // 8 Elite+ phone + active cooler + DeX 1080p 120 Hz
    public static final String[] PRESET_NAMES = {
        "8 Elite+", "Balanced", "Max smoothness", "Best quality", "Battery saver",
        "GPU-heavy games", "Meta Quest 3 / 3S", "DeX mode"};
    public static final String[] PRESET_DETAILS = {
        "Tuned for Snapdragon 8 Elite and newer: 65% resolution + FSR, LSFG performance, flow 50%, 2x",
        "80% resolution + FSR, LSFG performance, flow 60%, 2x",
        "75% resolution + FSR, flow 50%, 3x (adaptive keeps it within the display rate)",
        "Full resolution, LSFG quality, flow 75%, 2x - needs a lot of GPU headroom",
        "50% resolution + FSR, flow 35%, 2x - coolest and longest battery",
        "For shaders and other GPU-bound games: LSFG + CPU processor, 70% resolution + FSR, 2x",
        "Flat games in a Quest panel: full panel resolution, LSFG performance, flow 50%, 2x",
        "8 Elite+ phone on a 1080p 120 Hz DeX monitor (a phone cooler is recommended): the game "
            + "renders at 720p (67%), SGSR brings it to 1080p, LSFG performance 2x towards 120 fps"};

    /** Presets offered on this device type (the phone chip presets make no sense on Quest). */
    public static boolean presetVisible(int preset) {
        if (BuildConfig.QUEST) return preset != PRESET_ELITE && preset != PRESET_DEX;
        return preset != PRESET_QUEST;
    }

    /** Snapdragon 8 Elite family (and newer). */
    public static boolean isSnapdragon8Elite() {
        String soc = Build.SOC_MODEL == null ? "" : Build.SOC_MODEL.toUpperCase(java.util.Locale.ROOT);
        String model = Build.MODEL == null ? "" : Build.MODEL.toUpperCase(java.util.Locale.ROOT);
        return soc.startsWith("SM8750") || soc.startsWith("SM8850") || model.startsWith("SM-S93");
    }

    /**
     * SGSR and GSR 2 are plain Vulkan shaders, so any Vulkan GPU runs them; they only need the
     * GPU upscale pass, which the CPU-only processor skips.
     */
    public static boolean upscalerSupported(int upscaler, int processor) {
        if (upscaler != 2 && upscaler != 4) return true;
        return processor != NativeEngine.PROCESSOR_CPU && vulkan;
    }

    /** Set once by the app. */
    static boolean vulkan = true;

    public static String deviceName() {
        String soc = Build.SOC_MODEL == null || Build.SOC_MODEL.isEmpty() ? "unknown chip" : Build.SOC_MODEL;
        return Build.MANUFACTURER + " " + Build.MODEL + " (" + soc + ")";
    }

    public int preset() { return sp.getInt("preset", -1); }

    public void applyPreset(int preset) {
        int scale, flow, mult, quality;
        boolean perf;
        switch (preset) {
            case PRESET_ELITE: scale = 65; flow = 50; mult = 2; perf = true; quality = 1; break;
            // the cooler sustains the GPU clocks, so the flow can stay at 60% while the game
            // renders at 720p for a 1080p monitor
            case PRESET_DEX: scale = 67; flow = 60; mult = 2; perf = true; quality = 1; break;
            case PRESET_SMOOTH: scale = 75; flow = 50; mult = 3; perf = true; quality = 1; break;
            case PRESET_QUALITY: scale = 100; flow = 75; mult = 2; perf = false; quality = 2; break;
            case PRESET_BATTERY: scale = 50; flow = 35; mult = 2; perf = true; quality = 0; break;
            case PRESET_HEAVY: scale = 70; flow = 35; mult = 2; perf = true; quality = 1; break;
            case PRESET_QUEST: scale = 100; flow = 50; mult = 2; perf = true; quality = 1; break;
            default: preset = PRESET_BALANCED; scale = 80; flow = 60; mult = 2; perf = true; quality = 1; break;
        }
        // GPU-heavy games: LSFG while there is headroom, the CPU takes over when the game needs the GPU
        int processor = preset == PRESET_HEAVY ? NativeEngine.PROCESSOR_LSFG_CPU : NativeEngine.PROCESSOR_GPU;
        // upscaling only does something below 100 %; keep a chosen upscaler, else SGSR
        // (best detail of the three in tools/host_test/fsr_test and the cheapest on Adreno).
        // 8 Elite+ and DeX mode always pick SGSR, FSR 1 where SGSR can't run.
        int up = scale >= 100 ? 0 : upscaler() == 0 ? 2 : upscaler();
        if (preset == PRESET_ELITE || preset == PRESET_DEX) up = upscalerSupported(2, processor) ? 2 : 1;
        sp.edit().putInt("upscaler", up).putInt("sharpness", 80)
                .putInt("preset", preset).putInt("renderScale", scale).putInt("lsfgFlow", flow)
                .putInt("processor", processor).putBoolean("protectGame", true)
                .putInt("multiplier", mult).putBoolean("lsfgPerf", perf).putInt("builtinQuality", quality)
                .putInt("backend", NativeEngine.BACKEND_AUTO).putBoolean("adaptive", true)
                .putBoolean("vsync", true).putBoolean("fp16", true).apply();
    }

    /** First launch of 1.2+: start from the optimized preset for this device. */
    public boolean applyDefaultPresetOnce() {
        if (sp.getBoolean("presetDefaulted", false)) return false;
        applyPreset(BuildConfig.QUEST ? PRESET_QUEST : isSnapdragon8Elite() ? PRESET_ELITE : PRESET_BALANCED);
        sp.edit().putBoolean("presetDefaulted", true).apply();
        return true;
    }

    /** Any manual change leaves the preset. */
    public void markCustom() {
        sp.edit().putInt("preset", -1).apply();
    }

    /** Settings each game keeps for itself. Pre-rotation, overlay and appearance belong to the phone. */
    private static final String[] GAME_KEYS = {"preset", "mode", "backend", "multiplier", "lsfgFlow", "lsfgPerf",
        "lsfg4", "fp16", "builtinQuality", "zerofgFlow", "renderScale", "adaptive", "upscaler", "aa", "sharpness", "processor",
        "protectGame", "vsync", "orientation", "restartApp", "mouseAsTouch",
        "vibrance", "crosshair", "crosshairColor", "crosshairSize"};

    /** Remember the settings of each game and bring them back when it is picked again. */
    public boolean perGame() { return sp.getBoolean("perGame", true); }

    private String gameSettings() {
        JSONObject o = new JSONObject();
        try {
            for (String k : GAME_KEYS) if (sp.contains(k)) o.put(k, sp.getAll().get(k));
        } catch (JSONException e) {
            throw new IllegalStateException(e); // only for NaN and infinite numbers, never stored here
        }
        return o.toString();
    }

    /** @return true when this changed any setting */
    private boolean switchGameSettings(String from, String to) {
        if (!perGame() || from.isEmpty() || from.equals(to)) return false;
        String now = gameSettings();
        String saved = sp.getString("game:" + to, null);
        SharedPreferences.Editor e = sp.edit().putString("game:" + from, now);
        boolean changed = saved != null && !saved.equals(now);
        if (changed) {
            try {
                JSONObject o = new JSONObject(saved);
                for (String k : GAME_KEYS) {
                    Object v = o.opt(k);
                    if (v instanceof Integer) e.putInt(k, (Integer) v);
                    else if (v instanceof Boolean) e.putBoolean(k, (Boolean) v);
                    else e.remove(k); // was at its default
                }
            } catch (JSONException ex) {
                AppLog.w("app", "saved settings of " + to + " are unreadable", ex);
                changed = false;
            }
        }
        e.apply();
        return changed;
    }

    /** Most recently launched packages, newest first. */
    public List<String> recents() {
        String s = sp.getString("recents", "");
        return s.isEmpty() ? new ArrayList<>() : new ArrayList<>(Arrays.asList(s.split("\n")));
    }

    public void addRecent(String pkg) {
        List<String> r = recents();
        r.remove(pkg);
        r.add(0, pkg);
        sp.edit().putString("recents", String.join("\n", r.subList(0, Math.min(r.size(), 8)))).apply();
    }

    public boolean setTarget(String pkg, String activity, String label) {
        return setTarget(pkg, activity, label, false);
    }

    /**
     * @param vr immersive VR game (FrameGen VR: launched with VR Boost, not frame generation)
     * @return true when the game brought its own saved settings back
     */
    public boolean setTarget(String pkg, String activity, String label, boolean vr) {
        boolean restored = switchGameSettings(targetPackage(), pkg);
        sp.edit().putString("targetPackage", pkg).putString("targetActivity", activity)
                .putString("targetLabel", label).putBoolean("targetVr", vr).apply();
        return restored;
    }

    public boolean targetVr() { return BuildConfig.QUEST && sp.getBoolean("targetVr", false); }

    static int clamp(int v, int lo, int hi) {
        return Math.max(lo, Math.min(hi, v));
    }
}
