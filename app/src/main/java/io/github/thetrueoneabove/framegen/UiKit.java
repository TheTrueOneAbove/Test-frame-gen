// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.button.MaterialButtonToggleGroup;
import com.google.android.material.card.MaterialCardView;
import com.google.android.material.materialswitch.MaterialSwitch;
import com.google.android.material.slider.Slider;

/** Builders for the card-based settings pages (keeps the look consistent). */
final class UiKit {
    interface IntListener {
        void onValue(int value);
    }

    interface BoolListener {
        void onValue(boolean value);
    }

    private final Context ctx;
    private final float dp;

    UiKit(Context ctx) {
        this.ctx = ctx;
        this.dp = ctx.getResources().getDisplayMetrics().density;
    }

    int px(float v) {
        return Math.round(v * dp);
    }

    int color(int res) {
        return ctx.getColor(res);
    }

    /** Scrollable page with a vertical column. */
    LinearLayout page(ViewGroup container) {
        ScrollView scroll = new ScrollView(ctx);
        scroll.setClipToPadding(false);
        scroll.setScrollBarStyle(View.SCROLLBARS_OUTSIDE_OVERLAY);
        scroll.setPadding(0, 0, px(8), px(16));
        LinearLayout col = new LinearLayout(ctx);
        col.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(col);
        container.addView(scroll, new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        return col;
    }

    TextView pageTitle(LinearLayout parent, String title, String subtitle) {
        TextView t = new TextView(ctx);
        t.setText(title);
        t.setTextAppearance(R.style.FgTitle);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 22);
        parent.addView(t);
        TextView s = body(parent, subtitle);
        s.setPadding(0, px(2), 0, px(10));
        return s;
    }

    /** A rounded card; returns its inner column. */
    LinearLayout card(LinearLayout parent, int iconRes, String title) {
        MaterialCardView card = new MaterialCardView(ctx, null, com.google.android.material.R.attr.materialCardViewFilledStyle);
        card.setCardBackgroundColor(color(R.color.fg_surface));
        card.setRadius(px(20));
        card.setStrokeColor(color(R.color.fg_stroke));
        card.setStrokeWidth(px(1));
        card.setCardElevation(0);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = px(12);
        parent.addView(card, lp);
        LinearLayout col = new LinearLayout(ctx);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(px(16), px(14), px(16), px(14));
        card.addView(col);
        if (title != null) {
            LinearLayout head = new LinearLayout(ctx);
            head.setOrientation(LinearLayout.HORIZONTAL);
            head.setGravity(Gravity.CENTER_VERTICAL);
            head.setPadding(0, 0, 0, px(6));
            if (iconRes != 0) {
                ImageView icon = new ImageView(ctx);
                icon.setImageResource(iconRes);
                icon.setImageTintList(ColorStateList.valueOf(color(R.color.fg_accent)));
                icon.setBackgroundResource(R.drawable.bg_icon_badge);
                icon.setPadding(px(6), px(6), px(6), px(6));
                head.addView(icon, new LinearLayout.LayoutParams(px(32), px(32)));
            }
            TextView t = new TextView(ctx);
            t.setText(title);
            t.setTextAppearance(R.style.FgCardTitle);
            LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
            tlp.setMarginStart(iconRes != 0 ? px(12) : 0);
            head.addView(t, tlp);
            col.addView(head);
        }
        return col;
    }

    TextView body(LinearLayout parent, String text) {
        TextView t = new TextView(ctx);
        t.setText(text);
        t.setTextAppearance(R.style.FgBody);
        parent.addView(t);
        return t;
    }

    TextView label(LinearLayout parent, String text) {
        TextView t = new TextView(ctx);
        t.setText(text);
        t.setTextAppearance(R.style.FgLabel);
        t.setPadding(0, px(10), 0, px(4));
        parent.addView(t);
        return t;
    }

    /** Status line with a coloured dot. */
    TextView status(LinearLayout parent) {
        TextView t = new TextView(ctx);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setCompoundDrawablePadding(px(8));
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setPadding(0, px(4), 0, px(4));
        parent.addView(t);
        return t;
    }

    void setStatus(TextView t, boolean ok, String text) {
        int c = color(ok ? R.color.fg_ok : R.color.fg_warn);
        t.setText(text);
        t.setTextColor(c);
        android.graphics.drawable.Drawable dot = ctx.getDrawable(R.drawable.bg_dot);
        if (dot != null) {
            dot = dot.mutate();
            dot.setTint(c);
        }
        t.setCompoundDrawablesRelativeWithIntrinsicBounds(dot, null, null, null);
    }

    MaterialSwitch toggle(LinearLayout parent, String title, String subtitle, boolean value, BoolListener l) {
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(0, px(6), 0, px(6));
        LinearLayout texts = new LinearLayout(ctx);
        texts.setOrientation(LinearLayout.VERTICAL);
        TextView t = new TextView(ctx);
        t.setText(title);
        t.setTextColor(color(R.color.fg_text));
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        texts.addView(t);
        if (subtitle != null) {
            TextView s = new TextView(ctx);
            s.setText(subtitle);
            s.setTextAppearance(R.style.FgBody);
            s.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
            texts.addView(s);
        }
        row.addView(texts, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        MaterialSwitch sw = new MaterialSwitch(ctx);
        sw.setChecked(value);
        sw.setOnCheckedChangeListener((b, checked) -> l.onValue(checked));
        row.addView(sw);
        row.setOnClickListener(v -> sw.toggle());
        parent.addView(row);
        return sw;
    }

    /** Labelled slider with a live value read-out. */
    Slider slider(LinearLayout parent, String title, int from, int to, int step, int value,
                  java.util.function.IntFunction<String> fmt, IntListener l) {
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(0, px(8), 0, 0);
        TextView t = new TextView(ctx);
        t.setText(title);
        t.setTextColor(color(R.color.fg_text));
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        row.addView(t, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        TextView v = new TextView(ctx);
        v.setTextColor(color(R.color.fg_accent));
        v.setTypeface(Typeface.DEFAULT_BOLD);
        v.setText(fmt.apply(value));
        row.addView(v);
        parent.addView(row);
        Slider s = new Slider(ctx);
        s.setValueFrom(from);
        s.setValueTo(to);
        s.setStepSize(step);
        s.setValue(Math.max(from, Math.min(to, value - ((value - from) % step))));
        s.setLabelFormatter(x -> fmt.apply(Math.round(x)));
        s.addOnChangeListener((sl, x, fromUser) -> v.setText(fmt.apply(Math.round(x))));
        s.addOnSliderTouchListener(new Slider.OnSliderTouchListener() {
            @Override
            public void onStartTrackingTouch(Slider slider) {}

            @Override
            public void onStopTrackingTouch(Slider slider) {
                l.onValue(Math.round(slider.getValue()));
            }
        });
        parent.addView(s);
        return s;
    }

    /** Segmented single-choice buttons. */
    MaterialButtonToggleGroup segmented(LinearLayout parent, String title, String[] items, int selected,
                                        IntListener l) {
        if (title != null) label(parent, title);
        MaterialButtonToggleGroup g = new MaterialButtonToggleGroup(ctx);
        g.setSingleSelection(true);
        g.setSelectionRequired(true);
        int[] ids = new int[items.length];
        for (int i = 0; i < items.length; i++) {
            MaterialButton b = new MaterialButton(ctx, null, com.google.android.material.R.attr.materialButtonOutlinedStyle);
            b.setId(View.generateViewId());
            ids[i] = b.getId();
            b.setText(items[i]);
            b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
            b.setAllCaps(false);
            g.addView(b, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        }
        g.check(ids[Math.max(0, Math.min(items.length - 1, selected))]);
        g.addOnButtonCheckedListener((group, id, checked) -> {
            if (!checked) return;
            for (int i = 0; i < ids.length; i++) if (ids[i] == id) l.onValue(i);
        });
        parent.addView(g, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        return g;
    }

    MaterialButton button(LinearLayout parent, String text, boolean filled, View.OnClickListener l) {
        MaterialButton b = filled
                ? new MaterialButton(ctx)
                : new MaterialButton(ctx, null, com.google.android.material.R.attr.materialButtonOutlinedStyle);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(l);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMarginEnd(px(8));
        parent.addView(b, lp);
        return b;
    }

    LinearLayout buttonRow(LinearLayout parent) {
        LinearLayout r = new LinearLayout(ctx);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setPadding(0, px(8), 0, 0);
        parent.addView(r);
        return r;
    }
}
