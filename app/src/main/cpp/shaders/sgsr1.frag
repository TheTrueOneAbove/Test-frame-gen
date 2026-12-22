#version 450
// Snapdragon Game Super Resolution 1 (spatial, single pass, tuned for Adreno):
// source -> an image the size of the content rectangle on screen. The algorithm and its
// BSD-3-Clause notice live in sgsr1_common.glsl (shared with gsr2_upscale.frag).
precision mediump float; // colours only: coordinates are highp
precision highp int;
layout(location = 0) in highp vec2 vNative;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;

#include "sgsr1_common.glsl"

void main() {
    outColor = vec4(sgsr1(uSrc, vNative), 1.0);
}
