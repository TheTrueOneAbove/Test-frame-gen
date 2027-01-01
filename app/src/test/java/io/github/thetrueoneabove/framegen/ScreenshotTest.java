// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertEquals;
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
import android.os.Handler;
import android.os.Looper;
import android.view.PixelCopy;
import android.view.View;
import androidx.recyclerview.widget.RecyclerView;
import android.widget.EditText;
import android.widget.TextView;


import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowPackageManager;

import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Field;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Renders the UI to PNGs (build/screens) for visual review. Uses the real hardware renderer
 * (PixelCopy) when available so the AGSL liquid glass is visible, else a software draw.
 */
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

    /** Robolectric fires vsync instantly: run with animations off (the reduce-motion path). */
    @org.junit.Before
    public void disableAnimations() throws Exception {
        // the phone UI; FrameGen VR has its own screenshots (src/testQuest)
        org.junit.Assume.assumeFalse(BuildConfig.QUEST);
        android.animation.ValueAnimator.class.getMethod("setDurationScale", float.class).invoke(null, 0f);
    }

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
        Prefs prefs = new Prefs(RuntimeEnvironment.getApplication());
        prefs.setTarget(APPS[0][0], APPS[0][0] + ".MainActivity", APPS[0][1]);
        // skip the first-launch snackbar so it doesn't cover the shots
        prefs.applyPreset(Prefs.PRESET_ELITE);
        prefs.putBool("presetDefaulted", true);
    }

    private static void settle() throws InterruptedException {
        for (int i = 0; i < 20; i++) {
            ShadowLooper.idleMainLooper();
            Thread.sleep(40);
        }
    }

    private static void shoot(MainActivity act, String name) throws Exception {
        View decor = act.getWindow().getDecorView();
        int w = decor.getWidth(), h = decor.getHeight();
        Bitmap bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        AtomicInteger result = new AtomicInteger(-1);
        boolean hw = false;
        try {
            PixelCopy.request(act.getWindow(), bmp, result::set, new Handler(Looper.getMainLooper()));
            for (int i = 0; i < 20 && result.get() < 0; i++) {
                ShadowLooper.idleMainLooper();
                Thread.sleep(20);
            }
            hw = result.get() == PixelCopy.SUCCESS;
        } catch (RuntimeException e) {
            hw = false;
        }
        if (!hw) {
            decor.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(h, View.MeasureSpec.EXACTLY));
            decor.layout(0, 0, w, h);
            bmp.eraseColor(Color.BLACK);
            decor.draw(new Canvas(bmp));
        }
        File dir = new File("build/screens");
        //noinspection ResultOfMethodCallIgnored
        dir.mkdirs();
        try (FileOutputStream out = new FileOutputStream(new File(dir, name + ".png"))) {
            bmp.compress(Bitmap.CompressFormat.PNG, 100, out);
        }
        System.out.println("screenshot " + name + (hw ? " (hardware)" : " (software)"));
    }

    private ActivityController<MainActivity> controller;

    private MainActivity start(int theme) throws Exception {
        installApps();
        new Prefs(RuntimeEnvironment.getApplication()).putInt("theme", theme);
        controller = Robolectric.buildActivity(MainActivity.class).setup();
        settle();
        return controller.get();
    }

    /** Recents lead the grid, a pick restores that game's tuning, search sees non-games and clears. */
    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void libraryRecentsRestoreAndSearch() throws Exception {
        new Prefs(RuntimeEnvironment.getApplication()).addRecent("com.example.racer");
        MainActivity act = start(Prefs.THEME_GLASS); // Neon Racer picked, 8 Elite+
        RecyclerView grid = act.findViewById(R.id.app_grid);
        assertEquals("Neon Racer", labelAt(grid, 0));
        grid.getChildAt(1).performClick();
        act.prefs().applyPreset(Prefs.PRESET_QUALITY);
        settle();
        grid.getChildAt(0).performClick();
        settle();
        assertEquals("com.example.racer", act.prefs().targetPackage());
        assertEquals(Prefs.PRESET_ELITE, act.prefs().preset());

        EditText search = act.findViewById(R.id.search);
        View clear = act.findViewById(R.id.search_clear);
        assertEquals(View.GONE, clear.getVisibility());
        search.setText("note"); // not a game, and the Games filter is on
        settle();
        assertEquals("Notes", labelAt(grid, 0));
        assertEquals(View.VISIBLE, clear.getVisibility());
        ShadowLooper.idleMainLooper(2, java.util.concurrent.TimeUnit.SECONDS); // the tile fades in
        assertEquals(1f, grid.getChildAt(0).getAlpha(), 0f);
        shoot(act, "library_search");
        clear.performClick();
        settle();
        assertEquals("", search.getText().toString());
        assertEquals(View.GONE, clear.getVisibility());
        assertEquals("Neon Racer", labelAt(grid, 0));
        controller.pause().stop().destroy();
    }

    private static String labelAt(RecyclerView grid, int i) {
        return ((TextView) grid.getChildAt(i).findViewById(R.id.app_label)).getText().toString();
    }

    private void capturePages(String prefix, int theme) throws Exception {
        MainActivity act = start(theme);
        int[] pages = {R.id.nav_library, R.id.nav_generator, R.id.nav_lsfg, R.id.nav_setup, R.id.nav_about};
        String[] names = {"library", "tuning", "lsfg", "setup", "about"};
        for (int i = 0; i < pages.length; i++) {
            act.findViewById(pages[i]).performClick();
            settle();
            shoot(act, prefix + "_" + names[i]);
        }
    }

    /** Puts a finished conversation into the session so the chat can be rendered offline. */
    @SuppressWarnings("unchecked")
    private static void fakeConversation() throws Exception {
        AiSession s = AiSession.INSTANCE;
        s.clear();
        Field f = AiSession.class.getDeclaredField("items");
        f.setAccessible(true);
        List<AiSession.Item> items = (List<AiSession.Item>) f.get(s);
        items.add(new AiSession.Item(AiSession.Kind.USER, "My game runs at about 40 fps. What should I change?",
                null, false));
        items.add(new AiSession.Item(AiSession.Kind.ACTION, "Applied preset: 8 Elite+", null, false));
        items.add(new AiSession.Item(AiSession.Kind.ASSISTANT, "Your Galaxy S25 has plenty of headroom, so I "
                + "applied the **Snapdragon 8 Elite** preset:\n\n- 65% capture resolution\n- LSFG performance "
                + "mode with `flow 50%`\n- 2× multiplier, so 40 fps becomes 80 fps\n\nIf it still stutters, "
                + "try Shizuku mode for lower latency.", null, false));
    }

    private void captureAssistant(String prefix) throws Exception {
        AiSettings ai = new AiSettings(RuntimeEnvironment.getApplication());
        ai.setProvider(AiProvider.ANTHROPIC);
        ai.setKey(AiProvider.ANTHROPIC, "sk-ant-test-key");
        AiSession.INSTANCE.clear();
        MainActivity act = start(Prefs.THEME_GLASS);
        act.findViewById(R.id.btn_ai).performClick();
        settle();
        Thread.sleep(500);
        settle();
        shoot(act, prefix + "_assistant_empty");
        fakeConversation();
        controller.recreate();
        settle();
        MainActivity again = controller.get();
        if (!again.findViewById(R.id.overlay).isShown()) again.findViewById(R.id.btn_ai).performClick();
        settle();
        Thread.sleep(500);
        settle();
        shoot(again, prefix + "_assistant_chat");
        AiSession.INSTANCE.clear();
        ai.setKey(AiProvider.ANTHROPIC, "");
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

    /** The processor choice (GPU / CPU + GPU / CPU) and the game-FPS protection. */
    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void processorSection() throws Exception {
        MainActivity act = start(Prefs.THEME_GLASS);
        // after start(): its setup applies a preset, which resets the processor
        new Prefs(RuntimeEnvironment.getApplication()).putInt("processor", NativeEngine.PROCESSOR_LSFG_CPU);
        act.findViewById(R.id.nav_generator).performClick();
        settle();
        TextView label = findText(act.findViewById(R.id.page_container), "Processor");
        View p = label;
        while (!(p.getParent() instanceof android.widget.ScrollView)) p = (View) p.getParent();
        ((android.widget.ScrollView) p.getParent()).scrollTo(0, label.getTop() - 20);
        settle();
        shoot(act, "processor_section");
        new Prefs(RuntimeEnvironment.getApplication()).putInt("processor", NativeEngine.PROCESSOR_GPU);
    }

    /** Portrait dock: the launch bar expanded to show mode and multiplier. */
    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void launchDockExpanded() throws Exception {
        MainActivity act = start(Prefs.THEME_GLASS);
        View options = act.findViewById(R.id.launch_options);
        org.junit.Assert.assertEquals(View.GONE, options.getVisibility());
        act.findViewById(R.id.launch_expand).performClick();
        settle();
        Thread.sleep(500);
        settle();
        org.junit.Assert.assertEquals(View.VISIBLE, options.getVisibility());
        shoot(act, "portrait_dock_expanded");
        act.findViewById(R.id.launch_expand).performClick();
        settle();
        org.junit.Assert.assertEquals(View.GONE, options.getVisibility());
    }

    /** FSR upscaling controls, and the DeX monitor section with a connected 1080p monitor. */
    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void upscalingAndMonitor() throws Exception {
        int monitor = org.robolectric.shadows.ShadowDisplayManager.addDisplay("w1920dp-h1080dp-mdpi");
        MainActivity act = start(Prefs.THEME_GLASS);
        act.findViewById(R.id.nav_generator).performClick();
        settle();
        for (String section : new String[] {"Upscaling", "Crosshair", "Monitor · Samsung DeX"}) {
            TextView label = findText(act.findViewById(R.id.page_container), section);
            View p = label;
            while (!(p.getParent() instanceof android.widget.ScrollView)) p = (View) p.getParent();
            ((android.widget.ScrollView) p.getParent()).scrollTo(0, label.getTop() - 20);
            settle();
            shoot(act, section.split(" ")[0].toLowerCase(java.util.Locale.ROOT) + "_section");
        }
        org.robolectric.shadows.ShadowDisplayManager.removeDisplay(monitor);
    }

    /** Custom background colour: library, plus the tuning page scrolled to the colour picker. */
    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void customBackground() throws Exception {
        new Prefs(RuntimeEnvironment.getApplication()).setBackground(Prefs.BG_CUSTOM, 0xFFE11D48);
        MainActivity act = start(Prefs.THEME_GLASS);
        shoot(act, "custom_bg_library");
        act.findViewById(R.id.nav_generator).performClick();
        settle();
        android.view.ViewGroup container = act.findViewById(R.id.page_container);
        for (int i = 0; i < container.getChildCount(); i++) {
            View page = container.getChildAt(i);
            if (page.getVisibility() == View.VISIBLE && page instanceof android.view.ViewGroup) {
                View scroll = ((android.view.ViewGroup) page).getChildAt(0);
                if (scroll instanceof android.widget.ScrollView) {
                    ((android.widget.ScrollView) scroll).fullScroll(View.FOCUS_DOWN);
                }
            }
        }
        settle();
        shoot(act, "custom_bg_picker");
        new Prefs(RuntimeEnvironment.getApplication()).setBackground(Prefs.BG_AURORA, Prefs.DEFAULT_BG_COLOR);
    }

    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void portrait() throws Exception {
        capturePages("portrait", Prefs.THEME_GLASS);
    }

    @Test
    @Config(qualifiers = "w840dp-h384dp-land-xxhdpi")
    public void landscape() throws Exception {
        capturePages("landscape", Prefs.THEME_GLASS);
    }

    @Test
    @Config(qualifiers = "w840dp-h384dp-land-xxhdpi")
    public void landscapeAmoled() throws Exception {
        capturePages("amoled_landscape", Prefs.THEME_AMOLED);
    }

    @Test
    @Config(qualifiers = "w411dp-h891dp-port-xxhdpi")
    public void portraitAssistant() throws Exception {
        captureAssistant("portrait");
    }

    @Test
    @Config(qualifiers = "w840dp-h384dp-land-xxhdpi")
    public void landscapeAssistant() throws Exception {
        captureAssistant("landscape");
    }

    @Test
    @Config(qualifiers = "w840dp-h384dp-land-xxhdpi")
    public void assistantSettings() throws Exception {
        AiSettings ai = new AiSettings(RuntimeEnvironment.getApplication());
        ai.setKey(AiProvider.ANTHROPIC, "");
        AiSession.INSTANCE.clear();
        MainActivity act = start(Prefs.THEME_GLASS);
        act.findViewById(R.id.btn_ai).performClick();
        settle();
        Thread.sleep(500);
        settle();
        shoot(act, "landscape_assistant_settings");
    }
}
