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

    private final Runnable tick = new Runnable() {
        @Override
        public void run() {
            if (!running) return;
            view.setText(format(engine.stats(), engine.status()));
            handler.postDelayed(this, 500);
        }
    };

    Hud(TextView view, NativeEngine engine) {
        this.view = view;
        this.engine = engine;
        view.setTextColor(Color.WHITE);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        view.setShadowLayer(3f, 1f, 1f, Color.BLACK);
        view.setBackgroundColor(0x66000000);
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
        String backend = s[3] == 1 ? "LSFG" : s[3] == 2 ? "Built-in" : "-";
        return String.format(Locale.US, "%.0f → %.0f fps  ·  %s x%d  ·  %.1f ms  ·  %dx%d\n%s",
                s[0], s[1], backend, (int) s[4], s[2], (int) s[5], (int) s[6], status);
    }
}
