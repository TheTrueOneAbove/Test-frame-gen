// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.SharedPreferences;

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

    public int mode() { return sp.getInt("mode", MODE_PROJECTION); }
    public int backend() { return sp.getInt("backend", NativeEngine.BACKEND_AUTO); }
    /** output frames per real frame (2 = double the frame rate) */
    public int multiplier() { return clamp(sp.getInt("multiplier", 2), 2, 6); }
    public int lsfgFlowPercent() { return clamp(sp.getInt("lsfgFlow", 75), 25, 100); }
    public float lsfgFlowScale() { return lsfgFlowPercent() / 100f; }
    public boolean lsfgPerformance() { return sp.getBoolean("lsfgPerf", true); }
    public boolean allowFp16() { return sp.getBoolean("fp16", true); }
    public int builtinQuality() { return clamp(sp.getInt("builtinQuality", 1), 0, 2); }
    public float builtinFlowScale() { return BUILTIN_QUALITY_SCALES[builtinQuality()]; }
    /** capture / virtual display resolution in percent of the screen */
    public int renderScalePercent() { return clamp(sp.getInt("renderScale", 100), 50, 100); }
    public boolean adaptive() { return sp.getBoolean("adaptive", true); }
    public boolean vsyncAlign() { return sp.getBoolean("vsync", true); }
    public boolean preRotate() { return sp.getBoolean("preRotate", true); }
    public boolean showHud() { return sp.getBoolean("hud", true); }
    public int orientation() { return clamp(sp.getInt("orientation", ORIENT_LANDSCAPE), 0, 2); }
    public boolean restartApp() { return sp.getBoolean("restartApp", true); }
    public String targetPackage() { return sp.getString("targetPackage", ""); }
    public String targetActivity() { return sp.getString("targetActivity", ""); }
    public String targetLabel() { return sp.getString("targetLabel", ""); }

    public void putInt(String key, int v) { sp.edit().putInt(key, v).apply(); }
    public void putBool(String key, boolean v) { sp.edit().putBoolean(key, v).apply(); }

    public void setTarget(String pkg, String activity, String label) {
        sp.edit().putString("targetPackage", pkg).putString("targetActivity", activity)
                .putString("targetLabel", label).apply();
    }

    static int clamp(int v, int lo, int hi) {
        return Math.max(lo, Math.min(hi, v));
    }
}
