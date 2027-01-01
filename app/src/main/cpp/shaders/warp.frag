#version 450
// Motion-compensated interpolation between prev and cur at time pc.t.
// The flow field holds, per texel of the (low resolution) motion grid, the
// displacement prev -> cur in flow texels, estimated symmetrically around the
// midpoint, plus the matching cost in .z.
//
// Per output pixel the vector is chosen among the four surrounding motion
// grid texels and their bilinear blend by comparing the two motion
// compensated samples; this keeps object edges sharp even though the motion
// grid is coarse.
precision mediump float; // colours only: coordinates are highp
precision highp int;
layout(location = 0) in highp vec2 vNative;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uPrev;
layout(set = 0, binding = 1) uniform sampler2D uCur;
layout(set = 0, binding = 2) uniform highp sampler2D uFlow;
#include "present_common.glsl"

const float kGoodMatch = 0.02; // summed RGB difference of a match no other vector can visibly improve
const vec3 LUMA = vec3(0.299, 0.587, 0.114);

float gT;
highp vec2 gUv;
vec3 gA;
vec3 gB;
float gErr;
float gCost;
highp vec2 gMv;   // full prev -> cur motion of the chosen candidate (uv units)

// no mip levels and no filtering across them: explicit LOD, so the reads may sit in branches
void candidate(highp vec4 f) {
    highp vec2 mv = f.xy / pc.flowSize;
    if (mv == gMv && gErr < 1e4) return; // the vector already chosen (most of a frame moves as one)
    vec3 a = textureLod(uPrev, gUv - gT * mv, 0.0).rgb;
    vec3 b = textureLod(uCur, gUv + (1.0 - gT) * mv, 0.0).rgb;
    vec3 d = abs(a - b);
    float e = d.r + d.g + d.b;
    if (e < gErr) {
        gErr = e;
        gA = a;
        gB = b;
        gCost = f.z;
        gMv = mv;
    }
}

void main() {
    highp vec2 uv;
    if (!contentUv(vNative, uv)) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    gUv = uv;
    gT = pc.t;
    gErr = 1e4;
    gMv = vec2(0.0);

    highp vec2 g = uv * pc.flowSize - 0.5;
    highp vec2 g0 = floor(g);
    highp vec2 inv = 1.0 / pc.flowSize;
    highp vec4 blend = textureLod(uFlow, uv, 0.0);
    candidate(blend);                                                    // bilinear blend
    if (gErr > kGoodMatch) { // otherwise the two frames already agree here
        candidate(textureLod(uFlow, (g0 + vec2(0.5, 0.5)) * inv, 0.0));  // four nearest texels
        candidate(textureLod(uFlow, (g0 + vec2(1.5, 0.5)) * inv, 0.0));
        candidate(textureLod(uFlow, (g0 + vec2(0.5, 1.5)) * inv, 0.0));
        candidate(textureLod(uFlow, (g0 + vec2(1.5, 1.5)) * inv, 0.0));
        // the next ring: near static HUD elements or small objects the four nearest
        // motion cells can all belong to them, while the background's vector is one further
        candidate(textureLod(uFlow, (g0 + vec2(-0.5, 0.5)) * inv, 0.0));
        candidate(textureLod(uFlow, (g0 + vec2(2.5, 1.5)) * inv, 0.0));
        candidate(textureLod(uFlow, (g0 + vec2(1.5, -0.5)) * inv, 0.0));
        candidate(textureLod(uFlow, (g0 + vec2(0.5, 2.5)) * inv, 0.0));
    }
    // Static pixels (HUD, crosshair, menus, text) stay put while the world moves
    // behind them. Matching both frames at this spot is not enough (where a small
    // detail passes by, both frames show the same background here); the pixel's
    // own content must also NOT have moved along with the scene's motion.
    vec3 rawPrev = textureLod(uPrev, uv, 0.0).rgb;
    vec3 rawCur = textureLod(uCur, uv, 0.0).rgb;
    {
        vec3 a = rawPrev;
        vec3 b = rawCur;
        vec3 d = abs(a - b);
        float e = d.r + d.g + d.b;
        if (e < 0.05 && dot(gMv * pc.flowSize, gMv * pc.flowSize) > 0.04) {
            vec3 fwd = abs(a - textureLod(uCur, gUv + gMv, 0.0).rgb);
            vec3 bwd = abs(b - textureLod(uPrev, gUv - gMv, 0.0).rgb);
            float moved = min(fwd.r + fwd.g + fwd.b, bwd.r + bwd.g + bwd.b);
            if (moved > e + 0.15) {
                gErr = e;
                gA = a;
                gB = b;
                gCost = 0.0;
            }
        }
    }

    float t = gT;
    vec3 blended = mix(gA, gB, t);

    // Where even the best pair of motion-compensated samples disagrees
    // (occlusion), avoid a double image: use the warped sample of the
    // temporally closer frame.
    float d = abs(dot(gA - gB, LUMA));
    float matchConf = clamp(1.0 - (d - pc.params.x) * pc.params.y, 0.0, 1.0);
    vec3 warped = mix(t < 0.5 ? gA : gB, blended, matchConf);

    // Where the motion vector itself is unreliable, fall back to the closer
    // real frame without warping.
    float vecConf = clamp(1.0 - (gCost - pc.params.z) * pc.params.w, 0.0, 1.0);
    vec3 raw = t < 0.5 ? rawPrev : rawCur;

    // scene change (cut, flash, menu): motion can only produce a ghost, so show
    // the nearer real frame; .w of the flow field holds the frame's confidence
    float sceneConf = blend.w;
    outColor = vec4(vivid(mix(raw, mix(raw, warped, vecConf), sceneConf)), 1.0);
}
