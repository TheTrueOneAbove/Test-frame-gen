// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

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
import android.widget.TextView;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;

import java.io.File;
import java.io.FileOutputStream;
import java.util.concurrent.atomic.AtomicInteger;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

/** Renders glass panels over a striped backdrop with the hardware renderer and checks the lens. */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(qualifiers = "w400dp-h1200dp-xhdpi")
public class GlassLensTest {
    /** High-contrast stripes so refraction and blur are easy to see. */
    static final class Stripes extends Drawable {
        private final Paint p = new Paint();

        @Override
        public void draw(Canvas c) {
            int w = getBounds().width(), h = getBounds().height();
            c.drawColor(0xFF101020);
            for (int x = 0; x < w; x += 40) {
                p.setColor(((x / 40) % 2 == 0) ? 0xFFFF4060 : 0xFF40C0FF);
                c.drawRect(x, 0, x + 20, h, p);
            }
        }

        @Override public void setAlpha(int a) {}
        @Override public void setColorFilter(ColorFilter cf) {}
        @Override public int getOpacity() { return PixelFormat.OPAQUE; }
    }

    @Test
    public void lensRefractsTheBackdrop() throws Exception {
        run(260, "glass_lens");
    }

    /** A sheet taller than 2048 px (a phone-height assistant sheet). */
    @Test
    public void tallSheet() throws Exception {
        run(2200, "glass_lens_tall");
    }

    private void run(int sheetH, String name) throws Exception {
        android.animation.ValueAnimator.class.getMethod("setDurationScale", float.class).invoke(null, 0f);
        assertTrue("AGSL lens must compile", Glass.lensSupported());
        Activity act = Robolectric.buildActivity(Activity.class).setup().get();
        act.setTheme(R.style.AppTheme);
        new Prefs(act).putBool("liquidGlass", true); // the lens is opt-in on phones
        GlassHost host = new GlassHost(act);
        host.setBackdrop(new Stripes());
        FrameLayout page = new FrameLayout(act);
        View card = new View(act);
        card.setBackground(Glass.panel(act, 24, Glass.Style.CARD));
        page.addView(card, new FrameLayout.LayoutParams(400, 300, Gravity.TOP | Gravity.START));
        ((FrameLayout.LayoutParams) card.getLayoutParams()).setMargins(60, 60, 0, 0);
        TextView label = new TextView(act);
        label.setText("PAGE TEXT");
        label.setTextSize(30);
        label.setTextColor(Color.WHITE);
        FrameLayout.LayoutParams tlp = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.START);
        tlp.setMargins(80, 480, 0, 0);
        page.addView(label, tlp);
        host.addView(page, new FrameLayout.LayoutParams(-1, -1));
        FrameLayout overlay = new FrameLayout(act);
        View scrim = new View(act);
        scrim.setBackgroundColor(0x8C02040A);
        overlay.addView(scrim, new FrameLayout.LayoutParams(-1, -1));
        android.widget.LinearLayout sheet = new android.widget.LinearLayout(act);
        sheet.setBackground(Glass.panel(act, 28, Glass.Style.FLOATING));
        sheet.setClipToOutline(true);
        sheet.setClickable(true);
        View chip = new View(act);
        chip.setBackground(Glass.panel(act, 22, Glass.Style.CONTROL));
        sheet.addView(chip, new android.widget.LinearLayout.LayoutParams(300, 80));
        FrameLayout.LayoutParams slp = new FrameLayout.LayoutParams(500, sheetH, Gravity.TOP | Gravity.START);
        slp.setMargins(40, 420, 0, 0);
        overlay.addView(sheet, slp);
        host.addView(overlay, new FrameLayout.LayoutParams(-1, -1));
        overlay.setVisibility(View.GONE);
        act.setContentView(host);
        for (int i = 0; i < 10; i++) ShadowLooper.idleMainLooper();
        overlay.setVisibility(View.VISIBLE);
        overlay.bringToFront();
        for (int i = 0; i < 10; i++) ShadowLooper.idleMainLooper();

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
        int[] hostLoc = new int[2];
        host.getLocationInWindow(hostLoc);
        // inside the card the stripes are frosted: neighbouring columns end up close in colour
        int y = hostLoc[1] + 60 + 150;
        int a = bmp.getPixel(hostLoc[0] + 60 + 200, y), b = bmp.getPixel(hostLoc[0] + 60 + 220, y);
        int outsideA = bmp.getPixel(hostLoc[0] + 5, y), outsideB = bmp.getPixel(hostLoc[0] + 25, y);
        int inside = Math.abs(Color.red(a) - Color.red(b)) + Math.abs(Color.blue(a) - Color.blue(b));
        int outside = Math.abs(Color.red(outsideA) - Color.red(outsideB))
                + Math.abs(Color.blue(outsideA) - Color.blue(outsideB));
        System.out.println("stripe contrast inside card " + inside + ", outside " + outside);
        assertTrue("card should blur the stripes (" + inside + " vs " + outside + ")", inside * 2 < outside);
        // the floating sheet must blur the page text underneath it too
        int sy = hostLoc[1] + 420 + 130;
        int sa = bmp.getPixel(hostLoc[0] + 40 + 250, sy), sb = bmp.getPixel(hostLoc[0] + 40 + 270, sy);
        int sheetContrast = Math.abs(Color.red(sa) - Color.red(sb)) + Math.abs(Color.blue(sa) - Color.blue(sb));
        System.out.println("stripe contrast inside sheet " + sheetContrast);
        assertTrue("sheet should blur the page (" + sheetContrast + ")", sheetContrast * 2 < outside);
    }
}
