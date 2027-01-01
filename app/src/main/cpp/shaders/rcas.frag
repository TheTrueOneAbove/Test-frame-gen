#version 450
// FSR 1 RCAS (Robust Contrast Adaptive Sharpening) of the EASU output, drawn
// to the swapchain: the EASU image maps 1:1 to the content rectangle, so this
// pass also applies the letterbox and the pre-rotation.
#include "fsr1_license.glsl"
precision mediump float; // colours only: coordinates are highp
precision highp int;
layout(location = 0) in highp vec2 vNative;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;
#include "present_common.glsl"
// pc.params.x: sharpness as a linear lobe scale, 0 = off .. 1 = maximum
// (AMD's "stops" s map to exp2(-s))

#define FSR_RCAS_LIMIT (0.25 - (1.0 / 16.0))

ivec2 gMax;

vec3 tap(ivec2 p) {
    return texelFetch(uSrc, clamp(p, ivec2(0), gMax), 0).rgb;
}

float luma(vec3 c) {
    return c.b * 0.5 + (c.r * 0.5 + c.g);
}

void main() {
    highp vec2 uv;
    if (!contentUv(vNative, uv)) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    ivec2 size = textureSize(uSrc, 0);
    gMax = size - 1;
    ivec2 sp = clamp(ivec2(uv * vec2(size)), ivec2(0), gMax);

    //    b
    //  d e f
    //    h
    vec3 e = tap(sp);
    float con = pc.params.x;
    if (con <= 0.0) {
        outColor = vec4(vivid(e), 1.0);
        return;
    }
    vec3 b = tap(sp + ivec2(0, -1));
    vec3 d = tap(sp + ivec2(-1, 0));
    vec3 f = tap(sp + ivec2(1, 0));
    vec3 h = tap(sp + ivec2(0, 1));

    float bL = luma(b), dL = luma(d), eL = luma(e), fL = luma(f), hL = luma(h);
    // noise detection (FSR_RCAS_DENOISE)
    float nz = 0.25 * bL + 0.25 * dL + 0.25 * fL + 0.25 * hL - eL;
    float range = max(max(max(bL, dL), max(eL, fL)), hL) - min(min(min(bL, dL), min(eL, fL)), hL);
    nz = clamp(abs(nz) / max(range, 1.0 / 4096.0), 0.0, 1.0);
    nz = -0.5 * nz + 1.0;

    // min and max of the ring
    vec3 mn4 = min(min(b, d), min(f, h));
    vec3 mx4 = max(max(b, d), max(f, h));
    // limiters
    vec3 hitMin = min(mn4, e) / max(4.0 * mx4, vec3(1.0 / 4096.0));
    vec3 hitMax = (1.0 - max(mx4, e)) / min(4.0 * mn4 - 4.0, vec3(-1.0 / 4096.0));
    vec3 lobeRGB = max(-hitMin, hitMax);
    float lobe = max(-FSR_RCAS_LIMIT, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * con;
    lobe *= nz;

    float rcpL = 1.0 / (4.0 * lobe + 1.0);
    vec3 pix = (lobe * b + lobe * d + lobe * h + lobe * f + e) * rcpL;
    outColor = vec4(vivid(clamp(pix, 0.0, 1.0)), 1.0);
}
