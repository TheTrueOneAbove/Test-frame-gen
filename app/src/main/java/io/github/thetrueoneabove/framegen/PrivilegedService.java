// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.annotation.SuppressLint;
import android.content.AttributionSource;
import android.content.Context;
import android.content.ContextWrapper;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.os.IBinder;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.lang.reflect.Constructor;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;

/**
 * Runs inside a process started by Shizuku as the shell (or root) user. It
 * owns the private virtual display the game renders into, launches the game
 * on it and injects touch / key input. Uses hidden APIs, which are allowed in
 * this app_process-based process.
 */
@SuppressLint({"PrivateApi", "DiscouragedPrivateApi", "BlockedPrivateApi"})
public class PrivilegedService extends IPrivilegedService.Stub {
    private static final String TAG = "FrameGenPriv";
    private static final String SHELL_PACKAGE = "com.android.shell";

    // DisplayManager.VIRTUAL_DISPLAY_FLAG_* (several are @hide)
    private static final int FLAG_PUBLIC = 1;
    private static final int FLAG_PRESENTATION = 1 << 1;
    private static final int FLAG_OWN_CONTENT_ONLY = 1 << 3;
    private static final int FLAG_SUPPORTS_TOUCH = 1 << 6;
    private static final int FLAG_TRUSTED = 1 << 10;
    private static final int FLAG_OWN_DISPLAY_GROUP = 1 << 11;
    private static final int FLAG_ALWAYS_UNLOCKED = 1 << 12;
    private static final int FLAG_TOUCH_FEEDBACK_DISABLED = 1 << 13;
    private static final int FLAG_OWN_FOCUS = 1 << 14;
    private static final int FLAG_DEVICE_DISPLAY_GROUP = 1 << 15;

    private static final int INJECT_ASYNC = 0;

    private final Context baseContext;
    private VirtualDisplay display;
    private String lastError = "";
    private Object inputManager;
    private Method injectMethod;
    private Method setDisplayIdMethod;

    /** Used by Shizuku servers older than v13. */
    public PrivilegedService() {
        this(null);
    }

    /** Shizuku v13+ passes a context. */
    public PrivilegedService(Context context) {
        baseContext = context;
    }

    /** Context that identifies itself as the shell package, as the system expects for this uid. */
    private static final class ShellContext extends ContextWrapper {
        ShellContext(Context base) {
            super(base);
        }

        @Override
        public String getPackageName() {
            return SHELL_PACKAGE;
        }

        @Override
        public String getOpPackageName() {
            return SHELL_PACKAGE;
        }

        @Override
        public AttributionSource getAttributionSource() {
            return new AttributionSource.Builder(Process.myUid()).setPackageName(SHELL_PACKAGE).build();
        }

        @Override
        public int getDeviceId() {
            return 0; // Context.DEVICE_ID_DEFAULT
        }

        @Override
        public Context getApplicationContext() {
            return this;
        }
    }

    private Context systemContext() throws Exception {
        if (baseContext != null) return baseContext;
        Class<?> at = Class.forName("android.app.ActivityThread");
        Object thread = at.getMethod("currentActivityThread").invoke(null);
        if (thread == null) {
            thread = at.getMethod("systemMain").invoke(null);
        }
        return (Context) at.getMethod("getSystemContext").invoke(thread);
    }

    @Override
    public void destroy() {
        releaseDisplay();
        System.exit(0);
    }

    @Override
    public String gpuGovernor(String value) {
        if (Process.myUid() != 0) return "!Needs root";
        java.io.File node = gpuGovernorNode();
        if (node == null) return "!No GPU governor found";
        try {
            String prev = readLine(node);
            if (value != null && !value.isEmpty()) {
                // only names the kernel lists, so nothing else can be written to sysfs
                String avail = readLine(new java.io.File(node.getParentFile(), "available_governors"));
                if (!(" " + avail + " ").contains(" " + value + " ")) return "!Not available: " + value;
                try (java.io.FileWriter w = new java.io.FileWriter(node)) {
                    w.write(value);
                }
            }
            return prev;
        } catch (Exception e) {
            return "!" + e.getMessage();
        }
    }

    private static java.io.File gpuGovernorNode() {
        java.io.File kgsl = new java.io.File("/sys/class/kgsl/kgsl-3d0/devfreq/governor"); // Adreno
        if (kgsl.exists()) return kgsl;
        java.io.File[] all = new java.io.File("/sys/class/devfreq").listFiles();
        if (all == null) return null;
        for (java.io.File d : all) {
            String n = d.getName().toLowerCase(java.util.Locale.ROOT);
            java.io.File g = new java.io.File(d, "governor");
            if ((n.contains("gpu") || n.contains("mali") || n.contains("kgsl")) && g.exists()) return g;
        }
        return null;
    }

    private static String readLine(java.io.File f) throws java.io.IOException {
        try (BufferedReader r = new BufferedReader(new java.io.FileReader(f))) {
            String l = r.readLine();
            return l == null ? "" : l.trim();
        }
    }

    @Override
    public int uid() {
        return Process.myUid();
    }

    @Override
    public String lastError() {
        return lastError;
    }

    @SuppressLint("WrongConstant") // hidden VIRTUAL_DISPLAY_FLAG_* values
    @Override
    public synchronized int createDisplay(Surface surface, int width, int height, int densityDpi) {
        releaseDisplay();
        try {
            Context ctx = new ShellContext(systemContext());
            Constructor<DisplayManager> ctor = DisplayManager.class.getDeclaredConstructor(Context.class);
            ctor.setAccessible(true);
            DisplayManager dm = ctor.newInstance(ctx);
            int base = FLAG_PUBLIC | FLAG_PRESENTATION | FLAG_OWN_CONTENT_ONLY | FLAG_SUPPORTS_TOUCH;
            int full = base | FLAG_TRUSTED | FLAG_OWN_DISPLAY_GROUP | FLAG_ALWAYS_UNLOCKED
                    | FLAG_TOUCH_FEEDBACK_DISABLED | FLAG_OWN_FOCUS | FLAG_DEVICE_DISPLAY_GROUP;
            try {
                display = dm.createVirtualDisplay("FrameGen", width, height, densityDpi, surface, full);
            } catch (SecurityException e) {
                Log.w(TAG, "trusted display refused, retrying without extra flags", e);
                display = dm.createVirtualDisplay("FrameGen", width, height, densityDpi, surface,
                        base | FLAG_TRUSTED);
            }
            if (display == null) {
                lastError = "createVirtualDisplay returned null";
                return -1;
            }
            int id = display.getDisplay().getDisplayId();
            Log.i(TAG, "virtual display " + id + " " + width + "x" + height + " dpi " + densityDpi);
            return id;
        } catch (Throwable t) {
            Log.e(TAG, "createDisplay failed", t);
            Throwable root = t.getCause() != null ? t.getCause() : t;
            lastError = root.getClass().getSimpleName() + ": " + root.getMessage();
            return -1;
        }
    }

    @Override
    public synchronized void releaseDisplay() {
        if (display != null) {
            try {
                display.release();
            } catch (Throwable t) {
                Log.w(TAG, "release failed", t);
            }
        }
        display = null;
    }

    @Override
    public String launchApp(int displayId, String component, boolean restart) {
        List<String> cmd = new ArrayList<>();
        cmd.add("am");
        cmd.add("start");
        if (restart) cmd.add("-S");
        cmd.add("--display");
        cmd.add(String.valueOf(displayId));
        cmd.add("-n");
        cmd.add(component);
        String out = exec(cmd.toArray(new String[0]));
        if (out == null) return "Unable to run am start";
        if (out.contains("Error") || out.contains("Exception")) return out.trim();
        if (out.contains("Activity not started"))
            return "The app was already running and stayed on the main screen. "
                    + "Enable \"Restart app on launch\" or close the app first.";
        return null;
    }

    @Override
    public String enableAccessibility(String component, String packageName) {
        String current = exec(new String[] {"settings", "get", "secure", "enabled_accessibility_services"});
        if (current == null) return "Unable to read accessibility settings";
        current = current.trim();
        if (current.equals("null")) current = "";
        boolean present = false;
        for (String s : current.split(":")) {
            if (s.equalsIgnoreCase(component)) present = true;
        }
        // let the user (and us) turn on a service of a sideloaded app
        exec(new String[] {"appops", "set", packageName, "ACCESS_RESTRICTED_SETTINGS", "allow"});
        if (!present) {
            String value = current.isEmpty() ? component : current + ":" + component;
            String r = exec(new String[] {"settings", "put", "secure", "enabled_accessibility_services", value});
            if (r == null) return "Unable to write accessibility settings";
        }
        exec(new String[] {"settings", "put", "secure", "accessibility_enabled", "1"});
        return null;
    }

    private void ensureInput() throws Exception {
        if (injectMethod != null) return;
        Object im = null;
        Method inject = null;
        try {
            // IInputManager binder: stable across Android versions
            Class<?> sm = Class.forName("android.os.ServiceManager");
            IBinder binder = (IBinder) sm.getMethod("getService", String.class).invoke(null, "input");
            Class<?> stub = Class.forName("android.hardware.input.IInputManager$Stub");
            im = stub.getMethod("asInterface", IBinder.class).invoke(null, binder);
            inject = im.getClass().getMethod("injectInputEvent", InputEvent.class, int.class);
        } catch (Throwable t) {
            Log.w(TAG, "IInputManager unavailable, falling back to InputManagerGlobal", t);
            Class<?> global = Class.forName("android.hardware.input.InputManagerGlobal");
            im = global.getMethod("getInstance").invoke(null);
            inject = global.getMethod("injectInputEvent", InputEvent.class, int.class);
        }
        setDisplayIdMethod = InputEvent.class.getMethod("setDisplayId", int.class);
        inputManager = im;
        injectMethod = inject;
    }

    private void inject(InputEvent event, int displayId) {
        try {
            ensureInput();
            setDisplayIdMethod.invoke(event, displayId);
            injectMethod.invoke(inputManager, event, INJECT_ASYNC);
        } catch (Throwable t) {
            Log.w(TAG, "inject failed", t);
        }
    }

    @Override
    public void injectMotion(MotionEvent event, int displayId) {
        if (event.getSource() == InputDevice.SOURCE_UNKNOWN) {
            event.setSource(InputDevice.SOURCE_TOUCHSCREEN);
        }
        inject(event, displayId);
        event.recycle();
    }

    @Override
    public void injectKey(int keyCode, int displayId) {
        long now = SystemClock.uptimeMillis();
        KeyEvent down = new KeyEvent(now, now, KeyEvent.ACTION_DOWN, keyCode, 0, 0,
                KeyCharacterMap.VIRTUAL_KEYBOARD, 0, 0, InputDevice.SOURCE_KEYBOARD);
        KeyEvent up = new KeyEvent(now, now, KeyEvent.ACTION_UP, keyCode, 0, 0,
                KeyCharacterMap.VIRTUAL_KEYBOARD, 0, 0, InputDevice.SOURCE_KEYBOARD);
        inject(down, displayId);
        inject(up, displayId);
    }

    @Override
    public void injectKeyEvent(KeyEvent event, int displayId) {
        if (event == null) return;
        // re-create with the original timing so the game sees a real keyboard key
        KeyEvent copy = new KeyEvent(event.getDownTime(), event.getEventTime(), event.getAction(),
                event.getKeyCode(), event.getRepeatCount(), event.getMetaState(),
                KeyCharacterMap.VIRTUAL_KEYBOARD, event.getScanCode(),
                event.getFlags() & ~KeyEvent.FLAG_FROM_SYSTEM, InputDevice.SOURCE_KEYBOARD);
        inject(copy, displayId);
    }

    /** "cmd display" refuses anything else; checked again here because the caller is an app. */
    private static boolean validMode(int displayId, int width, int height, float hz) {
        return displayId > 0 && width >= 320 && width <= 16384 && height >= 240 && height <= 16384
                && hz >= 23f && hz <= 500f;
    }

    @Override
    public String setPreferredDisplayMode(int displayId, int width, int height, float refreshRate) {
        if (!validMode(displayId, width, height, refreshRate)) return "Invalid display mode";
        String rate = String.format(java.util.Locale.US, "%.2f", refreshRate);
        String out = exec(new String[] {"cmd", "display", "set-user-preferred-display-mode",
                String.valueOf(width), String.valueOf(height), rate, String.valueOf(displayId)});
        if (out == null) return "Unable to run cmd display";
        String t = out.trim();
        if (t.isEmpty()) return null;
        String lower = t.toLowerCase(java.util.Locale.ROOT);
        if (lower.contains("unknown command") || lower.contains("usage"))
            return "This Android build has no per-display preferred mode command";
        if (lower.contains("error") || lower.contains("exception") || lower.contains("invalid")) return t;
        return null;
    }

    @Override
    public String clearPreferredDisplayMode(int displayId) {
        if (displayId <= 0) return "Invalid display";
        String out = exec(new String[] {"cmd", "display", "clear-user-preferred-display-mode",
                String.valueOf(displayId)});
        if (out == null) return "Unable to run cmd display";
        String lower = out.trim().toLowerCase(java.util.Locale.ROOT);
        return lower.contains("error") || lower.contains("exception") ? out.trim() : null;
    }

    private static final java.util.regex.Pattern PACKAGE =
            java.util.regex.Pattern.compile("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z0-9_]+)+");

    @Override
    public String setTuningProps(String[] keys, String[] values) {
        if (keys == null || values == null || keys.length != values.length) return "Invalid request";
        // validate everything first: nothing is changed unless every entry is allowed
        for (int i = 0; i < keys.length; i++) {
            if (!VrProfile.allowedKey(keys[i])) return "Not an allowed property: " + keys[i];
            if (!VrProfile.allowedValue(values[i])) return "Not an allowed value for " + keys[i];
        }
        for (int i = 0; i < keys.length; i++) {
            // no shell: arguments go straight to setprop; "" restores the game's own setting
            String out = exec(new String[] {"setprop", keys[i], values[i]});
            if (out == null) return "Unable to run setprop";
            if (!out.trim().isEmpty()) return "setprop " + keys[i] + ": " + out.trim();
        }
        return null;
    }

    @Override
    public String getTuningProps(String[] keys) {
        StringBuilder sb = new StringBuilder();
        if (keys == null) return "";
        for (String k : keys) {
            if (!VrProfile.allowedKey(k)) continue;
            String out = exec(new String[] {"getprop", k});
            sb.append(k).append('=').append(out == null ? "" : out.trim()).append('\n');
        }
        return sb.toString();
    }

    @Override
    public String forceStop(String packageName) {
        if (packageName == null || !PACKAGE.matcher(packageName).matches()) return "Invalid package name";
        String out = exec(new String[] {"am", "force-stop", packageName});
        if (out == null) return "Unable to run am force-stop";
        return out.contains("Exception") || out.contains("Error") ? out.trim() : null;
    }

    @Override
    public String freeMemory() {
        String out = exec(new String[] {"am", "kill-all"});
        if (out == null) return "Unable to run am kill-all";
        return out.contains("Exception") || out.contains("Error") ? out.trim() : null;
    }

    /** Runs a command, returning combined stdout/stderr or null if it could not start. */
    private static String exec(String[] cmd) {
        try {
            java.lang.Process p = new ProcessBuilder(cmd).redirectErrorStream(true).start();
            StringBuilder sb = new StringBuilder();
            try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                String line;
                while ((line = r.readLine()) != null) sb.append(line).append('\n');
            }
            p.waitFor();
            return sb.toString();
        } catch (Exception e) {
            Log.w(TAG, "exec failed: " + String.join(" ", cmd), e);
            return null;
        }
    }
}
