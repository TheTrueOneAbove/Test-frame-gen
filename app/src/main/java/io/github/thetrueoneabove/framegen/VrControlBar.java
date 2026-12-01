// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * FrameGen VR's controls over a running flat game: a large bar at the top of the game panel
 * that appears when the controller ray or a hand points at the top of the game, and hides
 * again three seconds after the pointer leaves. Touches reach the game whenever it is hidden.
 */
final class VrControlBar extends LinearLayout {
    interface Actions {
        boolean generationPaused();

        void toggleGeneration();

        void back();

        void stop();
    }

    private static final long HIDE_AFTER_MS = 3000;

    private final Actions actions;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final float dp;
    private final TextView pause;
    private boolean shown;
    private final Runnable hide = this::hide;

    VrControlBar(Context ctx, Actions actions) {
        super(ctx);
        this.actions = actions;
        dp = ctx.getResources().getDisplayMetrics().density;
        setOrientation(HORIZONTAL);
        setGravity(Gravity.CENTER_VERTICAL);
        int pad = px(10);
        setPadding(pad, pad, pad, pad);
        setBackground(Glass.panel(ctx, 34, Glass.Style.FLOATING));
        setVisibility(GONE);
        pause = button(R.drawable.ic_pause, "Pause frame generation", v -> {
            actions.toggleGeneration();
            updateLabels();
            keepShowing();
        });
        addView(pause);
        addView(button(R.drawable.ic_arrow_back, "Back", v -> {
            actions.back();
            keepShowing();
        }));
        TextView stop = button(R.drawable.ic_stop, "Stop", v -> actions.stop());
        stop.setTextColor(ctx.getColor(R.color.fg_bad));
        stop.setCompoundDrawableTintList(ColorStateList.valueOf(ctx.getColor(R.color.fg_bad)));
        addView(stop);
        // pointing at the bar (between buttons) keeps it open
        setOnHoverListener((v, e) -> {
            keepShowing();
            return false;
        });
    }

    private int px(float v) {
        return Math.round(v * dp);
    }

    private TextView button(int icon, String text, OnClickListener l) {
        TextView b = new TextView(getContext());
        b.setText(text);
        b.setTextColor(getContext().getColor(R.color.fg_text));
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 18);
        b.setGravity(Gravity.CENTER);
        b.setMinHeight(px(64));
        b.setPadding(px(22), 0, px(26), 0);
        Drawable d = getContext().getDrawable(icon);
        if (d != null) {
            d = d.mutate();
            d.setBounds(0, 0, px(26), px(26));
        }
        b.setCompoundDrawablesRelative(d, null, null, null);
        b.setCompoundDrawablePadding(px(10));
        b.setCompoundDrawableTintList(ColorStateList.valueOf(getContext().getColor(R.color.fg_text)));
        b.setBackground(Glass.panel(getContext(), 32, Glass.Style.CONTROL));
        GradientDrawable mask = new GradientDrawable();
        mask.setColor(0xFFFFFFFF);
        mask.setCornerRadius(px(32));
        b.setForeground(new RippleDrawable(ColorStateList.valueOf(0x33FFFFFF), null, mask));
        b.setContentDescription(text);
        b.setOnClickListener(l);
        // the buttons consume hover events, so they keep the bar open themselves
        b.setOnHoverListener((v, e) -> {
            keepShowing();
            return false;
        });
        Glass.pressable(b);
        LayoutParams lp = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
        lp.setMarginStart(px(6));
        lp.setMarginEnd(px(6));
        b.setLayoutParams(lp);
        return b;
    }

    private void updateLabels() {
        boolean paused = actions.generationPaused();
        pause.setText(paused ? "Resume frame generation" : "Pause frame generation");
        pause.setContentDescription(pause.getText());
        Drawable d = getContext().getDrawable(paused ? R.drawable.ic_play : R.drawable.ic_pause);
        if (d != null) {
            d = d.mutate();
            d.setBounds(0, 0, px(26), px(26));
        }
        pause.setCompoundDrawablesRelative(d, null, null, null);
    }

    /**
     * Adds the bar to the top of {@code root} and shows it whenever the pointer hovers the top
     * part of {@code game}.
     */
    void attachTo(FrameLayout root, View game) {
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        lp.topMargin = px(16);
        root.addView(this, lp);
        game.setOnHoverListener((v, e) -> {
            if (e.getActionMasked() != MotionEvent.ACTION_HOVER_EXIT && e.getY() < hotZone(v.getHeight())) {
                show();
            }
            return false; // the game still gets the event path it had
        });
    }

    /** Top band of the game that summons the bar. */
    int hotZone(int height) {
        return Math.max(px(110), Math.round(height * 0.16f));
    }

    boolean isOpen() {
        return shown;
    }

    void show() {
        keepShowing();
        if (shown) return;
        shown = true;
        updateLabels();
        setVisibility(VISIBLE);
        if (Glass.reduceMotion()) {
            setAlpha(1f);
            setTranslationY(0f);
            return;
        }
        setAlpha(0f);
        setTranslationY(-px(16));
        animate().cancel();
        animate().alpha(1f).translationY(0f).setDuration(220).setInterpolator(Glass.EMPHASIZED_DECELERATE)
                .start();
    }

    private void keepShowing() {
        handler.removeCallbacks(hide);
        handler.postDelayed(hide, HIDE_AFTER_MS);
    }

    void hide() {
        handler.removeCallbacks(hide);
        if (!shown) return;
        shown = false;
        if (Glass.reduceMotion()) {
            setVisibility(GONE);
            return;
        }
        animate().cancel();
        animate().alpha(0f).translationY(-px(12)).setDuration(180).setInterpolator(Glass.EMPHASIZED_ACCELERATE)
                .withEndAction(() -> {
                    if (!shown) setVisibility(GONE);
                }).start();
    }

    @Override
    protected void onDetachedFromWindow() {
        handler.removeCallbacksAndMessages(null);
        super.onDetachedFromWindow();
    }
}
