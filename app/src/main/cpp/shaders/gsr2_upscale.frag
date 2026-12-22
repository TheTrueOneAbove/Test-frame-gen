#version 450
//============================================================================================================
//
//                  Copyright (c) 2024, Qualcomm Innovation Center, Inc. All rights reserved.
//                              SPDX-License-Identifier: BSD-3-Clause
//
//============================================================================================================
// Port of sgsr/v2/include/glsl_2_pass_fs/sgsr2_upscale.fs (Snapdragon Game Super Resolution 2,
// 2-pass fragment variant). Changes for screen capture, where there is no depth, jitter or game
// motion vectors:
//  - motion comes from our own motion estimate (FlowInterp RGBA16F field, .xy = prev->cur
//    displacement in flow texels), scaled by the share of that motion one presented frame covers;
//  - depth clip is 0 everywhere (the convert pass is skipped), jitter is 0;
//  - parameters come from push constants; render/output sizes from the bound images;
//  - the 4 diagonal taps stay disabled, as upstream ships it;
//  - the current-frame colour is our SGSR 1 sample in place of the 5-tap kernel's colour (its
//    weight still drives the blend): with no jitter the 5-tap result is never refined on a static
//    screen, and it scores ~3 dB under bilinear there;
//  - history is fetched with Catmull-Rom, not bilinear, so reprojection does not soften it
//    every frame, and the blend never drops below kMinAlpha of the current frame.
precision mediump float;

layout(location = 0) in highp vec2 vNative;
layout(location = 0) out vec4 Output;
layout(set = 0, binding = 0) uniform sampler2D PrevOutput; // output-size history
layout(set = 0, binding = 1) uniform sampler2D InputColor; // render-size current frame
layout(set = 0, binding = 2) uniform highp sampler2D Flow;
layout(push_constant) uniform PC {
    vec4 rect;
    int transform;
    float t;
    highp vec2 flowSize; // flow field size in texels
    vec4 params;         // x: reset (1 = drop history), y: minLerpContribution, z: motion scale
} pc;

float FastLanczos(float base) {
    float y = base - 1.0;
    float y2 = y * y;
    float y_temp = 0.75 * y + y2;
    return y_temp * y2;
}

#include "sgsr1_common.glsl"

const float kMinAlpha = 0.4; // host-tuned: lower values soften a 1.5x pan, higher ones lose the 2x gain

// 9-fetch Catmull-Rom (bilinear taps), as in common TAA resolves
vec3 CatmullRom(sampler2D tex, highp vec2 uv, highp vec2 size) {
    highp vec2 p = uv * size;
    highp vec2 t1 = floor(p - 0.5) + 0.5;
    vec2 f = vec2(p - t1);
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    highp vec2 tc0 = (t1 - 1.0) / size;
    highp vec2 tc3 = (t1 + 2.0) / size;
    highp vec2 tc12 = (t1 + w2 / w12) / size;
    vec3 c = (textureLod(tex, vec2(tc0.x, tc0.y), 0.0).xyz * w0.x +
              textureLod(tex, vec2(tc12.x, tc0.y), 0.0).xyz * w12.x +
              textureLod(tex, vec2(tc3.x, tc0.y), 0.0).xyz * w3.x) * w0.y +
             (textureLod(tex, vec2(tc0.x, tc12.y), 0.0).xyz * w0.x +
              textureLod(tex, vec2(tc12.x, tc12.y), 0.0).xyz * w12.x +
              textureLod(tex, vec2(tc3.x, tc12.y), 0.0).xyz * w3.x) * w12.y +
             (textureLod(tex, vec2(tc0.x, tc3.y), 0.0).xyz * w0.x +
              textureLod(tex, vec2(tc12.x, tc3.y), 0.0).xyz * w12.x +
              textureLod(tex, vec2(tc3.x, tc3.y), 0.0).xyz * w3.x) * w3.y;
    return c;
}

void main() {
    highp vec2 renderSize = vec2(textureSize(InputColor, 0));
    highp vec2 outputSize = vec2(textureSize(PrevOutput, 0));
    float Biasmax_viewportXScale = outputSize.x / renderSize.x;
    float scalefactor = min(20.0, pow((outputSize.x * outputSize.y) / (renderSize.x * renderSize.y), 3.0));

    highp vec2 Hruv = vNative;
    highp ivec2 InputPos = ivec2(Hruv * renderSize);

    // upstream: PrevUV = uv - 0.5 * Motion, so Motion = 2 * (uv - prevUv)
    highp vec2 Motion = 2.0 * pc.params.z * texture(Flow, Hruv).xy / pc.flowSize;
    highp vec2 PrevUV = clamp(Hruv - 0.5 * Motion, 0.0, 1.0);
    const float depthfactor = 0.0;

    // on reset the history is never written yet (undefined layout): don't read it
    vec3 HistoryColor = pc.params.x > 0.5 ? vec3(0.0) : max(CatmullRom(PrevOutput, PrevUV, outputSize), vec3(0.0));

    vec4 Upsampledcw = vec4(0.0);
    float biasmax = Biasmax_viewportXScale;
    float biasmin = max(1.0, 0.3 + 0.3 * biasmax);
    float biasfactor = 0.25 * depthfactor;
    float kernelbias = mix(biasmax, biasmin, biasfactor);
    float motion_viewport_len = length(Motion * outputSize);
    float curvebias = mix(-2.0, -3.0, clamp(motion_viewport_len * 0.02, 0.0, 1.0));

    highp vec3 rectboxcenter = vec3(0.0);
    highp vec3 rectboxvar = vec3(0.0);
    highp float rectboxweight = 0.0;
    highp vec2 srcpos = vec2(InputPos) + vec2(0.5);

    kernelbias *= 0.5;
    float kernelbias2 = kernelbias * kernelbias;
    vec2 srcpos_srcOutputPos = srcpos - Hruv * renderSize;
    vec3 rectboxmin = vec3(1e4);
    vec3 rectboxmax = vec3(-1e4);
    const ivec2 taps[5] = ivec2[5](ivec2(0, 1), ivec2(1, 0), ivec2(-1, 0), ivec2(0, 0), ivec2(0, -1));
    highp ivec2 gMax = ivec2(renderSize) - 1;
    for (int i = 0; i < 5; i++) {
        vec3 samplecolor = texelFetch(InputColor, clamp(InputPos + taps[i], ivec2(0), gMax), 0).xyz;
        vec2 baseoffset = srcpos_srcOutputPos + vec2(taps[i]);
        float baseoffset_dot = dot(baseoffset, baseoffset);
        float base = clamp(baseoffset_dot * kernelbias2, 0.0, 1.0);
        float weight = FastLanczos(base);
        Upsampledcw += vec4(samplecolor * weight, weight);
        highp float boxweight = exp(baseoffset_dot * curvebias);
        rectboxmin = min(rectboxmin, samplecolor);
        rectboxmax = max(rectboxmax, samplecolor);
        highp vec3 wsample = samplecolor * boxweight;
        rectboxcenter += wsample;
        rectboxvar += (samplecolor * wsample);
        rectboxweight += boxweight;
    }

    rectboxweight = 1.0 / rectboxweight;
    rectboxcenter *= rectboxweight;
    rectboxvar *= rectboxweight;
    rectboxvar = sqrt(abs(rectboxvar - rectboxcenter * rectboxcenter));

    Upsampledcw.xyz = sgsr1(InputColor, Hruv);
    // the 5-tap sum can go <= 0 between texels: alphasum then hits EPSILON and alpha flips to history
    Upsampledcw.w = max(Upsampledcw.w, 0.0) * (1.0 / 3.0);

    float baseupdate = 1.0 - depthfactor;
    baseupdate = min(baseupdate, mix(baseupdate, Upsampledcw.w * 10.0, clamp(10.0 * motion_viewport_len, 0.0, 1.0)));
    baseupdate = min(baseupdate, mix(baseupdate, Upsampledcw.w, clamp(motion_viewport_len * 0.05, 0.0, 1.0)));
    float basealpha = baseupdate;

    const float EPSILON = 1.0 / 16384.0; // upstream: 1.192e-07, which a half float cannot hold
    float boxscale = max(depthfactor, clamp(motion_viewport_len * 0.05, 0.0, 1.0));
    float boxsize = mix(scalefactor, 1.0, boxscale);
    vec3 sboxvar = rectboxvar * boxsize;
    vec3 boxmin = rectboxcenter - sboxvar;
    vec3 boxmax = rectboxcenter + sboxvar;
    rectboxmax = min(rectboxmax, boxmax);
    rectboxmin = max(rectboxmin, boxmin);

    vec3 clampedcolor = clamp(HistoryColor, rectboxmin, rectboxmax);
    float startLerpValue = pc.params.y;
    if ((abs(Motion.x) + abs(Motion.y)) > 0.000001) startLerpValue = 0.0;
    float lerpcontribution = (any(greaterThan(rectboxmin, HistoryColor)) || any(greaterThan(HistoryColor, rectboxmax))) ? startLerpValue : 1.0;

    HistoryColor = mix(clampedcolor, HistoryColor, clamp(lerpcontribution, 0.0, 1.0));
    float basemin = min(basealpha, 0.1);
    basealpha = mix(basemin, basealpha, clamp(lerpcontribution, 0.0, 1.0));

    float alphasum = max(EPSILON, basealpha + Upsampledcw.w);
    float alpha = pc.params.x > 0.5 ? 1.0 : clamp(Upsampledcw.w / alphasum, kMinAlpha, 1.0);

    Upsampledcw.xyz = mix(HistoryColor, Upsampledcw.xyz, alpha);

    Output = vec4(Upsampledcw.xyz, 1.0);
}
