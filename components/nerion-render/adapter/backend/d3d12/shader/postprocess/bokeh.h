/**
 * @file bokeh.h
 * @brief Sample opaque device depth for inspection and camera-space depth of field.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_BOKEH_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_BOKEH_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Read single-sample device depth and apply the same 41-tap kernel as Metal.
 */
inline constexpr char kDepthEffectsShader[] = R"hlsl(
Texture2D<float> depthImage : register(t1);

float4 DepthPreviewFragment(Varying input) : SV_Target {
    const float raw = image.SampleLevel(pointClamp,input.uv,0).r;
    const float value = tint.x < 0.0 ? raw : tint.x*raw/(tint.y*(1.0-raw)+tint.x*raw);
    return float4((float3)value,1.0);
}

float4 BokehFragment(Varying input) : SV_Target {
    const float2 uv = input.uv;
    const float raw = depthImage.SampleLevel(pointClamp,uv,0);
    const float nearPlane = coverage.x;
    const float farPlane = coverage.y;
    const float distance = coverage.z != 0.0 ? lerp(nearPlane,farPlane,raw)
        : nearPlane*(farPlane/lerp(farPlane,nearPlane,raw));
    const float blur = clamp((tint.x-distance)*tint.y,-tint.z,tint.z);
    float4 sum = image.SampleLevel(linearClamp,uv,0);
    /*
     * Skip defocus taps at the focal plane. The symmetric kernel filters
     * premultiplied RGBA together so translucent edges retain coverage.
     */
    if (abs(blur)*coverage.w <= 0.0001) {
        return sum;
    }
    const float2 radius = blur*float2(1.0,-tint.w);
    const float2 axes[4] = {
        float2(0.0,0.4),float2(0.4,0.0),float2(0.29,0.29),float2(-0.29,0.29)
    };
    const float2 oblique[4] = {
        float2(0.15,0.37),float2(-0.15,0.37),float2(0.37,0.15),float2(-0.37,0.15)
    };
    for (int index = 0; index < 4; ++index) {
        const float2 a = axes[index]*radius;
        const float2 b = oblique[index]*radius;
        sum += image.SampleLevel(linearClamp,uv+a,0)+image.SampleLevel(linearClamp,uv-a,0);
        sum += image.SampleLevel(linearClamp,uv+b,0)+image.SampleLevel(linearClamp,uv-b,0);
        sum += image.SampleLevel(linearClamp,uv+b*0.9,0)+image.SampleLevel(linearClamp,uv-b*0.9,0);
        sum += image.SampleLevel(linearClamp,uv+a*0.7,0)+image.SampleLevel(linearClamp,uv-a*0.7,0);
        sum += image.SampleLevel(linearClamp,uv+a*0.4,0)+image.SampleLevel(linearClamp,uv-a*0.4,0);
    }
    return sum*(1.0/41.0);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
