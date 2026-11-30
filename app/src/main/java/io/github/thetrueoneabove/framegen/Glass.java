// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.drawable.Animatable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.StateListDrawable;
import android.os.SystemClock;
import android.view.animation.LinearInterpolator;

/** "Liquid glass" and AMOLED surfaces, drawn in code so both themes share layouts. */
final class Glass {
    private Glass() {}

    static boolean amoled(Context ctx) {
        return new Prefs(ctx).theme() == Prefs.THEME_AMOLED;
    }

    /** Frosted panel: translucent fill with a vertical sheen and a bright specular rim. */
    static final class Panel extends Drawable {
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint rim = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rect = new RectF();
        private final float radius;
        private final float rimWidth;
        private final boolean amoled;
        private final boolean accent;

        Panel(Context ctx, float radiusDp, boolean accent) {
            float d = ctx.getResources().getDisplayMetrics().density;
            this.radius = radiusDp * d;
            this.rimWidth = (accent ? 2f : 1f) * d;
            this.amoled = amoled(ctx);
            this.accent = accent;
            rim.setStyle(Paint.Style.STROKE);
            rim.setStrokeWidth(rimWidth);
        }

        @Override
        protected void onBoundsChange(Rect b) {
            float h = Math.max(1, b.height());
            float w = Math.max(1, b.width());
            if (amoled) {
                fill.setShader(null);
                fill.setColor(accent ? 0xFF06212B : 0xFF0A0A0E);
                rim.setShader(null);
                rim.setColor(accent ? 0xFF34D3FF : 0xFF1C1C24);
            } else {
                int top = accent ? 0x4034D3FF : 0x2EFFFFFF;
                int bottom = accent ? 0x1A8B5CF6 : 0x0FFFFFFF;
                fill.setShader(new LinearGradient(0, b.top, 0, b.top + h, top, bottom, Shader.TileMode.CLAMP));
                int[] rimColors = accent
                        ? new int[] {0xFF7DE6FF, 0xFF34D3FF, 0xFF8B5CF6}
                        : new int[] {0x8CFFFFFF, 0x14FFFFFF, 0x14FFFFFF, 0x52FFFFFF};
                rim.setShader(new LinearGradient(b.left, b.top, b.left + w, b.top + h, rimColors, null,
                        Shader.TileMode.CLAMP));
            }
        }

        @Override
        public void draw(Canvas c) {
            Rect b = getBounds();
            float inset = rimWidth / 2f;
            rect.set(b.left + inset, b.top + inset, b.right - inset, b.bottom - inset);
            c.drawRoundRect(rect, radius, radius, fill);
            c.drawRoundRect(rect, radius, radius, rim);
        }

        @Override
        public void setAlpha(int alpha) {
            fill.setAlpha(alpha);
            rim.setAlpha(alpha);
        }

        @Override
        public void setColorFilter(ColorFilter cf) {
            fill.setColorFilter(cf);
            rim.setColorFilter(cf);
        }

        @Override
        public int getOpacity() {
            return PixelFormat.TRANSLUCENT;
        }

        @Override
        public void getOutline(android.graphics.Outline outline) {
            outline.setRoundRect(getBounds(), radius);
        }
    }

    static Drawable panel(Context ctx, float radiusDp) {
        return new Panel(ctx, radiusDp, false);
    }

    /** Selectable tile: glass normally, accent glass when selected. */
    static Drawable tile(Context ctx) {
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[] {android.R.attr.state_selected}, new Panel(ctx, 20, true));
        s.addState(new int[] {}, new Panel(ctx, 20, false));
        return s;
    }

    /**
     * Animated background: soft colour blobs drifting slowly behind the glass
     * (redrawn at ~20 fps, only while started). AMOLED: pure black.
     */
    static final class LiquidBackground extends Drawable implements Animatable {
        private static final int[][] BLOBS = {
            // colour, phase x/y (as int degrees) - deep, saturated tones
            {0xFF0EA5E9, 0, 90}, {0xFF7C3AED, 120, 10}, {0xFFDB2777, 240, 200}, {0xFF2563EB, 60, 300},
        };
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint base = new Paint();
        private final boolean amoled;
        private ValueAnimator animator;
        private long lastFrame;
        private float time;

        LiquidBackground(Context ctx) {
            amoled = amoled(ctx);
            base.setColor(amoled ? Color.BLACK : 0xFF070A14);
        }

        @Override
        public void draw(Canvas c) {
            Rect b = getBounds();
            c.drawRect(b, base);
            if (amoled) return;
            float w = b.width(), h = b.height();
            float r = Math.max(w, h) * 0.55f;
            for (int i = 0; i < BLOBS.length; i++) {
                double px = Math.toRadians(BLOBS[i][1]) + time * (0.11 + 0.03 * i);
                double py = Math.toRadians(BLOBS[i][2]) + time * (0.07 + 0.02 * i);
                float cx = b.left + w * (0.5f + 0.42f * (float) Math.sin(px));
                float cy = b.top + h * (0.5f + 0.42f * (float) Math.cos(py));
                int color = BLOBS[i][0];
                int inner = (color & 0x00FFFFFF) | 0x55000000;
                int outer = color & 0x00FFFFFF;
                paint.setShader(new RadialGradient(cx, cy, r, inner, outer, Shader.TileMode.CLAMP));
                c.drawCircle(cx, cy, r, paint);
            }
        }

        @Override
        public void start() {
            if (amoled || isRunning()) return;
            animator = ValueAnimator.ofFloat(0f, 1f);
            animator.setDuration(1000);
            animator.setRepeatCount(ValueAnimator.INFINITE);
            animator.setInterpolator(new LinearInterpolator());
            animator.addUpdateListener(a -> {
                long now = SystemClock.uptimeMillis();
                if (now - lastFrame < 50) return; // ~20 fps is plenty for a slow drift
                lastFrame = now;
                time = now / 1000f;
                invalidateSelf();
            });
            animator.start();
        }

        @Override
        public void stop() {
            if (animator != null) animator.cancel();
            animator = null;
        }

        @Override
        public boolean isRunning() {
            return animator != null && animator.isRunning();
        }

        @Override
        public void setAlpha(int alpha) {}

        @Override
        public void setColorFilter(ColorFilter cf) {}

        @Override
        public int getOpacity() {
            return PixelFormat.OPAQUE;
        }
    }
}
