// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;

import java.text.Collator;
import java.util.ArrayList;
import java.util.List;

/** Dialog listing launchable apps. */
final class AppPicker {
    interface Listener {
        void onPicked(String packageName, String activity, String label);
    }

    private static final class Entry {
        final String pkg;
        final String activity;
        final String label;

        Entry(String pkg, String activity, String label) {
            this.pkg = pkg;
            this.activity = activity;
            this.label = label;
        }
    }

    private AppPicker() {}

    static void show(Activity activity, Listener listener) {
        new Thread(() -> {
            PackageManager pm = activity.getPackageManager();
            Intent main = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER);
            List<ResolveInfo> infos = pm.queryIntentActivities(main, PackageManager.ResolveInfoFlags.of(0));
            List<Entry> entries = new ArrayList<>();
            for (ResolveInfo ri : infos) {
                if (ri.activityInfo == null) continue;
                if (ri.activityInfo.packageName.equals(activity.getPackageName())) continue;
                entries.add(new Entry(ri.activityInfo.packageName, ri.activityInfo.name,
                        String.valueOf(ri.loadLabel(pm))));
            }
            Collator collator = Collator.getInstance();
            entries.sort((a, b) -> collator.compare(a.label, b.label));
            activity.runOnUiThread(() -> {
                if (activity.isFinishing() || activity.isDestroyed()) return;
                String[] labels = new String[entries.size()];
                for (int i = 0; i < labels.length; i++) {
                    labels[i] = entries.get(i).label + "\n" + entries.get(i).pkg;
                }
                new AlertDialog.Builder(activity)
                        .setTitle("Choose the game")
                        .setItems(labels, (d, which) -> {
                            Entry e = entries.get(which);
                            listener.onPicked(e.pkg, e.activity, e.label);
                        })
                        .setNegativeButton(android.R.string.cancel, null)
                        .show();
            });
        }, "app-picker").start();
    }
}
