// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.app.Activity;
import android.content.Context;
import android.content.res.Configuration;
import android.hardware.display.DisplayManager;
import android.os.RemoteException;
import android.os.SystemClock;
import android.view.Display;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.TreeSet;

/**
 * Samsung DeX and other desktop / external-monitor setups.
 *
 * <p>DeX detection follows Samsung's developer guide: the Samsung-only
 * {@code Configuration.semDesktopModeEnabled} field compared with
 * {@code SEM_DESKTOP_MODE_ENABLED}, read by reflection (absent on other phones).
 */
final class DexSupport {
    private DexSupport() {}

    /** Samsung DeX desktop mode is active for this context's configuration. */
    static boolean isDexMode(Context ctx) {
        return isDexMode(ctx.getResources().getConfiguration());
    }

    /** Samsung's fields on {@code config} (any object, so it can be tested off-device). */
    static boolean isDexMode(Object config) {
        try {
            Class<?> c = config.getClass();
            int enabledValue = c.getField("SEM_DESKTOP_MODE_ENABLED").getInt(c);
            int current = c.getField("semDesktopModeEnabled").getInt(config);
            return current == enabledValue;
        } catch (ReflectiveOperationException | RuntimeException e) {
            return false; // not a Samsung device with DeX
        }
    }

    /** The activity is on an external monitor (DeX, or another desktop mode). */
    static boolean onExternalDisplay(Activity a) {
        Display d = displayOf(a);
        return d != null && d.getDisplayId() != Display.DEFAULT_DISPLAY;
    }

    /** The activity's display, or null when it has none yet. */
    static Display displayOf(Activity a) {
        try {
            return a.getDisplay();
        } catch (UnsupportedOperationException e) {
            return null; // not attached to a window
        }
    }

    /** Desktop-style window: DeX, an external monitor or a desk-mode configuration. */
    static boolean desktop(Activity a) {
        int ui = a.getResources().getConfiguration().uiMode & Configuration.UI_MODE_TYPE_MASK;
        return isDexMode(a) || onExternalDisplay(a) || ui == Configuration.UI_MODE_TYPE_DESK;
    }

    /** Monitors other than the phone's own screen (excludes FrameGen's private display). */
    static List<Display> externalDisplays(Context ctx) {
        List<Display> out = new ArrayList<>();
        DisplayManager dm = ctx.getSystemService(DisplayManager.class);
        if (dm == null) return out;
        for (Display d : dm.getDisplays()) {
            if (d.getDisplayId() == Display.DEFAULT_DISPLAY) continue;
            if ("FrameGen".equals(d.getName())) continue;
            if ((d.getFlags() & Display.FLAG_PRIVATE) != 0) continue;
            out.add(d);
        }
        return out;
    }

    /** Refresh rates Android offers at the display's current resolution, ascending. */
    static float[] refreshRates(Display d) {
        Display.Mode cur = d.getMode();
        TreeSet<Float> rates = new TreeSet<>();
        for (Display.Mode m : d.getSupportedModes()) {
            if (m.getPhysicalWidth() == cur.getPhysicalWidth() && m.getPhysicalHeight() == cur.getPhysicalHeight())
                rates.add((float) Math.round(m.getRefreshRate() * 100f) / 100f);
        }
        if (rates.isEmpty()) rates.add((float) Math.round(d.getRefreshRate() * 100f) / 100f);
        float[] out = new float[rates.size()];
        int i = 0;
        for (Float r : rates) out[i++] = r;
        return out;
    }

    static String hz(float rate) {
        return Math.abs(rate - Math.round(rate)) < 0.05f
                ? String.format(Locale.US, "%d Hz", Math.round(rate))
                : String.format(Locale.US, "%.2f Hz", rate);
    }

    /** e.g. "1920 × 1080 at 60 Hz · offered: 60 Hz, 120 Hz" */
    static String describe(Display d) {
        Display.Mode cur = d.getMode();
        StringBuilder sb = new StringBuilder();
        sb.append(cur.getPhysicalWidth()).append(" × ").append(cur.getPhysicalHeight())
                .append(" at ").append(hz(d.getRefreshRate())).append(" · offered: ");
        float[] rates = refreshRates(d);
        for (int i = 0; i < rates.length; i++) {
            if (i > 0) sb.append(", ");
            sb.append(hz(rates[i]));
        }
        return sb.toString();
    }

    /** Highest refresh rate Android offers at the current resolution. */
    static float maxOffered(Display d) {
        float[] rates = refreshRates(d);
        return rates.length == 0 ? d.getRefreshRate() : rates[rates.length - 1];
    }

    /**
     * Size of the game's virtual display for a monitor: the monitor's resolution (landscape)
     * times the render scale, so FSR has a sensible target whatever the window size.
     */
    static int[] virtualSizeForMonitor(Display d, float scale) {
        Display.Mode m = d.getMode();
        int w = Math.max(m.getPhysicalWidth(), m.getPhysicalHeight());
        int h = Math.min(m.getPhysicalWidth(), m.getPhysicalHeight());
        return new int[] {DisplayUtil.even(Math.round(w * scale)), DisplayUtil.even(Math.round(h * scale))};
    }

    /**
     * Asks Android, with Shizuku (ADB-level) rights, to prefer the monitor's fastest mode at its
     * current resolution, then checks whether it switched. Blocking: call off the main thread.
     * Returns a message for the user.
     */
    static String requestMaxRefresh(Context ctx, IPrivilegedService s, int displayId) {
        DisplayManager dm = ctx.getSystemService(DisplayManager.class);
        Display d = dm == null ? null : dm.getDisplay(displayId);
        if (d == null) return "The monitor is no longer connected.";
        float now = d.getRefreshRate();
        float best = maxOffered(d);
        Display.Mode cur = d.getMode();
        String size = cur.getPhysicalWidth() + " × " + cur.getPhysicalHeight();
        if (best <= now + 0.5f) {
            if (best >= 100f) return "Already at " + hz(now) + ", the fastest mode offered at " + size + ".";
            return "Android only offers " + hz(best) + " for this monitor at " + size + ". On Galaxy "
                    + "phones One UI's DeX caps external monitors (often at 60 Hz) and an ADB-level "
                    + "app like Shizuku can't lift that cap. FrameGen still fills every refresh.";
        }
        try {
            String err = s.setPreferredDisplayMode(displayId, cur.getPhysicalWidth(), cur.getPhysicalHeight(), best);
            if (err != null) return "Android refused the request: " + err;
        } catch (RemoteException e) {
            return "Shizuku service error: " + e.getMessage();
        }
        for (int i = 0; i < 25; i++) {
            SystemClock.sleep(100);
            Display again = dm.getDisplay(displayId);
            if (again == null) return "The monitor disconnected.";
            if (again.getRefreshRate() >= best - 0.5f)
                return "The monitor now runs at " + hz(again.getRefreshRate()) + ".";
        }
        Display again = dm.getDisplay(displayId);
        return "Requested " + hz(best) + ", but the monitor stays at "
                + hz(again != null ? again.getRefreshRate() : now) + ": DeX keeps its own limit. "
                + "Use Reset to remove the request.";
    }

    /** Removes the preferred mode set by {@link #requestMaxRefresh}. Blocking. */
    static String resetRefresh(IPrivilegedService s, int displayId) {
        try {
            String err = s.clearPreferredDisplayMode(displayId);
            return err == null ? "Removed FrameGen's refresh rate request." : "Couldn't reset: " + err;
        } catch (RemoteException e) {
            return "Shizuku service error: " + e.getMessage();
        }
    }
}
