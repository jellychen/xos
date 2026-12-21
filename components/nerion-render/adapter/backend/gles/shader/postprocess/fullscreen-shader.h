/**
 * @file fullscreen-shader.h
 * @brief GLES vertex entry point for application-authored fragment stages.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_POSTPROCESS_FULLSCREEN_SHADER_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_POSTPROCESS_FULLSCREEN_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Emit the shared top-down coordinate convention through the native bottom-up viewport.
 */
inline constexpr auto glesCustomVertex = R"glsl(#version 300 es
out vec2 texcoord;
void main() {
    vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    texcoord = vec2(corner.x, 1.0 - corner.y);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
