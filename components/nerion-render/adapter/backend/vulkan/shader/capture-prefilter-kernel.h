/**
 * @file capture-prefilter-kernel.h
 * @brief Vulkan capture prefilter kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_CAPTURE_PREFILTER_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_CAPTURE_PREFILTER_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Backend-independent ray projection and prefilter math used by fullscreen shaders.
 */
inline constexpr auto kVulkanCapturePrefilterKernel = R"glsl(
#ifndef NXR_RENDER_CAPTURE_LOOP
#define NXR_RENDER_CAPTURE_LOOP
#endif

float3 NxrCaptureDirection(int face, float2 uv) {
    float2 p = uv * 2.0 - 1.0;
    if (face == 0) return float3(1.0, -p.y, -p.x);
    if (face == 1) return float3(-1.0, -p.y, p.x);
    if (face == 2) return float3(p.x, 1.0, p.y);
    if (face == 3) return float3(p.x, -1.0, -p.y);
    if (face == 4) return float3(p.x, -p.y, 1.0);
    return float3(-p.x, -p.y, -1.0);
}

float3 NxrCaptureProject(float3 ray) {
    float3 a = abs(ray);
    if (a.x >= a.y && a.x >= a.z) {
        bool positive = ray.x >= 0.0;
        float2 uv = float2(positive ? -ray.z : ray.z, -ray.y) * (0.5 / a.x) + 0.5;
        return float3(uv, positive ? 0.0 : 1.0);
    }
    if (a.y >= a.z) {
        bool positive = ray.y >= 0.0;
        float2 uv = float2(ray.x, positive ? ray.z : -ray.z) * (0.5 / a.y) + 0.5;
        return float3(uv, positive ? 2.0 : 3.0);
    }
    bool positive = ray.z >= 0.0;
    float2 uv = float2(positive ? ray.x : -ray.x, -ray.y) * (0.5 / a.z) + 0.5;
    return float3(uv, positive ? 4.0 : 5.0);
}

float2 NxrCaptureTile(float face) {
    float row = floor(face / 3.0);
    return float2(face - 3.0 * row, row);
}

// The rendered camera has right-handed columns. Sampling the atlas also needs to account
// for the native row origin, before the pyramid normalizes it for every backend.
float3 NxrRawCapture(NXR_RENDER_SOURCE, float3 ray, float faceSize, float2 extent) {
    float3 location = NxrCaptureProject(ray);
    location.x = 1.0 - location.x;
    float2 uv = (NxrCaptureTile(location.z) * (faceSize + 2.0) +
                  1.0 + location.xy * faceSize) / extent;
    return NXR_RENDER_READ(NXR_RENDER_NATIVE_CAPTURE_UV(uv));
}

// Source mips retain one texel from beyond each face for sampling across cube seams.
float3 NxrPyramidSample(NXR_RENDER_SOURCE, float3 location, int level, int base, float2 extent) {
    int size = base >> level;
    int top = 2 * (2 * base - 2 * size + 2 * level);
    float2 pixel = float2(0.0, float(top)) + NxrCaptureTile(location.z) * float(size + 2) +
                   1.0 + location.xy * float(size);
    return NXR_RENDER_READ(pixel / extent);
}

float3 NxrSharpPrefilter(NXR_RENDER_SOURCE, float3 n, float alpha, int base, int last, float2 extent) {
    float3 up = abs(n.z) < 0.999 ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 tangent = normalize(cross(up, n));
    float3 bitangent = cross(n, tangent);
    float alpha2 = alpha * alpha;
    // A small source cannot resolve the same angular detail as a full-resolution probe.
    uint samples = base <= 32 ? 64u : 256u;
    float lodBias = log2(float(base)) + 0.5 * log2(6.0 / (float(samples) * alpha2)) + 0.5;
    float3 sum = float3(0, 0, 0);
    float weight = 0.0;
    NXR_RENDER_CAPTURE_LOOP
    for (uint i = 0u; i < samples; ++i) {
        // Reverse the eight Hammersley index bits to stratify the sample azimuth.
        uint polar = ((i & 0x55u) << 1u) | ((i & 0xaau) >> 1u);
        polar = ((polar & 0x33u) << 2u) | ((polar & 0xccu) >> 2u);
        polar = ((polar & 0x0fu) << 4u) | ((polar & 0xf0u) >> 4u);
        float azimuth = float(polar) * (6.283185307179586 / 256.0);
        float x = float(i) / float(samples);
        float inverse = 1.0 / (1.0 - x + alpha2 * x);
        float cosine = (1.0 - x - alpha2 * x) * inverse;
        if (cosine > 0.0) {
            float sine = 2.0 * alpha * sqrt(x * (1.0 - x)) * inverse;
            float3 ray = n * cosine +
                (tangent * cos(azimuth) + bitangent * sin(azimuth)) * sine;
            float3 location = NxrCaptureProject(ray);
            float mip = clamp(log2(alpha2 * inverse) + lodBias, 0.0, float(last));
            int from = int(mip);
            float3 a = NxrPyramidSample(NXR_RENDER_IMAGE, location, from, base, extent);
            if (mip > float(from)) {
                float3 b = NxrPyramidSample(NXR_RENDER_IMAGE, location, from + 1, base, extent);
                a = mix(a, b, mip - float(from));
            }
            sum += a * cosine;
            weight += cosine;
        }
    }
    return sum / max(weight, 1e-6);
}

// Opposing faces share one cosine magnitude. Reverse U on Y and V on X and Z
// to fetch only the hemisphere that contributes to the current lobe.
float4 NxrBroadTexel(NXR_RENDER_SOURCE, int face, int2 grid, int top, float cosine,
                     float solidAngle, float alpha2) {
    const int stride = 18;
    bool opposite = cosine < 0.0;
    int tile = face * 2 + int(opposite);
    int u = opposite && face == 1 ? 15 - grid.x : grid.x;
    int v = opposite && face != 1 ? 15 - grid.y : grid.y;
    int2 pixel = int2((tile % 3) * stride + u + 1,
                      top + (tile / 3) * stride + v + 1);
    float facing = abs(cosine);
    float d = 1.0 + alpha2 + (alpha2 - 1.0) * facing;
    float weight = facing * solidAngle / (d * d);
    return float4(NXR_RENDER_FETCH(pixel) * weight, weight);
}

// For broad lobes integrate the 16-pixel cube. A texel at the same local coordinate
// on each axis has the same length and solid angle, so compute both once for all six faces.
// At maximum roughness this kernel converges to Lambert irradiance divided by pi.
float3 NxrBroadPrefilter(NXR_RENDER_SOURCE, float3 n, float alpha2, int base, int last) {
    float4 sum = float4(0, 0, 0, 0);
    int top = 2 * (2 * base - 32 + 2 * last);
    NXR_RENDER_CAPTURE_LOOP
    for (int y = 0; y < 16; ++y) {
        NXR_RENDER_CAPTURE_LOOP
        for (int x = 0; x < 16; ++x) {
            int2 grid = int2(x, y);
            float2 uv = (float2(grid) + 0.5) / 8.0 - 1.0;
            float invLength = inversesqrt(1.0 + dot(uv, uv));
            float solidAngle = invLength * invLength * invLength;
            float cx = dot(n, float3(1.0, -uv.y, -uv.x)) * invLength;
            float cy = dot(n, float3(uv.x, 1.0, uv.y)) * invLength;
            float cz = dot(n, float3(uv.x, -uv.y, 1.0)) * invLength;
            sum += NxrBroadTexel(NXR_RENDER_IMAGE, 0, grid, top, cx, solidAngle, alpha2);
            sum += NxrBroadTexel(NXR_RENDER_IMAGE, 1, grid, top, cy, solidAngle, alpha2);
            sum += NxrBroadTexel(NXR_RENDER_IMAGE, 2, grid, top, cz, solidAngle, alpha2);
        }
    }
    return sum.xyz / max(sum.w, 1e-6);
}

float4 NxrFilterCapture(NXR_RENDER_SOURCE, int2 pixel, float4 inputInfo,
                        float4 outputInfo, float4 layoutInfo) {
    const bool bake = NXR_RENDER_FILTER_ENVIRONMENT != 0;
    int base = int(outputInfo.z);
    int levels = int(outputInfo.w);
    int level = 0;
    int size = base;
    int endLevel = levels;
    if (bake) {
        // Write the finished radiance into the same folded layout as CPU-baked environments.
        // Keep the source pyramid stacked so each integration lookup can use its row directly.
        int lower = 2 * (base + 2);
        if (pixel.y < lower) {
            endLevel = 1;
        } else {
            pixel.y -= lower;
            int split = 3 * (base / 2 + 2);
            if (pixel.x < split) {
                level = 1;
                endLevel = 2;
            } else {
                pixel.x -= split;
                level = 2;
            }
        }
    }
    // Stop at the end of the selected column and leave its unused area transparent.
    NXR_RENDER_CAPTURE_LOOP
    for (; level < endLevel; ++level) {
        size = max(base >> level, bake ? 8 : 16);
        int height = 2 * (size + 2);
        if (pixel.y < height) break;
        pixel.y -= height;
    }
    int stride = size + 2;
    if (level >= endLevel || pixel.x >= 3 * stride) return float4(0, 0, 0, 0);
    int face = 3 * (pixel.y / stride) + pixel.x / stride;
    float2 grid = (float2(pixel % stride) - 0.5) / float(size);
    float3 ray = NxrCaptureDirection(face, grid);
    if (!bake) {
        float rawFace = layoutInfo.z;
        int taps = min(8, max(1, int(ceil(rawFace / (2.0 * float(size))))));
        if (taps == 1) {
            return float4(NxrRawCapture(NXR_RENDER_IMAGE, ray, rawFace, inputInfo.xy), 1);
        }
        float3 radiance = float3(0, 0, 0);
        // Each linear lookup covers up to four input texels. Place these centers within the
        // output texel's footprint and use the neighboring face whenever a tap crosses an edge.
        NXR_RENDER_CAPTURE_LOOP
        for (int y = 0; y < taps; ++y) {
            NXR_RENDER_CAPTURE_LOOP
            for (int x = 0; x < taps; ++x) {
                float2 offset = ((float2(x, y) + 0.5) / float(taps) - 0.5) / float(size);
                radiance += NxrRawCapture(NXR_RENDER_IMAGE, NxrCaptureDirection(face, grid + offset),
                                         rawFace, inputInfo.xy);
            }
        }
        return float4(radiance / float(taps * taps), 1);
    }
    int sourceBase = int(layoutInfo.x);
    int last = int(layoutInfo.y);
    if (level == 0) {
        return float4(NxrPyramidSample(NXR_RENDER_IMAGE, NxrCaptureProject(ray),
                                     0, sourceBase, inputInfo.xy), 1);
    }
    // A fused multiply-add may put the last band's radicand just below zero.
    float roughness = 1.0 - sqrt(max(0.0, 1.0 - float(level) / float(levels - 1)));
    float alpha = roughness * roughness;
    float3 n = normalize(ray);
    if (level <= levels - 4) {
        return float4(NxrSharpPrefilter(NXR_RENDER_IMAGE, n, alpha, sourceBase, last, inputInfo.xy), 1);
    }
    return float4(NxrBroadPrefilter(NXR_RENDER_IMAGE, n, alpha * alpha, sourceBase, last), 1);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_CAPTURE_PREFILTER_KERNEL_H
