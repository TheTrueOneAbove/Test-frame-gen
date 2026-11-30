// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.animation.AnimatorSet;
import android.animation.ObjectAnimator;
import android.animation.StateListAnimator;
import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.BlendMode;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Outline;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RecordingCanvas;
import android.graphics.RectF;
import android.graphics.RenderEffect;
import android.graphics.RenderNode;
import android.graphics.RuntimeShader;
import android.graphics.Shader;
import android.graphics.drawable.Animatable;
import android.graphics.drawable.Drawable;
import android.view.Choreographer;
import android.view.View;
import android.view.animation.PathInterpolator;

/**
 * Liquid glass. On a hardware canvas every glass surface renders the live backdrop behind it
 * through an AGSL lens: the content is blurred, bent outward along a curved bezel at the edges
 * (so what is behind the panel wraps around its rim), split into colour fringes like real glass
 * dispersion, boosted in vibrancy and lit by a specular highlight. See {@link GlassHost} for how
 * the backdrop is captured. Software canvases (and the AMOLED theme) get a flat fallback.
 */
final class Glass {
    private Glass() {}

    /** Material 3 "emphasized" easing curves. */
    static final PathInterpolator EMPHASIZED_DECELERATE = new PathInterpolator(0.05f, 0.7f, 0.1f, 1f);
    static final PathInterpolator EMPHASIZED_ACCELERATE = new PathInterpolator(0.3f, 0f, 0.8f, 0.15f);
    static final PathInterpolator STANDARD = new PathInterpolator(0.2f, 0f, 0f, 1f);

    static boolean amoled(Context ctx) {
        return new Prefs(ctx).theme() == Prefs.THEME_AMOLED;
    }

    /** True when the user turned animations off in developer options / accessibility. */
    static boolean reduceMotion() {
        return !ValueAnimator.areAnimatorsEnabled();
    }

    // ---------------------------------------------------------------------------------------
    // the lens shader

    /**
     * Coordinates are in the panel's node space, which is the panel padded by {@code pad} on
     * every side so the bezel can sample the backdrop just outside the panel.
     */
    static final String LENS_AGSL =
            "uniform shader content;\n"
            + "uniform float2 size;\n"
            + "uniform float pad;\n"
            + "uniform float radius;\n"
            + "uniform float bezel;\n"
            + "uniform float strength;\n"
            + "uniform float dispersion;\n"
            + "uniform float saturation;\n"
            + "uniform float specular;\n"
            + "float sdRoundRect(float2 p, float2 b, float r) {\n"
            + "  float2 q = abs(p) - b + float2(r, r);\n"
            + "  return min(max(q.x, q.y), 0.0) + length(max(q, float2(0.0, 0.0))) - r;\n"
            + "}\n"
            + "half4 main(float2 xy) {\n"
            + "  float2 hs = size * 0.5;\n"
            + "  float2 p = xy - float2(pad, pad) - hs;\n"
            + "  float d = sdRoundRect(p, hs, radius);\n"
            + "  if (d > 1.0) { return half4(0.0); }\n"
            + "  float2 g = float2(sdRoundRect(p + float2(1.0, 0.0), hs, radius) - sdRoundRect(p - float2(1.0, 0.0), hs, radius),\n"
            + "                    sdRoundRect(p + float2(0.0, 1.0), hs, radius) - sdRoundRect(p - float2(0.0, 1.0), hs, radius));\n"
            + "  float gl = length(g);\n"
            + "  float2 n = gl > 0.0001 ? g / gl : float2(0.0, 0.0);\n"
            // 1 on the rim, 0 once we are a bezel-width inside
            + "  float t = clamp(1.0 + d / bezel, 0.0, 1.0);\n"
            // circular bezel profile: flat in the middle, bending harder towards the rim
            + "  float bend = 1.0 - sqrt(max(1.0 - t * t, 0.0));\n"
            + "  float2 off = n * (bend * strength);\n"
            + "  float3 c;\n"
            + "  c.r = float(content.eval(xy + off * (1.0 + dispersion)).r);\n"
            + "  c.g = float(content.eval(xy + off).g);\n"
            + "  c.b = float(content.eval(xy + off * (1.0 - dispersion)).b);\n"
            + "  float l = dot(c, float3(0.2126, 0.7152, 0.0722));\n"
            + "  c = mix(float3(l, l, l), c, saturation);\n"
            // key light from the top left, a weaker bounce on the opposite rim
            + "  float key = pow(max(dot(n, float2(-0.6, -0.8)), 0.0), 3.0);\n"
            + "  float fill = pow(max(dot(n, float2(0.6, 0.8)), 0.0), 3.0) * 0.45;\n"
            + "  float rim = t * t * t;\n"
            + "  c += float3(1.0, 1.0, 1.0) * ((key + fill) * rim * specular);\n"
            + "  float a = clamp(0.5 - d, 0.0, 1.0);\n"
            + "  return half4(half3(c * a), half(a));\n"
            + "}\n";

    private static Boolean shaderOk;

    /** Compiles the lens once per process to find out whether this device can run it. */
    static synchronized boolean lensSupported() {
        if (shaderOk == null) {
            try {
                new RuntimeShader(LENS_AGSL);
                shaderOk = true;
            } catch (Throwable t) {
                shaderOk = false;
            }
        }
        return shaderOk;
    }

    // ---------------------------------------------------------------------------------------
    // surfaces

    enum Style {
        /** Cards and grouped lists on a page: refracts the animated background. */
        CARD,
        /** Small controls (search field, capsules): lighter tint, thinner bezel. */
        CONTROL,
        /** Selected tile / active item: accent tinted glass. */
        ACCENT,
        /** Floating sheets above the page: refracts the page itself, frosted harder. */
        FLOATING,
        /** Round floating button. */
        ORB,
        /** Accent filled call-to-action (launch). */
        PRIMARY,
        /** Destructive state of the call-to-action (stop). */
        DANGER,
    }

    static Drawable panel(Context ctx, float radiusDp) {
        return new Panel(ctx, radiusDp, Style.CARD);
    }

    static Drawable panel(Context ctx, float radiusDp, Style style) {
        return new Panel(ctx, radiusDp, style);
    }

    /** Library tile: invisible until selected, then accent glass. */
    static Drawable tile(Context ctx) {
        android.graphics.drawable.StateListDrawable s = new android.graphics.drawable.StateListDrawable();
        s.addState(new int[] {android.R.attr.state_selected}, new Panel(ctx, 22, Style.ACCENT));
        s.addState(new int[] {}, new android.graphics.drawable.ColorDrawable(Color.TRANSPARENT));
        s.setEnterFadeDuration(160);
        s.setExitFadeDuration(160);
        return s;
    }

    static final class Panel extends Drawable {
        private final Paint tint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint sheen = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint rim = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rect = new RectF();
        private final float density;
        private final float radius;
        private final float rimWidth;
        private final boolean amoled;
        private final Style style;
        private int alpha = 255;

        // lens state
        private RenderNode node;
        private RuntimeShader shader;
        private int nodeW = -1, nodeH = -1;
        private int nodeLayerW, nodeLayerH;
        private float scale = 1f;
        private final float pad;
        final int[] lastOffset = {Integer.MIN_VALUE, Integer.MIN_VALUE};

        Panel(Context ctx, float radiusDp, Style style) {
            density = ctx.getResources().getDisplayMetrics().density;
            this.radius = radiusDp * density;
            this.style = style;
            this.amoled = amoled(ctx);
            this.rimWidth = Math.max(1f, density * (style == Style.FLOATING || style == Style.ORB ? 1.2f : 1f));
            this.pad = 24 * density;
            rim.setStyle(Paint.Style.STROKE);
            rim.setStrokeWidth(rimWidth);
        }

        Style style() {
            return style;
        }

        private boolean lensEnabled() {
            return !amoled && style != Style.PRIMARY && style != Style.DANGER && lensSupported();
        }

        private float blurDp() {
            switch (style) {
                case FLOATING: return 24f;
                case ORB: return 8f;
                case CONTROL: return 10f;
                case ACCENT: return 12f;
                default: return 14f;
            }
        }

        private float bezelDp() {
            switch (style) {
                case FLOATING: return 28f;
                case ORB: return 16f;
                case CONTROL: return 14f;
                default: return 22f;
            }
        }

        private float strengthDp() {
            switch (style) {
                case FLOATING: return 18f;
                case ORB: return 12f;
                case CONTROL: return 9f;
                default: return 14f;
            }
        }

        @Override
        protected void onBoundsChange(Rect b) {
            float h = Math.max(1, b.height());
            float w = Math.max(1, b.width());
            sheen.setShader(null);
            if (amoled) {
                switch (style) {
                    case PRIMARY: tint.setColor(0xFF5CC8FF); rim.setColor(0x00000000); break;
                    case DANGER: tint.setColor(0xFF2A0D10); rim.setColor(0xFF5A1F24); break;
                    case ACCENT: tint.setColor(0xFF07202C); rim.setColor(0xFF2B7BA0); break;
                    case FLOATING: tint.setColor(0xFF0A0A0D); rim.setColor(0xFF24242C); break;
                    default: tint.setColor(0xFF0A0A0D); rim.setColor(0xFF1C1C22); break;
                }
                rim.setShader(null);
                return;
            }
            boolean lens = lensEnabled();
            int tintColor;
            switch (style) {
                case PRIMARY: tintColor = 0xFF5CC8FF; break;
                case DANGER: tintColor = 0x4DFF6B6B; break;
                case ACCENT: tintColor = lens ? 0x385CC8FF : 0x405CC8FF; break;
                case FLOATING: tintColor = lens ? 0x8C0A0E1A : 0xF00E1322; break;
                case ORB: tintColor = lens ? 0x330E1322 : 0xCC161C2E; break;
                case CONTROL: tintColor = lens ? 0x400B0F1C : 0x1FFFFFFF; break;
                default: tintColor = lens ? 0x4D0B0F1C : 0x1AFFFFFF; break;
            }
            tint.setColor(tintColor);
            // soft top light: the upper part of the glass catches more light
            int sheenTop = style == Style.PRIMARY ? 0x47FFFFFF : style == Style.FLOATING ? 0x0FFFFFFF : 0x14FFFFFF;
            sheen.setShader(new LinearGradient(0, b.top, 0, b.top + Math.min(h, 96 * density),
                    sheenTop, 0x00FFFFFF, Shader.TileMode.CLAMP));
            int[] rimColors;
            switch (style) {
                case PRIMARY: rimColors = new int[] {0xB3FFFFFF, 0x33FFFFFF, 0x1AFFFFFF, 0x4DFFFFFF}; break;
                case DANGER: rimColors = new int[] {0x99FF9A9A, 0x26FF6B6B, 0x26FF6B6B, 0x66FF6B6B}; break;
                case ACCENT: rimColors = new int[] {0xCC9BDDFF, 0x405CC8FF, 0x265CC8FF, 0x805CC8FF}; break;
                default: rimColors = new int[] {0x8CFFFFFF, 0x1FFFFFFF, 0x0FFFFFFF, 0x4DFFFFFF}; break;
            }
            rim.setShader(new LinearGradient(b.left, b.top, b.left + w, b.top + h, rimColors, null,
                    Shader.TileMode.CLAMP));
        }

        @Override
        public void draw(Canvas c) {
            Rect b = getBounds();
            if (b.isEmpty()) return;
            if (lensEnabled() && c.isHardwareAccelerated()) drawLens(c, b);
            float inset = rimWidth / 2f;
            rect.set(b.left + inset, b.top + inset, b.right - inset, b.bottom - inset);
            float r = Math.min(radius, Math.min(rect.width(), rect.height()) / 2f);
            c.drawRoundRect(rect, r, r, tint);
            if (sheen.getShader() != null) c.drawRoundRect(rect, r, r, sheen);
            if (rim.getShader() != null || Color.alpha(rim.getColor()) != 0) c.drawRoundRect(rect, r, r, rim);
        }

        /**
         * Resolution divisor of the lens layer. The backdrop is blurred anyway, so large panels
         * render it at reduced resolution: ~4x less GPU work, and the layer always stays well
         * within the GPU's maximum texture size.
         */
        private float downscale(int w, int h) {
            float s = (style == Style.CONTROL || style == Style.ORB) ? 1f : Math.max(1f, density / 1.5f);
            float p2 = 2 * pad;
            float maxDim = Math.max(w + p2, h + p2);
            return Math.max(s, maxDim / 2048f);
        }

        /** Draws the refracted backdrop under this panel (no-op without a {@link GlassHost}). */
        private void drawLens(Canvas c, Rect b) {
            Callback cb = getCallback();
            if (!(cb instanceof View)) return;
            View view = (View) cb;
            GlassHost host = GlassHost.find(view);
            if (host == null) return;
            RenderNode source = host.sourceFor(view);
            if (source == null) return;
            int w = b.width(), h = b.height();
            ensureNode(w, h);
            int[] off = host.offsetOf(view, lastOffset);
            host.track(this, view);
            float p = pad;
            RecordingCanvas rc = node.beginRecording(nodeLayerW, nodeLayerH);
            try {
                rc.scale(1f / scale, 1f / scale);
                rc.translate(p - off[0] - b.left, p - off[1] - b.top);
                rc.drawRenderNode(source);
            } finally {
                node.endRecording();
            }
            node.setAlpha(alpha / 255f);
            int save = c.save();
            c.translate(b.left - p, b.top - p);
            c.scale(scale, scale);
            c.drawRenderNode(node);
            c.restoreToCount(save);
        }

        private void ensureNode(int w, int h) {
            if (node != null && w == nodeW && h == nodeH) return;
            nodeW = w;
            nodeH = h;
            scale = downscale(w, h);
            float s = scale;
            nodeLayerW = (int) Math.ceil((w + 2 * pad) / s);
            nodeLayerH = (int) Math.ceil((h + 2 * pad) / s);
            if (node == null) node = new RenderNode("glass");
            node.setPosition(0, 0, nodeLayerW, nodeLayerH);
            node.setClipToBounds(true);
            if (shader == null) shader = new RuntimeShader(LENS_AGSL);
            float r = Math.min(radius, Math.min(w, h) / 2f);
            shader.setFloatUniform("size", w / s, h / s);
            shader.setFloatUniform("pad", pad / s);
            shader.setFloatUniform("radius", r / s);
            shader.setFloatUniform("bezel", Math.max(4f, Math.min(bezelDp() * density, Math.min(w, h) / 2f)) / s);
            shader.setFloatUniform("strength", strengthDp() * density / s);
            shader.setFloatUniform("dispersion", style == Style.FLOATING ? 0.22f : 0.18f);
            shader.setFloatUniform("saturation", style == Style.FLOATING ? 1.35f : 1.5f);
            shader.setFloatUniform("specular", style == Style.ORB ? 0.55f : 0.4f);
            float blur = blurDp() * density / s;
            RenderEffect lens = RenderEffect.createRuntimeShaderEffect(shader, "content");
            RenderEffect frost = RenderEffect.createBlurEffect(blur, blur, Shader.TileMode.CLAMP);
            node.setRenderEffect(RenderEffect.createChainEffect(lens, frost));
        }

        @Override
        public void setAlpha(int a) {
            alpha = a;
            tint.setAlpha(Color.alpha(tint.getColor()) * a / 255);
            sheen.setAlpha(a);
            rim.setAlpha(a);
            invalidateSelf();
        }

        @Override
        public int getAlpha() {
            return alpha;
        }

        @Override
        public void setColorFilter(ColorFilter cf) {
            tint.setColorFilter(cf);
            rim.setColorFilter(cf);
        }

        @Override
        public int getOpacity() {
            return PixelFormat.TRANSLUCENT;
        }

        @Override
        public void getOutline(Outline outline) {
            Rect b = getBounds();
            outline.setRoundRect(b, Math.min(radius, Math.min(b.width(), b.height()) / 2f));
        }
    }

    // ---------------------------------------------------------------------------------------
    // motion helpers

    /** Gentle press feedback: scale down while pressed, settle back with a soft overshoot. */
    static void pressable(View v) {
        if (reduceMotion()) return;
        StateListAnimator s = new StateListAnimator();
        AnimatorSet down = new AnimatorSet();
        down.playTogether(ObjectAnimator.ofFloat(v, View.SCALE_X, 0.965f),
                ObjectAnimator.ofFloat(v, View.SCALE_Y, 0.965f));
        down.setDuration(110);
        down.setInterpolator(STANDARD);
        AnimatorSet up = new AnimatorSet();
        up.playTogether(ObjectAnimator.ofFloat(v, View.SCALE_X, 1f),
                ObjectAnimator.ofFloat(v, View.SCALE_Y, 1f));
        up.setDuration(260);
        up.setInterpolator(new android.view.animation.OvershootInterpolator(1.6f));
        s.addState(new int[] {android.R.attr.state_pressed}, down);
        s.addState(new int[] {}, up);
        v.setStateListAnimator(s);
    }

    /** Fades and lifts a view in. */
    static void reveal(View v, long delay) {
        if (reduceMotion()) {
            v.setAlpha(1f);
            v.setTranslationY(0f);
            return;
        }
        float dy = 10 * v.getResources().getDisplayMetrics().density;
        v.setAlpha(0f);
        v.setTranslationY(dy);
        v.animate().alpha(1f).translationY(0f).setStartDelay(delay).setDuration(280)
                .setInterpolator(EMPHASIZED_DECELERATE).withLayer().start();
    }

    // ---------------------------------------------------------------------------------------
    // background

    /**
     * Animated backdrop: large, soft colour fields drifting slowly. Driven by the display's vsync
     * (Choreographer) so it is perfectly smooth at any refresh rate, allocation free per frame,
     * and stopped whenever the activity is not visible. AMOLED: pure black.
     */
    static final class LiquidBackground extends Drawable implements Animatable, Choreographer.FrameCallback {
        private static final int[] COLORS = {0xFF1D4ED8, 0xFF6D28D9, 0xFF0891B2, 0xFFBE185D, 0xFF1E40AF};
        private static final float[][] PATH = {
            // phase x, phase y, speed x, speed y, size
            {0.0f, 1.6f, 0.050f, 0.037f, 0.62f},
            {2.1f, 0.2f, 0.041f, 0.055f, 0.55f},
            {4.2f, 3.5f, 0.058f, 0.032f, 0.50f},
            {1.0f, 5.0f, 0.034f, 0.046f, 0.42f},
            {5.4f, 2.4f, 0.045f, 0.060f, 0.38f},
        };
        private final Paint base = new Paint();
        private final Paint blob = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RadialGradient[] shaders = new RadialGradient[COLORS.length];
        private final android.graphics.Matrix m = new android.graphics.Matrix();
        private final boolean amoled;
        private boolean running;
        private long startNanos;
        private float baseTime = 17f; // a pleasing first frame for static rendering
        private float time = 17f;
        private float unit = -1;

        LiquidBackground(Context ctx) {
            amoled = amoled(ctx);
            base.setColor(amoled ? Color.BLACK : 0xFF06080F);
            blob.setBlendMode(BlendMode.SCREEN);
        }

        @Override
        protected void onBoundsChange(Rect b) {
            unit = -1;
        }

        private void ensureShaders(float u) {
            if (unit == u) return;
            unit = u;
            for (int i = 0; i < COLORS.length; i++) {
                int c = COLORS[i];
                shaders[i] = new RadialGradient(0, 0, u * PATH[i][4],
                        new int[] {(c & 0x00FFFFFF) | 0x8C000000, (c & 0x00FFFFFF) | 0x33000000, c & 0x00FFFFFF},
                        new float[] {0f, 0.45f, 1f}, Shader.TileMode.CLAMP);
            }
        }

        @Override
        public void draw(Canvas c) {
            Rect b = getBounds();
            c.drawRect(b, base);
            if (amoled || b.isEmpty()) return;
            float w = b.width(), h = b.height();
            float u = Math.max(w, h);
            ensureShaders(u);
            for (int i = 0; i < COLORS.length; i++) {
                float[] p = PATH[i];
                float cx = b.left + w * (0.5f + 0.45f * (float) Math.sin(p[0] + time * p[2]));
                float cy = b.top + h * (0.5f + 0.45f * (float) Math.cos(p[1] + time * p[3]));
                m.setTranslate(cx, cy);
                shaders[i].setLocalMatrix(m);
                blob.setShader(shaders[i]);
                c.drawCircle(cx, cy, u * p[4], blob);
            }
        }

        @Override
        public void doFrame(long frameTimeNanos) {
            if (!running) return;
            if (startNanos == 0) startNanos = frameTimeNanos;
            time = baseTime + (frameTimeNanos - startNanos) / 1e9f;
            invalidateSelf();
            Choreographer.getInstance().postFrameCallback(this);
        }

        @Override
        public void start() {
            if (amoled || running || reduceMotion()) return;
            running = true;
            baseTime = time; // continue where it paused
            startNanos = 0;
            Choreographer.getInstance().postFrameCallback(this);
        }

        @Override
        public void stop() {
            running = false;
            Choreographer.getInstance().removeFrameCallback(this);
        }

        @Override
        public boolean isRunning() {
            return running;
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
