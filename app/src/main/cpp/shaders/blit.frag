#version 450
precision mediump float; // colours only: coordinates are highp
precision highp int;
layout(location = 0) in highp vec2 vNative;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;
#include "present_common.glsl"

void main() {
    highp vec2 uv;
    if (!contentUv(vNative, uv)) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    outColor = vec4(vivid(texture(uSrc, uv).rgb), 1.0);
}
