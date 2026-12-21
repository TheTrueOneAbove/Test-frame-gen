// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.core.widget.ImageViewCompat;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.materialswitch.MaterialSwitch;
import com.google.android.material.slider.Slider;

/**
 * Builders for the settings pages: grouped glass lists with consistent rows, the way platform
 * settings screens are laid out (section label, group of rows with hairline dividers, footnote).
 */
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

    /**
     * FrameGen VR: panels are read at arm's length and aimed at with a controller ray or a
     * hand, so hit targets and text set in code are 20% larger there (1x on phones).
     */
    static final float VR = BuildConfig.QUEST ? 1.2f : 1f;

    /** Size of something you point at. */
    int target(float dpValue) {
        return px(dpValue * VR);
    }

    /** Text size set in code. */
    static float sp(float spValue) {
        return spValue * VR;
    }

    int color(int res) {
        return ctx.getColor(res);
    }

    private int attrRes(int attr) {
        TypedValue tv = new TypedValue();
        ctx.getTheme().resolveAttribute(attr, tv, true);
        return tv.resourceId;
    }

    /** Scrollable page; returns its column. */
    LinearLayout page(ViewGroup container) {
        ScrollView scroll = new ScrollView(ctx) {
            // content dissolves under the header; at the bottom it runs on under the glass dock
            @Override
            protected float getBottomFadingEdgeStrength() {
                return 0f;
            }
        };
        scroll.setVerticalFadingEdgeEnabled(true);
        scroll.setFadingEdgeLength(px(24));
        scroll.setClipToPadding(false);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setOverScrollMode(View.OVER_SCROLL_IF_CONTENT_SCROLLS);
        scroll.setPadding(0, px(4), 0, px(24));
        LinearLayout col = new LinearLayout(ctx);
        col.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(col, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        container.addView(scroll, new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        return col;
    }

    void pageHeader(LinearLayout parent, String title, String subtitle) {
        TextView t = text(title, R.style.FgDisplay);
        parent.addView(t);
        if (subtitle != null) {
            TextView s = text(subtitle, R.style.FgBody);
            s.setPadding(0, px(4), 0, 0);
            parent.addView(s);
        }
        View gap = new View(ctx);
        parent.addView(gap, new LinearLayout.LayoutParams(1, px(8)));
    }

    TextView text(String s, int style) {
        TextView t = new TextView(ctx);
        t.setTextAppearance(style);
        t.setText(s);
        return t;
    }

    /** Section label followed by a glass group; rows go into the returned group. */
    LinearLayout section(LinearLayout parent, String title) {
        if (title != null) {
            TextView label = text(title, R.style.FgLabel);
            label.setPadding(px(4), px(18), px(4), px(8));
            parent.addView(label);
        }
        LinearLayout group = new LinearLayout(ctx);
        group.setOrientation(LinearLayout.VERTICAL);
        group.setBackground(Glass.panel(ctx, 22));
        group.setClipToOutline(true);
        GradientDrawable line = new GradientDrawable();
        line.setColor(color(R.color.fg_divider));
        line.setSize(1, Math.max(1, px(0.75f)));
        group.setDividerDrawable(new InsetDrawable(line, px(16), 0, 0, 0));
        group.setShowDividers(LinearLayout.SHOW_DIVIDER_MIDDLE);
        parent.addView(group, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        return group;
    }

    /** Small explanatory text under a group. */
    TextView footnote(LinearLayout parent, String text) {
        TextView t = text(text, R.style.FgCaption);
        t.setPadding(px(4), px(8), px(4), 0);
        parent.addView(t);
        return t;
    }

    /** Free text inside a group. */
    TextView paragraph(LinearLayout group, String text) {
        TextView t = text(text, R.style.FgBody);
        t.setPadding(px(16), px(14), px(16), px(14));
        group.addView(t);
        return t;
    }

    /** Handle for a standard row so pages can update it in place. */
    static final class Row {
        final LinearLayout view;
        final ImageView icon;
        final TextView title;
        final TextView subtitle;
        final LinearLayout trailing;

        Row(LinearLayout view, ImageView icon, TextView title, TextView subtitle, LinearLayout trailing) {
            this.view = view;
            this.icon = icon;
            this.title = title;
            this.subtitle = subtitle;
            this.trailing = trailing;
        }

        void setSubtitle(CharSequence s) {
            subtitle.setText(s);
            subtitle.setVisibility(TextUtils.isEmpty(s) ? View.GONE : View.VISIBLE);
        }
    }

    /** Icon (optional) | title + subtitle | trailing slot. */
    Row row(LinearLayout group, int iconRes, String title, String subtitle, View.OnClickListener click) {
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setMinimumHeight(target(56));
        row.setPadding(px(16), px(12), px(12), px(12));
        ImageView icon = new ImageView(ctx);
        LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(px(22), px(22));
        ilp.setMarginEnd(px(14));
        row.addView(icon, ilp);
        if (iconRes != 0) {
            icon.setImageResource(iconRes);
            tint(icon, R.color.fg_text_2);
        } else {
            icon.setVisibility(View.GONE);
        }
        LinearLayout texts = new LinearLayout(ctx);
        texts.setOrientation(LinearLayout.VERTICAL);
        TextView t = text(title, R.style.FgRowTitle);
        texts.addView(t);
        TextView s = text(subtitle, R.style.FgBody);
        s.setPadding(0, px(2), 0, 0);
        if (TextUtils.isEmpty(subtitle)) s.setVisibility(View.GONE);
        texts.addView(s);
        row.addView(texts, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        LinearLayout trailing = new LinearLayout(ctx);
        trailing.setOrientation(LinearLayout.HORIZONTAL);
        trailing.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        tlp.setMarginStart(px(10));
        row.addView(trailing, tlp);
        if (click != null) {
            row.setForeground(ctx.getDrawable(attrRes(android.R.attr.selectableItemBackground)));
            row.setOnClickListener(click);
            Glass.hoverHighlight(row);
        }
        group.addView(row, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        return new Row(row, icon, t, s, trailing);
    }

    void tint(ImageView v, int colorRes) {
        ImageViewCompat.setImageTintList(v, ColorStateList.valueOf(color(colorRes)));
    }

    ImageView chevron() {
        ImageView c = new ImageView(ctx);
        c.setImageResource(R.drawable.ic_chevron_right);
        tint(c, R.color.fg_text_3);
        c.setLayoutParams(new LinearLayout.LayoutParams(px(20), px(20)));
        return c;
    }

    MaterialSwitch toggle(LinearLayout group, String title, String subtitle, boolean value, BoolListener l) {
        MaterialSwitch sw = new MaterialSwitch(ctx);
        Row r = row(group, 0, title, subtitle, null);
        r.view.setForeground(ctx.getDrawable(attrRes(android.R.attr.selectableItemBackground)));
        r.view.setOnClickListener(v -> sw.toggle());
        Glass.hoverHighlight(r.view);
        sw.setChecked(value);
        sw.setOnCheckedChangeListener((b, checked) -> l.onValue(checked));
        r.trailing.addView(sw);
        return sw;
    }

    /** Title + live value on one line, slider underneath, optional caption. */
    Slider slider(LinearLayout group, String title, String caption, int from, int to, int step, int value,
                  java.util.function.IntFunction<String> fmt, IntListener l) {
        LinearLayout box = new LinearLayout(ctx);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(px(16), px(14), px(16), px(8));
        LinearLayout head = new LinearLayout(ctx);
        head.setOrientation(LinearLayout.HORIZONTAL);
        head.setGravity(Gravity.CENTER_VERTICAL);
        head.addView(text(title, R.style.FgRowTitle),
                new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        TextView v = text(fmt.apply(value), R.style.FgRowTitle);
        v.setTextColor(color(R.color.fg_accent));
        v.setFontFeatureSettings("tnum");
        head.addView(v);
        box.addView(head);
        Slider s = new Slider(ctx);
        s.setValueFrom(from);
        s.setValueTo(to);
        s.setStepSize(step);
        int clamped = Math.max(from, Math.min(to, value));
        s.setValue(clamped - ((clamped - from) % step));
        s.setLabelBehavior(com.google.android.material.slider.LabelFormatter.LABEL_GONE);
        if (BuildConfig.QUEST) {
            s.setThumbHeight(target(28));
            s.setTrackHeight(target(12));
            s.setMinimumHeight(target(48));
        }
        s.setTickVisible(false);
        s.addOnChangeListener((sl, x, fromUser) -> v.setText(fmt.apply(Math.round(x))));
        s.addOnSliderTouchListener(new Slider.OnSliderTouchListener() {
            @Override
            public void onStartTrackingTouch(Slider slider) {}

            @Override
            public void onStopTrackingTouch(Slider slider) {
                l.onValue(Math.round(slider.getValue()));
            }
        });
        box.addView(s, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        if (caption != null) {
            TextView c = text(caption, R.style.FgCaption);
            c.setPadding(0, 0, 0, px(6));
            box.addView(c);
        }
        group.addView(box);
        return s;
    }

    /** Segmented single choice with a title line. */
    GlassSegmented segmented(LinearLayout group, String title, String[] items, int selected, IntListener l) {
        LinearLayout box = new LinearLayout(ctx);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(px(16), px(14), px(16), px(16));
        if (title != null) {
            TextView t = text(title, R.style.FgRowTitle);
            t.setPadding(0, 0, 0, px(10));
            box.addView(t);
        }
        GlassSegmented g = toggleGroup(items, selected, l);
        box.addView(g, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        group.addView(box);
        return g;
    }

    GlassSegmented toggleGroup(String[] items, int selected, IntListener l) {
        GlassSegmented g = new GlassSegmented(ctx, items, selected);
        g.setOnSelect(l);
        return g;
    }

    /**
     * Compact button (row trailing slots and button rows), in the same glass as the launch
     * button: lit accent glass for the main action, clear glass for the others.
     */
    MaterialButton button(String text, boolean primary, View.OnClickListener l) {
        MaterialButton b = new MaterialButton(ctx, null, com.google.android.material.R.attr.materialButtonOutlinedStyle);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp(13.5f));
        // 38dp of glass inside a 48dp hit area
        int inset = (target(48) - target(38)) / 2;
        b.setMinHeight(target(48));
        b.setMinimumHeight(target(48));
        b.setInsetTop(0);
        b.setInsetBottom(0);
        b.setStrokeWidth(0);
        b.setBackgroundTintList(null);
        b.setBackground(new InsetDrawable(Glass.panel(ctx, 19, primary ? Glass.Style.PRIMARY : Glass.Style.CONTROL),
                0, inset, 0, inset));
        b.setPadding(px(18), 0, px(18), 0); // after setBackground: an InsetDrawable resets padding to its insets
        b.setTextColor(color(primary ? R.color.fg_on_accent : R.color.fg_text));
        // the outlined style tints icons accent, invisible on the accent fill; match the label instead
        b.setIconTint(b.getTextColors());
        b.setIconGravity(MaterialButton.ICON_GRAVITY_TEXT_START);
        GradientDrawable mask = new GradientDrawable();
        mask.setColor(0xFFFFFFFF);
        mask.setCornerRadius(px(19));
        b.setForeground(new android.graphics.drawable.RippleDrawable(
                ColorStateList.valueOf(primary ? 0x33FFFFFF : 0x24FFFFFF), null, new InsetDrawable(mask, 0, inset, 0, inset)));
        Glass.pressable(b);
        b.setOnClickListener(l);
        return b;
    }

    /** A row of buttons inside a group. */
    LinearLayout buttonRow(LinearLayout group) {
        LinearLayout r = new LinearLayout(ctx);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(px(16), px(7), px(16), px(9));
        group.addView(r);
        return r;
    }

    void addButton(LinearLayout row, MaterialButton b) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                target(48));
        if (row.getChildCount() > 0) lp.setMarginStart(px(8));
        row.addView(b, lp);
    }

    /** IBM Plex Sans at weight 500, the app's label voice. */
    static android.graphics.Typeface medium(Context c) {
        return android.graphics.Typeface.create(c.getResources().getFont(R.font.plex_sans), 500, false);
    }

    /** Small rounded label, e.g. "Recommended". */
    TextView badge(String text, int colorRes) {
        TextView t = new TextView(ctx);
        t.setText(text);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp(11));
        t.setTypeface(medium(ctx));
        int c = color(colorRes);
        t.setTextColor(c);
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(px(10));
        bg.setColor((c & 0x00FFFFFF) | 0x24000000);
        t.setBackground(bg);
        t.setPadding(px(8), px(3), px(8), px(3));
        return t;
    }

    /** Leading status glyph for checklists. */
    void setStatusIcon(ImageView icon, boolean ok) {
        icon.setVisibility(View.VISIBLE);
        icon.setImageResource(ok ? R.drawable.ic_check_circle : R.drawable.ic_error);
        tint(icon, ok ? R.color.fg_ok : R.color.fg_warn);
    }

    /** A round colour choice; colour 0 draws the multi-colour Aurora swatch. */
    static final class Swatch extends View {
        private final android.graphics.Paint fill = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        private final android.graphics.Paint ring = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        private final android.graphics.Paint edge = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        private final int color;
        private final float dp;
        private boolean chosen;

        Swatch(Context ctx, int color) {
            super(ctx);
            this.color = color;
            dp = ctx.getResources().getDisplayMetrics().density;
            ring.setStyle(android.graphics.Paint.Style.STROKE);
            ring.setStrokeWidth(2.5f * dp);
            ring.setColor(0xFFFFFFFF);
            edge.setStyle(android.graphics.Paint.Style.STROKE);
            edge.setStrokeWidth(Math.max(1f, 0.75f * dp));
            edge.setColor(0x40FFFFFF);
            setFocusable(true);
        }

        void setChosen(boolean c) {
            if (chosen == c) return;
            chosen = c;
            setSelected(c);
            invalidate();
        }

        @Override
        protected void onSizeChanged(int w, int h, int ow, int oh) {
            fill.setColor(color == 0 ? Glass.LiquidBackground.LAMP : color); // 0 = the default warm lamp
        }

        @Override
        protected void onDraw(android.graphics.Canvas c) {
            float cx = getWidth() / 2f, cy = getHeight() / 2f;
            float r = Math.min(cx, cy) - 4 * dp;
            float inner = chosen ? r - 4 * dp : r;
            c.drawCircle(cx, cy, inner, fill);
            c.drawCircle(cx, cy, inner, edge);
            if (chosen) c.drawCircle(cx, cy, r, ring);
        }
    }

    Swatch swatch(int color, String description, View.OnClickListener l) {
        Swatch s = new Swatch(ctx, color);
        s.setContentDescription(description);
        s.setOnClickListener(l);
        TypedValue tv = new TypedValue();
        ctx.getTheme().resolveAttribute(android.R.attr.selectableItemBackgroundBorderless, tv, true);
        s.setForeground(ctx.getDrawable(tv.resourceId));
        Glass.pressable(s);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(target(48), target(48));
        lp.setMarginEnd(px(4));
        s.setLayoutParams(lp);
        return s;
    }
}
