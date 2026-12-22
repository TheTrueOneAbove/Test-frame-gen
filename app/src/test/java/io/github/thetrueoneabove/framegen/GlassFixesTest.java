// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.drawable.Drawable;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.PixelCopy;
import android.view.View;
import android.widget.FrameLayout;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;

import java.io.File;
import java.io.FileOutputStream;
import java.util.concurrent.atomic.AtomicInteger;

/** Regression tests for the liquid glass rendering fixes and the background palette. */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(qualifiers = "w400dp-h400dp-xhdpi")
public class GlassFixesTest {
    /** Solid colour backdrop that can change colour (like a frame of the animated background). */
    static final class Solid extends Drawable {
        int color = 0xFFE02020;
        private final Paint p = new Paint();

        @Override
        public void draw(Canvas c) {
            p.setColor(color);
            c.drawRect(getBounds(), p);
        }

        @Override public void setAlpha(int a) {}
        @Override public void setColorFilter(ColorFilter cf) {}
        @Override public int getOpacity() { return PixelFormat.OPAQUE; }
    }

    @Before
    public void noAnimations() throws Exception {
        android.animation.ValueAnimator.class.getMethod("setDurationScale", float.class).invoke(null, 0f);
    }

    private static void idle() {
        for (int i = 0; i < 10; i++) ShadowLooper.idleMainLooper();
    }

    private static Bitmap capture(Activity act, String name) throws Exception {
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
        return bmp;
    }

    private static float luma(int c) {
        return 0.2126f * Color.red(c) + 0.7152f * Color.green(c) + 0.0722f * Color.blue(c);
    }

    @Test
    public void glassFollowsBackdropAndHasNoEdgeFringe() throws Exception {
        Activity act = Robolectric.buildActivity(Activity.class).setup().get();
        act.setTheme(R.style.AppTheme);
        new Prefs(act).putBool("liquidGlass", true); // the lens is opt-in, and only on floating chrome
        GlassHost host = new GlassHost(act);
        Solid bg = new Solid();
        host.setBackdrop(bg);
        FrameLayout page = new FrameLayout(act);
        View card = new View(act);
        card.setBackground(Glass.panel(act, 24, Glass.Style.FLOATING));
        // flush against the right and bottom window edges, where the backdrop used to end
        page.addView(card, new FrameLayout.LayoutParams(400, 300, Gravity.BOTTOM | Gravity.END));
        host.addView(page, new FrameLayout.LayoutParams(-1, -1));
        act.setContentView(host);
        idle();

        Bitmap first = capture(act, "glass_edge");
        int[] loc = new int[2];
        card.getLocationInWindow(loc);
        int cx = loc[0] + 200, cy = loc[1] + 150;
        // a few px inside the card next to the window edge vs. the card centre: with the backdrop
        // ending at the window edge, the blur pulled in transparency and this went dark
        int edge = first.getPixel(loc[0] + 400 - 6, cy);
        int centre = first.getPixel(cx, cy);
        System.out.println("edge luma " + luma(edge) + " centre luma " + luma(centre));
        assertTrue("dark fringe at the window edge (" + luma(edge) + " vs " + luma(centre) + ")",
                luma(edge) > luma(centre) * 0.75f);
        assertTrue("glass shows the red backdrop", Color.red(centre) > Color.blue(centre) + 40);

        // the backdrop changes (next frame of the animation): the glass must follow
        bg.color = 0xFF2040E0;
        bg.invalidateSelf();
        idle();
        Bitmap second = capture(act, "glass_edge_after");
        int after = second.getPixel(cx, cy);
        System.out.println("centre before " + Integer.toHexString(centre) + " after " + Integer.toHexString(after));
        assertTrue("glass kept the old backdrop", Color.blue(after) > Color.red(after) + 40);
    }

    @Test
    public void alphaDoesNotCompound() {
        Glass.Panel p = new Glass.Panel(RuntimeEnvironment.getApplication(), 20, Glass.Style.PRIMARY);
        p.setBounds(0, 0, 100, 50);
        Bitmap ref = Bitmap.createBitmap(100, 50, Bitmap.Config.ARGB_8888);
        p.draw(new Canvas(ref));
        // a cross-fade calls setAlpha many times
        for (int a = 0; a <= 255; a += 5) p.setAlpha(a);
        p.setAlpha(255);
        Bitmap after = Bitmap.createBitmap(100, 50, Bitmap.Config.ARGB_8888);
        p.draw(new Canvas(after));
        assertEquals(ref.getPixel(50, 25), after.getPixel(50, 25));
    }

    @Test
    public void palettes() {
        int[] aurora = Glass.LiquidBackground.palette(0);
        assertEquals(Glass.LiquidBackground.AURORA_BASE, aurora[0]);
        int[] red = Glass.LiquidBackground.palette(0xFFEF4444);
        assertEquals(2, red.length);
        float[] hsv = new float[3];
        Color.colorToHSV(red[0], hsv);
        assertTrue("base stays dark for readable text", hsv[2] < 0.12f);
        Color.colorToHSV(red[1], hsv);
        assertTrue("lamp keeps the chosen hue", hsv[0] < 10f || hsv[0] > 350f);

        assertEquals(Integer.valueOf(0xFFEF4444), MainActivity.parseHex("#ef4444"));
        assertEquals(Integer.valueOf(0xFF00FF00), MainActivity.parseHex("00FF00"));
        assertNull(MainActivity.parseHex("#12345"));
        assertNull(MainActivity.parseHex("red"));
    }
}
