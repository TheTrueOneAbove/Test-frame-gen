package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.View;

/**
 * An animator's timing chart for the frame multiplier: tall blue ticks are frames the game drew,
 * short red ticks are the frames generated between them.
 */
final class TimingChart extends View {
    private final Paint key = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint tween = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint base = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float dp;
    private int multiplier = 2;
    private float grow = 1f; // 0..1 while the in-between ticks draw in after a change

    TimingChart(Context ctx) {
        super(ctx);
        dp = ctx.getResources().getDisplayMetrics().density;
        key.setColor(ctx.getColor(R.color.fg_accent));
        tween.setColor(ctx.getColor(R.color.fg_accent_2));
        base.setColor(ctx.getColor(R.color.fg_hairline));
        for (Paint p : new Paint[] {key, tween}) {
            p.setStrokeWidth(2 * dp);
            p.setStrokeCap(Paint.Cap.ROUND);
        }
        base.setStrokeWidth(dp);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
        describe();
    }

    void setMultiplier(int n, boolean animate) {
        if (n == multiplier) return;
        multiplier = n;
        describe();
        if (animate && !Glass.reduceMotion()) {
            android.animation.ValueAnimator a = android.animation.ValueAnimator.ofFloat(0f, 1f).setDuration(260);
            a.setInterpolator(new android.view.animation.DecelerateInterpolator());
            a.addUpdateListener(an -> { grow = (float) an.getAnimatedValue(); invalidate(); });
            a.start();
        } else {
            grow = 1f;
            invalidate();
        }
    }

    private void describe() {
        setContentDescription("Timing: " + (multiplier - 1) + " generated frame"
                + (multiplier == 2 ? "" : "s") + " after each game frame");
    }

    /** Ticks per chart; x of tick i is i * width / (count - 1). Kept to whole cycles. */
    static int tickCount(int multiplier) {
        int cycles = Math.max(2, 24 / multiplier);
        return cycles * multiplier + 1;
    }

    static boolean isKey(int tick, int multiplier) {
        return tick % multiplier == 0;
    }

    @Override
    protected void onMeasure(int w, int h) {
        setMeasuredDimension(getDefaultSize(getSuggestedMinimumWidth(), w), (int) (28 * dp));
    }

    @Override
    protected void onDraw(Canvas c) {
        float pad = 4 * dp, w = getWidth() - 2 * pad, y = getHeight() - 4 * dp;
        c.drawLine(pad, y, pad + w, y, base);
        int n = tickCount(multiplier);
        for (int i = 0; i < n; i++) {
            float x = pad + i * w / (n - 1);
            boolean k = isKey(i, multiplier);
            float len = (k ? 18 : 9 * grow) * dp;
            c.drawLine(x, y, x, y - len, k ? key : tween);
        }
    }
}
