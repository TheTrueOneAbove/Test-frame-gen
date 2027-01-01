// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.os.SystemClock;

import java.util.Locale;

/** One-line summary of a finished session, kept for the Tuning page. */
final class SessionReport {
    private final Context context;
    private final long startMs = SystemClock.elapsedRealtime();
    private final float startC;

    SessionReport(Context context) {
        this.context = context.getApplicationContext();
        startC = batteryC(this.context);
    }

    /** Call while the engine still exists. Sessions without enough frames keep the previous summary. */
    void finish(NativeEngine engine, Prefs prefs, String game) {
        float[] s = engine.stats();
        if (s == null || s.length <= 12 || s[12] <= 0) return;
        String line = format(game, SystemClock.elapsedRealtime() - startMs, s[11], s[12], startC, batteryC(context));
        prefs.raw().edit().putString("lastSession", line).apply();
        AppLog.i("FrameGen", "session: " + line);
    }

    static String format(String game, long ms, float avg, float low1, float startC, float endC) {
        long min = ms / 60000;
        String time = min > 0 ? min + " min" : ms / 1000 + " s";
        String temp = Float.isNaN(startC) || Float.isNaN(endC) ? ""
                : String.format(Locale.US, "  \u00b7  battery %.0f \u2192 %.0f \u00b0C", startC, endC);
        return String.format(Locale.US, "%s%s  \u00b7  average %.0f fps  \u00b7  1%% low %.0f fps%s",
                game.isEmpty() ? "" : game + "  \u00b7  ", time, avg, low1, temp);
    }

    private static float batteryC(Context context) {
        Intent i = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        int t = i == null ? Integer.MIN_VALUE : i.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
        return t == Integer.MIN_VALUE ? Float.NaN : t / 10f;
    }
}
