// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.robolectric.Shadows.shadowOf;

import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.ResolveInfo;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.view.View;

import org.robolectric.RuntimeEnvironment;

import com.google.android.material.navigationrail.NavigationRailView;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowPackageManager;

import java.io.File;
import java.io.FileOutputStream;

/** Renders the launcher UI to PNGs (build/screens) for visual review. */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class ScreenshotTest {
    private static final String[][] APPS = {
        {"com.example.racer", "Neon Racer", "#FF22D3EE", "game"},
        {"com.example.arena", "Arena Legends", "#FFF97316", "game"},
        {"com.example.skyfall", "Skyfall Tactics", "#FF8B5CF6", "game"},
        {"com.example.dungeon", "Dungeon Depths", "#FF10B981", "game"},
        {"com.example.blocks", "Block World", "#FFEF4444", "game"},
        {"com.example.drift", "Drift King", "#FFEAB308", "game"},
        {"com.example.puzzle", "Prism Puzzle", "#FFEC4899", "game"},
        {"com.example.notes", "Notes", "#FF64748B", "app"},
    };

    private void installApps() {
        ShadowPackageManager spm = shadowOf(RuntimeEnvironment.getApplication().getPackageManager());
        Intent main = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER);
        for (String[] a : APPS) {
            ApplicationInfo ai = new ApplicationInfo();
            ai.packageName = a[0];
            ai.category = "game".equals(a[3]) ? ApplicationInfo.CATEGORY_GAME : ApplicationInfo.CATEGORY_PRODUCTIVITY;
            ai.nonLocalizedLabel = a[1];
            PackageInfo pi = new PackageInfo();
            pi.packageName = a[0];
            pi.applicationInfo = ai;
            spm.installPackage(pi);
            GradientDrawable icon = new GradientDrawable(GradientDrawable.Orientation.TL_BR,
                    new int[] {Color.parseColor(a[2]), Color.parseColor("#FF1E293B")});
            icon.setCornerRadius(40f);
            icon.setSize(192, 192);
            spm.setApplicationIcon(a[0], icon);
            ResolveInfo ri = new ResolveInfo();
            ri.activityInfo = new ActivityInfo();
            ri.activityInfo.packageName = a[0];
            ri.activityInfo.name = a[0] + ".MainActivity";
            ri.activityInfo.applicationInfo = ai;
            ri.nonLocalizedLabel = a[1];
            spm.addResolveInfoForIntent(main, ri);
            spm.addActivityIfNotPresent(new ComponentName(a[0], a[0] + ".MainActivity"));
        }
        new Prefs(RuntimeEnvironment.getApplication()).setTarget(
                APPS[0][0], APPS[0][0] + ".MainActivity", APPS[0][1]);
    }

    private static void settle() throws InterruptedException {
        for (int i = 0; i < 20; i++) {
            ShadowLooper.idleMainLooper();
            Thread.sleep(50);
        }
    }

    private static void shoot(View root, String name) throws Exception {
        root.measure(View.MeasureSpec.makeMeasureSpec(root.getWidth(), View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(root.getHeight(), View.MeasureSpec.EXACTLY));
        root.layout(0, 0, root.getWidth(), root.getHeight());
        Bitmap bmp = Bitmap.createBitmap(root.getWidth(), root.getHeight(), Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(bmp);
        root.getRootView().getBackground().draw(c);
        root.draw(c);
        File dir = new File("build/screens");
        //noinspection ResultOfMethodCallIgnored
        dir.mkdirs();
        try (FileOutputStream out = new FileOutputStream(new File(dir, name + ".png"))) {
            bmp.compress(Bitmap.CompressFormat.PNG, 100, out);
        }
    }

    private void capture(String prefix) throws Exception {
        capture(prefix, Prefs.THEME_GLASS);
    }

    private void capture(String prefix, int theme) throws Exception {
        installApps();
        new Prefs(RuntimeEnvironment.getApplication()).putInt("theme", theme);
        ActivityController<MainActivity> ctl = Robolectric.buildActivity(MainActivity.class).setup();
        settle();
        MainActivity act = ctl.get();
        View decor = act.getWindow().getDecorView();
        NavigationRailView rail = act.findViewById(R.id.nav_rail);
        int[] pages = {R.id.nav_library, R.id.nav_generator, R.id.nav_lsfg, R.id.nav_setup, R.id.nav_about};
        String[] names = {"library", "tuning", "lsfg", "setup", "about"};
        for (int i = 0; i < pages.length; i++) {
            rail.setSelectedItemId(pages[i]);
            settle();
            shoot(decor, prefix + "_" + names[i]);
        }
    }

    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void portrait() throws Exception {
        capture("portrait");
    }

    @Test
    @Config(qualifiers = "w891dp-h411dp-land-xxhdpi")
    public void landscape() throws Exception {
        capture("landscape");
    }

    @Test
    @Config(qualifiers = "w891dp-h411dp-land-xxhdpi")
    public void landscapeAmoled() throws Exception {
        capture("amoled_landscape", Prefs.THEME_AMOLED);
    }

    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void portraitAmoled() throws Exception {
        capture("amoled_portrait", Prefs.THEME_AMOLED);
    }
}
