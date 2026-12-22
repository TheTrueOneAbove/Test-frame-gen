// Shared by blit.frag and warp.frag (#include, resolved by glslc).
layout(push_constant) uniform PC {
    highp vec4 rect; // content rectangle in logical uv: xy origin, zw size
    int transform;   // 0 identity, 1 rot90, 2 rot180, 3 rot270 (clockwise pre-rotation)
    highp float t;   // interpolation position (warp only)
    highp vec2 flowSize; // flow field size in texels (warp only)
    highp vec4 params;   // x,y: match threshold/slope; z,w: cost threshold/slope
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
