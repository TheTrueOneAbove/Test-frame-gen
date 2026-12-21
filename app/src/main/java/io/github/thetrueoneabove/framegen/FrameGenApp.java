// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.app.Application;
import android.app.NotificationChannel;
import android.app.NotificationManager;

import java.io.File;

public final class FrameGenApp extends Application {
    public static final String CHANNEL_ID = "framegen";
    /** ZeroFG was running when the app last died (see ensureZeroFg's marker) and has been switched off. */
    public static boolean zerofgCrashed;

    @Override
    public void onCreate() {
        super.onCreate();
        AppLog.init(this);
        // Vulkan 1.1, the engine's floor; without it no GPU upscaler can run
        Prefs.vulkan = getPackageManager().hasSystemFeature(
                android.content.pm.PackageManager.FEATURE_VULKAN_HARDWARE_VERSION, 0x401000);
        rikka.sui.Sui.init(getPackageName()); // rooted phones with the Sui module need no Shizuku app
        File marker = new File(getFilesDir(), "zerofg_running");
        if (marker.exists()) {
            AppLog.e("app", "ZeroFG did not shut down cleanly last session (device crash or kill)");
            marker.delete();
            Prefs prefs = new Prefs(this);
            if (prefs.backend() == NativeEngine.BACKEND_ZEROFG) {
                prefs.putInt("backend", NativeEngine.BACKEND_BUILTIN);
                zerofgCrashed = true;
            }
        }
        NotificationManager nm = getSystemService(NotificationManager.class);
        NotificationChannel ch = new NotificationChannel(CHANNEL_ID,
                getString(R.string.notif_channel), NotificationManager.IMPORTANCE_LOW);
        ch.setShowBadge(false);
        nm.createNotificationChannel(ch);
    }
}
