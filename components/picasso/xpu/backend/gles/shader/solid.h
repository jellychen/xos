/**
 * @file solid.h
 * @brief GLSL ES 3.00 shaders for instanced antialiased strips.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_GLES_SHADER_SOLID_H
#define XOS_PICASSO_XPU_BACKEND_GLES_SHADER_SOLID_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Unpack channel bytes in high precision without requiring ES 3.1 intrinsics.
 * @details Reflect Y before rasterization so shared sample centers follow the target row order.
 */
inline constexpr char kGlesVertex[] = R"glsl(#version 300 es
precision highp float;
precision highp int;
layout(location=0) in vec4 x;
layout(location=1) in vec4 y;
layout(location=2) in uvec2 bytes;
flat out vec4 tint;
out float weight;
void main() {
    int i = gl_VertexID;
    gl_Position = vec4(x[i], -y[i], 0.0, 1.0);
    uvec4 channels = (uvec4(bytes.x) >> uvec4(16, 8, 0, 24)) & 255u;
    float coverage = float((bytes.y >> uint(8 * i)) & 255u);
    weight = coverage;
    tint = vec4(channels);
}
)glsl";

/**
 * @brief Quantize coverage and modulated source bytes before destination blending.
 */
inline constexpr char kGlesFragment[] = R"glsl(#version 300 es
precision highp float;
flat in vec4 tint;
in float weight;
out vec4 result;
void main() {
    result = floor((tint * round(weight) + 127.0) / 255.0) / 255.0;
}
)glsl";

}

#endif
