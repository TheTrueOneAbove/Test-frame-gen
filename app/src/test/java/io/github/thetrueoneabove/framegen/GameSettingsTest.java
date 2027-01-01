// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.view.View;
import android.widget.FrameLayout;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;

import java.util.Arrays;
import java.util.List;

/** Per-game settings, recently played order, searching past the games filter. */
@RunWith(RobolectricTestRunner.class)
public class GameSettingsTest {
    private Prefs p;

    @Before
    public void setUp() {
        p = new Prefs(RuntimeEnvironment.getApplication());
        p.raw().edit().clear().commit();
    }

    @Test
    public void eachGameKeepsItsSettings() {
        assertFalse(p.setTarget("a", "a.Main", "A"));
        p.applyPreset(Prefs.PRESET_ELITE);
        assertFalse(p.setTarget("b", "b.Main", "B")); // new game: keeps the current settings
        assertEquals(65, p.renderScalePercent());
        p.applyPreset(Prefs.PRESET_QUALITY);
        p.putInt("aa", 2); // not set for A, so A must get the default back
        p.putBool("preRotate", false); // belongs to the phone

        assertTrue(p.setTarget("a", "a.Main", "A"));
        assertEquals(Prefs.PRESET_ELITE, p.preset());
        assertEquals(65, p.renderScalePercent());
        assertTrue(p.lsfgPerformance());
        assertEquals(0, p.aa());
        assertFalse(p.preRotate());

        assertFalse(p.setTarget("a", "a.Main", "A")); // same game again changes nothing
        assertTrue(p.setTarget("b", "b.Main", "B"));
        assertEquals(100, p.renderScalePercent());
        assertFalse(p.lsfgPerformance());
        assertEquals(2, p.aa());

        p.putBool("perGame", false);
        assertFalse(p.setTarget("a", "a.Main", "A"));
        assertEquals(100, p.renderScalePercent());
        assertEquals("a", p.targetPackage());
    }

    @Test
    public void recentsAreNewestFirstWithoutRepeats() {
        assertTrue(p.recents().isEmpty());
        for (String s : new String[] {"a", "b", "a"}) p.addRecent(s);
        assertEquals(Arrays.asList("a", "b"), p.recents());
        for (int i = 0; i < 20; i++) p.addRecent("g" + i);
        assertEquals(8, p.recents().size());
        assertEquals("g19", p.recents().get(0));
    }

    @Test
    public void statsToggleWhileRunning() {
        TextView v = new TextView(RuntimeEnvironment.getApplication());
        Hud hud = new Hud(v, null);
        assertEquals(View.GONE, v.getVisibility());
        p.putBool("hudGraph", true);
        p.putBool("hud", false);
        hud.apply(p);
        assertEquals(View.GONE, v.getVisibility());
        assertTrue(v.getCompoundDrawablesRelative()[3] instanceof Hud.Graph);
        p.putBool("hudGraph", false);
        hud.apply(p);
        assertEquals(null, v.getCompoundDrawablesRelative()[3]);
        p.putBool("hud", true);
        hud.apply(p);
        assertEquals(View.VISIBLE, v.getVisibility());
        hud.stop();
    }

    @Test
    public void crosshairFollowsSettings() {
        FrameLayout root = new FrameLayout(RuntimeEnvironment.getApplication());
        Crosshair c = Crosshair.addTo(root, p);
        assertEquals(View.GONE, c.getVisibility());
        p.putInt("crosshair", 1);
        p.putInt("crosshairSize", 40);
        c.apply(p);
        assertEquals(View.VISIBLE, c.getVisibility());
        assertTrue(c.getLayoutParams().width >= 40);
    }

    @Test
    public void sessionNumbersAreShown() {
        float[] s = {60, 120, 1, 0, 2, 100, 100, 1, 0, 0, 0, 58.4f, 41.2f};
        assertTrue(Hud.format(s, "ok").contains("average 58 fps  \u00b7  1% low 41 fps\nok"));
        s[12] = 0; // fewer than 100 frames
        assertFalse(Hud.format(s, "ok").contains("average"));
        assertEquals("Game  \u00b7  42 min  \u00b7  average 58 fps  \u00b7  1% low 41 fps  \u00b7  battery 34 \u2192 39 \u00b0C",
                SessionReport.format("Game", 42 * 60000 + 9, 58.4f, 41.2f, 34.1f, 39f));
        assertEquals("30 s  \u00b7  average 58 fps  \u00b7  1% low 41 fps",
                SessionReport.format("", 30000, 58.4f, 41.2f, Float.NaN, 39f));
    }

    @Test
    public void searchLooksPastTheGamesFilter() {
        if (BuildConfig.QUEST) return; // VR games and flat apps stay separate there
        AppLibrary.Adapter a = new AppLibrary.Adapter(app -> { });
        a.setApps(List.of(new AppLibrary.App("x.game", "M", "Game", true),
                new AppLibrary.App("x.tool", "M", "Emulator", false)));
        a.setGamesOnly(true);
        assertEquals(1, a.shownCount());
        a.setQuery("emu");
        assertEquals(1, a.shownCount());
        assertFalse(a.gamesOnly());
        a.setQuery("");
        assertEquals(1, a.shownCount());
        assertTrue(a.gamesOnly());
    }
}
