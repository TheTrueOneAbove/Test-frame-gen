#version 450
// Temporal anti-aliasing for captured frames. The game's motion vectors aren't
// available, so there is no reprojection: the history is clamped to the
// current 3x3 neighbourhood (in YCoCg), which removes shimmer on still or slow
// content and falls back to the current frame where things move.
precision mediump float; // colours only: coordinates are highp
precision highp int;
layout(location = 0) in highp vec2 vNative;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uHistory;
layout(set = 0, binding = 1) uniform sampler2D uCurrent;
layout(push_constant) uniform PC {
    highp vec4 rect;
    int transform;
    highp float t;
    highp vec2 outSize;
    vec4 params; // x: 1 = no valid history yet; y: history weight
} pc;

vec3 toYCoCg(vec3 c) {
    return vec3(dot(c, vec3(0.25, 0.5, 0.25)), dot(c, vec3(0.5, 0.0, -0.5)), dot(c, vec3(-0.25, 0.5, -0.25)));
}
vec3 fromYCoCg(vec3 c) {
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

void main() {
    ivec2 size = textureSize(uCurrent, 0);
    ivec2 p = ivec2(vNative * vec2(size));
    ivec2 gMax = size - 1;
    vec3 cur = toYCoCg(texelFetch(uCurrent, clamp(p, ivec2(0), gMax), 0).rgb);
    if (pc.params.x > 0.5) {
        outColor = vec4(fromYCoCg(cur), 1.0);
        return;
    }
    // variance clipping: mean +- 1 standard deviation of the neighbourhood
    highp vec3 m1 = vec3(0.0), m2 = vec3(0.0); // a small difference of large sums
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            highp vec3 c = toYCoCg(texelFetch(uCurrent, clamp(p + ivec2(x, y), ivec2(0), gMax), 0).rgb);
            m1 += c;
            m2 += c * c;
        }
    }
    m1 /= 9.0;
    vec3 sigma = sqrt(max(m2 / 9.0 - m1 * m1, 0.0));
    vec3 hist = toYCoCg(texelFetch(uHistory, clamp(p, ivec2(0), gMax), 0).rgb);
    hist = clamp(hist, m1 - sigma, m1 + sigma);
    outColor = vec4(clamp(fromYCoCg(mix(cur, hist, pc.params.y)), 0.0, 1.0), 1.0);
}
