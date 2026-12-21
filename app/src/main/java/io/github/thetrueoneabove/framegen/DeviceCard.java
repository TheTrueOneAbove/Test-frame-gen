// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.annotation.SuppressLint;
import android.app.ActivityManager;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES20;
import android.os.Build;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.util.Locale;

/**
 * Device checker: a drawn chip with the SoC name, then CPU and GPU names, live clocks and RAM
 * use, refreshed every second while on screen.
 */
@SuppressLint("ViewConstructor")
final class DeviceCard extends LinearLayout {
    // GPU clock nodes: Adreno (Hz), Mali devfreq (Hz), Samsung Exynos (MHz)
    private static final String[] GPU_CLOCKS = {
        "/sys/class/kgsl/kgsl-3d0/gpuclk",
        "/sys/class/kgsl/kgsl-3d0/devfreq/cur_freq",
        "/sys/kernel/gpu/gpu_clock",
        "/sys/class/misc/mali0/device/cur_freq",
    };
    private static String gpuName;

    private final TextView stats;
    private final IntSupplier processor;
    private final Runnable tick = this::update;

    interface IntSupplier {
        int get();
    }

    DeviceCard(Context ctx, UiKit ui, IntSupplier processor) {
        super(ctx);
        this.processor = processor;
        setOrientation(HORIZONTAL);
        setGravity(Gravity.CENTER_VERTICAL);
        setPadding(ui.px(16), ui.px(14), ui.px(16), ui.px(14));
        addView(new Chip(ctx, ui), new LayoutParams(ui.px(84), ui.px(84)));
        stats = ui.text("", R.style.FgCaption);
        stats.setPadding(ui.px(14), 0, 0, 0);
        stats.setLineSpacing(0, 1.15f);
        addView(stats, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        if (gpuName == null) {
            new Thread(() -> {
                String n = queryGpuName();
                post(() -> {
                    gpuName = n != null ? n : "unknown";
                    update();
                });
            }, "gpu-name").start();
        }
        update();
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        removeCallbacks(tick);
        post(tick);
    }

    @Override
    protected void onDetachedFromWindow() {
        removeCallbacks(tick);
        super.onDetachedFromWindow();
    }

    private void update() {
        StringBuilder b = new StringBuilder();
        int cores = Runtime.getRuntime().availableProcessors();
        b.append("CPU  ").append(socName()).append(" · ").append(cores).append(" cores\n");
        b.append("CPU clocks  ");
        boolean any = false;
        for (int i = 0; i < cores; i++) {
            long khz = readLong("/sys/devices/system/cpu/cpu" + i + "/cpufreq/scaling_cur_freq");
            if (i > 0) b.append(' ');
            if (khz > 0) {
                b.append(String.format(Locale.US, "%.1f", khz / 1e6));
                any = true;
            } else {
                b.append("off");
            }
        }
        b.append(any ? " GHz\n" : " (not readable)\n");

        b.append("GPU  ").append(gpuName == null ? "checking…" : gpuName).append('\n');
        long mhz = gpuMhz();
        b.append("GPU clock  ").append(mhz > 0 ? mhz + " MHz" : "locked by Android on this phone").append('\n');

        ActivityManager.MemoryInfo m = new ActivityManager.MemoryInfo();
        ActivityManager am = getContext().getSystemService(ActivityManager.class);
        if (am != null) {
            am.getMemoryInfo(m);
            b.append(String.format(Locale.US, "RAM  %.1f of %.1f GB used\n",
                    (m.totalMem - m.availMem) / 1e9, m.totalMem / 1e9));
        }

        int proc = processor.get();
        boolean ok = Prefs.upscalerSupported(2, proc);
        b.append("SGSR, GSR 2  ").append(ok ? "supported"
                : !Prefs.vulkan ? "not supported (no Vulkan 1.1)" : "not used by the CPU processor");
        stats.setText(b);
        if (isAttachedToWindow()) {
            removeCallbacks(tick);
            postDelayed(tick, 1000);
        }
    }

    static String socName() {
        String model = Build.SOC_MODEL;
        if (model == null || model.isEmpty() || Build.UNKNOWN.equals(model)) return Build.HARDWARE;
        String maker = Build.SOC_MANUFACTURER;
        return maker == null || maker.isEmpty() || Build.UNKNOWN.equals(maker) ? model : maker + " " + model;
    }

    private static long gpuMhz() {
        for (String path : GPU_CLOCKS) {
            long v = readLong(path);
            if (v > 0) return v >= 1_000_000 ? v / 1_000_000 : v;
        }
        return -1;
    }

    /** First number in a sysfs file, or -1 when SELinux or the kernel hides it. */
    static long readLong(String path) {
        try (BufferedReader r = new BufferedReader(new FileReader(new File(path)))) {
            String l = r.readLine();
            if (l == null) return -1;
            l = l.trim();
            int end = 0;
            while (end < l.length() && Character.isDigit(l.charAt(end))) end++;
            return end == 0 ? -1 : Long.parseLong(l.substring(0, end));
        } catch (Exception e) {
            return -1;
        }
    }

    /** GL_RENDERER from a throwaway 1×1 pbuffer; the display stays initialized (HWUI shares it). */
    private static String queryGpuName() {
        try {
            EGLDisplay d = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
            int[] ver = new int[2];
            if (!EGL14.eglInitialize(d, ver, 0, ver, 1)) return null;
            int[] attr = {EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT, EGL14.EGL_NONE};
            EGLConfig[] cfg = new EGLConfig[1];
            int[] n = new int[1];
            if (!EGL14.eglChooseConfig(d, attr, 0, cfg, 0, 1, n, 0) || n[0] == 0) return null;
            EGLContext c = EGL14.eglCreateContext(d, cfg[0], EGL14.EGL_NO_CONTEXT,
                    new int[] {EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE}, 0);
            EGLSurface s = EGL14.eglCreatePbufferSurface(d, cfg[0],
                    new int[] {EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE}, 0);
            String r = null;
            if (EGL14.eglMakeCurrent(d, s, s, c)) r = GLES20.glGetString(GLES20.GL_RENDERER);
            EGL14.eglMakeCurrent(d, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
            EGL14.eglDestroySurface(d, s);
            EGL14.eglDestroyContext(d, c);
            return r;
        } catch (Throwable t) {
            return null;
        }
    }

    /** Generic drawn processor package: pins, die and the SoC name. No vendor marks. */
    private static final class Chip extends View {
        private final Paint body = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint edge = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint die = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint pin = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint label = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint small = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF r = new RectF();
        private final float dp;
        private final String name;

        Chip(Context ctx, UiKit ui) {
            super(ctx);
            dp = ctx.getResources().getDisplayMetrics().density;
            int accent = ui.color(R.color.fg_accent);
            body.setColor(ui.color(R.color.fg_surface_high));
            edge.setStyle(Paint.Style.STROKE);
            edge.setStrokeWidth(dp);
            edge.setColor((accent & 0x00FFFFFF) | 0x99000000);
            die.setColor((accent & 0x00FFFFFF) | 0x26000000);
            pin.setColor(ui.color(R.color.fg_text_3));
            pin.setStrokeWidth(1.5f * dp);
            pin.setStrokeCap(Paint.Cap.ROUND);
            label.setColor(ui.color(R.color.fg_text));
            label.setTypeface(UiKit.medium(ctx));
            label.setTextAlign(Paint.Align.CENTER);
            small.setColor(ui.color(R.color.fg_text_2));
            small.setTextAlign(Paint.Align.CENTER);
            small.setTextSize(8 * dp);
            String m = Build.SOC_MODEL;
            name = m == null || m.isEmpty() || Build.UNKNOWN.equals(m) ? Build.HARDWARE : m;
            setContentDescription("Processor " + socName());
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), s = Math.min(w, h);
            float pinLen = 7 * dp, inset = pinLen + dp;
            float left = (w - s) / 2 + inset, top = (h - s) / 2 + inset;
            float size = s - 2 * inset;
            // six pins per side
            for (int i = 0; i < 6; i++) {
                float t = top + size * (i + 0.5f) / 6, x = left + size * (i + 0.5f) / 6;
                c.drawLine(left - pinLen, t, left, t, pin);
                c.drawLine(left + size, t, left + size + pinLen, t, pin);
                c.drawLine(x, top - pinLen, x, top, pin);
                c.drawLine(x, top + size, x, top + size + pinLen, pin);
            }
            r.set(left, top, left + size, top + size);
            c.drawRoundRect(r, 6 * dp, 6 * dp, body);
            c.drawRoundRect(r, 6 * dp, 6 * dp, edge);
            r.inset(size * 0.16f, size * 0.16f);
            c.drawRoundRect(r, 3 * dp, 3 * dp, die);
            // shrink the name until it fits the die
            float ts = 13 * dp;
            label.setTextSize(ts);
            while (label.measureText(name) > r.width() - 2 * dp && ts > 6 * dp) label.setTextSize(ts -= dp);
            float cy = r.centerY();
            c.drawText(name, r.centerX(), cy + ts * 0.2f, label);
            c.drawText("CPU · GPU", r.centerX(), cy + ts * 0.2f + 10 * dp, small);
            // pin-1 dot
            c.drawCircle(left + 5 * dp, top + 5 * dp, 1.6f * dp, small);
        }
    }
}
