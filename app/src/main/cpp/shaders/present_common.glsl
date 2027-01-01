// Shared by blit.frag and warp.frag (#include, resolved by glslc).
layout(push_constant) uniform PC {
    highp vec4 rect; // content rectangle in logical uv: xy origin, zw size
    int transform;   // 0 identity, 1 rot90, 2 rot180, 3 rot270 (clockwise pre-rotation)
    highp float t;   // interpolation position (warp only)
    highp vec2 flowSize; // flow field size in texels (warp only)
    highp vec4 params;   // x,y: match threshold/slope; z,w: cost threshold/slope
    float vibrance;      // 0 = off .. 1
} pc;

// Undo the swapchain pre-rotation: native framebuffer uv -> logical uv.
highp vec2 toLogical(highp vec2 n) {
    if (pc.transform == 1) return vec2(n.y, 1.0 - n.x);
    if (pc.transform == 2) return vec2(1.0 - n.x, 1.0 - n.y);
    if (pc.transform == 3) return vec2(1.0 - n.y, n.x);
    return n;
}

bool contentUv(highp vec2 native, out highp vec2 uv) {
    uv = (toLogical(native) - pc.rect.xy) / pc.rect.zw;
    return uv.x >= 0.0 && uv.y >= 0.0 && uv.x <= 1.0 && uv.y <= 1.0;
}

// Stronger colours; already vivid pixels change less, greys not at all.
vec3 vivid(vec3 c) {
    if (pc.vibrance <= 0.0) return c;
    float sat = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    vec3 grey = vec3(dot(c, vec3(0.2126, 0.7152, 0.0722)));
    return clamp(mix(grey, c, 1.0 + pc.vibrance * (1.0 - sat)), 0.0, 1.0);
}
