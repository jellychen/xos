/**
 * @file solid.h
 * @brief GLSL ES 3.00 shaders for instanced antialiased strips.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_GLES_SHADER_SOLID_H
#define XOS_PICASSO_XPU_BACKEND_GLES_SHADER_SOLID_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Unpack channel bytes in high precision without requiring ES 3.1 intrinsics.
 */
inline constexpr char kGlesVertex[] = R"glsl(#version 300 es
precision highp float;
precision highp int;
layout(location=0) in vec4 x;
layout(location=1) in vec4 y;
layout(location=2) in uvec2 bytes;
out vec4 tint;
void main() {
    int i = gl_VertexID;
    gl_Position = vec4(x[i], y[i], 0.0, 1.0);
    uvec4 channels = (uvec4(bytes.x) >> uvec4(16, 8, 0, 24)) & 255u;
    float coverage = float((bytes.y >> uint(8 * i)) & 255u);
    tint = vec4(channels) * (coverage / 65025.0);
}
)glsl";

/**
 * @brief Forward interpolated premultiplied color to fixed-function blending.
 */
inline constexpr char kGlesFragment[] = R"glsl(#version 300 es
precision highp float;
in vec4 tint;
out vec4 result;
void main() {
    result = tint;
}
)glsl";

}

#endif
