/**
 * @file normal.h
 * @brief D3D12 camera-space mesh normals for materials and screen-space guides.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_NORMAL_H
#define NXR_ADAPTER_D3D12_SHADER_NORMAL_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Reuse the skinned forward vertex layout and encode material normals as premultiplied RGB.
 */
inline constexpr char kNormalShader[] = R"hlsl(
float3 GuideNormal(LitVarying input, float face) {
    /*
     * Missing vertex normals and flat materials derive their normal from the triangle.
     * Screen Y increases downward, so negate the second derivative before crossing.
     */
    if (materialRaster.y > 0 || dot(input.normal,input.normal) <= 1e-20)
        return Unit(cross(ddx(input.world),-ddy(input.world)));
    return Unit(input.normal)*face;
}

/*
 * Normal materials resolve their encoded normal at full strength per covered sample.
 */
float4 EncodeViewNormal(float3 normal, float clipCoverage) {
    const float alpha = materialRaster.x * clipCoverage;
    const float3 encoded = Unit(mul(worldToView,float4(normal,0)).xyz)*0.5+0.5;
    const float storedAlpha = rasterCoverage.x > 0.0 && rasterCoverage.y == 0.0 ? 1.0 : alpha;
    return float4(encoded * storedAlpha, alpha);
}

float4 NormalFragment(LitVarying input, bool front : SV_IsFrontFace) : SV_Target {
    const float clipCoverage = SceneClipCoverage(input.position);
    const float face = front == (materialRaster.z == 0) ? 1.0 : -1.0;
    return EncodeViewNormal(GuideNormal(input,face), clipCoverage);
}

float4 NormalMappedFragment(LitVarying input, bool front : SV_IsFrontFace) : SV_Target {
    const float clipCoverage = SceneClipCoverage(input.position);
    const float face = front == (materialRaster.z == 0) ? 1.0 : -1.0;
    const float2 uv = MaterialUv(input,0);
    const float3 mapped = image.Sample(materialSampler,uv).xyz*2-1;
    return EncodeViewNormal(ApplyNormalMap(input,GuideNormal(input,face),face,uv,mapped), clipCoverage);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
