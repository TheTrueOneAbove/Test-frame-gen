// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.graphics.PixelFormat;
import android.hardware.input.InputManager;
import android.os.Build;
import android.provider.Settings;
import android.view.Display;
import android.view.Gravity;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.widget.Toast;
import java.util.function.Consumer;

/**
 * Full-screen, non-touchable overlay that shows the generated frames on top
 * of the captured game. Hosted as an accessibility overlay when the FrameGen
 * accessibility service is on (trusted: full opacity with touch pass-through),
 * otherwise as an app overlay at the highest opacity Android still lets
 * touches through (normally 80%).
 */
final class OverlayHost implements SurfaceHolder.Callback {
    private static final String TAG = "FrameGen";

    private final Context context;
    private final NativeEngine engine;
    private final Prefs prefs;
    private final float refreshRate;
    private WindowManager wm;
    private FrameLayout root;
    private Hud hud;
    private Crosshair crosshair;
    private boolean trusted;
    private Consumer<Integer> recordingCallback;

    OverlayHost(Context context, NativeEngine engine, Prefs prefs, float refreshRate) {
        this.context = context;
        this.engine = engine;
        this.prefs = prefs;
        this.refreshRate = refreshRate;
    }

    /** @return false when neither the accessibility service nor the overlay permission is available */
    boolean show() {
        if (root != null) return true;
        Display display = DisplayUtil.defaultDisplay(context);
        Context wctx;
        int type;
        float alpha = 1f;
        FgAccessibilityService a11y = FgAccessibilityService.get();
        if (a11y != null) {
            wctx = a11y;
            type = WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY;
            trusted = true;
        } else if (Settings.canDrawOverlays(context)) {
            type = WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY;
            wctx = context.createWindowContext(display, type, null);
            InputManager im = context.getSystemService(InputManager.class);
            alpha = Math.min(1f, im.getMaximumObscuringOpacityForTouch());
            trusted = false;
        } else {
            return false;
        }
        wm = wctx.getSystemService(WindowManager.class);

        root = new FrameLayout(wctx);
        SurfaceView surface = new SurfaceView(wctx);
        surface.getHolder().setFormat(PixelFormat.OPAQUE);
        surface.getHolder().addCallback(this);
        root.addView(surface, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        crosshair = Crosshair.addTo(root, prefs);
        TextView text = new TextView(wctx);
        FrameLayout.LayoutParams hlp = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.START);
        int m = (int) (24 * wctx.getResources().getDisplayMetrics().density);
        hlp.setMargins(m, m, m, m);
        root.addView(text, hlp);
        hud = new Hud(text, engine);
        hud.apply(prefs);

        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                WindowManager.LayoutParams.MATCH_PARENT,
                WindowManager.LayoutParams.MATCH_PARENT,
                type,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                        | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE
                        | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                        | WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED
                        | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.TOP | Gravity.START;
        lp.alpha = alpha;
        lp.layoutInDisplayCutoutMode =
                WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        lp.setFitInsetsTypes(0);
        lp.preferredDisplayModeId = DisplayUtil.bestMode(display).getModeId();
        lp.setTitle("FrameGen");
        try {
            wm.addView(root, lp);
        } catch (RuntimeException e) {
            AppLog.e(TAG, "overlay addView failed", e);
            if (hud != null) hud.stop();
            root = null;
            return false;
        }
        AppLog.i(TAG, "overlay shown, trusted=" + trusted + " alpha=" + alpha);
        watchSelfCapture();
        return true;
    }

    boolean isTrusted() {
        return trusted;
    }

    void applyHud() {
        if (crosshair != null) crosshair.apply(prefs);
        if (hud != null) hud.apply(prefs);
    }

    void setVisible(boolean visible) {
        if (root != null) root.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    /**
     * Capturing "Entire screen" records our own overlay, so the engine interpolates its own output
     * and real fps reads as the display refresh. Android 15+ can tell us when that happens.
     */
    private void watchSelfCapture() {
        if (Build.VERSION.SDK_INT < 35) return;
        recordingCallback = state -> {
            if (state != WindowManager.SCREEN_RECORDING_STATE_VISIBLE) return;
            AppLog.w(TAG, "overlay is visible in the screen capture (Entire screen picked); frame generation sees its own output");
            Toast.makeText(context, "Pick \"A single app\" (your game) when starting, not \"Entire screen\"", Toast.LENGTH_LONG).show();
        };
        try {
            recordingCallback.accept(wm.addScreenRecordingCallback(context.getMainExecutor(), recordingCallback));
        } catch (RuntimeException e) {
            AppLog.w(TAG, "screen recording callback unavailable", e);
            recordingCallback = null;
        }
    }

    void hide() {
        if (recordingCallback != null && Build.VERSION.SDK_INT >= 35) wm.removeScreenRecordingCallback(recordingCallback);
        recordingCallback = null;
        if (hud != null) hud.stop();
        hud = null;
        if (root != null) {
            try {
                wm.removeViewImmediate(root);
            } catch (RuntimeException e) {
                AppLog.w(TAG, "overlay remove failed", e);
            }
        }
        root = null;
        engine.setOutput(null, 0f);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        // wait for surfaceChanged, which carries the final size
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        if (!engine.setOutput(holder.getSurface(), refreshRate))
            AppLog.e(TAG, "engine could not attach to the overlay surface");
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        engine.setOutput(null, 0f);
    }
}
