// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import org.json.JSONException;
import org.json.JSONObject;

import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Pattern;

/**
 * VR Boost settings for one VR game, and the Meta Quest system properties they
 * map to. Horizon OS reads these "debug.oculus.*" properties when a VR app
 * starts; only the shell user may set them (FrameGen VR does so through
 * Shizuku), they apply to the next app launch and are cleared by a reboot.
 * An empty value restores the game's own setting.
 */
final class VrProfile {
    static final String REFRESH = "debug.oculus.refreshRate";
    static final String TEX_W = "debug.oculus.textureWidth";
    static final String TEX_H = "debug.oculus.textureHeight";
    static final String FOV_LEVEL = "debug.oculus.foveation.level";
    static final String FOV_DYNAMIC = "debug.oculus.foveation.dynamic";
    static final String CPU = "debug.oculus.cpuLevel";
    static final String GPU = "debug.oculus.gpuLevel";

    /** Every property FrameGen VR may change (the privileged service accepts nothing else). */
    static final String[] KEYS = {REFRESH, TEX_W, TEX_H, FOV_LEVEL, FOV_DYNAMIC, CPU, GPU};

    /** Stock per-eye render size of Quest 3 and Quest 3S (Meta's documented defaults). */
    static final int STOCK_W = 1680;
    static final int STOCK_H = 1760;

    static final int[] REFRESH_RATES = {72, 90, 120};
    static final String[] FOVEATION_NAMES = {"Off", "Low", "Medium", "High", "Highest"};

    private static final Pattern VALUE = Pattern.compile("[0-9]{0,5}");

    /** 0 = game default, else Hz. */
    int refreshHz;
    /** 0 = game default, else percent of the stock eye resolution. */
    int resolutionPct;
    /** -1 = game default, else 0..4. */
    int foveation = -1;
    /** -1 = game default, 0 = off (use the level as is), 1 = on (level is the maximum). */
    int dynamicFoveation = -1;
    /** -1 = game default, else 0..5. */
    int cpuLevel = -1;
    int gpuLevel = -1;

    static boolean allowedKey(String key) {
        for (String k : KEYS) if (k.equals(key)) return true;
        return false;
    }

    /** Values are small numbers, or empty (= restore the game's setting). */
    static boolean allowedValue(String value) {
        return value != null && VALUE.matcher(value).matches();
    }

    boolean isDefault() {
        return refreshHz == 0 && resolutionPct == 0 && foveation < 0 && dynamicFoveation < 0 && cpuLevel < 0
                && gpuLevel < 0;
    }

    static int textureWidth(int pct) {
        return Math.round(STOCK_W * pct / 100f / 16f) * 16;
    }

    static int textureHeight(int pct) {
        // keep the stock aspect ratio, multiple of 8
        return Math.round(textureWidth(pct) * (float) STOCK_H / STOCK_W / 8f) * 8;
    }

    /** The properties to set (only non-default values), in a stable order. */
    Map<String, String> properties() {
        Map<String, String> m = new LinkedHashMap<>();
        if (refreshHz > 0) m.put(REFRESH, String.valueOf(refreshHz));
        if (resolutionPct > 0) {
            m.put(TEX_W, String.valueOf(textureWidth(resolutionPct)));
            m.put(TEX_H, String.valueOf(textureHeight(resolutionPct)));
        }
        if (foveation >= 0) m.put(FOV_LEVEL, String.valueOf(Math.min(4, foveation)));
        if (dynamicFoveation >= 0) m.put(FOV_DYNAMIC, dynamicFoveation > 0 ? "1" : "0");
        if (cpuLevel >= 0) m.put(CPU, String.valueOf(Math.min(5, cpuLevel)));
        if (gpuLevel >= 0) m.put(GPU, String.valueOf(Math.min(5, gpuLevel)));
        return m;
    }

    /** Short human summary, e.g. "90 Hz · 85% resolution · high foveation". */
    String summary() {
        if (isDefault()) return "Game defaults";
        StringBuilder sb = new StringBuilder();
        if (refreshHz > 0) append(sb, refreshHz + " Hz");
        if (resolutionPct > 0) append(sb, resolutionPct + "% resolution");
        if (foveation >= 0) {
            append(sb, FOVEATION_NAMES[Math.min(4, foveation)].toLowerCase(Locale.ROOT) + " foveation"
                    + (dynamicFoveation == 1 ? " (dynamic)" : ""));
        } else if (dynamicFoveation >= 0) {
            append(sb, "dynamic foveation " + (dynamicFoveation == 1 ? "on" : "off"));
        }
        if (cpuLevel >= 0) append(sb, "CPU " + cpuLevel);
        if (gpuLevel >= 0) append(sb, "GPU " + gpuLevel);
        return sb.toString();
    }

    private static void append(StringBuilder sb, String s) {
        if (sb.length() > 0) sb.append(" · ");
        sb.append(s);
    }

    // --- presets ------------------------------------------------------------------------

    static final String[] PRESET_NAMES = {"Game default", "Stop frame drops", "Battery saver", "Balanced",
        "Smooth 120 Hz", "Sharp"};
    static final String[] PRESET_DETAILS = {
        "Clears every override: the game runs exactly as its developer set it up",
        "85% resolution, dynamic foveation up to high, CPU and GPU level 4",
        "72 Hz, 85% resolution, high foveation: cooler and longer battery",
        "90 Hz, medium foveation",
        "120 Hz, 90% resolution, high foveation, GPU level 4 - for lighter games",
        "72 Hz, 120% resolution, low foveation, GPU level 4 - for games with headroom",
    };
    static final String[] PRESET_IDS = {"game_default", "stop_frame_drops", "battery_saver", "balanced",
        "smooth_120", "sharp"};

    static VrProfile preset(int index) {
        VrProfile p = new VrProfile();
        switch (index) {
            case 1: p.resolutionPct = 85; p.foveation = 3; p.dynamicFoveation = 1; p.cpuLevel = 4; p.gpuLevel = 4; break;
            case 2: p.refreshHz = 72; p.resolutionPct = 85; p.foveation = 3; break;
            case 3: p.refreshHz = 90; p.foveation = 2; break;
            case 4: p.refreshHz = 120; p.resolutionPct = 90; p.foveation = 3; p.gpuLevel = 4; break;
            case 5: p.refreshHz = 72; p.resolutionPct = 120; p.foveation = 1; p.gpuLevel = 4; break;
            default: break;
        }
        return p;
    }

    // --- storage ------------------------------------------------------------------------

    JSONObject toJson() throws JSONException {
        return new JSONObject().put("refresh", refreshHz).put("res", resolutionPct).put("fov", foveation)
                .put("dyn", dynamicFoveation).put("cpu", cpuLevel).put("gpu", gpuLevel);
    }

    static VrProfile fromJson(JSONObject o) {
        VrProfile p = new VrProfile();
        if (o == null) return p;
        p.refreshHz = o.optInt("refresh", 0);
        p.resolutionPct = o.optInt("res", 0);
        p.foveation = o.optInt("fov", -1);
        p.dynamicFoveation = o.optInt("dyn", -1);
        p.cpuLevel = o.optInt("cpu", -1);
        p.gpuLevel = o.optInt("gpu", -1);
        p.sanitize();
        return p;
    }

    /** Clamps every field to a supported value (stored or model-provided data). */
    void sanitize() {
        boolean okRate = refreshHz == 0;
        for (int r : REFRESH_RATES) okRate |= r == refreshHz;
        if (!okRate) refreshHz = 0;
        if (resolutionPct != 0) resolutionPct = Math.max(50, Math.min(150, resolutionPct));
        foveation = foveation < 0 ? -1 : Math.min(4, foveation);
        dynamicFoveation = dynamicFoveation < 0 ? -1 : Math.min(1, dynamicFoveation);
        cpuLevel = cpuLevel < 0 ? -1 : Math.min(5, cpuLevel);
        gpuLevel = gpuLevel < 0 ? -1 : Math.min(5, gpuLevel);
    }

    VrProfile copy() {
        return fromJson(safeJson());
    }

    private JSONObject safeJson() {
        try {
            return toJson();
        } catch (JSONException e) {
            return null;
        }
    }
}
