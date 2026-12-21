/**
 * @file smaa.h
 * @brief D3D12 implementations of the three shared SMAA 1x Medium stages.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_SMAA_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_SMAA_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Match the Metal resolve while reusing the shared area and search atlas.
 * @see postprocess/pass/smaa-license.txt
 */
inline constexpr char kSmaaShader[] = R"hlsl(
Texture2D<float4> smaaLookup : register(t1);

/*
 * The reference algorithm searches from bottom to top. The texture rows and
 * raster coordinates use the native top-down convention.
 */
float2 SmaaTopDown(float2 uv) {
    return float2(uv.x, 1.0 - uv.y);
}

float4 SmaaColor(float2 uv) {
    return image.SampleLevel(linearClamp, SmaaTopDown(uv), 0);
}

float SmaaDelta(float4 first, float4 second) {
    const float4 difference = abs(first - second);
    /*
     * A black silhouette against transparent black only changes coverage.
     */
    return max(max(difference.r, difference.g), max(difference.b, difference.a));
}

float4 SmaaEdgesFragment(Varying input) : SV_Target {
    const float2 uv = SmaaTopDown(input.uv);
    const float2 x = float2(tint.x, 0);
    const float2 y = float2(0, tint.y);
    const float4 base = SmaaColor(uv);
    const float2 first = float2(SmaaDelta(base, SmaaColor(uv - x)),
                               SmaaDelta(base, SmaaColor(uv + y)));
    const float2 edges = step((float2)0.1, first);
    if (edges.x + edges.y == 0) {
        return 0;
    }
    /*
     * Suppress weak local transitions adjacent to a stronger silhouette.
     */
    float contrast = max(first.x, first.y);
    contrast = max(contrast, SmaaDelta(base, SmaaColor(uv + x)));
    contrast = max(contrast, SmaaDelta(base, SmaaColor(uv - y)));
    contrast = max(contrast, SmaaDelta(base, SmaaColor(uv - 2.0 * x)));
    contrast = max(contrast, SmaaDelta(base, SmaaColor(uv + 2.0 * y)));
    return float4(edges * step((float2)(contrast * 0.5), first), 0, 0);
}

float2 SmaaEdgeAt(float2 probe, float2 pixelStep) {
    return SmaaColor(probe * pixelStep).rg;
}

float SmaaSearchLength(float2 crossings, bool positive) {
    /*
     * The search table is point sampled and packed below the area band.
     */
    const float u = crossings.x * 0.5 + (positive ? 0.5 : 0.0);
    const float2 pixel = clamp(floor(float2(u, crossings.y) * float2(66, 33)),
                               (float2)0, float2(65, 32));
    return round(smaaLookup.Load(int3(int2(pixel) + int2(0, 80), 0)).r * 255.0);
}

float SmaaSearch(float2 probe, float2 pixelStep, bool horizontal, bool positive) {
    const float direction = positive ? 1.0 : -1.0;
    const float2 advance = horizontal ? float2(2.0 * direction, 0)
                                      : float2(0, 2.0 * direction);
    float2 crossings = 0;
    /*
     * Quarter-pixel probes gather surrounding binary edges with one bilinear
     * read. Medium quality bounds each run to eight probes.
     */
    [loop]
    for (int index = 0; index < 8; ++index) {
        const float2 edge = SmaaEdgeAt(probe, pixelStep);
        crossings = horizontal ? edge : edge.gr;
        probe += advance;
        if (crossings.y <= 0.8281 || crossings.x != 0.0) {
            break;
        }
    }
    /*
     * Undo the last stride and the sampling and lookup biases.
     */
    const float correction = SmaaSearchLength(crossings, horizontal ? positive : !positive)
                           - 3.25;
    return (horizontal ? probe.x : probe.y) + direction * correction;
}

float2 SmaaArea(float2 distance, float2 crossings) {
    const float2 pixel = 16.0 * floor(4.0 * crossings + 0.5) + sqrt(abs(distance));
    return smaaLookup.SampleLevel(linearClamp, (pixel + 0.5) / float2(80, 113), 0).rg;
}

float4 SmaaWeightsFragment(Varying input) : SV_Target {
    /*
     * Start from the actual pixel center to keep quarter-pixel search offsets
     * independent of the interpolated coordinates on odd-sized attachments.
     */
    const float2 pixelStep = tint.xy;
    const float2 p = floor(SmaaTopDown(input.uv) / pixelStep) + 0.5;
    const float2 e = SmaaEdgeAt(p, pixelStep);
    float4 weights = 0;
    if (e.g > 0) {
        const float leftEnd = SmaaSearch(p + float2(-0.25, 0.125), pixelStep, true, false);
        const float rightEnd = SmaaSearch(p + float2(1.25, 0.125), pixelStep, true, true);
        const float first = SmaaEdgeAt(float2(leftEnd, p.y + 0.25), pixelStep).r;
        const float last = SmaaEdgeAt(float2(rightEnd + 1.0, p.y + 0.25), pixelStep).r;
        weights.rg = SmaaArea(float2(leftEnd, rightEnd) - p.x, float2(first, last));
    }
    if (e.r > 0) {
        const float up = SmaaSearch(p + float2(-0.125, 0.25), pixelStep, false, true);
        const float down = SmaaSearch(p + float2(-0.125, -1.25), pixelStep, false, false);
        const float first = SmaaEdgeAt(float2(p.x - 0.25, up), pixelStep).g;
        const float last = SmaaEdgeAt(float2(p.x - 0.25, down - 1.0), pixelStep).g;
        weights.ba = SmaaArea(float2(up, down) - p.y, float2(first, last));
    }
    return weights;
}

float4 SmaaBlendFragment(Varying input) : SV_Target {
    const float2 pixelStep = tint.xy;
    const float2 uv = SmaaTopDown(input.uv);
    const float4 base = SmaaColor(uv);
    const float4 areas = smaaLookup.SampleLevel(linearClamp, input.uv, 0);
    const float below = smaaLookup.SampleLevel(
        linearClamp, SmaaTopDown(uv - float2(0, pixelStep.y)), 0).g;
    const float right = smaaLookup.SampleLevel(
        linearClamp, SmaaTopDown(uv + float2(pixelStep.x, 0)), 0).a;
    if (areas.r + areas.b + below + right < 1e-5) {
        return base;
    }
    const float x = right > areas.b ? right : -areas.b;
    const float y = below > areas.r ? -below : areas.r;
    /*
     * The lower row has a negative offset in the reference coordinates. On a tie
     * the vertical edge wins. Apply the reference's power-law color
     * interpolation around premultiplied coverage to preserve transparent edges.
     */
    const float2 direction = abs(x) > abs(y) ? float2(sign(x), 0) : float2(0, sign(y));
    const float4 neighbor = SmaaColor(uv + direction * pixelStep);
    const float weight = max(abs(x), abs(y));
    const float alpha = lerp(base.a, neighbor.a, weight);
    const float3 first = pow(max(base.rgb / max(base.a, 1e-8), 0), 2.2) * base.a;
    const float3 last = pow(max(neighbor.rgb / max(neighbor.a, 1e-8), 0), 2.2) * neighbor.a;
    const float3 mixed = lerp(first, last, weight) / max(alpha, 1e-8);
    return float4(pow(max(mixed, 0), 1.0 / 2.2) * alpha, alpha);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
