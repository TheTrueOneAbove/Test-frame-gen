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
        ShizukuOneShot.run(ctx.getApplicationContext(), s -> s.gpuGovernor("performance"), r -> {
            if (r != null && r.startsWith("!")) {
                AppLog.e("gpuboost", r.substring(1));
            } else if (r != null && !r.equals("performance")) {
                // keep the first value seen: a crash between start and stop must not save "performance"
                if (prefs.raw().getString(PREV, "").isEmpty()) prefs.raw().edit().putString(PREV, r).apply();
                AppLog.i("gpuboost", "GPU governor " + r + " -> performance");
            }
        });
    }

    static void stop(Context ctx) {
        Prefs prefs = new Prefs(ctx);
        String prev = prefs.raw().getString(PREV, "");
        if (prev.isEmpty() || !ShizukuHelper.root()) return;
        ShizukuOneShot.run(ctx.getApplicationContext(), s -> s.gpuGovernor(prev), r -> {
            if (r != null && r.startsWith("!")) AppLog.e("gpuboost", r.substring(1));
            else {
                prefs.raw().edit().remove(PREV).apply();
                AppLog.i("gpuboost", "GPU governor restored to " + prev);
            }
        });
    }
}
