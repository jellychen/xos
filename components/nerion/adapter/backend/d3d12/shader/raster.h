/**
 * @file raster.h
 * @brief HLSL for mesh raster, rectangle batches, premultiplied View composition and output
 * transfer.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_RASTER_H
#define NXR_ADAPTER_D3D12_SHADER_RASTER_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Compile entry points independently. Scene transforms already use zero-to-one clip depth.
 */
inline constexpr char kRasterShader[] = R"hlsl(
cbuffer DrawParameters : register(b0) {
    column_major float4x4 transform;
    float4 tint;
    float4 coverage;
};
Texture2D image : register(t0);
SamplerState linearClamp : register(s0);
SamplerState pointClamp : register(s1);
SamplerState materialSampler : register(s2);

float2 TextureUv(float4 uv01, float4 uv23, float4 u, float4 v) {
    if (u.w < 0.0) return uv01.xy;
    float2 uv = u.w < 1.0 ? uv01.xy : u.w < 2.0 ? uv01.zw : u.w < 3.0 ? uv23.xy : uv23.zw;
    return float2(dot(u.xyz,float3(uv,1)),dot(v.xyz,float3(uv,1)));
}

struct Varying {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float eyeDepth : TEXCOORD7;
#ifdef NXR_ALPHA_HASH
    float3 hashPosition : TEXCOORD8;
#endif
};

Varying MeshVertex(float3 position : POSITION, float4 color : COLOR, float2 uv : TEXCOORD,
                   float2 uv1 : TEXCOORD1, float2 uv2 : TEXCOORD2, float2 uv3 : TEXCOORD3,
                   uint index : SV_VertexID) {
    Varying result;
    result.color = coverage.y > 0.0 ? color : 1.0;
#ifdef NXR_ALPHA_HASH
    result.hashPosition = position;
#endif
#ifdef NXR_DEFORM
    float3 normal = 0, tangent = 0;
    Deform(index,coverage.zw,position,normal,tangent,result.color);
#endif
    result.position = mul(transform, float4(position, 1));
    result.eyeDepth = result.position.w;
    result.uv = TextureUv(float4(uv,uv1),float4(uv2,uv3),baseUvX,baseUvY);
    return result;
}

Varying CanvasVertex(uint index : SV_VertexID, float4 bounds : POSITION, float4 color : COLOR) {
    Varying result;
    float2 corner = float2(index & 1, index >> 1);
    result.position = float4(bounds.xy + corner * bounds.zw, 0, 1);
    result.uv = 0;
    result.color = color;
    result.eyeDepth = 0;
#ifdef NXR_ALPHA_HASH
    result.hashPosition = 0;
#endif
    return result;
}

float4 SolidFragment(Varying input) : SV_Target {
    return float4(input.color.rgb * input.color.a, input.color.a);
}

Varying ScreenVertex(uint index : SV_VertexID) {
    Varying result;
    result.uv = float2((index << 1) & 2, index & 2);
    result.position = float4(result.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    result.color = 1;
    result.eyeDepth = 0;
#ifdef NXR_ALPHA_HASH
    result.hashPosition = 0;
#endif
    return result;
}

float4 CompositeFragment(Varying input) : SV_Target {
    float4 color = image.Sample(linearClamp, input.uv);
    float luminance = dot(color.rgb, float3(0.2126, 0.7152, 0.0722));
    color.rgb = lerp(color.rgb, luminance.xxx, tint.x);
    return color * tint.y;
}

float4 DownsampleFragment(Varying input) : SV_Target {
    /*
     * Each descriptor exposes just the preceding mip. Sampling its normalized pixel
     * centers preserves premultiplied alpha and also handles odd extents.
     */
    return image.SampleLevel(linearClamp,input.uv,0);
}

float3 Aces(float3 color) {
    const float3x3 inputMatrix = {0.59719,0.35458,0.04823, 0.07600,0.90834,0.01566,
                                  0.02840,0.13383,0.83777};
    const float3x3 outputMatrix = {1.60475,-0.53108,-0.07367, -0.10208,1.10813,-0.00605,
                                   -0.00327,-0.07276,1.07602};
    color = mul(inputMatrix, color / 0.6);
    return mul(outputMatrix,(color * (color + 0.0245786) - 0.000090537) /
                            (color * (0.983729 * color + 0.4329510) + 0.238081));
}

float3 Agx(float3 color) {
    const float3x3 to2020 = {0.6274,0.3293,0.0433, 0.0691,0.9195,0.0113, 0.0164,0.088,0.8956};
    const float3x3 inset = {0.85662715,0.09512124,0.04825161, 0.13731897,0.76124199,0.10143904,
                             0.11189821,0.07679942,0.81130237};
    const float3x3 outset = {1.12710058,-0.11060664,-0.01649394, -0.14132976,1.15782370,-0.01649394,
                             -0.14132976,-0.11060664,1.25193641};
    const float3x3 toSrgb = {1.6605,-0.5876,-0.0728, -0.1246,1.1329,-0.0083, -0.0182,-0.1006,1.1187};
    float3 x = saturate((log2(max(mul(inset,mul(to2020,color)),1e-10)) + 12.47393) / 16.5);
    float3 x2 = x*x;
    float3 y = x2*x2*(15.5*x2-40.14*x+31.96) + x2*(0.4298-6.868*x)+0.1191*x-0.00232;
    return mul(toSrgb,pow(max(mul(outset,y),0),2.2));
}

float3 Neutral(float3 color) {
    float x = min(color.r,min(color.g,color.b));
    color -= x < 0.08 ? x - 6.25*x*x : 0.04;
    float peak = max(color.r,max(color.g,color.b));
    if (peak < 0.76) return color;
    float compressed = 1 - 0.24*0.24/(peak + 0.24 - 0.76);
    color *= compressed / peak;
    return lerp(color,compressed.xxx,1 - 1/(0.15*(peak-compressed)+1));
}

float4 OutputColor(float4 color, float4 encoding) {
    if (color.a <= 0) return 0;
    float3 rgb = max(color.rgb / color.a, 0);
    if (encoding.w > 0) {
        rgb = lerp(rgb/12.92,pow((rgb+0.055)/1.055,2.4),step(0.04045,rgb));
    } else {
        if (encoding.y > 0 && encoding.y < 7) rgb *= encoding.x;
        if (encoding.y == 1) rgb = Aces(rgb);
        if (encoding.y == 2) rgb /= 1+rgb;
        if (encoding.y == 4) {
            rgb = max(rgb-0.004,0);
            rgb = pow(rgb*(6.2*rgb+0.5)/(rgb*(6.2*rgb+1.7)+0.06),2.2);
        }
        if (encoding.y == 5) rgb = Agx(rgb);
        if (encoding.y == 6) rgb = Neutral(rgb);
        rgb = saturate(rgb);
        if (encoding.z > 0) rgb = lerp(12.92*rgb,1.055*pow(rgb,1.0/2.4)-0.055,step(0.0031308,rgb));
    }
    return float4(rgb*color.a,color.a);
}

float4 SceneOutput(float4 color) {
    /*
     * The negative height flag also identifies a display-space MSAA resolve. Reuse the
     * View's transfer settings so the per-draw signature remains within 64 DWORDs.
     */
    if (fogRange.w >= 0) return color;
    const float curve = fogColor.w == -2 ? 1 : fogColor.w == -1 ? 6 : 0;
    return OutputColor(color,float4(fogDepth.x,curve,1,0));
}

/*
 * A replace draw deposits the whole RGB in each selected sample. Only blending
 * premultiplies RGB. Preserve source alpha for the hardware sample mask in both cases.
 */
float4 CoverageColor(float3 rgb, float alpha, float4 position, float eyeDepth, bool noFog) {
    const float storedAlpha = rasterCoverage.y > 0.0 ? alpha : 1.0;
    const float4 value = SceneOutput(float4(rgb * storedAlpha, storedAlpha));
    return float4(ApplySceneFog(value, position, eyeDepth, noFog).rgb, alpha);
}

/*
 * Keep the source mesh coordinates for the stochastic test. Morph and skin
 * change the rasterized silhouette without moving the noise grid relative to the mesh.
 */
float4 MeshColor(float4 texel, Varying input, float clipCoverage) {
    const float cutoff = coverage.x;
    const float3 rgb = texel.rgb * tint.rgb;
    const bool noFog = baseUvY.w > 0.0;
#ifdef NXR_ALPHA_HASH
    {
        float alpha = texel.a * tint.a * clipCoverage;
        if (rasterCoverage.x > 0.0) {
            alpha = AlphaCoverage(alpha, cutoff);
        } else {
            clip(alpha - cutoff);
        }
        clip(alpha - AlphaHashThreshold(input.hashPosition));
        const float storedAlpha = rasterCoverage.y > 0.0 ? alpha : 1.0;
        return CoverageColor(rgb, storedAlpha, input.position, input.eyeDepth, noFog);
    }
#else
    if (rasterCoverage.x > 0.0) {
        const float alpha = AlphaCoverage(
            tint.a * clipCoverage * (cutoff == -1.0 ? 1.0 : texel.a), cutoff);
        clip(alpha > 0.0 ? 1.0 : -1.0);
        return CoverageColor(rgb, alpha, input.position, input.eyeDepth, noFog);
    }
    if (cutoff > 0.0) {
        clip(texel.a - cutoff);
    }
    const float alpha = cutoff < -1.0 ? texel.a * tint.a : tint.a;
    return ApplySceneFog(
        SceneOutput(float4(rgb * alpha, alpha)), input.position, input.eyeDepth, noFog);
#endif
}

float4 MeshFragment(Varying input) : SV_Target {
    return MeshColor(input.color, input, SceneClipCoverage(input.position));
}

float4 MappedFragment(Varying input) : SV_Target {
    const float clipCoverage = SceneClipCoverage(input.position);
    return MeshColor(image.Sample(materialSampler,input.uv) * input.color, input, clipCoverage);
}

float4 OutputFragment(Varying input) : SV_Target {
    return OutputColor(image.Sample(pointClamp, input.uv), tint);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
