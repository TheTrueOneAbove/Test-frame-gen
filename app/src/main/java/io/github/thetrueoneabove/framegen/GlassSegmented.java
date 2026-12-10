// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.animation.ArgbEvaluator;
import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.VelocityTracker;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.dynamicanimation.animation.FloatPropertyCompat;
import androidx.dynamicanimation.animation.SpringAnimation;
import androidx.dynamicanimation.animation.SpringForce;

/**
 * Single choice as a glass pill: an inset track with a lit thumb that springs to the chosen
 * option, stretching a little while it travels. Tap an option or drag the thumb across;
 * options are real child views, so screen readers, keyboards, hover and performClick work.
 */
@SuppressLint("ViewConstructor")
final class GlassSegmented extends FrameLayout {
    private final LinearLayout row;
    private final TextView[] items;
    private final Paint trackFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint trackEdge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint thumbFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint thumbEdge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint thumbGlow = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rect = new RectF();
    private final ArgbEvaluator argb = new ArgbEvaluator();
    private final int onColor;
    private final int offColor;
    private final float dp;
    private final float inset;
    private final SpringAnimation spring;
    private UiKit.IntListener listener;
    private int selected;
    /** thumb position in option units (0 = first option) */
    private float pos;
    private boolean dragging;
    private float downX;
    private VelocityTracker velocity;
    private int shaderW = -1;

    private static final FloatPropertyCompat<GlassSegmented> POS =
            new FloatPropertyCompat<GlassSegmented>("thumb") {
                @Override
                public float getValue(GlassSegmented s) {
                    return s.pos;
                }

                @Override
                public void setValue(GlassSegmented s, float v) {
                    s.setPos(v);
                }
            };

    GlassSegmented(Context ctx, String[] labels, int selectedIndex) {
        super(ctx);
        dp = ctx.getResources().getDisplayMetrics().density;
        inset = 3 * dp;
        setWillNotDraw(false);
        setClipChildren(false);
        onColor = ctx.getColor(R.color.fg_text);
        offColor = ctx.getColor(R.color.fg_text_2);
        int accent = ctx.getColor(R.color.fg_accent);

        trackFill.setColor(Glass.amoled(ctx) ? 0x14FFFFFF : 0x1F000000);
        trackEdge.setStyle(Paint.Style.STROKE);
        trackEdge.setStrokeWidth(Math.max(1f, 0.75f * dp));
        trackEdge.setColor(0x1AFFFFFF);
        thumbEdge.setStyle(Paint.Style.STROKE);
        thumbEdge.setStrokeWidth(Math.max(1f, dp));
        thumbGlow.setColor((accent & 0x00FFFFFF) | 0x33000000);
        thumbGlow.setMaskFilter(new android.graphics.BlurMaskFilter(8 * dp, android.graphics.BlurMaskFilter.Blur.NORMAL));

        row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        items = new TextView[labels.length];
        for (int i = 0; i < labels.length; i++) {
            TextView t = new TextView(ctx);
            t.setText(labels[i]);
            t.setGravity(Gravity.CENTER);
            t.setTextSize(TypedValue.COMPLEX_UNIT_SP, UiKit.sp(13.5f));
            t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
            t.setMaxLines(1);
            t.setEllipsize(TextUtils.TruncateAt.END);
            t.setPadding(Math.round(6 * dp), 0, Math.round(6 * dp), 0);
            t.setFocusable(true);
            t.setClickable(true);
            final int index = i;
            t.setOnClickListener(v -> select(index, true, true));
            t.setAccessibilityDelegate(new AccessibilityDelegate() {
                @Override
                public void onInitializeAccessibilityNodeInfo(View host, AccessibilityNodeInfo info) {
                    super.onInitializeAccessibilityNodeInfo(host, info);
                    info.setClassName("android.widget.RadioButton");
                    info.setCheckable(true);
                    info.setChecked(index == selected);
                }
            });
            items[i] = t;
            row.addView(t, new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1));
        }
        addView(row, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        spring = new SpringAnimation(this, POS);
        spring.setSpring(new SpringForce().setStiffness(520f).setDampingRatio(0.78f));
        spring.setMinimumVisibleChange(0.002f);
        selected = clamp(selectedIndex);
        setPos(selected);
    }

    void setOnSelect(UiKit.IntListener l) {
        listener = l;
    }

    int selected() {
        return selected;
    }

    int count() {
        return items.length;
    }

    /** Moves the selection; {@code notify} calls the listener (user action). */
    void select(int index, boolean animate, boolean notify) {
        index = clamp(index);
        boolean changed = index != selected;
        selected = index;
        if (animate && !Glass.reduceMotion() && isLaidOut()) {
            spring.animateToFinalPosition(index);
        } else {
            spring.cancel();
            setPos(index);
        }
        if (changed) {
            for (TextView t : items) t.sendAccessibilityEvent(android.view.accessibility.AccessibilityEvent.TYPE_VIEW_SELECTED);
            if (notify) {
                performHapticFeedback(HapticFeedbackConstants.SEGMENT_TICK);
                if (listener != null) listener.onValue(index);
            }
        }
    }

    private int clamp(int i) {
        return Math.max(0, Math.min(items.length - 1, i));
    }

    private void setPos(float p) {
        pos = p;
        for (int i = 0; i < items.length; i++) {
            float near = 1f - Math.min(1f, Math.abs(i - p));
            items[i].setTextColor((Integer) argb.evaluate(near, offColor, onColor));
        }
        invalidate();
    }

    @Override
    protected void onMeasure(int widthSpec, int heightSpec) {
        int h = Math.round(42 * dp * UiKit.VR);
        super.onMeasure(widthSpec, MeasureSpec.makeMeasureSpec(h, MeasureSpec.EXACTLY));
    }

    @Override
    protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        if (w <= 0 || h <= 0 || items.length == 0) return;
        float r = h / 2f;
        rect.set(0, 0, w, h);
        c.drawRoundRect(rect, r, r, trackFill);
        rect.inset(trackEdge.getStrokeWidth() / 2f, trackEdge.getStrokeWidth() / 2f);
        c.drawRoundRect(rect, r, r, trackEdge);

        // thumb: stretches up to 14 % of an option while travelling, like a drop of liquid
        float seg = (w - 2 * inset) / items.length;
        float travel = Math.min(1f, Math.abs(pos - selected));
        float stretch = dragging ? 0.08f : 0.14f * travel;
        float tw = seg * (1f + stretch);
        float cx = inset + seg * (pos + 0.5f);
        float left = Math.max(inset, cx - tw / 2f);
        float right = Math.min(w - inset, cx + tw / 2f);
        rect.set(left, inset, right, h - inset);
        float tr = (h - 2 * inset) / 2f;
        if (shaderW != (int) h) {
            shaderW = (int) h;
            int accent = getContext().getColor(R.color.fg_accent);
            int accent2 = getContext().getColor(R.color.fg_accent_2);
            thumbFill.setShader(new LinearGradient(0, 0, 0, h,
                    (accent & 0x00FFFFFF) | 0x4D000000, (accent2 & 0x00FFFFFF) | 0x38000000, Shader.TileMode.CLAMP));
            thumbEdge.setShader(new LinearGradient(0, 0, 0, h,
                    0x73FFFFFF, (accent & 0x00FFFFFF) | 0x40000000, Shader.TileMode.CLAMP));
        }
        c.drawRoundRect(rect, tr, tr, thumbGlow);
        c.drawRoundRect(rect, tr, tr, thumbFill);
        rect.inset(thumbEdge.getStrokeWidth() / 2f, thumbEdge.getStrokeWidth() / 2f);
        c.drawRoundRect(rect, tr, tr, thumbEdge);
    }

    /** The option a flick at {@code v} options/s coasts to from {@code p}: v/1000 * d/(1-d), d = 0.99. */
    static int landing(float p, float v) {
        return Math.round(p + 0.099f * v);
    }

    private void endTracking() {
        if (velocity != null) velocity.recycle();
        velocity = null;
    }

    // drag the thumb across the options
    @Override
    public boolean onInterceptTouchEvent(MotionEvent ev) {
        int action = ev.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            downX = ev.getX();
            dragging = false;
            endTracking();
            velocity = VelocityTracker.obtain();
        }
        // an option owns the touch until we intercept, so onTouchEvent misses everything up to here
        if (velocity != null) velocity.addMovement(ev);
        if (action == MotionEvent.ACTION_MOVE && !dragging
                && Math.abs(ev.getX() - downX) > ViewConfiguration.get(getContext()).getScaledTouchSlop()) {
            dragging = true;
            getParent().requestDisallowInterceptTouchEvent(true);
            return true;
        }
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) endTracking();
        return false;
    }

    @SuppressLint("ClickableViewAccessibility")
    @Override
    public boolean onTouchEvent(MotionEvent ev) {
        if (!dragging) return super.onTouchEvent(ev);
        if (velocity != null) velocity.addMovement(ev);
        float seg = (getWidth() - 2 * inset) / items.length;
        float p = Math.max(0f, Math.min(items.length - 1f, (ev.getX() - inset) / seg - 0.5f));
        switch (ev.getActionMasked()) {
            case MotionEvent.ACTION_MOVE:
                spring.cancel();
                int before = Math.round(pos);
                setPos(p);
                if (Math.round(p) != before) performHapticFeedback(HapticFeedbackConstants.SEGMENT_FREQUENT_TICK);
                return true;
            case MotionEvent.ACTION_UP:
                dragging = false;
                float v = 0f;
                if (velocity != null) {
                    velocity.computeCurrentVelocity(1000);
                    v = velocity.getXVelocity() / seg;
                }
                endTracking();
                spring.setStartVelocity(v); // the thumb leaves at the finger's speed, no stall on release
                select(landing(p, v), true, true);
                return true;
            case MotionEvent.ACTION_CANCEL:
                dragging = false;
                endTracking();
                spring.setStartVelocity(0f); // a cancelled spring keeps its last velocity
                spring.animateToFinalPosition(selected);
                return true;
            default:
                return true;
        }
    }
}
