/**
 * @file canvas-shaders.h
 * @brief Native Vulkan shaders for Canvas2D rectangles.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_CANVAS_SHADERS_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_CANVAS_SHADERS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Expand one packed rectangle into a triangle strip and forward its linear fill.
 */
inline constexpr char vulkanCanvasVertex[] = R"GLSL(
layout(location = 0) in vec4 bounds;
layout(location = 1) in vec4 color;
layout(location = 0) out vec4 fill;

/**
 * @brief Derive the strip corners in clip space without a separate per-vertex stream.
 */
void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    gl_Position = vec4(bounds.xy + corner * bounds.zw, 0.0, 1.0);
    fill = color;
}
)GLSL";

/**
 * @brief Write premultiplied RGBA for blending into the View's linear color attachment.
 */
inline constexpr char vulkanCanvasFragment[] = R"GLSL(
layout(location = 0) in vec4 fill;
layout(location = 0) out vec4 outputColor;

/**
 * @brief Premultiply the instance color exactly once before fixed-function blending.
 */
void main() {
    outputColor = vec4(fill.rgb * fill.a, fill.a);
}
)GLSL";

}  // namespace XOS::Nerion::Detail
#endif
