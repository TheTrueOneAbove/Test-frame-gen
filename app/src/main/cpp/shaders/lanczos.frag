#version 450
// Lanczos-2 upscaling (4x4 taps), with the result clamped to the 2x2 nearest
// source pixels so edges don't ring: source -> the content-rect sized image.
precision mediump float; // colours only: coordinates are highp
precision highp int;
layout(location = 0) in highp vec2 vNative;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;

float lanczos2(float x) {
    x = abs(x);
    if (x < 1e-2) return 1.0; // the true value is within 0.0002
    if (x >= 2.0) return 0.0;
    float px = 3.14159265 * x;
    return 2.0 * sin(px) * sin(px * 0.5) / (px * px);
}

void main() {
    ivec2 size = textureSize(uSrc, 0);
    ivec2 gMax = size - 1;
    highp vec2 p = vNative * vec2(size) - 0.5;
    vec2 f = p - floor(p);
    ivec2 base = ivec2(floor(p)) - 1;
    vec4 wx = vec4(lanczos2(f.x + 1.0), lanczos2(f.x), lanczos2(f.x - 1.0), lanczos2(f.x - 2.0));
    vec4 wy = vec4(lanczos2(f.y + 1.0), lanczos2(f.y), lanczos2(f.y - 1.0), lanczos2(f.y - 2.0));
    vec3 sum = vec3(0.0);
    vec3 lo = vec3(1.0), hi = vec3(0.0);
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            vec3 c = texelFetch(uSrc, clamp(base + ivec2(x, y), ivec2(0), gMax), 0).rgb;
            sum += c * (wx[x] * wy[y]);
            if (x >= 1 && x <= 2 && y >= 1 && y <= 2) { lo = min(lo, c); hi = max(hi, c); }
        }
    }
    float wsum = dot(wx, vec4(1.0)) * dot(wy, vec4(1.0));
    outColor = vec4(clamp(sum / wsum, lo, hi), 1.0);
}
