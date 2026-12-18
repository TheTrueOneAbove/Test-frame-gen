// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.os.Build;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/** App log in files/log.txt, shared with the native engine (common/log.cpp). Each line is synced so it survives a
 *  device crash; the previous session is kept in log.prev.txt. */
public final class AppLog {
    private static final long MAX_BYTES = 4L << 20; // same cap as native
    private static File file, prev;

    private AppLog() {}

    public static void init(Context c) {
        file = new File(c.getFilesDir(), "log.txt");
        prev = new File(c.getFilesDir(), "log.prev.txt");
        if (file.exists() && !file.renameTo(prev)) file.delete();
        i("app", "start " + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE
                + " (SDK " + Build.VERSION.SDK_INT + "), app " + BuildConfig.VERSION_NAME);
        if (Build.VERSION.SDK_INT >= 30) { // native crashes and GPU/driver kills never reach the Java handler below
            try {
                android.app.ActivityManager am = c.getSystemService(android.app.ActivityManager.class);
                for (android.app.ApplicationExitInfo x : am.getHistoricalProcessExitReasons(c.getPackageName(), 0, 3))
                    i("exit", new SimpleDateFormat("MM-dd HH:mm:ss", Locale.US).format(new Date(x.getTimestamp()))
                            + " " + x.getProcessName() + " reason=" + x.getReason() + " status=" + x.getStatus()
                            + " pss=" + (x.getPss() >> 10) + "MB " + x.getDescription());
            } catch (RuntimeException ex) {
                w("exit", "exit reasons unavailable", ex);
            }
        }
        Thread.UncaughtExceptionHandler next = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> {
            StringWriter sw = new StringWriter();
            e.printStackTrace(new PrintWriter(sw));
            e("crash", "uncaught on " + t.getName() + ": " + sw);
            if (next != null) next.uncaughtException(t, e);
        });
    }

    public static void i(String tag, String msg) { Log.i(tag, msg); append('I', tag, msg); }
    public static void w(String tag, String msg) { Log.w(tag, msg); append('W', tag, msg); }
    public static void e(String tag, String msg) { Log.e(tag, msg); append('E', tag, msg); }
    public static void w(String tag, String msg, Throwable t) { w(tag, msg + ": " + Log.getStackTraceString(t)); }
    public static void e(String tag, String msg, Throwable t) { e(tag, msg + ": " + Log.getStackTraceString(t)); }

    private static synchronized void append(char level, String tag, String msg) {
        if (file == null || file.length() > MAX_BYTES) return;
        String line = new SimpleDateFormat("MM-dd HH:mm:ss.SSS", Locale.US).format(new Date())
                + " " + level + " " + tag + ": " + msg + "\n";
        try (FileOutputStream out = new FileOutputStream(file, true)) {
            out.write(line.getBytes(StandardCharsets.UTF_8));
            out.getFD().sync();
        } catch (IOException ignored) {
            // logging must never take the app down
        }
    }

    /** Previous session, then this one. */
    public static String read() {
        return "=== previous session ===\n" + text(prev) + "\n=== this session ===\n" + text(file);
    }

    private static String text(File f) {
        try {
            return f != null && f.exists() ? new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8)
                    : "(empty)\n";
        } catch (IOException e) {
            return "(unreadable: " + e.getMessage() + ")\n";
        }
    }
}
