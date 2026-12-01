// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;

/** A 0..1 slider whose track is a colour gradient (hue, saturation or brightness). */
final class ColorSlider extends View {
    interface Listener {
        /** {@code done}: the finger was lifted (commit), otherwise a live drag update. */
        void onValue(float value, boolean done);
    }

    private final Paint track = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint thumbFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint thumbRing = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint thumbShadow = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rect = new RectF();
    private final float dp;
    private int[] colors = {Color.BLACK, Color.WHITE};
    private float value;
    private Listener listener;

    ColorSlider(Context ctx) {
        super(ctx);
        dp = ctx.getResources().getDisplayMetrics().density;
        thumbRing.setStyle(Paint.Style.STROKE);
        thumbRing.setStrokeWidth(3 * dp);
        thumbRing.setColor(Color.WHITE);
        thumbShadow.setColor(0x66000000);
        setFocusable(true);
        setMinimumHeight(Math.round(36 * dp));
    }

    void setListener(Listener l) {
        listener = l;
    }

    void setColors(int[] c) {
        colors = c;
        track.setShader(null);
        invalidate();
    }

    void setValue(float v) {
        value = Math.max(0f, Math.min(1f, v));
        invalidate();
    }

    float value() {
        return value;
    }

    /** Colour under the thumb (for the thumb fill). */
    private int colorAt(float t) {
        if (colors.length == 1) return colors[0];
        float x = t * (colors.length - 1);
        int i = Math.min(colors.length - 2, (int) x);
        float f = x - i;
        int a = colors[i], b = colors[i + 1];
        return Color.rgb(
                Math.round(Color.red(a) + (Color.red(b) - Color.red(a)) * f),
                Math.round(Color.green(a) + (Color.green(b) - Color.green(a)) * f),
                Math.round(Color.blue(a) + (Color.blue(b) - Color.blue(a)) * f));
    }

    private float inset() {
        return 14 * dp;
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        track.setShader(null);
    }

    @Override
    protected void onDraw(Canvas c) {
        float in = inset();
        float cy = getHeight() / 2f;
        float th = 10 * dp;
        rect.set(in, cy - th / 2, getWidth() - in, cy + th / 2);
        if (track.getShader() == null) {
            track.setShader(new LinearGradient(rect.left, 0, rect.right, 0, colors, null, Shader.TileMode.CLAMP));
        }
        c.drawRoundRect(rect, th / 2, th / 2, track);
        float x = rect.left + rect.width() * value;
        float r = 11 * dp;
        c.drawCircle(x, cy + dp, r + dp, thumbShadow);
        thumbFill.setColor(colorAt(value));
        c.drawCircle(x, cy, r, thumbFill);
        c.drawCircle(x, cy, r - 1.5f * dp, thumbRing);
    }

    @SuppressLint("ClickableViewAccessibility")
    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (!isEnabled()) return false;
        float in = inset();
        float t = (e.getX() - in) / Math.max(1f, getWidth() - 2 * in);
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                // keep a vertical scroll container from stealing the drag
                getParent().requestDisallowInterceptTouchEvent(true);
                setPressed(true);
                update(t, false);
                return true;
            case MotionEvent.ACTION_MOVE:
                update(t, false);
                return true;
            case MotionEvent.ACTION_UP:
                update(t, true);
                setPressed(false);
                getParent().requestDisallowInterceptTouchEvent(false);
                return true;
            case MotionEvent.ACTION_CANCEL:
                setPressed(false);
                if (listener != null) listener.onValue(value, true);
                return true;
            default:
                return false;
        }
    }

    private void update(float t, boolean done) {
        setValue(t);
        if (listener != null) listener.onValue(value, done);
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (keyCode == KeyEvent.KEYCODE_DPAD_LEFT || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT) {
            update(value + (keyCode == KeyEvent.KEYCODE_DPAD_RIGHT ? 0.02f : -0.02f), true);
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    // accessibility: behave like a seek bar (TalkBack can read and adjust it)
    @Override
    public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);
        info.setClassName(android.widget.SeekBar.class.getName());
        info.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(
                AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_PERCENT, 0f, 100f, value * 100f));
        info.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_FORWARD);
        info.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_SCROLL_BACKWARD);
    }

    @Override
    public boolean performAccessibilityAction(int action, Bundle args) {
        if (action == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD || action == AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD) {
            update(value + (action == AccessibilityNodeInfo.ACTION_SCROLL_FORWARD ? 0.05f : -0.05f), true);
            return true;
        }
        return super.performAccessibilityAction(action, args);
    }
}
