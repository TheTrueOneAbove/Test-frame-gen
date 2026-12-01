// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.animation.ArgbEvaluator;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.TypedArray;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.util.AttributeSet;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.HapticFeedbackConstants;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.PopupMenu;
import android.widget.TextView;

import androidx.core.widget.ImageViewCompat;
import androidx.dynamicanimation.animation.FloatPropertyCompat;
import androidx.dynamicanimation.animation.SpringAnimation;
import androidx.dynamicanimation.animation.SpringForce;

import java.util.ArrayList;
import java.util.List;

/**
 * Navigation as a row (portrait dock) or a column (landscape rail) of destinations with a lit
 * glass indicator that springs from one to the next. Items come from a menu resource and their
 * views carry the menu item ids, so {@code findViewById(R.id.nav_x).performClick()} works.
 */
public final class GlassNavBar extends FrameLayout {
    interface Listener {
        void onSelected(int id, boolean reselected);
    }

    private final List<LinearLayout> itemViews = new ArrayList<>();
    private final List<ImageView> icons = new ArrayList<>();
    private final List<TextView> labels = new ArrayList<>();
    private final List<Integer> ids = new ArrayList<>();
    private final LinearLayout strip;
    private final boolean vertical;
    private final boolean showLabels;
    private final float dp;
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint edge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint glow = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rect = new RectF();
    private final ArgbEvaluator argb = new ArgbEvaluator();
    private final int onColor;
    private final int offColor;
    private final int labelOff;
    private final SpringAnimation spring;
    private Listener listener;
    private int selected = -1;
    /** indicator position in item units */
    private float pos;
    private int shaderSize = -1;

    private static final FloatPropertyCompat<GlassNavBar> POS = new FloatPropertyCompat<GlassNavBar>("indicator") {
        @Override
        public float getValue(GlassNavBar b) {
            return b.pos;
        }

        @Override
        public void setValue(GlassNavBar b, float v) {
            b.pos = v;
            b.tintItems();
            b.invalidate();
        }
    };

    public GlassNavBar(Context ctx, AttributeSet attrs) {
        super(ctx, attrs);
        dp = ctx.getResources().getDisplayMetrics().density;
        TypedArray a = ctx.obtainStyledAttributes(attrs, new int[] {android.R.attr.orientation});
        vertical = a.getInt(0, LinearLayout.HORIZONTAL) == LinearLayout.VERTICAL;
        a.recycle();
        showLabels = !vertical;
        setWillNotDraw(false);
        setClipChildren(false);
        onColor = ctx.getColor(R.color.fg_accent);
        offColor = ctx.getColor(R.color.fg_text_2);
        labelOff = ctx.getColor(R.color.fg_text_3);
        edge.setStyle(Paint.Style.STROKE);
        edge.setStrokeWidth(Math.max(1f, dp));
        glow.setColor((onColor & 0x00FFFFFF) | 0x2E000000);
        glow.setMaskFilter(new android.graphics.BlurMaskFilter(10 * dp, android.graphics.BlurMaskFilter.Blur.NORMAL));

        strip = new LinearLayout(ctx);
        strip.setOrientation(vertical ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        strip.setGravity(vertical ? Gravity.CENTER_HORIZONTAL | Gravity.TOP : Gravity.CENTER);
        addView(strip, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        Menu menu = new PopupMenu(ctx, this).getMenu();
        new android.view.MenuInflater(ctx).inflate(R.menu.nav_rail, menu);
        for (int i = 0; i < menu.size(); i++) addItem(menu.getItem(i), i);

        spring = new SpringAnimation(this, POS);
        spring.setSpring(new SpringForce().setStiffness(420f).setDampingRatio(0.76f));
        spring.setMinimumVisibleChange(0.002f);
    }

    private void addItem(MenuItem m, int index) {
        Context ctx = getContext();
        LinearLayout item = new LinearLayout(ctx);
        item.setOrientation(LinearLayout.VERTICAL);
        item.setGravity(Gravity.CENTER);
        item.setId(m.getItemId());
        item.setContentDescription(m.getTitle());
        item.setTooltipText(m.getTitle());
        item.setClickable(true);
        item.setFocusable(true);
        item.setOnClickListener(v -> onItemClick(index));
        item.setAccessibilityDelegate(new AccessibilityDelegate() {
            @Override
            public void onInitializeAccessibilityNodeInfo(View host, AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName("android.widget.Tab");
                info.setSelected(index == selected);
            }
        });
        Glass.pressable(item);

        ImageView icon = new ImageView(ctx);
        icon.setImageDrawable(m.getIcon());
        int is = Math.round(24 * dp);
        item.addView(icon, new LinearLayout.LayoutParams(is, is));
        TextView label = new TextView(ctx);
        label.setText(m.getTitle());
        label.setTextSize(TypedValue.COMPLEX_UNIT_SP, UiKit.sp(11.5f));
        label.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        label.setMaxLines(1);
        label.setPadding(0, Math.round(4 * dp), 0, 0);
        label.setVisibility(showLabels ? VISIBLE : GONE);
        label.setGravity(Gravity.CENTER);
        label.setEllipsize(android.text.TextUtils.TruncateAt.END);
        item.addView(label, new LinearLayout.LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));

        LinearLayout.LayoutParams lp = vertical
                ? new LinearLayout.LayoutParams(Math.round(56 * dp), Math.round(56 * dp))
                : new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1);
        if (vertical && index > 0) lp.topMargin = Math.round(10 * dp);
        strip.addView(item, lp);
        itemViews.add(item);
        icons.add(icon);
        labels.add(label);
        ids.add(m.getItemId());
    }

    void setListener(Listener l) {
        listener = l;
    }

    int selectedId() {
        return selected < 0 ? View.NO_ID : ids.get(selected);
    }

    /** Selects a destination like a tap would (the listener is told). */
    void setSelectedItemId(int id) {
        int i = ids.indexOf(id);
        if (i >= 0) onItemClick(i);
    }

    /** Moves the indicator without telling the listener (restoring state). */
    void showSelected(int id, boolean animate) {
        int i = ids.indexOf(id);
        if (i < 0) return;
        moveTo(i, animate);
    }

    private void onItemClick(int index) {
        boolean again = index == selected;
        if (!again) {
            performHapticFeedback(HapticFeedbackConstants.SEGMENT_TICK);
            moveTo(index, true);
            View icon = icons.get(index);
            if (!Glass.reduceMotion()) {
                icon.animate().cancel();
                icon.setScaleX(0.82f);
                icon.setScaleY(0.82f);
                icon.animate().scaleX(1f).scaleY(1f).setDuration(420)
                        .setInterpolator(new android.view.animation.OvershootInterpolator(2.4f)).start();
            }
        }
        if (listener != null) listener.onSelected(ids.get(index), again);
    }

    private void moveTo(int index, boolean animate) {
        boolean first = selected < 0;
        selected = index;
        for (int i = 0; i < itemViews.size(); i++) itemViews.get(i).setSelected(i == index);
        if (animate && !first && !Glass.reduceMotion() && isLaidOut()) {
            spring.animateToFinalPosition(index);
        } else {
            spring.cancel();
            pos = index;
            tintItems();
            invalidate();
        }
    }

    private void tintItems() {
        for (int i = 0; i < icons.size(); i++) {
            float near = 1f - Math.min(1f, Math.abs(i - pos));
            int c = (Integer) argb.evaluate(near, offColor, onColor);
            ImageViewCompat.setImageTintList(icons.get(i), ColorStateList.valueOf(c));
            labels.get(i).setTextColor((Integer) argb.evaluate(near, labelOff, getContext().getColor(R.color.fg_text)));
        }
    }

    /** Centre of item {@code i} along the bar, interpolated for fractional positions. */
    private float centre(float p) {
        int lo = (int) Math.floor(p), hi = Math.min(itemViews.size() - 1, lo + 1);
        lo = Math.max(0, Math.min(itemViews.size() - 1, lo));
        float f = p - (float) Math.floor(p);
        View a = itemViews.get(lo), b = itemViews.get(hi);
        float ca = vertical ? a.getTop() + a.getHeight() / 2f : a.getLeft() + a.getWidth() / 2f;
        float cb = vertical ? b.getTop() + b.getHeight() / 2f : b.getLeft() + b.getWidth() / 2f;
        return ca + (cb - ca) * f;
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        super.onLayout(changed, l, t, r, b);
        if (selected < 0) return;
        if (!spring.isRunning()) pos = selected;
        tintItems();
    }

    @Override
    protected void onDraw(Canvas c) {
        if (selected < 0 || itemViews.isEmpty() || !itemViews.get(0).isLaidOut()) return;
        float travel = Math.min(1f, Math.abs(pos - selected));
        float mid = centre(pos) + (vertical ? strip.getTop() : strip.getLeft());
        float iw, ih, cx, cy;
        if (vertical) {
            iw = 52 * dp;
            ih = 52 * dp * (1f + 0.25f * travel);
            cx = getWidth() / 2f;
            cy = mid;
        } else {
            View icon = icons.get(selected);
            iw = 60 * dp * (1f + 0.3f * travel);
            ih = 32 * dp;
            cx = mid;
            View item = itemViews.get(selected);
            cy = strip.getTop() + item.getTop() + icon.getTop() + icon.getHeight() / 2f;
        }
        rect.set(cx - iw / 2f, cy - ih / 2f, cx + iw / 2f, cy + ih / 2f);
        float r = Math.min(iw, ih) / 2f;
        int size = Math.round(ih);
        if (shaderSize != size) {
            shaderSize = size;
            int accent2 = getContext().getColor(R.color.fg_accent_2);
            fill.setShader(new LinearGradient(0, -ih / 2f, 0, ih / 2f,
                    (onColor & 0x00FFFFFF) | 0x3D000000, (accent2 & 0x00FFFFFF) | 0x2B000000, Shader.TileMode.CLAMP));
            edge.setShader(new LinearGradient(0, -ih / 2f, 0, ih / 2f,
                    0x66FFFFFF, (onColor & 0x00FFFFFF) | 0x33000000, Shader.TileMode.CLAMP));
        }
        c.drawRoundRect(rect, r, r, glow);
        c.save();
        c.translate(0, cy);
        rect.offset(0, -cy);
        c.drawRoundRect(rect, r, r, fill);
        rect.inset(edge.getStrokeWidth() / 2f, edge.getStrokeWidth() / 2f);
        c.drawRoundRect(rect, r, r, edge);
        c.restore();
    }

    /** For tests and screenshots: the running indicator animation, if any. */
    boolean animating() {
        return spring.isRunning();
    }
}
