#version 450
// Fullscreen triangle. vNative is the normalised position in the swapchain
// image (native panel orientation, origin top-left).
layout(location = 0) out vec2 vNative;

void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    vNative = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
