// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.ResolveInfo;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.view.PixelCopy;
import android.view.View;
import android.widget.TextView;

import com.google.android.material.navigationrail.NavigationRailView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowPackageManager;

import java.io.File;
import java.io.FileOutputStream;
import java.util.concurrent.atomic.AtomicInteger;

/** FrameGen VR in a Quest panel (1280 x 800 dp): library, VR Boost, setup. */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(qualifiers = "w1280dp-h800dp-land-hdpi")
public class QuestScreenshotTest {
    // label, package, colour, vr?
    private static final String[][] APPS = {
        {"Beat Arena", "com.example.beatarena", "#FFEF4444", "vr"},
        {"Orbit Racer VR", "com.example.orbitvr", "#FF22D3EE", "vr"},
        {"Dungeon Crawl XR", "com.example.dungeonxr", "#FF10B981", "vr"},
        {"Sky Pilots", "com.example.skypilots", "#FF8B5CF6", "vr"},
        {"Pocket Kart", "com.example.pocketkart", "#FFF97316", "flat"},
        {"Puzzle Prism", "com.example.prism", "#FFEC4899", "flat"},
    };

    @Before
    public void setUp() throws Exception {
        assertTrue("these tests run for the quest flavor", BuildConfig.QUEST);
        android.animation.ValueAnimator.class.getMethod("setDurationScale", float.class).invoke(null, 0f);
        ShadowPackageManager spm = shadowOf(RuntimeEnvironment.getApplication().getPackageManager());
        for (String[] a : APPS) {
            ApplicationInfo ai = new ApplicationInfo();
            ai.packageName = a[1];
            ai.nonLocalizedLabel = a[0];
            PackageInfo pi = new PackageInfo();
            pi.packageName = a[1];
            pi.applicationInfo = ai;
            spm.installPackage(pi);
            GradientDrawable icon = new GradientDrawable(GradientDrawable.Orientation.TL_BR,
                    new int[] {Color.parseColor(a[2]), Color.parseColor("#FF1E293B")});
            icon.setCornerRadius(40f);
            icon.setSize(192, 192);
            spm.setApplicationIcon(a[1], icon);
            ResolveInfo ri = new ResolveInfo();
            ri.activityInfo = new ActivityInfo();
            ri.activityInfo.packageName = a[1];
            ri.activityInfo.name = a[1] + ".Main";
            ri.activityInfo.applicationInfo = ai;
            ri.nonLocalizedLabel = a[0];
            Intent main = new Intent(Intent.ACTION_MAIN).addCategory(
                    "vr".equals(a[3]) ? VrBoost.VR_CATEGORY : Intent.CATEGORY_LAUNCHER);
            spm.addResolveInfoForIntent(main, ri);
            spm.addActivityIfNotPresent(new ComponentName(a[1], a[1] + ".Main"));
        }
        Prefs prefs = new Prefs(RuntimeEnvironment.getApplication());
        prefs.setTarget(APPS[1][1], APPS[1][1] + ".Main", APPS[1][0], true);
    }

    private static void settle() throws InterruptedException {
        for (int i = 0; i < 20; i++) {
            ShadowLooper.idleMainLooper();
            Thread.sleep(40);
        }
    }

    private static void shoot(MainActivity act, String name) throws Exception {
        View decor = act.getWindow().getDecorView();
        Bitmap bmp = Bitmap.createBitmap(decor.getWidth(), decor.getHeight(), Bitmap.Config.ARGB_8888);
        AtomicInteger result = new AtomicInteger(-1);
        PixelCopy.request(act.getWindow(), bmp, result::set, new Handler(Looper.getMainLooper()));
        for (int i = 0; i < 20 && result.get() < 0; i++) {
            ShadowLooper.idleMainLooper();
            Thread.sleep(20);
        }
        assertEquals(PixelCopy.SUCCESS, result.get());
        File dir = new File("build/screens");
        //noinspection ResultOfMethodCallIgnored
        dir.mkdirs();
        try (FileOutputStream out = new FileOutputStream(new File(dir, name + ".png"))) {
            bmp.compress(Bitmap.CompressFormat.PNG, 100, out);
        }
    }

    private static TextView findText(View v, String text) {
        if (v instanceof TextView && text.contentEquals(((TextView) v).getText())) return (TextView) v;
        if (v instanceof android.view.ViewGroup) {
            android.view.ViewGroup g = (android.view.ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++) {
                TextView t = findText(g.getChildAt(i), text);
                if (t != null) return t;
            }
        }
        return null;
    }

    @Test
    public void questPanel() throws Exception {
        MainActivity act = Robolectric.buildActivity(MainActivity.class).setup().get();
        settle();
        Prefs prefs = new Prefs(act);
        assertEquals(Prefs.MODE_SHIZUKU, prefs.mode());
        assertEquals(Prefs.PRESET_QUEST, prefs.preset());
        // launch panel: VR game selected -> VR Boost, no mode toggle, no multiplier
        assertEquals(View.GONE, act.findViewById(R.id.mode_group).getVisibility());
        assertEquals("Boost & launch", ((TextView) act.findViewById(R.id.btn_launch)).getText().toString());
        assertTrue(findText(act.findViewById(R.id.page_container), "4 VR games") != null);
        shoot(act, "quest_library_vr");
        // a controller ray pointing at a tile: it lights up and lifts
        androidx.recyclerview.widget.RecyclerView grid = act.findViewById(R.id.app_grid);
        View tile = grid.getChildAt(0);
        long now = android.os.SystemClock.uptimeMillis();
        android.view.MotionEvent hv = android.view.MotionEvent.obtain(now, now,
                android.view.MotionEvent.ACTION_HOVER_ENTER, tile.getWidth() / 2f, tile.getHeight() / 2f, 0);
        hv.setSource(android.view.InputDevice.SOURCE_MOUSE);
        tile.dispatchGenericMotionEvent(hv);
        // let the tile's 160 ms highlight fade-in run (the test clock only moves when told to)
        ShadowLooper.idleMainLooper(400, java.util.concurrent.TimeUnit.MILLISECONDS);
        settle();
        assertTrue("tile reacts to the pointer", tile.isHovered());
        // (the lift animation is covered by VrPointerTest; animations are off here)
        shoot(act, "quest_hover");
        android.view.MotionEvent ex = android.view.MotionEvent.obtain(now, now + 5,
                android.view.MotionEvent.ACTION_HOVER_EXIT, tile.getWidth() / 2f, tile.getHeight() / 2f, 0);
        ex.setSource(android.view.InputDevice.SOURCE_MOUSE);
        tile.dispatchGenericMotionEvent(ex);
        settle();

        NavigationRailView rail = act.findViewById(R.id.nav_rail);
        rail.setSelectedItemId(R.id.nav_vrboost);
        settle();
        assertTrue(findText(act.findViewById(R.id.page_container), "Orbit Racer VR") != null);
        shoot(act, "quest_vrboost");
        // scrolled to the settings
        TextView settings = findText(act.findViewById(R.id.page_container), "Settings");
        View p = settings;
        while (!(p.getParent() instanceof android.widget.ScrollView)) p = (View) p.getParent();
        ((android.widget.ScrollView) p.getParent()).scrollTo(0, settings.getTop() - 20);
        settle();
        shoot(act, "quest_vrboost_settings");

        rail.setSelectedItemId(R.id.nav_setup);
        settle();
        shoot(act, "quest_setup");

        // a flat app: frame generation, multiplier back
        rail.setSelectedItemId(R.id.nav_library);
        settle();
        findText(act.findViewById(R.id.page_container), "Flat apps").performClick();
        settle();
        assertTrue(findText(act.findViewById(R.id.page_container), "2 flat apps") != null);
        act.selectApp(new AppLibrary.App(APPS[4][1], APPS[4][1] + ".Main", APPS[4][0], false, false));
        settle();
        assertEquals(View.VISIBLE, ((android.view.ViewGroup) act.findViewById(R.id.multiplier_slot)).getChildAt(0).getVisibility());
        assertEquals(getLaunch(act), ((TextView) act.findViewById(R.id.btn_launch)).getText().toString());
        shoot(act, "quest_library_flat");
    }

    private static String getLaunch(MainActivity act) {
        return act.getString(R.string.launch);
    }
}
