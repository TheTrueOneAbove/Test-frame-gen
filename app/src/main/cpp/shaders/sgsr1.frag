#version 450
// Snapdragon Game Super Resolution 1 (spatial, single pass, tuned for Adreno):
// source -> an image the size of the content rectangle on screen.
// Ported from Qualcomm's sgsr1_shader_mobile.frag (RGBA mode, green as luma).
//
// Copyright (c) 2025, Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause
// Redistribution and use in source and binary forms, with or without modification, are permitted
// provided that the following conditions are met: 1. Redistributions of source code must retain
// the above copyright notice, this list of conditions and the following disclaimer.
// 2. Redistributions in binary form must reproduce the above copyright notice, this list of
// conditions and the following disclaimer in the documentation and/or other materials provided
// with the distribution. 3. Neither the name of the copyright holder nor the names of its
// contributors may be used to endorse or promote products derived from this software without
// specific prior written permission.
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR
// IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
// FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
// CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
// WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY
// WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
layout(location = 0) in vec2 vNative;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSrc;

const float kEdgeThreshold = 8.0 / 255.0;
const float kEdgeSharpness = 2.0;

float fastLanczos2(float x) {
    float wA = x - 4.0;
    float wB = x * wA - wA;
    wA *= wA;
    return wB * wA;
}

vec2 weightY(float dx, float dy, float c, float stdev) {
    float x = (dx * dx + dy * dy) * 0.55 + clamp(abs(c) * stdev, 0.0, 1.0);
    float w = fastLanczos2(x);
    return vec2(w, w * c);
}

void main() {
    vec2 size = vec2(textureSize(uSrc, 0));
    vec2 texel = 1.0 / size;
    vec2 uv = vNative;
    vec4 color = vec4(textureLod(uSrc, uv, 0.0).rgb, 0.0);

    vec2 imgCoord = uv * size + vec2(-0.5, 0.5);
    vec2 imgCoordPixel = floor(imgCoord);
    vec2 coord = imgCoordPixel * texel;
    vec2 pl = imgCoord - imgCoordPixel;
    vec4 left = textureGather(uSrc, coord, 1);

    float edgeVote = abs(left.z - left.y) + abs(color.g - left.y) + abs(color.g - left.z);
    if (edgeVote > kEdgeThreshold) {
        coord.x += texel.x;
        vec4 right = textureGather(uSrc, coord + vec2(texel.x, 0.0), 1);
        vec4 upDown;
        upDown.xy = textureGather(uSrc, coord + vec2(0.0, -texel.y), 1).wz;
        upDown.zw = textureGather(uSrc, coord + vec2(0.0, texel.y), 1).yx;

        float mean = (left.y + left.z + right.x + right.w) * 0.25;
        left -= vec4(mean);
        right -= vec4(mean);
        upDown -= vec4(mean);
        color.w = color.g - mean;

        float sum = abs(left.x) + abs(left.y) + abs(left.z) + abs(left.w) +
                    abs(right.x) + abs(right.y) + abs(right.z) + abs(right.w) +
                    abs(upDown.x) + abs(upDown.y) + abs(upDown.z) + abs(upDown.w);
        float stdev = 2.181818 / sum;

        vec2 aWY = weightY(pl.x, pl.y + 1.0, upDown.x, stdev);
        aWY += weightY(pl.x - 1.0, pl.y + 1.0, upDown.y, stdev);
        aWY += weightY(pl.x - 1.0, pl.y - 2.0, upDown.z, stdev);
        aWY += weightY(pl.x, pl.y - 2.0, upDown.w, stdev);
        aWY += weightY(pl.x + 1.0, pl.y - 1.0, left.x, stdev);
        aWY += weightY(pl.x, pl.y - 1.0, left.y, stdev);
        aWY += weightY(pl.x, pl.y, left.z, stdev);
        aWY += weightY(pl.x + 1.0, pl.y, left.w, stdev);
        aWY += weightY(pl.x - 1.0, pl.y - 1.0, right.x, stdev);
        aWY += weightY(pl.x - 2.0, pl.y - 1.0, right.y, stdev);
        aWY += weightY(pl.x - 2.0, pl.y, right.z, stdev);
        aWY += weightY(pl.x - 1.0, pl.y, right.w, stdev);

        float finalY = aWY.y / aWY.x;
        float maxY = max(max(left.y, left.z), max(right.x, right.w));
        float minY = min(min(left.y, left.z), min(right.x, right.w));
        finalY = clamp(kEdgeSharpness * finalY, minY, maxY);
        // smooth high contrast input
        float deltaY = clamp(finalY - color.w, -23.0 / 255.0, 23.0 / 255.0);
        color.rgb = clamp(color.rgb + deltaY, 0.0, 1.0);
    }
    outColor = vec4(color.rgb, 1.0);
}
