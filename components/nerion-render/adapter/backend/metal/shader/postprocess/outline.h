/**
 * @file outline.h
 * @brief Metal shaders for Three.js OutlinePass. See postprocess/pass/three-license.txt.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_OUTLINE_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_OUTLINE_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Convert two native depths to a mask, then detect, filter and blend its outline.
 */
inline constexpr auto metalOutline = R"msl(
fragment float4 OutlineMaskFragment(Varying input [[stage_in]],
    depth2d<float> selected [[texture(0)]], depth2d<float> occluder [[texture(1)]],
    texture2d<float> silhouette [[texture(2)]]) {
    // Both native depths use the same centered projection and increasing distance.
    int2 size = int2(silhouette.get_width(), silhouette.get_height());
    uint2 cell = uint2(clamp(int2(input.uv * float2(size)), int2(0), size - 1));
    float outside = silhouette.read(cell).r;
    float hidden = outside > 0.5 || selected.read(cell) > occluder.read(cell) ? 1.0 : 0.0;
    return float4(outside, hidden, 1.0, 1.0);
}

fragment float4 OutlineFragment(Varying input [[stage_in]],
    texture2d<float> image0 [[texture(0)]], texture2d<float> image1 [[texture(1)]],
    texture2d<float> image2 [[texture(2)]], texture2d<float> image3 [[texture(3)]],
    texture2d<float> image4 [[texture(4)]], sampler patternSampler [[sampler(0)]],
    constant float4* controls [[buffer(0)]]) {
    constexpr sampler linear(address::clamp_to_edge, filter::linear);
    float4 info = controls[0];
    int stage = int(info.x);
    float2 uv = input.uv;

    if (stage == 5) {
        float outside = 1.0 - image0.sample(linear, uv, level(0.0)).a;
        float edge = 0.0;
        // Test the Sobel neighborhood at each radius so a wide outline still reaches
        // thin silhouettes. Solid interiors need no further mask reads.
        if (outside > 0.0) {
            for (float ring = 1.0; ring <= ceil(info.w); ring += 1.0) {
                float2 step = min(ring, info.w) * info.yz;
                float2 dx = float2(step.x, 0.0);
                float2 dy = float2(0.0, step.y);
                float nw = image0.sample(linear, uv - dx - dy, level(0.0)).a;
                float ne = image0.sample(linear, uv + dx - dy, level(0.0)).a;
                float sw = image0.sample(linear, uv - dx + dy, level(0.0)).a;
                float se = image0.sample(linear, uv + dx + dy, level(0.0)).a;
                float2 gradient = float2(
                    ne + se - nw - sw + 2.0 * (image0.sample(linear, uv + dx, level(0.0)).a - image0.sample(linear, uv - dx, level(0.0)).a),
                    sw + se - nw - ne + 2.0 * (image0.sample(linear, uv + dy, level(0.0)).a - image0.sample(linear, uv - dy, level(0.0)).a));
                edge = max(edge, min(1.0, length(gradient) * 0.25));
                if (edge >= 1.0) {
                    break;
                }
            }
        }
        float alpha = edge * outside * controls[1].a;
        return float4(controls[1].rgb * alpha, alpha);
    }
    if (stage == 1) {
        return image0.sample(linear, uv);
    }

    if (stage == 2) {
        float2 dx(info.y, 0.0);
        float2 dy(0.0, info.z);
        float2 right = image0.sample(linear, uv + dx).rg;
        float2 left = image0.sample(linear, uv - dx).rg;
        float2 above = image0.sample(linear, uv + dy).rg;
        float2 below = image0.sample(linear, uv - dy).rg;
        float edge = length(float2(right.r - left.r, above.r - below.r) * 0.5);
        // Classify the edge using the most visible of its four neighbors.
        float visibility = min(min(right.g, left.g), min(above.g, below.g));
        float3 color = 1.0 - visibility > 0.001 ? controls[1].rgb : controls[2].rgb;
        return float4(color, 1.0) * edge;
    }

    if (stage == 3) {
        // sigma = radius / 2. The normalized weights of the four pairs are constant.
        constexpr float weights[] = {0.882496903, 0.606530660, 0.324652467, 0.135335283};
        float4 sum = image0.sample(linear, uv);
        float2 offset = info.yz;
        for (int pair = 0; pair < 4; ++pair) {
            sum += (image0.sample(linear, uv + offset) + image0.sample(linear, uv - offset)) *
                weights[pair];
            offset += info.yz;
        }
        return sum / 4.89803063;
    }

    float4 beauty = image0.sample(linear, uv);
    float2 mask = image1.sample(linear, uv).rg;
    float4 line = float4(0.0);
    if (info.y > 0.0) {
        float4 edge = image2.sample(linear, uv);
        if (info.z > 0.0) {
            edge += image3.sample(linear, uv) * info.z;
        }
        line = info.y * mask.r * edge;
    }
    if (info.w > 0.0) {
        float visibility = mask.g < 1.0 ? 1.0 : 0.5;
        line += visibility * (1.0 - mask.r) * (1.0 - image4.sample(patternSampler, uv * 6.0).r);
    }
    // Match the reference's additive blend factors and preserve valid View coverage in HDR.
    return float4(beauty.rgb + line.rgb * line.a, min(beauty.a + line.a, 1.0));
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
