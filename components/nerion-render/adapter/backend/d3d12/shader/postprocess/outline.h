/**
 * @file outline.h
 * @brief Native D3D12 outline masks and contours. See postprocess/pass/three-license.txt.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_OUTLINE_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_OUTLINE_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Match Metal's selected depth comparison, filters and premultiplied overlay.
 */
inline constexpr char kOutlineShader[] = R"hlsl(
cbuffer OutlineParameters : register(b0) {
    float4 outlineInfo;
    float4 visibleColor;
    float4 hiddenColor;
};

Texture2D image : register(t0);
Texture2D image1 : register(t1);
Texture2D image2 : register(t10);
Texture2D image3 : register(t11);
Texture2D image4 : register(t20);
SamplerState linearClamp : register(s0);
SamplerState pointClamp : register(s1);
SamplerState materialSampler : register(s2);

/*
 * The register order matches the shared fullscreen vertex entry point.
 */
struct OutlineVarying {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float eyeDepth : TEXCOORD7;
};

float4 OutlineMaskFragment(OutlineVarying input) : SV_Target {
    /*
     * All three inputs share the same extent and projection. Read their exact
     * pixel centers so filtered depth cannot turn a visible edge into a hidden one.
     */
    const int3 pixel = int3(int2(input.position.xy),0);
    const float outside = image2.Load(pixel).r;
    const float selectedDepth = image.SampleLevel(pointClamp,input.uv,0).r;
    const float occludingDepth = image1.SampleLevel(pointClamp,input.uv,0).r;
    const float hidden = outside > 0.5 || selectedDepth > occludingDepth ? 1.0 : 0.0;
    return float4(outside,hidden,1.0,1.0);
}

float4 OutlineFragment(OutlineVarying input) : SV_Target {
    const float4 info = outlineInfo;
    const float4 visible = visibleColor;
    const float4 hidden = hiddenColor;
    int stage = int(info.x);
    float2 uv = input.uv;

    if (stage == 5) {
        float outside = 1.0 - image.SampleLevel(linearClamp, uv, 0).a;
        float edge = 0.0;
        /*
         * Test the Sobel neighborhood at each radius so a wide outline still reaches
         * thin silhouettes. Solid interiors need no further mask reads.
         */
        if (outside > 0.0) {
            for (float ring = 1.0; ring <= ceil(info.w); ring += 1.0) {
                float2 stepSize = min(ring, info.w) * info.yz;
                float2 dx = float2(stepSize.x, 0.0);
                float2 dy = float2(0.0, stepSize.y);
                float nw = image.SampleLevel(linearClamp, uv - dx - dy, 0).a;
                float ne = image.SampleLevel(linearClamp, uv + dx - dy, 0).a;
                float sw = image.SampleLevel(linearClamp, uv - dx + dy, 0).a;
                float se = image.SampleLevel(linearClamp, uv + dx + dy, 0).a;
                const float east = image.SampleLevel(linearClamp, uv + dx, 0).a;
                const float west = image.SampleLevel(linearClamp, uv - dx, 0).a;
                const float south = image.SampleLevel(linearClamp, uv + dy, 0).a;
                const float north = image.SampleLevel(linearClamp, uv - dy, 0).a;
                const float2 gradient = float2(
                    ne + se - nw - sw + 2.0 * (east - west),
                    sw + se - nw - ne + 2.0 * (south - north));
                edge = max(edge, min(1.0, length(gradient) * 0.25));
                if (edge >= 1.0) {
                    break;
                }
            }
        }
        float alpha = edge * outside * visible.a;
        return float4(visible.rgb * alpha, alpha);
    }
    if (stage == 1) {
        return image.SampleLevel(linearClamp, uv, 0);
    }

    if (stage == 2) {
        float2 dx = float2(info.y, 0.0);
        float2 dy = float2(0.0, info.z);
        float2 right = image.SampleLevel(linearClamp, uv + dx, 0).rg;
        float2 left = image.SampleLevel(linearClamp, uv - dx, 0).rg;
        float2 above = image.SampleLevel(linearClamp, uv + dy, 0).rg;
        float2 below = image.SampleLevel(linearClamp, uv - dy, 0).rg;
        float edge = length(float2(right.r - left.r, above.r - below.r) * 0.5);
        /*
         * Classify the edge using the most visible of its four neighbors.
         */
        float visibility = min(min(right.g, left.g), min(above.g, below.g));
        const float3 color = lerp(hidden.rgb, visible.rgb, step(0.001, 1.0 - visibility));
        return float4(color, 1.0) * edge;
    }

    if (stage == 3) {
        /*
         * sigma = radius / 2. The normalized weights of the four pairs are constant.
         */
        const float weights[4] = {0.882496903, 0.606530660, 0.324652467, 0.135335283};
        float4 sum = image.SampleLevel(linearClamp, uv, 0);
        float2 offset = info.yz;
        for (int pair = 0; pair < 4; ++pair) {
            sum += (image.SampleLevel(linearClamp, uv + offset, 0) + image.SampleLevel(linearClamp, uv - offset, 0)) *
                weights[pair];
            offset += info.yz;
        }
        return sum / 4.89803063;
    }

    float4 beauty = image.SampleLevel(linearClamp, uv, 0);
    float2 mask = image1.SampleLevel(linearClamp, uv, 0).rg;
    float4 contour = (float4)0.0;
    if (info.y > 0.0) {
        float4 edge = image2.SampleLevel(linearClamp, uv, 0);
        if (info.z > 0.0) {
            edge += image3.SampleLevel(linearClamp, uv, 0) * info.z;
        }
        contour = info.y * mask.r * edge;
    }
    if (info.w > 0.0) {
        float visibility = mask.g < 1.0 ? 1.0 : 0.5;
        contour += visibility * (1.0 - mask.r) * (1.0 - image4.Sample(materialSampler, uv * 6.0).r);
    }
    /*
     * Match the reference's additive blend factors and preserve valid View coverage in HDR.
     */
    return float4(beauty.rgb + contour.rgb * contour.a, min(beauty.a + contour.a, 1.0));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
