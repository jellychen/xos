/**
 * @file rect-area-shading.h
 * @brief GLES rect area shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_RECT_AREA_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_RECT_AREA_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Read the packed lookup through uniform blocks without consuming fragment samplers.
 */
inline constexpr auto kGlesRectAreaTables = R"glsl(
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
inline constexpr auto kGlesRectAreaShading = R"glsl(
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
 * Read the punctual-light matrix from the packed uniform blocks. Keep
 * the eight fractional bits of each interpolation weight in highp and
 * round to half only after filtering both axes.
 */
highp vec4 NxrSampleDiskFit(highp vec2 position) {
    highp vec2 texel = roundEven(clamp(position, 0.0, 1.0) * (63.0 * 256.0)) / 256.0;
    highp ivec2 cell = min(ivec2(texel), ivec2(62));
    highp int i = cell.y * 64 + cell.x;
    highp vec2 t = texel - vec2(cell);
    highp vec4 low = mix(NxrAreaMatrix(i), NxrAreaMatrix(i + 1), t.x);
    highp vec4 high = mix(NxrAreaMatrix(i + 64), NxrAreaMatrix(i + 65), t.x);
    highp vec4 m = mix(low, high, t.y);
    return vec4(unpackHalf2x16(packHalf2x16(m.xy)), unpackHalf2x16(packHalf2x16(m.zw)));
}

/*
 * Keep directions and the two refraction ratios in highp even on mobile
 * implementations that use mediump for the fragment color.
 */
highp vec4 NxrSphereTransmission(highp vec3 n, highp vec3 eye, highp float ior, highp float blur,
                                  out highp vec3 outward, out highp vec3 axis) {
    if (abs(n.z) < 1.0) {
        highp vec2 p = n.xy / dot(abs(n), vec3(1));
        if (n.z < 0.0) {
            p = (1.0 - abs(p.yx)) * mix(vec2(-1), vec2(1), greaterThanEqual(p, vec2(0)));
        }
        highp vec2 xy = roundEven((p + 1.0) * 32767.5) * (2.0 / 65535.0) - 1.0;
        highp float z = 1.0 - abs(xy.x) - abs(xy.y);
        n = normalize(vec3(xy - sign(xy) * max(-z, 0.0), z));
    }
    highp float smoothness = clamp(1.0 - blur * blur, 0.0, 1.0);
    highp float amount = smoothness * (sqrt(smoothness) + 1.0 - smoothness);
    highp vec3 path = mix(-n, refract(-eye, n, 1.0 / max(ior, 1e-5)), amount);
    path = dot(path, path) > 1e-20 ? normalize(path) : -n;
    outward = normalize(reflect(n, path));
    highp vec3 tangent = eye - outward * dot(eye, outward);
    axis = tangent * inversesqrt(max(1e-12, dot(tangent, tangent)));
    highp float c = clamp(dot(-n, path), 0.0, 1.0);
    highp float cosine = sqrt(clamp(1.0 - ior * ior * (1.0 - c*c), 0.0, 1.0));
    return NxrSampleDiskFit(vec2(blur, sqrt(1.0 - cosine)));
}

/*
 * The 64-entry horizon row crosses zero between its central texels.
 * Reconstruct the two half-precision neighbors for both interfaces so
 * the projected disk retains partial coverage at grazing angles.
 */
highp float NxrDiskResponse(highp vec4 m, highp float x, highp float z) {
    highp vec2 q = m.xy * x + m.zw * z;
    highp float inv = inversesqrt(max(dot(q, q) + max(0.0, 1.0 - x * x - z * z), 1e-20));
    highp float density = abs(m.x * m.w - m.y * m.z) * inv * inv * inv;
    highp float u = clamp(0.5 + 0.5 * q.y * inv, 0.0, 1.0);
    u = roundEven(u * (63.0 * 256.0)) / 256.0;
    highp vec2 values = max((floor(u) + vec2(0, 1)) * (2.0 / 63.0) - 1.0, vec2(0));
    highp vec2 taps = unpackHalf2x16(packHalf2x16(values));
    highp float filtered = mix(taps.x, taps.y, fract(u));
    highp float cosine = unpackHalf2x16(packHalf2x16(vec2(filtered, 0))).x;
    return 0.318309886 * cosine * density / (1.0 + 1e-6 * density);
}

/*
 * Reject lighting below the actual interface even when the tilted
 * reflection transform maps that direction above its own horizon.
 */
highp float NxrVisibleIrradiance(highp vec4 m, highp float x, highp float z) {
    highp float fade = clamp(1.0 + 10.0 * (z + 0.001), 0.0, 1.0);
    return fade * NxrDiskResponse(m, x, z);
}

highp vec2 NxrGgxPair(int i) {
    highp uint bits = dfgTable[64 + i / 4][i & 3];
    return unpackHalf2x16(bits);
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

NxrBoundary NxrGgxBoundary(float2 basis, highp float btdf, float power, float3 tint, float3 through,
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
 * Inner-interface response uses critical-angle coordinates. Keep all
 * address calculations in high precision on OpenGL ES mobile hardware.
 */
highp vec4 NxrInterfaceLayers(highp vec2 grid, highp float width) {
    highp float depth = min(16.0 * width, 15.0);
    highp float layer = min(floor(depth), 14.0);
    highp vec2 pos = clamp(grid, 0.0, 1.0) * 63.0 + vec2(0.5, 64.5 + layer * 64.0);
    highp vec2 atlas = vec2(64, 1088);
    highp vec4 lower = textureLod(specularColorMap, pos / atlas, 0.0);
    highp vec4 upper = textureLod(specularColorMap, (pos + vec2(0,64)) / atlas, 0.0);
    return mix(lower, upper, depth - layer);
}

highp float NxrInterfaceEnergy(NXR_RENDER_AREA_PARAMETERS highp float power, highp float horizon,
                               highp float width, bool useGrid) {
    if (power <= 0.0) return 1.0;
    if (!useGrid) return NxrGgxBtdf(NXR_RENDER_AREA_ARGUMENTS power, horizon, width);
    return NxrInterfaceLayers(vec2(sqrt(sqrt(power)), horizon), width).a;
}

highp vec2 NxrGlassEnergy(highp float ior, highp float r, highp float nv, bool multi) {
    if (ior == 1.0) return vec2(0, 1);
    highp float a = abs(ior - 1.0) / (ior + 1.0);
    highp float horizon = sqrt(max(0.0, 1.0 - nv));
    highp vec2 grid = vec2(sqrt(a), horizon);
    if (ior < 1.0) {
        highp float critical = sqrt(1.0 - ior * ior);
        highp float offset = nv - critical;
        highp float span = offset > 0.0 ? 1.0 - critical : critical;
        grid = vec2(ior * ior, 0.5 * (1.0 + offset / max(span, 1e-8)));
    }
    highp vec4 fit = NxrInterfaceLayers(grid, r);
    highp float edge = 1.0;
    if (ior > 1.0) {
        highp vec2 brdf = (vec2(r, horizon) * 63.0 + 0.5) / vec2(64, 1088);
        fit.xy = textureLod(specularColorMap, brdf, 0.0).xy;
        fit.z = fit.w;
        edge = min(1.0, a * (2.33 / 0.33));
    }
    highp float f0 = a * a;
    highp float transmitted = (1.0 - f0) * fit.z;
    highp float energy = f0 * fit.x + fit.y + transmitted;
    return vec2(f0 * fit.x + edge * fit.y, transmitted) / (multi ? max(1e-6, energy) : 1.0);
}

NxrGraphLight NxrGraphWeights(NXR_RENDER_AREA_PARAMETERS int code, float3 base, float metal,
                              float roughness, float nv, float power, float level,
                              float3 tint, float transmission, bool useGrid, highp float surfaceIor) {
    NxrGraphLight result = NxrEmptyGraphLight();
    float3 white = float3(1.0, 1.0, 1.0);
    if (code == 9) {
        result.transmission = max(float3(0.0), base);
        result.diffuse = 0.0;
        return result;
    }
    if (code == 0 || code == 4) {
        return result;
    }
    // Reconstruct RGB10_A2 roughness at the input to the light integral.
    float lightRoughness = roundEven(1023.0 * roughness) * (1.0 / 1023.0);
    highp float horizon = sqrt(1.0 - nv);
    result.transform = NxrSampleDiskFit(vec2(lightRoughness, horizon));
    if (code == 3 || code == 7) {
        highp vec2 response = NxrGlassEnergy(surfaceIor, roughness, nv, code == 3);
        result.diffuse = 0.0;
        result.reflection = max(base, vec3(0)) * response.x;
        result.transmission = max(base, vec3(0)) * response.y;
        return result;
    }
    float2 p = float2(roughness, horizon) * 31.0;
    int2 cell = min(int2(p), int2(30, 30));
    float2 t = p - float2(cell);
    int first = cell.x + 32 * cell.y;
    highp vec2 basis;
    highp float edgeTerm = 0.0;
    if (useGrid) {
        highp vec2 center = (vec2(roughness, horizon) * 63.0 + 0.5) / vec2(64, 1088);
        vec3 sampleValue = textureLod(specularColorMap, center, 0.0).rgb;
        basis = sampleValue.rg;
        edgeTerm = sampleValue.b;
    } else {
        basis = mix(
            mix(NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS first),
                NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS first + 1), t.x),
            mix(NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS first + 32),
                NxrGgxPair(NXR_RENDER_AREA_ARGUMENTS first + 33), t.x), t.y);
    }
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
            float edge = useGrid ? edgeTerm : NxrGgxBilinear(NXR_RENDER_AREA_ARGUMENTS 2048 + first, 32, t);
            float3 atPeak = rho + (white - rho) * 0.462664366;
            conductor -= (white - tint) * atPeak * (17.6513846 * edge);
            result.reflection = metal * max(conductor, white * 0.0);
        }
        /*
         * Reuse the interface sample unless a specular level adjustment
         * changes the dielectric coating alone. The reservoir depends on
         * the relative energy of both dielectric lobes.
         */
        highp float paintPower = clamp(power * level, 0.0, 1.0);
        highp float through = 1.0;
        if (metal < 1.0 && (transmission > 0.0 || (multi && paintPower == power))) {
            through = NxrInterfaceEnergy(NXR_RENDER_AREA_ARGUMENTS power, horizon, roughness, useGrid);
        }
        if (metal < 1.0 && transmission < 1.0) {
            highp float reflected = through;
            if (multi && paintPower != power) {
                reflected = NxrInterfaceEnergy(NXR_RENDER_AREA_ARGUMENTS paintPower, horizon, roughness, useGrid);
            }
            NxrBoundary paint = NxrGgxBoundary(basis, reflected, paintPower, tint, white * 0.0, multi);
            result.reflection += (1.0 - metal) * (1.0 - transmission) * paint.reflection;
            float3 r = paint.reflection;
            result.diffuse = max(0.0, 1.0 - max(max(r.x, r.y), r.z));
        }
        if (metal < 1.0 && transmission > 0.0) {
            NxrBoundary solid = NxrGgxBoundary(basis, through, power, tint, sqrt(rho), multi);
            result.reflection += (1.0 - metal) * transmission * solid.reflection;
            result.transmission = (1.0 - metal) * solid.transmission;
        }
    }
    return result;
}

// Resolve the RGB10_A2 closure and RGB9_E5 radiance in registers. Summing
// before rounding gives each lobe a single shared exponent across all lights.
// Keep the full precision forward range outside the deferred formats' gamut.
vec3 NxrResolveDirect(vec3 color, vec3 light, bool doublePass) {
    float peak = max(color.x, max(color.y, color.z));
    float flux = max(light.x, max(light.y, light.z));
    if (peak > 8.0 || flux > 65408.0 || min(light.x, min(light.y, light.z)) < 0.0) {
        return doublePass ? color * color * light : color * light;
    }
    float scale = peak > 2.0 ? (peak > 4.0 ? 8.0 : 4.0) : (peak > 1.0 ? 2.0 : 1.0);
    float unit = exp2(max(-16.0, floor(log2(max(flux, 1e-8)))) - 8.0);
    if (flux >= 511.5 * unit) {
        unit *= 2.0;
    }
    float3 coefficient = floor(color * (1023.0 / scale) + 0.5);
    float3 radiance = floor(light / unit + 0.5);
    vec3 product = coefficient * radiance * (scale * unit / 1023.0);
    if (doublePass) product *= coefficient * (scale / 1023.0);
    return product;
}

vec3 NxrResolveDirect(vec3 color, vec3 light) {
    return NxrResolveDirect(color, light, false);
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
inline constexpr auto kGlesRectAreaContribution = R"glsl(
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
    bool translucent, inout vec3 diffuseFlux,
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
            mat3 areaFrame = translucent ? NxrAreaFrame(normalize(center), view) : basis;
            float diffuseArea = NxrAreaFormFactor(areaFrame, center, width, height);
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
                diffuseFlux += (0.318309886 * diffuseArea) * luminance.rgb;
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

#endif  // NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_RECT_AREA_SHADING_H
