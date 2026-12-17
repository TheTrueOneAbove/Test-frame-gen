// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.ComponentName;
import android.content.Context;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;

import rikka.shizuku.Shizuku;

/** Shizuku availability, permission and user-service binding. */
final class ShizukuHelper {
    static final int REQUEST_CODE = 7001;

    private ShizukuHelper() {}

    /** Shizuku is installed and its service is running. */
    static boolean available() {
        try {
            return Shizuku.pingBinder() && !Shizuku.isPreV11();
        } catch (Throwable t) {
            return false;
        }
    }

    static boolean granted() {
        try {
            return available() && Shizuku.checkSelfPermission() == PackageManager.PERMISSION_GRANTED;
        } catch (Throwable t) {
            return false;
        }
    }

    /** Shizuku or Sui runs as root, so root-only options work. */
    static boolean root() {
        try {
            return granted() && Shizuku.getUid() == 0;
        } catch (Throwable t) {
            return false;
        }
    }

    static void request() {
        if (available() && !granted()) Shizuku.requestPermission(REQUEST_CODE);
    }

    /** Long-lived service owning the virtual display. */
    static final String TAG_SESSION = "session";
    /** Short-lived service for one-off commands (separate process, never kills a session). */
    static final String TAG_ONESHOT = "oneshot";

    static Shizuku.UserServiceArgs args(Context ctx, String tag) {
        return new Shizuku.UserServiceArgs(
                new ComponentName(ctx.getPackageName(), PrivilegedService.class.getName()))
                .tag(tag)
                .daemon(false)
                .processNameSuffix("privileged_" + tag)
                .debuggable(BuildConfig.DEBUG)
                .version(BuildConfig.VERSION_CODE);
    }

    static void bind(Context ctx, String tag, ServiceConnection connection) {
        Shizuku.bindUserService(args(ctx, tag), connection);
    }

    static void unbind(Context ctx, String tag, ServiceConnection connection) {
        try {
            Shizuku.unbindUserService(args(ctx, tag), connection, true);
        } catch (Throwable ignored) {
            // Shizuku already gone
        }
    }
}
