/**
 * @file rect-area-shading.h
 * @brief Metal rect area shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_RECT_AREA_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_RECT_AREA_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate and sample the matrix fit shared by PBR and clearcoat.
 */
inline constexpr auto kMetalRectAreaShading = R"metal(
// GLSL and Metal construct matrices from columns. Native HLSL supplies its own conversion
// and an explicit matrix product so that every backend integrates the same oriented polygon.
#ifndef NXR_RENDER_AREA_MATRIX
#define NXR_RENDER_AREA_MATRIX(x,y,z) float3x3(x,y,z)
#define NXR_RENDER_AREA_TRANSFORM(matrix,vector) ((matrix) * (vector))
#endif

// Real-Time Polygonal-Light Shading with Linearly Transformed Cosines.
// Heitz, Dupuy, Hill and Neubelt, ACM Transactions on Graphics 35(4), 2016.
struct NxrAreaFit {
    float4 transform;
    float2 fresnel;
};

NxrAreaFit NxrSampleAreaFit(NXR_RENDER_AREA_PARAMETERS float roughness, float cosineView) {
    // The fit is sampled at texel centers in roughness and sqrt(1 - n·v).
    float2 coordinate = float2(clamp(roughness, 0.0, 1.0),
                              sqrt(1.0 - clamp(cosineView, 0.0, 1.0))) * 63.0;
    int2 first = int2(coordinate);
    int2 last = min(first + int2(1, 1), int2(63, 63));
    float2 fraction = coordinate - float2(first);
    int a = first.y * 64 + first.x;
    int b = first.y * 64 + last.x;
    int c = last.y * 64 + first.x;
    int d = last.y * 64 + last.x;
    NxrAreaFit fit;
    fit.transform = mix(
        mix(NxrAreaMatrix(NXR_RENDER_AREA_ARGUMENTS a), NxrAreaMatrix(NXR_RENDER_AREA_ARGUMENTS b), fraction.x),
        mix(NxrAreaMatrix(NXR_RENDER_AREA_ARGUMENTS c), NxrAreaMatrix(NXR_RENDER_AREA_ARGUMENTS d), fraction.x),
        fraction.y);
    fit.fresnel = mix(
        mix(NxrAreaFresnel(NXR_RENDER_AREA_ARGUMENTS a), NxrAreaFresnel(NXR_RENDER_AREA_ARGUMENTS b), fraction.x),
        mix(NxrAreaFresnel(NXR_RENDER_AREA_ARGUMENTS c), NxrAreaFresnel(NXR_RENDER_AREA_ARGUMENTS d), fraction.x),
        fraction.y);
    return fit;
}

/*
 * Reflection and refraction sample the same LTC matrix for punctual lights.
 * Round the filter weights to eight fractional bits and the filtered matrix
 * to half precision. Polygon lights retain their separate Fresnel fit.
 */
float4 NxrDiskTransform(constant uint* areaWords, float width, float horizon) {
    float2 p = rint(saturate(float2(width, horizon)) * (63 * 256)) / 256.0f;
    int2 cell = min(int2(p), int2(62));
    int i = cell.x + 64 * cell.y;
    float2 f = p - float2(cell);
    float4 a = mix(NxrAreaMatrix(areaWords, i), NxrAreaMatrix(areaWords, i + 1), f.x);
    float4 b = mix(NxrAreaMatrix(areaWords, i + 64), NxrAreaMatrix(areaWords, i + 65), f.x);
    return float4(half4(mix(a, b, f.y)));
}

/*
 * Evaluate the second sphere crossing once per fragment. The entry
 * direction goes through the two-channel normal buffer first. Preserve
 * exact poles to avoid introducing an arbitrary azimuth at normal incidence.
 */
float4 NxrExitFit(constant uint* areaWords, float3 n, float3 view, float ior, float width,
                  thread float3& outward, thread float3& tangent) {
    if (abs(n.z) < 1.0f) {
        float2 oct = n.xy / dot(abs(n), float3(1));
        if (n.z < 0) {
            oct = (1.0f - abs(oct.yx)) * select(float2(-1), float2(1), oct >= 0.0f);
        }
        float2 xy = rint((oct + 1.0f) * 32767.5f) * (2.0f / 65535.0f) - 1.0f;
        float z = 1.0f - dot(abs(xy), float2(1));
        n = normalize(float3(xy - sign(xy) * max(-z, 0.0f), z));
    }
    float t = saturate(1.0f - width * width);
    float3 ray = mix(-n, refract(-view, n, 1.0f / max(ior, 1e-5f)), t * (sqrt(t) + 1.0f - t));
    float3 path = dot(ray, ray) > 1e-20f ? normalize(ray) : -n;
    outward = normalize(reflect(n, path));
    float3 axis = view - outward * dot(view, outward);
    tangent = axis * rsqrt(max(dot(axis, axis), 1e-12f));
    float cosine = saturate(dot(-n, path));
    float exitCos = sqrt(saturate(1.0f - ior * ior * (1.0f - cosine * cosine)));

    return NxrDiskTransform(areaWords, width, sqrt(1.0f - exitCos));
}

/*
 * The small-disk limit of the clipped sphere integral uses a 64-sample
 * positive cosine. Interpolate the two half values across the transformed
 * horizon and limit the projected density to a one-milliradian disk.
 */
float NxrDiskResponse(float4 m, float x, float z) {
    float2 q = m.xy * x + m.zw * z;
    float inv = rsqrt(max(dot(q, q) + max(0.0f, 1.0f - x * x - z * z), 1e-20f));
    float density = abs(m.x * m.w - m.y * m.z) * inv * inv * inv;
    float u = rint(saturate(0.5f + 0.5f * q.y * inv) * (63 * 256)) / 256.0f;
    float2 edge = floor(u) + float2(0, 1);
    float2 taps = float2(half2(max(edge * (2.0f / 63.0f) - 1.0f, float2(0))));
    float integral = float(half(mix(taps.x, taps.y, fract(u))));
    return 0.318309886f * integral * density / (1.0f + 1e-6f * density);
}

/*
 * The LTC transform can move a backlight above its local horizon.
 * Test the original visibility at each interface independently.
 */
float NxrVisibleDisk(float4 m, float x, float z) {
    float facing = saturate(1.0f + 10.0f * (z + 0.001f));
    return facing * NxrDiskResponse(m, x, z);
}

float2 NxrGgxPair(constant uint* areaWords, int i) {
    return float2(as_type<half2>(areaWords[12288 + i]));
}

// The first 1024 pairs store the Schlick basis. Scalar offsets 2048 and
// 3072 address the F82 correction and the transmission volume respectively.
float NxrGgxScalar(NXR_RENDER_AREA_PARAMETERS int i) {
    return NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS i >> 1)[i & 1];
}

float NxrGgxBilinear(NXR_RENDER_AREA_PARAMETERS int first, int stride, float2 t) {
    float a = NxrGgxScalar(NXR_RENDER_AREA_ARGUMENTS first);
    float b = NxrGgxScalar(NXR_RENDER_AREA_ARGUMENTS first + 1);
    float c = NxrGgxScalar(NXR_RENDER_AREA_ARGUMENTS first + stride);
    float d = NxrGgxScalar(NXR_RENDER_AREA_ARGUMENTS first + stride + 1);
    return mix(mix(a, b, t.x), mix(c, d, t.x), t.y);
}

float NxrGgxBtdf(NXR_RENDER_AREA_PARAMETERS float power, float horizon, float roughness) {
    float2 p = 15.0 * float2(sqrt(sqrt(power)), horizon);
    int2 cell = min(int2(p), int2(14, 14));
    float2 t = p - float2(cell);
    float slice = min(roughness * 16.0, 15.0);
    int z = min(int(slice), 14);
    int first = 3072 + cell.x + 16 * cell.y + 256 * z;
    return mix(NxrGgxBilinear(NXR_RENDER_AREA_ARGUMENTS first, 16, t),
               NxrGgxBilinear(NXR_RENDER_AREA_ARGUMENTS first + 256, 16, t), slice - float(z));
}

// Integrate both sides of the interface before accounting for repeated
// scattering. Mixing a metal and a dielectric before this step loses energy.
struct NxrBoundary {
    float3 reflection;
    float3 transmission;
};

NxrBoundary NxrGgxBoundary(float2 basis, float btdf, float power, float3 tint, float3 through,
                           bool multi) {
    NxrBoundary result;
    power = clamp(power, 0.0, 1.0);
    float3 white = float3(1.0, 1.0, 1.0);
    float3 f0 = clamp(tint * power, white * 0.0, white);
    float grazing = min(1.0, (2.33 / 0.33) * sqrt(power));
    result.reflection = f0 * basis.x + grazing * basis.y;
    result.transmission = (white - f0) * through * btdf;
    if (multi && power > 0.0) {
        float loss = 1.0 - (power * basis.x + basis.y + (1.0 - power) * btdf);
        float3 average = dot(through, through) > 0.0 ? through : f0 + (grazing - f0) / 21.0;
        float3 gain = white / max(white - loss * average, white * 1e-6);
        result.reflection *= gain;
        result.transmission *= gain;
    }
    return result;
}

struct NxrGraphLight {
    float3 reflection;
    float3 transmission;
    float diffuse;
    float4 transform;
};

NxrGraphLight NxrEmptyGraphLight() {
    NxrGraphLight result;
    float3 white = float3(1.0, 1.0, 1.0);
    result.reflection = white * 0.0;
    result.transmission = white * 0.0;
    result.diffuse = 1.0;
    result.transform = float4(1.0, 0.0, 0.0, 1.0);
    return result;
}

/*
 * The first page stores the reflection basis. Each subsequent page carries
 * the inside split sum in RGB and outside transmission in A. Interpolate
 * adjacent pages explicitly to preserve the viewport's roughness mapping.
 */
float4 NxrInterfaceGrid(texture2d<float> atlas, sampler linear, float2 axes, float width) {
    float slice = min(width * 16.0f, 15.0f);
    float low = min(floor(slice), 14.0f);
    float2 uv = (saturate(axes) * 63 + 0.5f + float2(0, 64 * (1 + low))) / float2(64, 1088);
    return mix(atlas.sample(linear, uv, level(0)),
               atlas.sample(linear, uv + float2(0, 1.0f/17.0f), level(0)), slice - low);
}

float2 NxrGlassWeights(texture2d<float> atlas, sampler linear, float ior, float width,
                       float nv, bool multi) {
    if (ior == 1.0f) return float2(0, 1);
    float amplitude = abs(ior - 1.0f) / (ior + 1.0f);
    float horizon = sqrt(1.0f - nv);
    float2 axes = float2(sqrt(amplitude), horizon);
    if (ior < 1.0f) {
        float critical = sqrt(1.0f - ior * ior);
        float side = nv - critical;
        axes = float2(ior * ior, 0.5f + 0.5f * side /
                      max(1e-8f, side > 0 ? 1.0f - critical : critical));
    }
    float4 data = NxrInterfaceGrid(atlas, linear, axes, width);
    float2 basis = data.xy;
    float pass = data.z;
    float grazing = 1.0f;
    if (ior > 1.0f) {
        float2 brdf = (float2(width, horizon) * 63 + 0.5f) / float2(64, 1088);
        basis = atlas.sample(linear, brdf, level(0)).xy;
        pass = data.w;
        grazing = saturate(amplitude * (2.33f / 0.33f));
    }
    float f0 = amplitude * amplitude;
    float through = (1.0f - f0) * pass;
    float loss = f0 * basis.x + basis.y + through;
    return float2(f0 * basis.x + grazing * basis.y, through) / (multi ? max(loss, 1e-6f) : 1.0f);
}

/*
 * A textured specular tint occupies the atlas sampler on a native single
 * leaf. Only that layout needs the smaller uniform-buffer approximation.
 */
float NxrInterfacePass(NXR_RENDER_AREA_PARAMETERS texture2d<float> atlas, sampler linear,
                       float power, float horizon, float width, bool lookup) {
    if (power <= 0.0f) return 1.0f;
    if (!lookup) return NxrGgxBtdf(NXR_RENDER_AREA_ARGUMENTS power, horizon, width);
    return NxrInterfaceGrid(atlas, linear, float2(sqrt(sqrt(power)), horizon), width).a;
}

NxrGraphLight NxrGraphWeights(NXR_RENDER_AREA_PARAMETERS texture2d<float> atlas, sampler linear,
                              int code, float3 base, float metal,
                              float roughness, float nv, float power, float level,
                              float3 tint, float transmission, float3 splitSum) {
    NxrGraphLight result = NxrEmptyGraphLight();
    float3 white = float3(1.0, 1.0, 1.0);
    /*
     * Pure transmission uses the authored tint directly. No reflective
     * split sum or diffuse energy is present at this interface.
     */
    if (code == 9) {
        result.diffuse = 0.0f;
        result.transmission = max(base, float3(0));
        return result;
    }
    if (code == 0 || code == 4) {
        return result;
    }
    /*
     * Deferred reflection reads roughness from a 10-bit G-buffer component.
     * The material evaluation below still uses the unquantized input.
     */
    float storedRoughness = rint(roughness * 1023.0f) / 1023.0f;
    float horizon = sqrt(1.0 - nv);
    result.transform = NxrDiskTransform(areaWords, storedRoughness, horizon);
    float2 p = float2(roughness, horizon) * 31.0;
    int2 cell = min(int2(p), int2(30, 30));
    float2 t = p - float2(cell);
    int first = cell.x + 32 * cell.y;
    float2 basis = splitSum.x >= 0.0f ? splitSum.xy : mix(
        mix(NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS first),
            NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS first + 1), t.x),
        mix(NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS first + 32),
            NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS first + 33), t.x), t.y);
    bool multi = code < 4;
    int model = code & 3;
    float loss = 1.0 - basis.x - basis.y;
    float3 rho = clamp(base, white * 0.0, white);
    result.diffuse = 0.0;
    if (model == 1) {
        result.reflection = base * (basis.x + basis.y);
        if (multi) {
            result.reflection /= max(white - loss * rho, white * 1e-6);
        }
    } else if (model == 3) {
        const float3 glassTint = max(base, float3(0.0f));
        result.reflection = glassTint * splitSum.x;
        result.transmission = glassTint * splitSum.y;
    } else {
        if (metal > 0.0) {
            float3 conductor = rho * basis.x + basis.y;
            if (multi) {
                conductor /= max(white - loss * (rho + (white - rho) / 21.0), white * 1e-6);
            }
            // At cos(theta) = 1/7 the edge correction peaks at (6/7)^6 / 7.
            float edge = splitSum.x >= 0.0f ? splitSum.z : NxrGgxBilinear(NXR_RENDER_AREA_ARGUMENTS 2048 + first, 32, t);
            float3 atPeak = rho + (white - rho) * 0.462664366;
            conductor -= (white - tint) * atPeak * (17.6513846 * edge);
            result.reflection = metal * max(conductor, white * 0.0);
        }
        /*
         * The default IOR level uses one integral for both dielectric lobes.
         * Small errors in their relative energy can select a different lobe.
         */
        float coatPower = saturate(power * level);
        float pass = 1.0f;
        if (metal < 1.0f && (transmission > 0.0f || (multi && coatPower == power))) {
            pass = NxrInterfacePass(NXR_RENDER_AREA_ARGUMENTS atlas, linear,
                                    power, horizon, roughness, splitSum.x >= 0.0f);
        }
        if (metal < 1.0 && transmission < 1.0) {
            float paintPass = pass;
            if (multi && coatPower != power) {
                paintPass = NxrInterfacePass(NXR_RENDER_AREA_ARGUMENTS atlas, linear,
                                             coatPower, horizon, roughness, splitSum.x >= 0.0f);
            }
            NxrBoundary paint = NxrGgxBoundary(basis, paintPass, coatPower, tint, white * 0.0, multi);
            result.reflection += (1.0 - metal) * (1.0 - transmission) * paint.reflection;
            float3 r = paint.reflection;
            result.diffuse = max(0.0, 1.0 - max(max(r.x, r.y), r.z));
        }
        if (metal < 1.0 && transmission > 0.0) {
            NxrBoundary solid = NxrGgxBoundary(basis, pass, power, tint, sqrt(rho), multi);
            result.reflection += (1.0 - metal) * transmission * solid.reflection;
            result.transmission = (1.0 - metal) * solid.transmission;
        }
    }
    return result;
}

// Resolve the RGB10_A2 closure and RGB9_E5 radiance in registers. Summing
// before rounding gives each lobe a single shared exponent across all lights.
// Keep the full precision forward range outside the deferred formats' gamut.
float3 NxrResolveDirect(float3 color, float3 light, bool scatterTwice = false) {
    float peak = max(color.x, max(color.y, color.z));
    float flux = max(light.x, max(light.y, light.z));
    if (peak > 8.0 || flux > 65408.0 || min(light.x, min(light.y, light.z)) < 0.0) {
        return scatterTwice ? color * color * light : color * light;
    }
    float scale = peak > 2.0 ? (peak > 4.0 ? 8.0 : 4.0) : (peak > 1.0 ? 2.0 : 1.0);
    float unit = exp2(max(-16.0, floor(log2(max(flux, 1e-8)))) - 8.0);
    if (flux >= 511.5 * unit) {
        unit *= 2.0;
    }
    float3 coefficient = floor(color * (1023.0 / scale) + 0.5);
    float3 radiance = floor(light / unit + 0.5);
    if (scatterTwice) {
        float3 tint = coefficient * (scale / 1023.0);
        return tint * tint * (radiance * unit);
    }
    return coefficient * radiance * (scale * unit / 1023.0);
}

float3x3 NxrAreaFrame(float3 normal, float3 view) {
    float3 tangent = view - normal * dot(view, normal);
    if (dot(tangent, tangent) < 1e-12) {
        // A normal-incidence BRDF is rotationally symmetric around its normal.
        float3 axis = abs(normal.z) < 0.99 ? float3(0, 0, 1) : float3(0, 1, 0);
        tangent = cross(axis, normal);
    }
    tangent = NxrUnit(tangent);
    return transpose(NXR_RENDER_AREA_MATRIX(tangent, cross(tangent, normal), normal));
}

float3 NxrAreaEdge(float3 start, float3 end) {
    // Fit angle / sin(angle) / (2π), matching the polygon edge integral.
    float cosine = clamp(dot(start, end), -1.0, 1.0);
    float x = abs(cosine);
    float weight = (0.8543985 + x * (0.4965155 + 0.0145206 * x)) /
                   (3.4175940 + x * (4.1616724 + x));
    if (cosine < 0.0) {
        weight = 0.5 * rsqrt(max(1.0 - cosine * cosine, 1e-7)) - weight;
    }
    return cross(start, end) * weight;
}

float NxrAreaFormFactor(float3x3 frame, float3 center, float3 width, float3 height) {
    // Transform the four relative corners once, then project them onto the unit sphere.
    float3 origin = NXR_RENDER_AREA_TRANSFORM(frame, center);
    float3 x = NXR_RENDER_AREA_TRANSFORM(frame, width);
    float3 y = NXR_RENDER_AREA_TRANSFORM(frame, height);
    float3 a = NxrUnit(origin + x - y);
    float3 b = NxrUnit(origin - x - y);
    float3 c = NxrUnit(origin - x + y);
    float3 d = NxrUnit(origin + x + y);
    float3 vectorArea = NxrAreaEdge(a, b) + NxrAreaEdge(b, c) +
                        NxrAreaEdge(c, d) + NxrAreaEdge(d, a);
    // Approximate the portion of the projected solid angle above the receiver horizon.
    float radius = length(vectorArea);
    return max((dot(vectorArea, vectorArea) + vectorArea.z) / (1.0 + radius), 0.0);
}

float3x3 NxrAreaSpecularFrame(float3x3 basis, float4 fit) {
    float3x3 transform = NXR_RENDER_AREA_MATRIX(
        float3(fit.x, 0, fit.y), float3(0, 1, 0), float3(fit.z, 0, fit.w));
    return NXR_RENDER_AREA_TRANSFORM(transform, basis);
}
)metal";

/**
 * @brief Add rectangles to the existing diffuse, specular and clearcoat accumulators.
 */
inline constexpr auto kMetalRectAreaContribution = R"metal(
#ifndef NXR_RENDER_AREA_VIEW_MEMBER
#define NXR_RENDER_AREA_VIEW_MEMBER(member) lighting.member
#endif

/*
 * Only variants with depth bindings need the geometric receiver normal.
 */
#ifdef NXR_RENDER_SHADOW_PARAMETERS
#define NXR_RENDER_AREA_SHADOW_PARAMETERS NXR_RENDER_SHADOW_PARAMETERS float3 receiverNormal,
#ifdef NXR_RENDER_USE_SHADOWS
#define NXR_RENDER_AREA_SHADOW_ARGUMENTS geometricNormal,
#else
#define NXR_RENDER_AREA_SHADOW_ARGUMENTS NXR_RENDER_SHADOW_ARGUMENTS geometricNormal,
#endif

/**
 * @brief Estimate finite rectangular visibility in the lamp's perspective depth tile.
 * @param index Packed rectangular light slot.
 * @param position World-space receiver position.
 * @param normal Geometric receiver normal before material perturbation.
 * @return Fraction of the direct light reaching the receiver.
 */
float NxrAreaVisibility(NXR_RENDER_SHADOW_PARAMETERS int index, float3 position, float3 normal) {
    float4 options = shadowData.lights[index];
    int face = int(options.x) - 1;
    float4 projected = NXR_RENDER_AREA_TRANSFORM(shadowData.transforms[face],
        float4(position + normal * options.z, 1.0));
    /*
     * Reject receivers behind the emitter or outside the camera frustum
     * before dividing by W or reading the depth atlas.
     */
    if (projected.w <= 0.0 || projected.z < 0.0 || projected.z > projected.w ||
        max(abs(projected.x), abs(projected.y)) >= projected.w) {
        return 1.0;
    }
    float3 clip = projected.xyz / projected.w;
    float strength = shadowData.strengths[face / 4][face % 4];
    if (options.w == 0.0) {
        clip.z += options.y;
        return mix(1.0, NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip, float2(0.0, 0.0), true),
                   strength);
    }

    /*
     * Fit the projected receiver plane once. Comparing each tap with the
     * center depth instead produces stripes on tilted floors and walls.
     */
    float3 axis = abs(normal.z) < 0.8 ? float3(0, 0, 1) : float3(0, 1, 0);
    float3 tangent = cross(normal, axis);
    float4 a = NXR_RENDER_AREA_TRANSFORM(shadowData.transforms[face], float4(tangent, 0.0));
    float4 b = NXR_RENDER_AREA_TRANSFORM(shadowData.transforms[face], float4(cross(normal, tangent), 0.0));
    float3 plane = cross(a.xyz - clip * a.w, b.xyz - clip * b.w);
    float tile = shadowData.atlas.w;
    float2 slope = float2(0.0, 0.0);
    if (abs(plane.z) > 1e-6 * max(abs(plane.x), abs(plane.y)) && abs(plane.z) > 1e-12) {
        slope = (-2.0 / tile) * plane.xy / plane.z;
        slope.y = NXR_RENDER_SHADOW_OFFSET_Y(slope.y);
    }
    clip.z += options.y - abs(slope.x) - abs(slope.y);
    /*
     * Search a centered footprint in light space. Perspective depth is affine
     * in reciprocal distance, so each blocker gap directly scales both axes.
     */
    float2 scales = shadowData.cascades[face].xy * tile;
    float limit = min(options.w, 0.125 * tile);
    float2 search = scales * (limit / max(max(scales.x, scales.y), 1e-6));
    float blockers = 0.0;
    float gaps = 0.0;
    for (int i = 0; i < 9; ++i) {
        float2 offset = float2(float(i % 3 - 1), float(i / 3 - 1)) * search * 0.75;
        offset.y = NXR_RENDER_SHADOW_OFFSET_Y(offset.y);
        float depth = NXR_RENDER_SHADOW_READ(NxrShadowUV(NXR_RENDER_SHADOW_ARGUMENTS face, clip, offset, false));
        float gap = clip.z + dot(slope, offset) - depth;
        gaps += max(gap, 0.0);
        blockers += gap > 0.0 ? 1.0 : 0.0;
    }
    float2 radius = scales * (gaps / max(1.0, blockers));
    float reach = max(radius.x, radius.y);
    /*
     * A hardware depth comparison handles clear receivers and tight contacts.
     * Stratify the remaining rectangular footprint without frame-varying noise.
     */
    if (reach < 0.5) {
        return mix(1.0, NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip, float2(0.0, 0.0), false),
                   strength);
    }
    radius *= min(1.0, limit / reach);
    int taps = shadowData.raster.w > 0.0 ? 32 : 8;
    float visibility = 0.0;
    for (int i = 0; i < taps; ++i) {
        /*
         * An odd coprime stride visits every Y stratum exactly once and
         * pairs opposite positions to keep the center of the light fixed.
         */
        int stepY = taps == 32 ? 13 : 3;
        int row = (stepY * i + (stepY - 1) / 2) % taps;
        float2 offset = ((float2(float(i), float(row)) + 0.5) * (2.0 / float(taps)) - 1.0) * radius;
        /*
         * Keep the same strata on bottom-up GLES and top-down native atlases.
         */
        offset.y = NXR_RENDER_SHADOW_OFFSET_Y(offset.y);
        float3 receiver = clip + float3(0.0, 0.0, dot(slope, offset));
        visibility += NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, receiver, offset, false);
    }
    return mix(1.0, visibility / float(taps), strength);
}
#else
#define NXR_RENDER_AREA_SHADOW_PARAMETERS
#define NXR_RENDER_AREA_SHADOW_ARGUMENTS
#endif

/**
 * @brief Add direct rectangular lighting and return its broad irradiance contribution.
 * @return Diffuse and multiple scattering available for contact occlusion.
 */
float3 NxrAddAreaLights(
    NXR_RENDER_AREA_PARAMETERS NXR_RENDER_AREA_VIEW NXR_RENDER_AREA_SHADOW_PARAMETERS
    float3 worldPosition, float3 normal, float3 view,
    float roughness, float3 f0, float f90, float3 areaDiffuse, bool graph, float3 graphReflection,
    bool translucent, thread float3& transmittedFlux,
#ifdef NXR_RENDER_CLEARCOAT
    bool areaCoat, float3 coatNormal, float coatRoughness, NXR_RENDER_AREA_ACCUMULATOR coatRadiance,
#endif
    NXR_RENDER_AREA_ACCUMULATOR reflected) {
    float3 broad = float3(0.0, 0.0, 0.0);
    float packedCount = NXR_RENDER_AREA_VIEW_MEMBER(environment).w;
    int rectangleCount = int(packedCount < 0.0 ? -packedCount - 1.0 : packedCount);
    if (rectangleCount > 0) {
        // The fit depends on the material and camera. Reuse it for all emitters at this pixel.
        float3x3 basis = NxrAreaFrame(normal, view);
        NxrAreaFit fit = NxrSampleAreaFit(NXR_RENDER_AREA_ARGUMENTS roughness, dot(normal, view));
        float3x3 specularFrame = NxrAreaSpecularFrame(basis, fit.transform);
        float3 fresnel = graph ? graphReflection : f0 * fit.fresnel.x + (float3(f90, f90, f90) - f0) * fit.fresnel.y;
#ifdef NXR_RENDER_CLEARCOAT
        float3x3 coatFrame;
        float coatFresnel = 0.0;
        if (areaCoat) {
            NxrAreaFit coatFit = NxrSampleAreaFit(
                NXR_RENDER_AREA_ARGUMENTS coatRoughness, dot(coatNormal, view));
            coatFrame = NxrAreaSpecularFrame(NxrAreaFrame(coatNormal, view), coatFit.transform);
            coatFresnel = 0.04 * coatFit.fresnel.x + 0.96 * coatFit.fresnel.y;
        }
#endif
        for (int offset = 0; offset < rectangleCount; ++offset) {
            int index = NXR_RENDER_MAX_LIGHTS - 1 - offset;
            float4 placement = NXR_RENDER_AREA_VIEW_MEMBER(lights)[index];
            float4 luminance = NXR_RENDER_AREA_VIEW_MEMBER(energy)[index];
            float4 orientation = NXR_RENDER_AREA_VIEW_MEMBER(cones)[index];
            float3 center = placement.xyz - worldPosition;
            float3 width = float3(placement.w, luminance.w, orientation.w);
            float3 height = orientation.xyz;
            // The front of the emitter is local -Z. Coplanar points have no solid angle.
            if (dot(cross(width, height), center) <= 0.0) {
                continue;
            }
            float3x3 receiver = translucent ? NxrAreaFrame(normalize(center), view) : basis;
            float diffuseArea = NxrAreaFormFactor(receiver, center, width, height);
            float specularArea = NxrAreaFormFactor(specularFrame, center, width, height);
            /*
             * Apply direct visibility to the whole emitter including clearcoat.
             * Exclude shadow-mapped lights from contact AO to avoid removing
             * the same incoming light a second time in the ambient resolve.
             */
#ifdef NXR_RENDER_SHADOW_PARAMETERS
#ifdef NXR_RENDER_USE_SHADOWS
            bool receives = true;
#else
            bool receives = NXR_RENDER_RECEIVE_SHADOWS;
#endif
            if (receives && shadowData.lights[index].x != 0.0) {
                luminance.rgb *= NxrAreaVisibility(NXR_RENDER_SHADOW_ARGUMENTS index, worldPosition,
                    receiverNormal);
            } else
#endif
            {
                if (!translucent) broad += luminance.rgb * (areaDiffuse * diffuseArea);
            }
            if (translucent) {
                transmittedFlux += luminance.rgb * (diffuseArea * 0.318309886f);
                continue;
            }
            reflected += luminance.rgb * (areaDiffuse * diffuseArea + fresnel * specularArea);
#ifdef NXR_RENDER_CLEARCOAT
            if (areaCoat) {
                coatRadiance += luminance.rgb *
                    (coatFresnel * NxrAreaFormFactor(coatFrame, center, width, height));
            }
#endif
        }
    }
    return broad;
}
)metal";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_RECT_AREA_SHADING_H
