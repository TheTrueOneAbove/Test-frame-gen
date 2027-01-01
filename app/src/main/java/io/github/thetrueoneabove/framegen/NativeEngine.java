// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.view.Surface;

/** Thin wrapper around the native Vulkan frame generation engine. */
public final class NativeEngine {
    static {
        System.loadLibrary("framegen");
    }

    /** Frame generation backends (must match fg::Backend). */
    public static final int BACKEND_AUTO = 0;
    public static final int BACKEND_LSFG = 1;
    public static final int BACKEND_BUILTIN = 2;
    public static final int BACKEND_ZEROFG = 3;
    public static final int BACKEND_GHOST = 4;
    /** Ghostframe motion, frames predicted past the newest one (no added latency). */
    public static final int BACKEND_EXTRAP = 5;
    /** Ghostframe pyramid, one global camera shift instead of per-block motion (cheapest). */
    public static final int BACKEND_PAN = 6;

    private static String lastCreateError = "";
    private long handle;

    private NativeEngine(long handle) {
        this.handle = handle;
    }

    /** Creates an engine, or returns null (see {@link #lastCreateError()}). */
    public static NativeEngine create(Context context) {
        long h = nativeCreate(context.getFilesDir().getAbsolutePath(),
                context.getCacheDir().getAbsolutePath(), new Prefs(context).protectGame());
        if (h == 0) {
            lastCreateError = nativeLastCreateError();
            return null;
        }
        return new NativeEngine(h);
    }

    public static String lastCreateError() {
        return lastCreateError;
    }

    /** Creates (or replaces) the capture surface that a VirtualDisplay renders into. */
    public synchronized Surface createInput(int width, int height) {
        return handle != 0 ? nativeCreateInput(handle, width, height) : null;
    }

    /** Attaches the output surface (or detaches with null). Blocks until applied. */
    public synchronized boolean setOutput(Surface surface, float frameRate) {
        return handle != 0 && nativeSetOutput(handle, surface, frameRate);
    }

    public synchronized void applySettings(Prefs p, boolean bypass) {
        if (handle == 0) return;
        nativeSetConfig(handle, p.backend(), p.multiplier(), p.lsfgFlowScale(), p.lsfgPerformance(),
                p.allowFp16(), p.builtinFlowScale(), p.adaptive(), p.preRotate(), p.vsyncAlign(),
                bypass, p.processor(), p.protectGame(), p.upscaler(), p.aa(), p.sharpness(), p.lsfgModel4(),
                p.vibrance(), p.zerofgFlow());
    }

    public synchronized void setDisplayRefresh(float hz) {
        if (handle != 0) nativeSetDisplayRefresh(handle, hz);
    }

    public synchronized void start() {
        if (handle != 0) nativeStart(handle);
    }

    public synchronized void stop() {
        if (handle != 0) nativeStop(handle);
    }

    /** Processors (must match fg::Processor). */
    public static final int PROCESSOR_GPU = 0;
    public static final int PROCESSOR_HYBRID = 1;
    public static final int PROCESSOR_CPU = 2;
    /** LSFG on the GPU; when the game needs the GPU, the CPU finds the motion (as CPU + GPU). */
    public static final int PROCESSOR_LSFG_CPU = 3;

    /**
     * realFps, outputFps, processMs, backend (1 LSFG, 2 built-in, 3 CPU + GPU, 4 CPU, 5 ZeroFG, 6 Ghostframe, 7 Extrapolate, 8 Pan),
     * frames per real frame, w, h, gpuMs, protect level (0 = full settings), upscaler mode (0 none, 1 FSR 1, 2 SGSR, 3 Lanczos, 4 GSR 2), LSFG paused (1 = game already fills the display, 2 = GPU too busy to finish generated frames in time, 3 = paused by the user, any generator),
     * average game fps of the session, 1 % low of the session (0 until 100 frames)
     */
    public synchronized float[] stats() {
        float[] out = new float[13];
        if (handle != 0) nativeGetStats(handle, out);
        return out;
    }

    public synchronized String status() {
        return handle != 0 ? nativeGetStatus(handle) : "Stopped";
    }

    public synchronized void destroy() {
        if (handle != 0) {
            nativeStop(handle);
            nativeDestroy(handle);
            handle = 0;
        }
    }

    /** Extracts the LSFG shaders from a Lossless.dll copy. Returns null or an error. */
    public static String importDll(Context context, String dllPath) {
        return nativeImportDll(dllPath, context.getFilesDir().getAbsolutePath());
    }

    private static native long nativeCreate(String filesDir, String cacheDir, boolean lowPriority);
    private static native String nativeLastCreateError();
    private static native void nativeDestroy(long h);
    private static native Surface nativeCreateInput(long h, int width, int height);
    private static native boolean nativeSetOutput(long h, Surface surface, float frameRate);
    private static native void nativeSetConfig(long h, int backend, int multiplier,
            float lsfgFlowScale, boolean lsfgPerformance, boolean allowFp16,
            float builtinFlowScale, boolean adaptive, boolean preRotate, boolean vsyncAlign,
            boolean bypass, int processor, boolean protectGame, int upscaler, int aa, float sharpness,
            boolean lsfgModel4, float vibrance, int zerofgFlow);
    private static native void nativeSetDisplayRefresh(long h, float hz);
    private static native void nativeStart(long h);
    private static native void nativeStop(long h);
    private static native void nativeGetStats(long h, float[] out);
    private static native String nativeGetStatus(long h);
    private static native String nativeImportDll(String dllPath, String filesDir);
}
