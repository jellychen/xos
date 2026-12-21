/**
 * @file render-pixelated.h
 * @brief Low-resolution depth and normal edge resolve for the metal backend.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_RENDER_PIXELATED_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_RENDER_PIXELATED_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Apply the Three.js r187 RenderPixelatedPass edge response. See three-license.txt.
 */
inline constexpr auto metalRenderPixelated = R"msl(
fragment float4 RenderPixelatedFragment(Varying input [[stage_in]],
    texture2d<float> beauty [[texture(0)]], depth2d<float> depths [[texture(1)]],
    texture2d<float> normals [[texture(2)]], constant float4& controls [[buffer(0)]]) {
    const float2 uv = input.uv;
    const int2 limit = int2(beauty.get_width(), beauty.get_height()) - 1;
    const int2 center = clamp(int2(uv * float2(limit + 1)), int2(0), limit);
    const float4 color = beauty.read(uint2(center));
    if (controls.x == 0.0 && controls.y == 0.0) {
        return color;
    }

    // Work on adjacent low-resolution texels. Depth uses the device projection's [0, 1] range.
    const float depth = depths.read(uint2(center));
    const float3 surface = controls.x > 0.0 ? normals.read(uint2(center)).rgb * 2.0 - 1.0 : float3(0.0);
    const int2 offsets[4] = {int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1)};
    float depthDrop = 0.0;
    float normalChange = 0.0;
    for (int edge = 0; edge < 4; ++edge) {
        const int2 neighbor = clamp(center + offsets[edge], int2(0), limit);
        const float difference = depths.read(uint2(neighbor)) - depth;
        depthDrop += max(difference, 0.0);
        if (controls.x > 0.0) {
            const float3 next = normals.read(uint2(neighbor)).rgb * 2.0 - 1.0;
            // Give the crease to the shallower surface whose normal points more toward the bias.
            const float facing = smoothstep(-0.01, 0.01, dot(surface - next, float3(1.0)));
            const float visible = difference > -0.01 ? 1.0 : 0.0;
            normalChange += (1.0 - dot(surface, next)) * visible * facing;
        }
    }
    // The reference quantizes falling depth into half- and full-strength dark edges.
    const float depthEdge = floor(smoothstep(0.01, 0.02, depthDrop) * 2.0) * 0.5;
    const float strength = controls.y > 0.0 && depthEdge > 0.0
        ? 1.0 - controls.y * depthEdge : 1.0 + controls.x * step(0.1, normalChange);

    // The View compositor expects valid premultiplied coverage even where RGB is brightened.
    return float4(color.rgb * strength, min(color.a * strength, 1.0));
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
