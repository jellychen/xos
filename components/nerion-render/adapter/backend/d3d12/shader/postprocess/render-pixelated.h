/**
 * @file render-pixelated.h
 * @brief Low-resolution depth and normal edge resolve for the D3D12 backend.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_RENDER_PIXELATED_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_RENDER_PIXELATED_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Apply the Three.js r187 RenderPixelatedPass edge response. See three-license.txt.
 */
inline constexpr char kRenderPixelatedShader[] = R"hlsl(
Texture2D<float> pixelDepth : register(t1);
Texture2D<float4> pixelNormal : register(t10);

float4 RenderPixelatedFragment(Varying input) : SV_Target {
    uint width, height;
    image.GetDimensions(width,height);
    const int2 size = int2(width,height);
    const int2 limit = size-1;
    const int2 center = clamp(int2(input.uv*size),0,limit);
    const float4 color = image.Load(int3(center,0));
    if (tint.x == 0 && tint.y == 0) return color;

    const float depth = pixelDepth.Load(int3(center,0));
    const float3 surface = tint.x > 0 ? pixelNormal.Load(int3(center,0)).rgb*2-1 : 0;
    const int2 offsets[4] = {int2(1,0),int2(-1,0),int2(0,1),int2(0,-1)};
    float depthDrop = 0;
    float normalChange = 0;
    /*
     * Adjacent low-resolution texels are clamped to the viewport. Accumulate only
     * depth increases so dark edges stay on the surface closest to the camera.
     */
    [unroll]
    for (int edge = 0; edge < 4; ++edge) {
        const int3 neighbor = int3(clamp(center+offsets[edge],0,limit),0);
        const float difference = pixelDepth.Load(neighbor)-depth;
        depthDrop += max(difference,0);
        if (tint.x > 0) {
            const float3 next = pixelNormal.Load(neighbor).rgb*2-1;
            const float facing = smoothstep(-0.01,0.01,dot(surface-next,float3(1,1,1)));
            normalChange += (1-dot(surface,next))*(difference > -0.01 ? 1.0 : 0.0)*facing;
        }
    }
    const float depthEdge = floor(smoothstep(0.01,0.02,depthDrop)*2)*0.5;
    const float strength = tint.y > 0 && depthEdge > 0
        ? 1-tint.y*depthEdge : 1+tint.x*step(0.1,normalChange);
    return float4(color.rgb*strength,min(color.a*strength,1.0));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
