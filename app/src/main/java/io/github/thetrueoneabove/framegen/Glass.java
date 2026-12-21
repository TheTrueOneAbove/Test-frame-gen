// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.animation.AnimatorSet;
import android.animation.ObjectAnimator;
import android.animation.StateListAnimator;
import android.animation.ValueAnimator;
import android.content.Context;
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
import android.view.View;
import android.view.animation.PathInterpolator;

/**
 * Surfaces for the light-table look: opaque drafting sheets with a hairline edge, on a warm
 * graphite table lit by one lamp. With the Appearance "Liquid glass" switch on, floating chrome
 * (the dock, floating buttons, sheets) becomes real glass: an AGSL lens renders the live page
 * behind it, bent outward along a curved bezel so the content wraps around the rim, with slight
 * dispersion and a lit edge. See {@link GlassHost} for how the page is captured.
 */
final class Glass {
    private Glass() {}

    /** Hover feedback: on with a pointer (FrameGen VR's ray / hands, a DeX mouse). Main thread. */
    private static boolean pointerUi = BuildConfig.QUEST;

    static void setPointerUi(boolean on) {
        pointerUi = on;
    }

    static boolean pointerUi() {
        return pointerUi;
    }

    /** Material 3 "emphasized" easing curves. */
    static final PathInterpolator EMPHASIZED_DECELERATE = new PathInterpolator(0.05f, 0.7f, 0.1f, 1f);
    static final PathInterpolator EMPHASIZED_ACCELERATE = new PathInterpolator(0.3f, 0f, 0.8f, 0.15f);
    static final PathInterpolator STANDARD = new PathInterpolator(0.2f, 0f, 0f, 1f);
    /** Material 3 "emphasized": quick start, long gentle settle (for things that move far). */
    static final PathInterpolator EMPHASIZED = emphasized();

    /**
     * Damped spring as a time curve (damping ratio 0.55, about 12% overshoot, settled at t=1):
     * pops and releases ease out like a real spring instead of the stiff OvershootInterpolator.
     */
    static final android.animation.TimeInterpolator SPRING = t -> {
        if (t >= 1f) return 1f;
        double zeta = 0.55, w = 9.6, wd = w * Math.sqrt(1 - zeta * zeta);
        return (float) (1 - Math.exp(-zeta * w * t) * (Math.cos(wd * t) + zeta * w / wd * Math.sin(wd * t)));
    };

    private static PathInterpolator emphasized() {
        android.graphics.Path p = new android.graphics.Path();
        p.moveTo(0f, 0f);
        p.cubicTo(0.05f, 0f, 0.133333f, 0.06f, 0.166666f, 0.4f);
        p.cubicTo(0.208333f, 0.82f, 0.25f, 1f, 1f, 1f);
        return new PathInterpolator(p);
    }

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
        s.addState(new int[] {android.R.attr.state_selected}, new Panel(ctx, 22, Style.ACCENT, false));
        if (pointerUi) {
            // VR / DeX: a tile the ray, hand or mouse points at shows lit glass
            s.addState(new int[] {android.R.attr.state_hovered}, new Panel(ctx, 22, Style.CONTROL, false));
        }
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
        private final boolean allowLens;
        /** the Appearance "Liquid glass" switch */
        private final boolean liquid;
        private int alpha = 255;
        private int baseTint;
        /** pointed at by a controller ray / hand (FrameGen VR) */
        private boolean hovered;
        private final Paint hoverRim = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint hoverFill = new Paint(Paint.ANTI_ALIAS_FLAG);

        // lens state
        private RenderNode node;
        private RuntimeShader shader;
        private int nodeW = -1, nodeH = -1;
        private int nodeLayerW, nodeLayerH;
        private float scale = 1f;
        private final float pad;
        /** view-to-host transform the lens was last recorded with */
        final float[] lastMatrix = new float[9];
        private final android.graphics.Matrix toHost = new android.graphics.Matrix();
        private final android.graphics.Matrix fromHost = new android.graphics.Matrix();

        Panel(Context ctx, float radiusDp, Style style) {
            this(ctx, radiusDp, style, true);
        }

        /** {@code allowLens=false} for panels hosted inside other drawables (tint only). */
        Panel(Context ctx, float radiusDp, Style style, boolean allowLens) {
            this.allowLens = allowLens;
            density = ctx.getResources().getDisplayMetrics().density;
            this.radius = radiusDp * density;
            this.style = style;
            this.amoled = amoled(ctx);
            this.liquid = new Prefs(ctx).liquidGlass();
            this.rimWidth = Math.max(1f, density * (style == Style.FLOATING || style == Style.ORB ? 1.2f : 1f));
            this.pad = 24 * density;
            rim.setStyle(Paint.Style.STROKE);
            rim.setStrokeWidth(rimWidth);
            hoverRim.setStyle(Paint.Style.STROKE);
            hoverRim.setStrokeWidth(Math.max(1.5f, 1.5f * density));
            hoverRim.setColor(style == Style.PRIMARY || style == Style.ACCENT ? 0xCCFFFFFF : 0x996CA8FF);
            hoverFill.setColor(style == Style.PRIMARY ? 0x26FFFFFF : 0x1A6CA8FF);
        }

        /** Hover reacts only with a pointer: FrameGen VR's ray / hand, or a mouse on DeX. */
        @Override
        public boolean isStateful() {
            return pointerUi;
        }

        @Override
        protected boolean onStateChange(int[] state) {
            boolean h = false;
            for (int st : state) if (st == android.R.attr.state_hovered) h = true;
            if (h == hovered) return false;
            hovered = h;
            invalidateSelf();
            return true;
        }

        boolean isHovered() {
            return hovered;
        }

        Style style() {
            return style;
        }

        private boolean lensEnabled() {
            // glass belongs on the navigation layer: only floating chrome bends the page under it
            return allowLens && liquid && !amoled && (style == Style.FLOATING || style == Style.ORB)
                    && lensSupported();
        }

        /** Clear glass: a little frost so text on the dock stays readable, no milky blur. */
        private float blurDp() {
            return style == Style.ORB ? 1.5f : 4f;
        }

        private float bezelDp() {
            return style == Style.ORB ? 18f : 26f;
        }

        private float strengthDp() {
            return style == Style.ORB ? 14f : 22f;
        }

        @Override
        protected void onBoundsChange(Rect b) {
            float h = Math.max(1, b.height());
            float w = Math.max(1, b.width());
            sheen.setShader(null);
            rim.setShader(null);
            if (lensEnabled()) {
                // real glass: a thin smoked tint over the refracted page, lit edge from the top left
                setBaseTint(style == Style.ORB ? 0x1F0F0E0C : 0x590F0E0C);
                rim.setShader(new LinearGradient(b.left, b.top, b.left + w, b.top + h,
                        new int[] {0xB3FFFFFF, 0x1AFFFFFF, 0x0DFFFFFF, 0x59FFFFFF}, null, Shader.TileMode.CLAMP));
                rim.setAlpha(alpha);
                return;
            }
            // light table: opaque drafting sheets with a hairline edge
            int fill, edge;
            switch (style) {
                case PRIMARY: fill = 0xFF6CA8FF; edge = 0x00000000; break;
                case DANGER: fill = amoled ? 0xFF2A100D : 0xFF3A1F1A; edge = 0xFFB4483D; break;
                case ACCENT: fill = amoled ? 0xFF0E1A2C : 0xFF1F2A3A; edge = 0xFF4A78B8; break;
                case FLOATING: fill = amoled ? 0xFF0E0E0E : 0xFF23211D; edge = amoled ? 0xFF2A2A2A : 0xFF3D3A32; break;
                case ORB: fill = amoled ? 0xFF141414 : 0xFF2A2823; edge = amoled ? 0xFF303030 : 0xFF45413A; break;
                case CONTROL: fill = amoled ? 0xFF111111 : 0xFF24221E; edge = amoled ? 0xFF262626 : 0xFF35322B; break;
                default: fill = amoled ? 0xFF0A0A0A : 0xFF1C1B18; edge = amoled ? 0xFF1E1E1E : 0xFF35322B; break;
            }
            setBaseTint(fill);
            rim.setColor(edge);
            rim.setAlpha(Color.alpha(edge) * alpha / 255);
        }

        private void setBaseTint(int color) {
            baseTint = color;
            tint.setColor(color);
            tint.setAlpha(Color.alpha(color) * alpha / 255);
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
            if (hovered) {
                // pointed at: brighter glass and a lit rim
                boolean bright = style == Style.PRIMARY || style == Style.ACCENT;
                hoverFill.setAlpha((style == Style.PRIMARY ? 0x26 : 0x1A) * alpha / 255);
                hoverRim.setAlpha((bright ? 0xCC : 0x99) * alpha / 255);
                c.drawRoundRect(rect, r, r, hoverFill);
                c.drawRoundRect(rect, r, r, hoverRim);
            }
        }

        /**
         * Resolution divisor of the lens layer: full resolution (crisp rim and refraction) unless
         * the layer would exceed 2048 px, a size every GPU can hold as one texture.
         */
        private float downscale(int w, int h) {
            float maxDim = Math.max(w, h) + 2 * pad;
            return Math.max(1f, maxDim / 2048f);
        }

        /** Draws the refracted backdrop under this panel (no-op without a {@link GlassHost}). */
        private void drawLens(Canvas c, Rect b) {
            Callback cb = getCallback();
            if (!(cb instanceof View)) return;
            View view = (View) cb;
            GlassHost host = GlassHost.find(view);
            if (host == null) return;
            RenderNode source = host.sourceFor(view);
            if (source == null || !host.viewToHost(view, toHost) || !toHost.invert(fromHost)) return;
            toHost.getValues(lastMatrix);
            int w = b.width(), h = b.height();
            ensureNode(w, h);
            host.track(this, view);
            float p = pad;
            RecordingCanvas rc = node.beginRecording(nodeLayerW, nodeLayerH);
            try {
                // node pixel -> view-local point -> host point (handles scroll, translation and
                // scale animations exactly, not just the position)
                rc.scale(1f / scale, 1f / scale);
                rc.translate(p - b.left, p - b.top);
                rc.concat(fromHost);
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
            shader.setFloatUniform("dispersion", 0.08f);
            shader.setFloatUniform("saturation", 1.15f);
            shader.setFloatUniform("specular", style == Style.ORB ? 0.7f : 0.6f);
            float blur = blurDp() * density / s;
            RenderEffect lens = RenderEffect.createRuntimeShaderEffect(shader, "content");
            RenderEffect frost = RenderEffect.createBlurEffect(blur, blur, Shader.TileMode.CLAMP);
            node.setRenderEffect(RenderEffect.createChainEffect(lens, frost));
        }

        @Override
        public void setAlpha(int a) {
            if (a == alpha) return;
            alpha = a;
            // always derive from the base colour: drawable containers call this every frame
            // of a cross-fade, and compounding would fade the panel away for good
            tint.setAlpha(Color.alpha(baseTint) * a / 255);
            sheen.setAlpha(a);
            if (rim.getShader() != null) rim.setAlpha(a);
            else rim.setAlpha(Color.alpha(rim.getColor()) == 0 ? 0 : a);
            if (node != null) node.setAlpha(a / 255f);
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
        down.setDuration(150);
        down.setInterpolator(STANDARD);
        AnimatorSet up = new AnimatorSet();
        up.playTogether(ObjectAnimator.ofFloat(v, View.SCALE_X, 1f),
                ObjectAnimator.ofFloat(v, View.SCALE_Y, 1f));
        up.setDuration(420);
        up.setInterpolator(SPRING);
        s.addState(new int[] {android.R.attr.state_pressed}, down);
        if (pointerUi) {
            // VR / DeX: things lift towards you when the ray, hand or mouse points at them
            AnimatorSet lift = new AnimatorSet();
            lift.playTogether(ObjectAnimator.ofFloat(v, View.SCALE_X, 1.04f),
                    ObjectAnimator.ofFloat(v, View.SCALE_Y, 1.04f));
            lift.setDuration(160);
            lift.setInterpolator(EMPHASIZED_DECELERATE);
            s.addState(new int[] {android.R.attr.state_hovered}, lift);
        }
        s.addState(new int[] {}, up);
        v.setStateListAnimator(s);
    }

    /**
     * FrameGen VR: an explicit highlight for list rows under the controller ray / hand (does
     * not depend on the ripple's hover layer). No-op on phones.
     */
    static void hoverHighlight(View v) {
        if (!pointerUi) return;
        android.graphics.drawable.StateListDrawable s = new android.graphics.drawable.StateListDrawable();
        android.graphics.drawable.GradientDrawable lit = new android.graphics.drawable.GradientDrawable();
        lit.setColor(0x1F6CA8FF);
        s.addState(new int[] {android.R.attr.state_hovered}, lit);
        s.addState(new int[] {}, new android.graphics.drawable.ColorDrawable(Color.TRANSPARENT));
        v.setBackground(s);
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
        v.animate().alpha(1f).translationY(0f).setStartDelay(delay).setDuration(360)
                .setInterpolator(EMPHASIZED_DECELERATE).withLayer().start();
    }

    // ---------------------------------------------------------------------------------------
    // background

    /**
     * The table under every page: warm graphite lit by one soft lamp from above. Static, so it
     * costs nothing per frame; start/stop stay for callers. The lamp takes the Appearance colour
     * (0 = the warm default lamp). AMOLED: pure black.
     */
    static final class LiquidBackground extends Drawable implements Animatable {
        /** Default lamp: warm white light on graphite. */
        static final int LAMP = 0xFFFFE2B8;
        static final int AURORA_BASE = 0xFF0F0E0C;
        private final Paint base = new Paint();
        private final Paint lamp = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final boolean amoled;
        private int glow = LAMP;

        LiquidBackground(Context ctx) {
            amoled = amoled(ctx);
            Prefs p = new Prefs(ctx);
            setPalette(p.backgroundStyle() == Prefs.BG_CUSTOM ? p.backgroundColor() : 0);
        }

        /** 0 for the default warm lamp, otherwise a lamp of that colour on a deep shade of it. */
        void setPalette(int color) {
            int[] pal = palette(color);
            base.setColor(amoled ? Color.BLACK : pal[0]);
            glow = pal[1];
            lamp.setShader(null);
            invalidateSelf();
        }

        /** {table, lamp} for a chosen colour (0 = default lamp). The table stays dark for text. */
        static int[] palette(int color) {
            if (color == 0) return new int[] {AURORA_BASE, LAMP};
            float[] hsv = new float[3];
            Color.colorToHSV(color, hsv);
            int table = Color.HSVToColor(new float[] {hsv[0], Math.min(hsv[1], 0.5f) * 0.6f, 0.05f + 0.03f * hsv[2]});
            return new int[] {table, color | 0xFF000000};
        }

        @Override
        protected void onBoundsChange(Rect b) {
            lamp.setShader(null);
        }

        @Override
        public void draw(Canvas c) {
            Rect b = getBounds();
            c.drawRect(b, base);
            if (amoled || b.isEmpty()) return;
            float r = Math.max(b.width(), b.height()) * 0.75f;
            if (lamp.getShader() == null) {
                lamp.setShader(new RadialGradient(b.exactCenterX(), b.top + b.height() * 0.18f, r,
                        new int[] {(glow & 0x00FFFFFF) | 0x1F000000, (glow & 0x00FFFFFF) | 0x0A000000, glow & 0x00FFFFFF},
                        new float[] {0f, 0.5f, 1f}, Shader.TileMode.CLAMP));
            }
            c.drawRect(b, lamp);
        }

        @Override
        public void start() {}

        @Override
        public void stop() {}

        @Override
        public boolean isRunning() {
            return false;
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
