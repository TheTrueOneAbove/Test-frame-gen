// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.RecordingCanvas;
import android.graphics.RenderNode;
import android.graphics.drawable.Drawable;
import android.util.AttributeSet;
import android.view.View;
import android.view.ViewParent;
import android.view.ViewTreeObserver;
import android.widget.FrameLayout;

import androidx.annotation.NonNull;

import java.util.Iterator;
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
 * RenderNodes are shared by reference, so glass panels see the newest backdrop without being
 * re-recorded; a panel only re-records when it moves relative to the window (scroll, animation),
 * which the pre-draw pass below detects.
 */
public final class GlassHost extends FrameLayout {
    private final RenderNode backgroundNode = new RenderNode("glass-background");
    private final RenderNode pageNode = new RenderNode("glass-page");
    private final Map<Glass.Panel, View> tracked = new WeakHashMap<>();
    private final int[] hostLoc = new int[2];
    private final int[] viewLoc = new int[2];
    private final int[] scratch = new int[2];
    private Drawable backdrop;

    private final ViewTreeObserver.OnPreDrawListener movementWatcher = () -> {
        if (tracked.isEmpty()) return true;
        Iterator<Map.Entry<Glass.Panel, View>> it = tracked.entrySet().iterator();
        while (it.hasNext()) {
            Map.Entry<Glass.Panel, View> e = it.next();
            View v = e.getValue();
            if (v == null || !v.isAttachedToWindow()) {
                it.remove();
                continue;
            }
            if (!v.isShown()) continue;
            offsetOf(v, scratch);
            int[] last = e.getKey().lastOffset;
            if (scratch[0] != last[0] || scratch[1] != last[1]) e.getKey().invalidateSelf();
        }
        return true;
    };

    public GlassHost(Context context) {
        this(context, null);
    }

    public GlassHost(Context context, AttributeSet attrs) {
        super(context, attrs);
        setWillNotDraw(false);
    }

    void setBackdrop(Drawable d) {
        if (backdrop != null) backdrop.setCallback(null);
        backdrop = d;
        if (d != null) d.setCallback(this);
        invalidate();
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
        if (drawable == backdrop) invalidate();
        else super.invalidateDrawable(drawable);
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

    /** Position of {@code v} relative to this host, written to {@code out} (and returned). */
    int[] offsetOf(View v, int[] out) {
        getLocationInWindow(hostLoc);
        v.getLocationInWindow(viewLoc);
        out[0] = viewLoc[0] - hostLoc[0];
        out[1] = viewLoc[1] - hostLoc[1];
        return out;
    }

    void track(Glass.Panel panel, View v) {
        tracked.put(panel, v);
    }

    @Override
    protected void dispatchDraw(@NonNull Canvas canvas) {
        int w = getWidth(), h = getHeight();
        if (backdrop != null) backdrop.setBounds(0, 0, w, h);
        if (!canvas.isHardwareAccelerated() || w == 0 || h == 0) {
            if (backdrop != null) backdrop.draw(canvas);
            super.dispatchDraw(canvas);
            return;
        }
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
