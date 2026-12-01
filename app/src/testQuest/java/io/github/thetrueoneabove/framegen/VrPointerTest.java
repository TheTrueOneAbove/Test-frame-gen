// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;


/** FrameGen VR pointer (controller ray / hand) behaviour: hover glow and the game control bar. */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(qualifiers = "w1280dp-h720dp-land-hdpi")
public class VrPointerTest {
    @Before
    public void noAnimations() throws Exception {
        android.animation.ValueAnimator.class.getMethod("setDurationScale", float.class).invoke(null, 0f);
    }

    private static MotionEvent hover(int action, float x, float y) {
        long now = SystemClock.uptimeMillis();
        MotionEvent e = MotionEvent.obtain(now, now, action, x, y, 0);
        e.setSource(InputDevice.SOURCE_MOUSE);
        return e;
    }

    private static Bitmap render(Glass.Panel p) {
        Bitmap b = Bitmap.createBitmap(200, 80, Bitmap.Config.ARGB_8888);
        p.draw(new Canvas(b));
        return b;
    }

    @Test
    public void glassGlowsWhenPointedAt() {
        Glass.Panel p = new Glass.Panel(RuntimeEnvironment.getApplication(), 20, Glass.Style.ORB);
        p.setBounds(0, 0, 200, 80);
        assertTrue(p.isStateful());
        Bitmap idle = render(p);
        assertTrue(p.setState(new int[] {android.R.attr.state_hovered, android.R.attr.state_enabled}));
        assertTrue(p.isHovered());
        Bitmap lit = render(p);
        assertFalse("hover must change the look", idle.sameAs(lit));
        assertTrue(p.setState(new int[] {android.R.attr.state_enabled}));
        assertTrue("back to normal", idle.sameAs(render(p)));
    }

    @Test
    public void controlBarAppearsOnlyAtTheTopOfTheGame() {
        Activity act = Robolectric.buildActivity(Activity.class).setup().get();
        FrameLayout root = new FrameLayout(act);
        View game = new View(act);
        root.addView(game, new FrameLayout.LayoutParams(-1, -1));
        boolean[] paused = {false};
        int[] backs = {0};
        boolean[] stopped = {false};
        VrControlBar bar = new VrControlBar(act, new VrControlBar.Actions() {
            @Override public boolean generationPaused() { return paused[0]; }
            @Override public void toggleGeneration() { paused[0] = !paused[0]; }
            @Override public void back() { backs[0]++; }
            @Override public void stop() { stopped[0] = true; }
        });
        bar.attachTo(root, game);
        act.setContentView(root);
        ShadowLooper.idleMainLooper();
        int h = game.getHeight();
        assertTrue(h > 0);
        assertEquals(View.GONE, bar.getVisibility());

        // pointing at the middle of the game: nothing appears, the game keeps the screen
        game.dispatchGenericMotionEvent(hover(MotionEvent.ACTION_HOVER_ENTER, 300, h / 2f));
        game.dispatchGenericMotionEvent(hover(MotionEvent.ACTION_HOVER_MOVE, 300, h / 2f));
        assertEquals(View.GONE, bar.getVisibility());

        // pointing at the top: the bar opens
        game.dispatchGenericMotionEvent(hover(MotionEvent.ACTION_HOVER_MOVE, 300, bar.hotZone(h) / 2f));
        assertTrue(bar.isOpen());
        assertEquals(View.VISIBLE, bar.getVisibility());

        TextView pause = (TextView) bar.getChildAt(0);
        assertEquals("Pause frame generation", pause.getText().toString());
        pause.performClick();
        assertTrue(paused[0]);
        assertEquals("Resume frame generation", pause.getText().toString());
        bar.getChildAt(1).performClick();
        assertEquals(1, backs[0]);

        // the pointer leaves: it hides after 3 s, and touches reach the game again
        ShadowLooper.idleMainLooper(3100, java.util.concurrent.TimeUnit.MILLISECONDS);
        assertFalse(bar.isOpen());
        assertEquals(View.GONE, bar.getVisibility());

        game.dispatchGenericMotionEvent(hover(MotionEvent.ACTION_HOVER_MOVE, 300, 10));
        assertTrue(bar.isOpen());
        ((ViewGroup) bar).getChildAt(2).performClick();
        assertTrue(stopped[0]);
    }

    @Test
    public void thingsLiftWhenPointedAt() throws Exception {
        android.animation.ValueAnimator.class.getMethod("setDurationScale", float.class).invoke(null, 1f);
        Activity act = Robolectric.buildActivity(Activity.class).setup().get();
        View v = new View(act);
        v.setClickable(true);
        Glass.pressable(v);
        act.setContentView(v, new ViewGroup.LayoutParams(200, 100));
        ShadowLooper.idleMainLooper();
        v.dispatchGenericMotionEvent(hover(MotionEvent.ACTION_HOVER_ENTER, 50, 50));
        assertTrue(v.isHovered());
        ShadowLooper.idleMainLooper(600, java.util.concurrent.TimeUnit.MILLISECONDS);
        assertEquals(1.04f, v.getScaleX(), 0.005f);
        v.dispatchGenericMotionEvent(hover(MotionEvent.ACTION_HOVER_EXIT, 50, 50));
        ShadowLooper.idleMainLooper(600, java.util.concurrent.TimeUnit.MILLISECONDS);
        assertEquals(1f, v.getScaleX(), 0.005f);
    }

    @Test
    public void tilesAndRowsLightUp() {
        Activity act = Robolectric.buildActivity(Activity.class).setup().get();
        View tile = new View(act);
        tile.setBackground(Glass.tile(act));
        tile.setClickable(true);
        UiKit ui = new UiKit(act);
        android.widget.LinearLayout group = new android.widget.LinearLayout(act);
        UiKit.Row row = ui.row(group, 0, "Row", null, v -> { });
        android.widget.LinearLayout col = new android.widget.LinearLayout(act);
        col.setOrientation(android.widget.LinearLayout.VERTICAL);
        col.addView(tile, new android.widget.LinearLayout.LayoutParams(200, 120));
        col.addView(group);
        act.setContentView(col);
        ShadowLooper.idleMainLooper();
        android.graphics.drawable.Drawable idleTile = tile.getBackground().getCurrent();
        tile.dispatchGenericMotionEvent(hover(MotionEvent.ACTION_HOVER_ENTER, 50, 50));
        assertTrue(tile.isHovered());
        android.graphics.drawable.Drawable lit = tile.getBackground().getCurrent();
        assertTrue("hovered tile shows glass", lit instanceof Glass.Panel);
        assertTrue("and it glows", ((Glass.Panel) lit).isHovered());
        assertNotEquals(idleTile, lit);

        android.graphics.drawable.Drawable idleRow = row.view.getBackground().getCurrent();
        row.view.dispatchGenericMotionEvent(hover(MotionEvent.ACTION_HOVER_ENTER, 20, 10));
        assertTrue(row.view.isHovered());
        assertTrue(row.view.getBackground().getCurrent() instanceof android.graphics.drawable.GradientDrawable);
        assertNotEquals(idleRow, row.view.getBackground().getCurrent());
    }

    @Test
    public void vrSizesAreLarger() {
        UiKit ui = new UiKit(RuntimeEnvironment.getApplication());
        assertEquals(1.2f, UiKit.VR, 0.0001f);
        assertNotEquals(ui.px(56), ui.target(56));
        assertEquals(ui.px(56 * 1.2f), ui.target(56));
    }
}
