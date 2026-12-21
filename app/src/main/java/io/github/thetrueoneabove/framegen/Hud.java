// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.graphics.Color;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.widget.TextView;

import java.util.Locale;

/** Small fps / status read-out updated twice per second. */
final class Hud {
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final TextView view;
    private final NativeEngine engine;
    private boolean running;

    /** Most recent read-out (also after a session ended) for the assistant's diagnostics. */
    static volatile String lastReport;
    static volatile long lastReportAt;

    private final Runnable tick = new Runnable() {
        @Override
        public void run() {
            if (!running) return;
            String report = format(engine.stats(), engine.status());
            lastReport = report;
            lastReportAt = System.currentTimeMillis();
            view.setText(report);
            handler.postDelayed(this, 500);
        }
    };

    Hud(TextView view, NativeEngine engine) {
        this.view = view;
        this.engine = engine;
        view.setTextColor(Color.WHITE);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        view.setShadowLayer(3f, 1f, 1f, Color.BLACK);
        view.setBackgroundColor(0x990F0E0C); // warm table black, readable over any game
        int pad = (int) (4 * view.getResources().getDisplayMetrics().density);
        view.setPadding(pad * 2, pad, pad * 2, pad);
    }

    void start() {
        if (running) return;
        running = true;
        handler.post(tick);
    }

    void stop() {
        running = false;
        handler.removeCallbacks(tick);
    }

    static String format(float[] s, String status) {
        String backend;
        switch ((int) s[3]) {
            case 1: backend = "LSFG"; break;
            case 2: backend = "Built-in"; break;
            case 3: backend = "CPU+GPU"; break;
            case 4: backend = "CPU"; break;
            case 5: backend = "ZeroFG"; break;
            case 6: backend = "Ghostframe"; break;
            case 7: backend = "Extrapolate"; break;
            case 8: backend = "Pan"; break;
            default: backend = "-";
        }
        String gpu = (int) s[3] == 4 ? "GPU 0 ms"
                : s.length > 7 && s[7] > 0 ? String.format(Locale.US, "GPU %.1f ms", s[7]) : "GPU -";
        int up = s.length > 9 ? (int) s[9] : 0;
        String fsr = up > 0 && up < Prefs.UPSCALERS.length ? " " + Prefs.UPSCALERS[up] : "";
        String protect = s.length > 8 && s[8] > 0 ? String.format(Locale.US, "  \u00b7  protecting game (%d)", (int) s[8]) : "";
        // Capture delivers nothing while the screen is still, so x1 there means "no motion", not "broken".
        String mode = s[0] < 1 ? backend + " waiting for motion (static screen)"
                : s.length > 10 && s[10] > 0 ? backend + " paused (game fills the display)"
                : String.format(Locale.US, "%s x%d", backend, (int) s[4]);
        return String.format(Locale.US,
                "game %.0f fps \u2192 %.0f fps  \u00b7  %s  \u00b7  %s  \u00b7  %dx%d%s%s%n%s",
                s[0], s[1], mode, gpu, (int) s[5], (int) s[6], fsr, protect, status);
    }
}
