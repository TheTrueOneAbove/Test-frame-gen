// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ComponentName;
import android.content.ServiceConnection;
import android.content.pm.ActivityInfo;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.PixelFormat;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.RemoteException;
import android.util.Log;
import android.view.Display;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.PopupMenu;
import android.widget.TextView;
import android.widget.Toast;
import android.window.OnBackInvokedDispatcher;

/**
 * Shizuku mode: the game runs on a private virtual display that renders
 * straight into the engine's capture surface (no screen capture, no overlay,
 * no feedback loop). This activity shows the generated frames full screen and
 * forwards touches and the back gesture to the game.
 */
@SuppressLint({"SourceLockedOrientationActivity", "ClickableViewAccessibility"})
public final class VirtualDisplayActivity extends Activity implements SurfaceHolder.Callback {
    private static final String TAG = "FrameGen";

    private final Handler handler = new Handler(Looper.getMainLooper());
    private Prefs prefs;
    private NativeEngine engine;
    private SurfaceView surfaceView;
    private Hud hud;
    private IPrivilegedService service;
    private boolean bound;
    private int displayId = -1;
    private int vdWidth;
    private int vdHeight;
    private float refreshRate = 60f;
    private boolean bypass;
    private boolean launched;
    private SurfaceHolder pendingHolder;

    /** The running Shizuku session, if any (main thread only). */
    private static java.lang.ref.WeakReference<VirtualDisplayActivity> active = new java.lang.ref.WeakReference<>(null);

    static boolean isRunning() {
        return active.get() != null;
    }

    /** Pushes changed settings into the running session. */
    static void applyLive() {
        VirtualDisplayActivity a = active.get();
        if (a != null && a.engine != null) a.engine.applySettings(a.prefs, a.bypass);
    }

    /** Ends the running session (the game returns to the main screen). */
    static void stopLive() {
        VirtualDisplayActivity a = active.get();
        if (a != null) a.finish();
    }

    private final ServiceConnection connection = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            service = IPrivilegedService.Stub.asInterface(binder);
            maybeStartSession();
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            service = null;
            if (!isFinishing()) {
                Toast.makeText(VirtualDisplayActivity.this, "Shizuku service disconnected",
                        Toast.LENGTH_LONG).show();
                finish();
            }
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = new Prefs(this);
        if (prefs.targetPackage().isEmpty() || !ShizukuHelper.granted()) {
            Toast.makeText(this, "Pick a game and grant Shizuku access first", Toast.LENGTH_LONG).show();
            finish();
            return;
        }
        switch (prefs.orientation()) {
            case Prefs.ORIENT_LANDSCAPE:
                setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
                break;
            case Prefs.ORIENT_PORTRAIT:
                setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT);
                break;
            default:
                setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LOCKED);
                break;
        }

        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        Display display = getDisplay();
        Display.Mode best = DisplayUtil.bestMode(display);
        refreshRate = DisplayUtil.maxRefreshRate(display);
        WindowManager.LayoutParams wlp = getWindow().getAttributes();
        wlp.preferredDisplayModeId = best.getModeId();
        wlp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        getWindow().setAttributes(wlp);

        engine = NativeEngine.create(this);
        if (engine == null) {
            Toast.makeText(this, "Vulkan engine failed: " + NativeEngine.lastCreateError(),
                    Toast.LENGTH_LONG).show();
            finish();
            return;
        }
        engine.setDisplayRefresh(refreshRate);
        engine.applySettings(prefs, false);

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        surfaceView = new SurfaceView(this);
        surfaceView.getHolder().setFormat(PixelFormat.OPAQUE);
        surfaceView.getHolder().addCallback(this);
        surfaceView.setOnTouchListener((v, ev) -> {
            forwardTouch(v, ev);
            return true;
        });
        root.addView(surfaceView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        float density = getResources().getDisplayMetrics().density;
        if (BuildConfig.QUEST) {
            // VR: a large control bar that appears when the ray / hand points at the top of the game
            new VrControlBar(this, new VrControlBar.Actions() {
                @Override
                public boolean generationPaused() {
                    return bypass;
                }

                @Override
                public void toggleGeneration() {
                    bypass = !bypass;
                    if (engine != null) engine.applySettings(prefs, bypass);
                }

                @Override
                public void back() {
                    sendBack();
                }

                @Override
                public void stop() {
                    finish();
                }
            }).attachTo(root, surfaceView);
        } else {
            Button menu = new Button(this);
            menu.setText("⋮");
            menu.setTextColor(Color.WHITE);
            menu.setAlpha(0.45f);
            menu.setBackgroundColor(0x80000000);
            menu.setOnClickListener(this::showMenu);
            FrameLayout.LayoutParams mlp = new FrameLayout.LayoutParams(
                    (int) (40 * density), (int) (40 * density), Gravity.TOP | Gravity.END);
            mlp.setMargins(0, (int) (8 * density), (int) (8 * density), 0);
            root.addView(menu, mlp);
        }

        if (prefs.showHud()) {
            TextView text = new TextView(this);
            FrameLayout.LayoutParams hlp = new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                    Gravity.TOP | Gravity.START);
            hlp.setMargins((int) (8 * density), (int) (8 * density), 0, 0);
            root.addView(text, hlp);
            hud = new Hud(text, engine);
        }
        setContentView(root);
        hideSystemBars();

        getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::sendBack);

        ShizukuHelper.bind(this, ShizukuHelper.TAG_SESSION, connection);
        bound = true;
        active = new java.lang.ref.WeakReference<>(this);
    }

    private void hideSystemBars() {
        WindowInsetsController c = getWindow().getInsetsController();
        if (c != null) {
            c.hide(WindowInsets.Type.systemBars());
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
    }

    private void showMenu(View anchor) {
        PopupMenu pm = new PopupMenu(this, anchor);
        pm.getMenu().add(0, 1, 0, bypass ? "Resume frame generation" : "Pause frame generation");
        pm.getMenu().add(0, 2, 1, "Back (to game)");
        pm.getMenu().add(0, 3, 2, "Stop and return game to the screen");
        pm.setOnMenuItemClickListener(item -> {
            switch (item.getItemId()) {
                case 1:
                    bypass = !bypass;
                    engine.applySettings(prefs, bypass);
                    return true;
                case 2:
                    sendBack();
                    return true;
                case 3:
                    finish();
                    return true;
                default:
                    return false;
            }
        });
        pm.show();
    }

    private void sendBack() {
        IPrivilegedService s = service;
        if (s != null && displayId >= 0) {
            try {
                s.injectKey(KeyEvent.KEYCODE_BACK, displayId);
            } catch (RemoteException e) {
                Log.w(TAG, "back injection failed", e);
            }
        }
    }

    private void forwardTouch(View v, MotionEvent ev) {
        IPrivilegedService s = service;
        if (s == null || displayId < 0 || v.getWidth() == 0 || v.getHeight() == 0) return;
        // Same aspect-fit rule as the native presenter: the picture fills the
        // view when the aspect ratios match (within 1%), otherwise it is
        // letterboxed (e.g. when Android ignores the orientation request on
        // large screens).
        float viewW = v.getWidth();
        float viewH = v.getHeight();
        float sx = vdWidth / viewW;
        float sy = vdHeight / viewH;
        float offX = 0f;
        float offY = 0f;
        float viewAspect = viewW / viewH;
        float contentAspect = vdWidth / (float) vdHeight;
        if (Math.abs(viewAspect / contentAspect - 1f) >= 0.01f) {
            float fit = Math.min(viewW / vdWidth, viewH / vdHeight);
            offX = (viewW - vdWidth * fit) / 2f;
            offY = (viewH - vdHeight * fit) / 2f;
            sx = sy = 1f / fit;
        }
        MotionEvent copy = MotionEvent.obtain(ev);
        Matrix m = new Matrix();
        m.setTranslate(-offX, -offY);
        m.postScale(sx, sy);
        copy.transform(m);
        try {
            s.injectMotion(copy, displayId);
        } catch (RemoteException e) {
            Log.w(TAG, "touch injection failed", e);
        } finally {
            copy.recycle();
        }
    }

    private void maybeStartSession() {
        SurfaceHolder holder = pendingHolder;
        IPrivilegedService s = service;
        if (launched || holder == null || s == null) return;
        int w = holder.getSurfaceFrame().width();
        int h = holder.getSurfaceFrame().height();
        if (w <= 0 || h <= 0) return;
        launched = true;

        float scale = prefs.renderScalePercent() / 100f;
        vdWidth = DisplayUtil.even(Math.round(w * scale));
        vdHeight = DisplayUtil.even(Math.round(h * scale));
        int dpi = Math.max(72, Math.round(getResources().getConfiguration().densityDpi * scale));
        android.view.Surface input = engine.createInput(vdWidth, vdHeight);
        if (input == null) {
            fail("Could not create the capture surface");
            return;
        }
        try {
            displayId = s.createDisplay(input, vdWidth, vdHeight, dpi);
            if (displayId < 0) {
                fail("Virtual display failed: " + s.lastError());
                return;
            }
            engine.setOutput(holder.getSurface(), refreshRate);
            engine.start();
            if (hud != null) hud.start();
            String component = prefs.targetPackage() + "/" + prefs.targetActivity();
            String err = s.launchApp(displayId, component, prefs.restartApp());
            if (err != null) {
                Toast.makeText(this, err, Toast.LENGTH_LONG).show();
            }
            Log.i(TAG, "session started on display " + displayId + " " + vdWidth + "x" + vdHeight);
        } catch (RemoteException e) {
            fail("Shizuku service error: " + e.getMessage());
        }
    }

    private void fail(String message) {
        Log.e(TAG, message);
        Toast.makeText(this, message, Toast.LENGTH_LONG).show();
        finish();
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        // size arrives in surfaceChanged
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        pendingHolder = holder;
        if (!launched) {
            maybeStartSession();
        } else if (engine != null) {
            engine.setOutput(holder.getSurface(), refreshRate);
        }
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        pendingHolder = null;
        if (engine != null) engine.setOutput(null, 0f);
    }

    @Override
    protected void onDestroy() {
        if (active.get() == this) active.clear();
        if (hud != null) hud.stop();
        if (engine != null) {
            engine.stop();
            engine.setOutput(null, 0f);
        }
        IPrivilegedService s = service;
        if (s != null) {
            try {
                s.releaseDisplay(); // the game moves back to the main screen
            } catch (RemoteException ignored) {
                // service died
            }
        }
        if (bound) ShizukuHelper.unbind(this, ShizukuHelper.TAG_SESSION, connection);
        bound = false;
        service = null;
        if (engine != null) engine.destroy();
        engine = null;
        handler.removeCallbacksAndMessages(null);
        super.onDestroy();
    }
}
