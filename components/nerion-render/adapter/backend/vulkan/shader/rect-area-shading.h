/**
 * @file rect-area-shading.h
 * @brief Vulkan rect area shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_RECT_AREA_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_RECT_AREA_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Read the packed lookup through uniform blocks without consuming fragment samplers.
 */
inline constexpr auto kVulkanRectAreaTables = R"glsl(
NXR_RENDER_AREA_BINDING(4) uniform NxrAreaTransformLowerBlock { uvec4 nxrAreaLower[1024]; };
NXR_RENDER_AREA_BINDING(5) uniform NxrAreaTransformUpperBlock { uvec4 nxrAreaUpper[1024]; };
NXR_RENDER_AREA_BINDING(6) uniform NxrAreaFresnelBlock { uvec4 nxrAreaFresnel[1024]; };

float4 NxrAreaMatrix(int index) {
    int vectorIndex = (index & 2047) >> 1;
    int word = (index & 1) * 2;
    uvec4 coefficients = index < 2048 ? nxrAreaLower[vectorIndex] : nxrAreaUpper[vectorIndex];
    return float4(unpackHalf2x16(coefficients[word]), unpackHalf2x16(coefficients[word + 1]));
}

float2 NxrAreaFresnel(int index) {
    return unpackHalf2x16(nxrAreaFresnel[index >> 2][index & 3]);
}
)glsl";

/**
 * @brief Evaluate and sample the matrix fit shared by PBR and clearcoat.
 */
inline constexpr auto kVulkanRectAreaShading = R"glsl(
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
 * Sample the packed LTC coefficients for both punctual light lobes with
 * eight fractional filter bits. Pack the bilinear result once to match
 * the image precision without native 16-bit arithmetic in SPIR-V.
 */
vec4 VkDiskMatrix(vec2 uv) {
    vec2 at = roundEven(clamp(uv, 0.0, 1.0) * (63.0 * 256.0)) / 256.0;
    ivec2 cell = min(ivec2(at), ivec2(62));
    int offset = 64 * cell.y + cell.x;
    vec2 f = at - vec2(cell);
    vec4 a = mix(NxrAreaMatrix(offset), NxrAreaMatrix(offset + 1), f.x);
    vec4 b = mix(NxrAreaMatrix(offset + 64), NxrAreaMatrix(offset + 65), f.x);
    vec4 m = mix(a, b, f.y);
    return vec4(unpackHalf2x16(packHalf2x16(m.xy)), unpackHalf2x16(packHalf2x16(m.zw)));
}

/*
 * Recover the exit normal of a tangent sphere from the encoded shading
 * normal. Keep exact poles on-axis at normal incidence. Use the original
 * camera vector for the LTC basis and the refracted ray for the LUT row.
 */
vec4 VkTransmissionFit(vec3 n, vec3 v, float index, float blur, out vec3 outward, out vec3 axis) {
    if (abs(n.z) < 1.0) {
        vec2 uv = n.xy / dot(abs(n), vec3(1));
        if (n.z < 0.0) {
            uv = (1.0 - abs(uv.yx)) * mix(vec2(-1), vec2(1), greaterThanEqual(uv, vec2(0)));
        }
        vec2 xy = 2.0 * unpackUnorm2x16(packUnorm2x16(uv * 0.5 + 0.5)) - 1.0;
        float z = 1.0 - dot(abs(xy), vec2(1));
        n = normalize(vec3(xy - sign(xy) * max(-z, 0.0), z));
    }
    float t = clamp(1.0 - blur * blur, 0.0, 1.0);
    vec3 ray = mix(-n, refract(-v, n, 1.0 / max(1e-5, index)), t * (sqrt(t) + 1.0 - t));
    vec3 path = dot(ray, ray) > 1e-20 ? normalize(ray) : -n;
    outward = normalize(reflect(n, path));
    vec3 tangent = v - outward * dot(v, outward);
    axis = tangent * inversesqrt(max(dot(tangent, tangent), 1e-12));
    float c = clamp(dot(-n, path), 0.0, 1.0);
    float cosine = sqrt(clamp(1.0 - index * index * (1.0 - c * c), 0.0, 1.0));

    return VkDiskMatrix(vec2(blur, sqrt(1.0 - cosine)));
}

/*
 * The zero-area row of the clipped sphere integral stores 64 positive
 * cosine samples. Filter in the transformed frame so directions on either
 * side of its horizon see the same transition as the half-float lookup.
 */
float NxrDiskResponse(vec4 m, float x, float z) {
    vec2 q = m.xy * x + m.zw * z;
    float inv = inversesqrt(max(dot(q, q) + max(0.0, 1.0 - x * x - z * z), 1e-20));
    float density = abs(m.x * m.w - m.y * m.z) * inv * inv * inv;
    float u = roundEven(clamp(0.5 + 0.5 * q.y * inv, 0.0, 1.0) * (63.0 * 256.0)) / 256.0;
    vec2 ends = (floor(u) + vec2(0, 1)) * (2.0 / 63.0) - 1.0;
    vec2 taps = unpackHalf2x16(packHalf2x16(max(ends, vec2(0))));
    float integral = unpackHalf2x16(packHalf2x16(vec2(mix(taps.x, taps.y, fract(u))))).x;
    return 0.318309886 * integral * density / (1.0 + 1e-6 * density);
}

/*
 * Use the physical hemisphere for visibility. An LTC fit may map a
 * light from behind the surface to a positive transformed cosine.
 */
float VkVisibleLight(vec4 m, float x, float z) {
    float facing = clamp(1.0 + 10.0 * (z + 0.001), 0.0, 1.0);
    return facing * NxrDiskResponse(m, x, z);
}

vec2 NxrGgxPair(int i) {
    return unpackHalf2x16(dfgTable[64 + (i >> 2)][i & 3]);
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
 * Reserve the first 64 rows for the reflection basis. The remaining
 * sixteen planes interpolate perceptual roughness in the shader.
 */
vec4 VkInterfaceFit(vec2 coords, float width) {
    float z = min(16.0 * width, 15.0);
    float plane = min(14.0, floor(z));
    vec2 atlas = vec2(64.0, 1088.0);
    vec2 uv = (clamp(coords, 0.0, 1.0) * 63.0 + 0.5 + vec2(0, 64.0 * (1.0 + plane))) / atlas;
    vec4 first = textureLod(specularColorMap, uv, 0.0);
    vec4 other = textureLod(specularColorMap, uv + vec2(0, 1.0 / 17.0), 0.0);
    return mix(first, other, z - plane);
}

float VkIntegratedBtdf(NXR_RENDER_AREA_PARAMETERS float power, float horizon, float width,
                       bool useGrid) {
    if (power <= 0.0) return 1.0;
    if (useGrid) return VkInterfaceFit(vec2(sqrt(sqrt(power)), horizon), width).w;
    return NxrGgxBtdf(NXR_RENDER_AREA_ARGUMENTS power, horizon, width);
}

vec2 VkGlassWeights(float ior, float width, float nv, bool multi) {
    if (ior == 1.0) return vec2(0, 1);
    float amplitude = abs(ior - 1.0) / (ior + 1.0);
    vec2 coords = vec2(sqrt(amplitude), sqrt(1.0 - nv));
    if (ior < 1.0) {
        float critical = sqrt(max(0.0, 1.0 - ior * ior));
        float shift = nv - critical;
        float radius = shift > 0.0 ? 1.0 - critical : critical;
        coords = vec2(ior * ior, 0.5 + 0.5 * shift / max(radius, 1e-8));
    }
    vec4 fit = VkInterfaceFit(coords, width);
    float grazing = 1.0;
    if (ior > 1.0) {
        vec2 base = (vec2(width, coords.y) * 63.0 + 0.5) / vec2(64, 1088);
        fit.xy = textureLod(specularColorMap, base, 0.0).xy;
        fit.z = fit.w;
        grazing = min(1.0, amplitude * (2.33 / 0.33));
    }
    float power = amplitude * amplitude;
    vec2 lobes = vec2(power * fit.x + grazing * fit.y, (1.0 - power) * fit.z);
    if (multi) lobes /= max(1e-6, power * fit.x + fit.y + lobes.y);
    return lobes;
}

NxrGraphLight NxrGraphWeights(NXR_RENDER_AREA_PARAMETERS int code, float3 base, float metal,
                              float roughness, float nv, float power, float level,
                              float3 tint, float transmission, bool useGrid, float surfaceIor) {
    NxrGraphLight result = NxrEmptyGraphLight();
    float3 white = float3(1.0, 1.0, 1.0);
    if (code == 9) {
        result.diffuse = 0.0;
        result.transmission = max(base, float3(0.0));
        return result;
    }
    if (code == 0 || code == 4) {
        return result;
    }
    /*
     * Only the matrix lookup uses the ten-bit roughness stored for deferred
     * reflection. Keep the original width for the split-sum weights.
     */
    float packedWidth = roundEven(roughness * 1023.0) / 1023.0;
    float horizon = sqrt(1.0 - nv);
    result.transform = VkDiskMatrix(vec2(packedWidth, horizon));
    if (code == 3 || code == 7) {
        vec2 lobes = VkGlassWeights(surfaceIor, roughness, nv, code == 3);
        result.diffuse = 0.0;
        result.reflection = max(base, vec3(0)) * lobes.x;
        result.transmission = max(base, vec3(0)) * lobes.y;
        return result;
    }
    float2 p = float2(roughness, horizon) * 31.0;
    int2 cell = min(int2(p), int2(30, 30));
    float2 t = p - float2(cell);
    int first = cell.x + 32 * cell.y;
    vec3 integration = vec3(0);
    if (useGrid) {
        vec2 lookupUv = (vec2(roughness, horizon) * 63.0 + 0.5) / vec2(64.0, 1088.0);
        integration = textureLod(specularColorMap, lookupUv, 0.0).rgb;
    }
    float2 basis = useGrid ? integration.xy : mix(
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
    } else {
        if (metal > 0.0) {
            float3 conductor = rho * basis.x + basis.y;
            if (multi) {
                conductor /= max(white - loss * (rho + (white - rho) / 21.0), white * 1e-6);
            }
            // At cos(theta) = 1/7 the edge correction peaks at (6/7)^6 / 7.
            float edge = useGrid ? integration.z : NxrGgxBilinear(NXR_RENDER_AREA_ARGUMENTS 2048 + first, 32, t);
            float3 atPeak = rho + (white - rho) * 0.462664366;
            conductor -= (white - tint) * atPeak * (17.6513846 * edge);
            result.reflection = metal * max(conductor, white * 0.0);
        }
        /*
         * One optical table lookup suffices when both lobes use the
         * original index. Skip it entirely for single-scatter reflection.
         */
        float btdf = 1.0;
        float adjusted = clamp(power * level, 0.0, 1.0);
        if (metal < 1.0 && (transmission > 0.0 || (multi && adjusted == power))) {
            btdf = VkIntegratedBtdf(NXR_RENDER_AREA_ARGUMENTS power, horizon, roughness, useGrid);
        }
        if (metal < 1.0 && transmission < 1.0) {
            float paintBtdf = btdf;
            if (multi && adjusted != power) {
                paintBtdf = VkIntegratedBtdf(NXR_RENDER_AREA_ARGUMENTS adjusted, horizon, roughness, useGrid);
            }
            NxrBoundary paint = NxrGgxBoundary(basis, paintBtdf, adjusted, tint, white * 0.0, multi);
            result.reflection += (1.0 - metal) * (1.0 - transmission) * paint.reflection;
            float3 r = paint.reflection;
            result.diffuse = max(0.0, 1.0 - max(max(r.x, r.y), r.z));
        }
        if (metal < 1.0 && transmission > 0.0) {
            NxrBoundary solid = NxrGgxBoundary(basis, btdf, power, tint, sqrt(rho), multi);
            result.reflection += (1.0 - metal) * transmission * solid.reflection;
            result.transmission = (1.0 - metal) * solid.transmission;
        }
    }
    return result;
}

// Resolve the RGB10_A2 closure and RGB9_E5 radiance in registers. Summing
// before rounding gives each lobe a single shared exponent across all lights.
// Keep the full precision forward range outside the deferred formats' gamut.
float3 VkResolveLighting(float3 color, float3 light, bool throughVolume) {
    float peak = max(color.x, max(color.y, color.z));
    float flux = max(light.x, max(light.y, light.z));
    if (peak > 8.0 || flux > 65408.0 || min(light.x, min(light.y, light.z)) < 0.0) {
        return (throughVolume ? color * color : color) * light;
    }
    float scale = peak > 2.0 ? (peak > 4.0 ? 8.0 : 4.0) : (peak > 1.0 ? 2.0 : 1.0);
    float unit = exp2(max(-16.0, floor(log2(max(flux, 1e-8)))) - 8.0);
    if (flux >= 511.5 * unit) {
        unit *= 2.0;
    }
    float3 coefficient = floor(color * (1023.0 / scale) + 0.5);
    float3 radiance = floor(light / unit + 0.5);
    if (throughVolume) {
        vec3 albedo = coefficient * (scale / 1023.0);
        return (radiance * unit) * albedo * albedo;
    }
    return coefficient * radiance * (scale * unit / 1023.0);
}

vec3 NxrResolveDirect(vec3 color, vec3 light) {
    return VkResolveLighting(color, light, false);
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
)glsl";

/**
 * @brief Add rectangles to the existing diffuse, specular and clearcoat accumulators.
 */
inline constexpr auto kVulkanRectAreaContribution = R"glsl(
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
    bool spherical, inout vec3 incident,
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
            mat3 projectedFrame = basis;
            if (spherical) projectedFrame = NxrAreaFrame(normalize(center), view);
            float diffuseArea = NxrAreaFormFactor(projectedFrame, center, width, height);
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
                if (!spherical) broad += luminance.rgb * (areaDiffuse * diffuseArea);
            }
            if (spherical) {
                incident += luminance.rgb * (diffuseArea / 3.14159265);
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
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_RECT_AREA_SHADING_H
