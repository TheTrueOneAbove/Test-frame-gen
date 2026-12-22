#version 450
// FXAA (fast approximate anti-aliasing, after Timothy Lottes' FXAA 3 console
// variant) at source resolution, before upscaling.
precision mediump float; // colours only: coordinates are highp
precision highp int;
layout(location = 0) in highp vec2 vNative;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;

const float kEdgeThreshold = 0.125;    // minimum local contrast, relative to the brightest luma
const float kEdgeThresholdMin = 0.0312; // skip dark areas
const float kSharpness = 8.0;

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

void main() {
    highp vec2 texel = 1.0 / vec2(textureSize(uSrc, 0));
    highp vec2 uv = vNative;
    vec3 rgbM = textureLod(uSrc, uv, 0.0).rgb;
    // the four diagonal neighbours, sampled half a texel away (bilinear = 2x2 average)
    float lNW = luma(textureLod(uSrc, uv + vec2(-0.5, -0.5) * texel, 0.0).rgb);
    float lNE = luma(textureLod(uSrc, uv + vec2(0.5, -0.5) * texel, 0.0).rgb);
    float lSW = luma(textureLod(uSrc, uv + vec2(-0.5, 0.5) * texel, 0.0).rgb);
    float lSE = luma(textureLod(uSrc, uv + vec2(0.5, 0.5) * texel, 0.0).rgb);
    float lM = luma(rgbM);
    float lMax = max(max(lNW, lNE), max(lSW, lSE));
    float lMin = min(min(lNW, lNE), min(lSW, lSE));
    if (max(lMax, lM) - min(lMin, lM) < max(kEdgeThresholdMin, lMax * kEdgeThreshold)) {
        outColor = vec4(rgbM, 1.0);
        return;
    }
    // direction along the edge
    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    dir = normalize(dir + vec2(1.0 / 1024.0));
    vec3 rgbN1 = textureLod(uSrc, uv - dir * texel * 0.5, 0.0).rgb;
    vec3 rgbP1 = textureLod(uSrc, uv + dir * texel * 0.5, 0.0).rgb;
    float dirAbsMinTimesC = min(abs(dir.x), abs(dir.y)) * kSharpness;
    vec2 dir2 = clamp(dir / dirAbsMinTimesC, -2.0, 2.0);
    vec3 rgbN2 = textureLod(uSrc, uv - dir2 * texel * 2.0, 0.0).rgb;
    vec3 rgbP2 = textureLod(uSrc, uv + dir2 * texel * 2.0, 0.0).rgb;
    vec3 rgbA = (rgbN1 + rgbP1) * 0.5;
    vec3 rgbB = (rgbN2 + rgbP2) * 0.25 + rgbA * 0.5;
    // the wide blend crossed another edge: keep the narrow one
    float lB = luma(rgbB);
    outColor = vec4((lB < min(lMin, lM) || lB > max(lMax, lM)) ? rgbA : rgbB, 1.0);
}
