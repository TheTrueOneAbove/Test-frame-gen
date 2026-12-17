// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.ComponentName;
import android.content.ServiceConnection;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;

/** Binds the privileged service, runs one call off the UI thread and unbinds. */
final class ShizukuOneShot {
    interface Call {
        String run(IPrivilegedService service) throws Exception;
    }

    interface Result {
        void done(String errorOrNull);
    }

    private ShizukuOneShot() {}

    static void run(Context activity, Call call, Result result) {
        if (!ShizukuHelper.granted()) {
            result.done("Shizuku is not ready");
            return;
        }
        ServiceConnection[] holder = new ServiceConnection[1];
        holder[0] = new ServiceConnection() {
            @Override
            public void onServiceConnected(ComponentName name, IBinder binder) {
                IPrivilegedService s = IPrivilegedService.Stub.asInterface(binder);
                new Thread(() -> {
                    String r;
                    try {
                        r = call.run(s);
                    } catch (Exception e) {
                        r = e.getMessage() != null ? e.getMessage() : e.toString();
                    }
                    final String out = r;
                    new Handler(Looper.getMainLooper()).post(() -> {
                        ShizukuHelper.unbind(activity, ShizukuHelper.TAG_ONESHOT, holder[0]);
                        result.done(out);
                    });
                }, "shizuku-call").start();
            }

            @Override
            public void onServiceDisconnected(ComponentName name) {
                // nothing to clean up
            }
        };
        try {
            ShizukuHelper.bind(activity, ShizukuHelper.TAG_ONESHOT, holder[0]);
        } catch (Throwable t) {
            result.done("Shizuku bind failed: " + t.getMessage());
        }
    }
}
