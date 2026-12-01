// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.RecordingCanvas;
import android.graphics.Rect;
import android.graphics.RenderNode;
import android.graphics.drawable.Drawable;
import android.util.AttributeSet;
import android.view.View;
import android.view.ViewParent;
import android.view.ViewTreeObserver;
import android.widget.FrameLayout;

import androidx.annotation.NonNull;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.WeakHashMap;

/**
 * Root of the window that makes liquid glass possible. Every frame it records two backdrop
 * layers as RenderNodes:
 * <ul>
 * <li>the animated background alone - sampled by glass that lives inside the page (cards), and
 * <li>the background plus the whole page (child 0) - sampled by floating glass above the page
 * (children 1..n, e.g. the assistant sheet), so it really refracts the UI behind it.
 * </ul>
 * The background is drawn a margin beyond the window edges so glass near the screen border
 * refracts and blurs real content instead of transparency.
 *
 * <p>Glass layers are re-recorded (and so fully re-rendered) whenever the backdrop changes, and
 * whenever a panel's transform relative to the window changes (scroll, translation and scale
 * animations). Relying on the shared backdrop node alone is not enough: the renderer only
 * reports a shared node's damage to the first parent that draws it, which would leave glass
 * layers stale or partially updated.
 */
public final class GlassHost extends FrameLayout {
    private final RenderNode backgroundNode = new RenderNode("glass-background");
    private final RenderNode pageNode = new RenderNode("glass-page");
    private final Map<Glass.Panel, View> tracked = new WeakHashMap<>();
    private final List<Glass.Panel> scratchList = new ArrayList<>();
    private final Matrix scratchMatrix = new Matrix();
    private final float[] scratchValues = new float[9];
    private final Rect visible = new Rect();
    private final int bleed;
    private Drawable backdrop;

    private final ViewTreeObserver.OnPreDrawListener movementWatcher = () -> {
        refreshPanels(false);
        return true;
    };

    public GlassHost(Context context) {
        this(context, null);
    }

    public GlassHost(Context context, AttributeSet attrs) {
        super(context, attrs);
        setWillNotDraw(false);
        bleed = Math.round(64 * context.getResources().getDisplayMetrics().density);
        backgroundNode.setClipToBounds(false);
        pageNode.setClipToBounds(false);
    }

    void setBackdrop(Drawable d) {
        if (backdrop != null) backdrop.setCallback(null);
        backdrop = d;
        if (d != null) d.setCallback(this);
        invalidate();
        refreshPanels(true);
    }

    Drawable backdrop() {
        return backdrop;
    }

    @Override
    protected boolean verifyDrawable(@NonNull Drawable who) {
        return who == backdrop || super.verifyDrawable(who);
    }

    @Override
    public void invalidateDrawable(@NonNull Drawable drawable) {
        if (drawable == backdrop) {
            // runs in the animation phase of the frame, before traversal: every visible glass
            // layer picks up this frame's backdrop
            invalidate();
            refreshPanels(true);
        } else {
            super.invalidateDrawable(drawable);
        }
    }

    /**
     * Re-records visible glass. {@code all}: the backdrop changed, refresh every visible panel;
     * otherwise only panels whose transform relative to the window changed.
     */
    private void refreshPanels(boolean all) {
        if (tracked.isEmpty()) return;
        scratchList.clear();
        Iterator<Map.Entry<Glass.Panel, View>> it = tracked.entrySet().iterator();
        while (it.hasNext()) {
            Map.Entry<Glass.Panel, View> e = it.next();
            View v = e.getValue();
            if (v == null || !v.isAttachedToWindow() || e.getKey().getCallback() != v) {
                // detached, or the drawable is no longer this view's background
                it.remove();
                continue;
            }
            if (!v.isShown() || !v.getGlobalVisibleRect(visible)) continue;
            if (!all) {
                if (!viewToHost(v, scratchMatrix)) continue;
                scratchMatrix.getValues(scratchValues);
                if (Arrays.equals(scratchValues, e.getKey().lastMatrix)) continue;
                // one refresh per movement: remember the transform now, so a draw that doesn't
                // record the lens (e.g. a software layer) can't cause an endless redraw loop
                System.arraycopy(scratchValues, 0, e.getKey().lastMatrix, 0, 9);
            }
            scratchList.add(e.getKey());
        }
        for (Glass.Panel p : scratchList) p.invalidateSelf();
        scratchList.clear();
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        getViewTreeObserver().addOnPreDrawListener(movementWatcher);
    }

    @Override
    protected void onDetachedFromWindow() {
        getViewTreeObserver().removeOnPreDrawListener(movementWatcher);
        tracked.clear();
        super.onDetachedFromWindow();
    }

    static GlassHost find(View v) {
        if (v instanceof GlassHost) return (GlassHost) v;
        ViewParent p = v.getParent();
        while (p != null && !(p instanceof GlassHost)) p = p.getParent();
        return (GlassHost) p;
    }

    /** Background-only for glass inside the page, background + page for glass floating above it. */
    RenderNode sourceFor(View v) {
        View child = v;
        ViewParent p = v.getParent();
        while (p != null && p != this) {
            if (!(p instanceof View)) return null;
            child = (View) p;
            p = p.getParent();
        }
        if (p != this) return null;
        return indexOfChild(child) == 0 ? backgroundNode : pageNode;
    }

    /**
     * The transform from {@code v}'s local coordinates to this host's: each ancestor's own
     * transform (translation, scale, rotation), position and its parent's scroll.
     */
    boolean viewToHost(View v, Matrix out) {
        out.reset();
        View cur = v;
        while (cur != this) {
            Matrix m = cur.getMatrix();
            if (!m.isIdentity()) out.postConcat(m);
            out.postTranslate(cur.getLeft(), cur.getTop());
            ViewParent p = cur.getParent();
            if (!(p instanceof View)) return false;
            View pv = (View) p;
            out.postTranslate(-pv.getScrollX(), -pv.getScrollY());
            cur = pv;
        }
        return true;
    }

    void track(Glass.Panel panel, View v) {
        tracked.put(panel, v);
    }

    @Override
    protected void dispatchDraw(@NonNull Canvas canvas) {
        int w = getWidth(), h = getHeight();
        if (!canvas.isHardwareAccelerated() || w == 0 || h == 0) {
            if (backdrop != null) {
                backdrop.setBounds(0, 0, w, h);
                backdrop.draw(canvas);
            }
            super.dispatchDraw(canvas);
            return;
        }
        if (backdrop != null) backdrop.setBounds(-bleed, -bleed, w + bleed, h + bleed);
        long time = getDrawingTime();
        backgroundNode.setPosition(0, 0, w, h);
        RecordingCanvas rc = backgroundNode.beginRecording(w, h);
        try {
            if (backdrop != null) backdrop.draw(rc);
        } finally {
            backgroundNode.endRecording();
        }
        pageNode.setPosition(0, 0, w, h);
        rc = pageNode.beginRecording(w, h);
        try {
            rc.drawRenderNode(backgroundNode);
            View page = getChildAt(0);
            if (page != null && (page.getVisibility() == VISIBLE || page.getAnimation() != null))
                drawChild(rc, page, time);
        } finally {
            pageNode.endRecording();
        }
        canvas.drawRenderNode(pageNode);
        for (int i = 1; i < getChildCount(); i++) {
            View c = getChildAt(i);
            if (c.getVisibility() == VISIBLE || c.getAnimation() != null) drawChild(canvas, c, time);
        }
    }
}
