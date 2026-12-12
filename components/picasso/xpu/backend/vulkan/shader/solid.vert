#version 450
layout(location=0) in vec4 x;
layout(location=1) in vec4 y;
layout(location=2) in uvec2 bytes;
layout(location=0) out vec4 tint;

void main() {
    int corner = gl_VertexIndex;
    gl_Position = vec4(x[corner], -y[corner], 0, 1);
    tint = unpackUnorm4x8(bytes.x).bgra * unpackUnorm4x8(bytes.y)[corner];
}
