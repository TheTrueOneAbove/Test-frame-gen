// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

/** Aiming mark in the middle of the picture; draws only when a setting changes. */
final class Crosshair extends View {
    static final String[] STYLES = {"Off", "Cross", "Dot", "Circle"};
    static final String[] COLORS = {"White", "Green", "Red", "Cyan"};
    private static final int[] RGB = {Color.WHITE, 0xFF35FF5A, 0xFFFF3B3B, 0xFF2EF2FF};

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private int style;
    private int color;

    private Crosshair(Context context) {
        super(context);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
    }

    static Crosshair addTo(FrameLayout root, Prefs prefs) {
        Crosshair c = new Crosshair(root.getContext());
        root.addView(c, new FrameLayout.LayoutParams(0, 0, Gravity.CENTER));
        c.apply(prefs);
        return c;
    }

    void apply(Prefs prefs) {
        style = prefs.crosshair();
        color = RGB[prefs.crosshairColor()];
        setVisibility(style == 0 ? GONE : VISIBLE);
        int px = Math.round(prefs.crosshairSize() * getResources().getDisplayMetrics().density);
        ViewGroup.LayoutParams lp = getLayoutParams();
        if (lp.width != px) {
            lp.width = lp.height = px;
            setLayoutParams(lp);
        }
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        float dp = getResources().getDisplayMetrics().density;
        // black first and wider, so the mark shows on any background
        mark(canvas, Color.BLACK, 3.5f * dp, dp);
        mark(canvas, color, 1.5f * dp, dp);
    }

    private void mark(Canvas canvas, int c, float width, float dp) {
        float m = getWidth() / 2f;
        float r = m - 2 * dp; // room for the outline
        paint.setColor(c);
        paint.setStrokeWidth(width);
        paint.setStyle(style == 2 ? Paint.Style.FILL : Paint.Style.STROKE);
        if (style == 1) {
            float end = (width - 1.5f * dp) / 2; // the outline also closes the ends
            float gap = r * 0.3f - end, tip = r + end;
            canvas.drawLine(m - tip, m, m - gap, m, paint);
            canvas.drawLine(m + gap, m, m + tip, m, paint);
            canvas.drawLine(m, m - tip, m, m - gap, paint);
            canvas.drawLine(m, m + gap, m, m + tip, paint);
        } else if (style == 2) {
            canvas.drawCircle(m, m, r * 0.3f + width / 2, paint);
        } else {
            canvas.drawCircle(m, m, r, paint);
        }
    }
}
