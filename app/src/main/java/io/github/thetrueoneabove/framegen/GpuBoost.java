// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;

/** Root option: GPU governor on "performance" while frame generation runs, restored after. */
final class GpuBoost {
    private static final String PREV = "gpuGovPrev";

    private GpuBoost() {}

    static void start(Context ctx) {
        Prefs prefs = new Prefs(ctx);
        if (!prefs.raw().getBoolean("gpuBoost", false) || !ShizukuHelper.root()) return;
        ShizukuOneShot.run(ctx.getApplicationContext(), s -> "=" + s.gpuGovernor("performance"), r -> {
            String was = governor(r);
            if (was != null && !was.equals("performance")) {
                // keep the first value seen: a crash between start and stop must not save "performance"
                if (prefs.raw().getString(PREV, "").isEmpty()) prefs.raw().edit().putString(PREV, was).apply();
                AppLog.i("gpuboost", "GPU governor " + was + " -> performance");
            }
            // the session ended while this call was running, so its stop() found nothing to restore
            if (!MainActivity.sessionRunning()) stop(ctx);
        });
    }

    static void stop(Context ctx) {
        Prefs prefs = new Prefs(ctx);
        String prev = prefs.raw().getString(PREV, "");
        if (prev.isEmpty() || !ShizukuHelper.root()) return;
        ShizukuOneShot.run(ctx.getApplicationContext(), s -> "=" + s.gpuGovernor(prev), r -> {
            // a name the kernel does not know can never be restored
            if (r != null && r.startsWith("=!Not available")) prefs.raw().edit().remove(PREV).apply();
            if (governor(r) != null) {
                prefs.raw().edit().remove(PREV).apply();
                AppLog.i("gpuboost", "GPU governor restored to " + prev);
            }
        });
    }

    /** The governor in a "=name" reply; null (logged) for "=!error" and for Shizuku errors, which have no "=". */
    static String governor(String reply) {
        if (reply != null && reply.startsWith("=") && !reply.startsWith("=!")) return reply.substring(1);
        AppLog.e("gpuboost", String.valueOf(reply));
        return null;
    }
}
