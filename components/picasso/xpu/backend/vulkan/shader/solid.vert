#version 450
layout(location=0) in vec4 x;
layout(location=1) in vec4 y;
layout(location=2) in uvec2 bytes;
layout(location=0) flat out vec4 tint;

layout(location=1) out float weight;

/**
 * @brief Interpolate unmodulated coverage independently from the solid tint.
 */
void main() {
    int corner = gl_VertexIndex;
    gl_Position = vec4(x[corner], -y[corner], 0, 1);
    weight = float((bytes.y >> (corner * 8)) & 255u);
    tint = vec4((uvec4(bytes.x) >> uvec4(16, 8, 0, 24)) & 255u);
}
