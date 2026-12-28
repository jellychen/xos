/**
 * @file lit-shading.h
 * @brief Metal forward material evaluation and light accumulation.
 */

#ifndef NXR_ADAPTER_METAL_LIT_SHADING_H
#define NXR_ADAPTER_METAL_LIT_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Define normalization, derivatives and normal mapping for this backend.
 */
inline constexpr auto kMetalLitNormalFunctions = R"shader(
NXR_CONSTANT float nxrInvPi = 0.3183098861837907;
NXR_CONSTANT float nxrEnvironmentMaxLevel = 5.0;

float NxrSaturate(float x) {
    return clamp(x, 0.0, 1.0);
}

float3 NxrUnit(float3 vector) {
    return vector * rsqrt(max(dot(vector, vector), 1e-20));
}

#if __METAL_VERSION__ >= 230
float3 NxrNormalAcrossPixel(float4 center, float4 edge, float direction, float3 normal) {
    // The edge is half a pixel from the center. Extrapolate the linear normal/W and
    // reciprocal W to the neighbor center, cancelling their common denominator.
    const float step = direction * 2.0;
    const float4 numerator = float4(center.xyz, 1.0) * (edge.w * (1.0 + step)) -
                             float4(edge.xyz, 1.0) * (center.w * step);
    return numerator.w == 0.0 ? normal :
                                NxrUnit(numerator.xyz) * copysign(1.0, numerator.w);
}

float3 NxrPrimitiveNormalDerivative(float4 center, float4 left, float4 top,
                                    float2 lane, float3 normal, float4x4 worldToView) {
    // Pair pixel centers as dFdx/dFdy do, using the current primitive even at partial quad
    // coverage. Metal helper-lane derivatives can vary here and make highlights and LOD flicker.
    const float3 dx = NxrNormalAcrossPixel(center, left, lane.x, normal) - normal;
    const float3 dy = NxrNormalAcrossPixel(center, top, lane.y, normal) - normal;
    return max(abs((worldToView * float4(dx, 0.0)).xyz),
               abs((worldToView * float4(dy, 0.0)).xyz));
}

template <typename T>
T NxrProjectedGradient(T center, T edge, float centerW, float edgeW, float lane) {
    // Convert the half-pixel offset to the other lane of this 2x2 quad in perspective space.
    const float oppositeW = edgeW + (edgeW - centerW) * (2.0 * lane);
    return oppositeW == 0.0 ? T(0.0) : (center - edge) * (2.0 * centerW / oppositeW);
}

float2 NxrUvPair(float2 coordinates, bool) {
    return coordinates;
}

float2 NxrUvPair(float4 coordinates, bool secondPair) {
    return secondPair ? coordinates.zw : coordinates.xy;
}

template <typename T>
float4 NxrPrimitiveGradient(interpolant<T, interpolation::perspective> coordinates,
                            float2 uv, float clipW, float2 edgeW, float2 lane,
                            bool secondPair = false) {
    // Derive the mip from this primitive. Helper lanes from another triangle can change
    // the background color and the thickness sampled by refraction.
    const float2 left = float2(0.0, 0.5);
    const float2 top = float2(0.5, 0.0);
    const float2 dx = NxrProjectedGradient(
        uv, NxrUvPair(coordinates.interpolate_at_offset(left), secondPair), clipW, edgeW.x, lane.x);
    const float2 dy = NxrProjectedGradient(
        uv, NxrUvPair(coordinates.interpolate_at_offset(top), secondPair), clipW, edgeW.y, lane.y);
    return float4(dx, dy);
}

float2x3 NxrPrimitivePositionGradient(interpolant<float3, interpolation::perspective> position,
                                     float3 center, float clipW, float2 edgeW, float2 lane) {
    // Match the UV gradient's two pixel pairs so the cotangent frame stays on this triangle.
    const float3 left = position.interpolate_at_offset(float2(0.0, 0.5));
    const float3 top = position.interpolate_at_offset(float2(0.5, 0.0));
    return float2x3(NxrProjectedGradient(center, left, clipW, edgeW.x, lane.x),
                    NxrProjectedGradient(center, top, clipW, edgeW.y, lane.y));
}

float4 NxrMaterialGradient(interpolant<float4, interpolation::perspective> first,
                          interpolant<float4, interpolation::perspective> second,
                          float4 uv01, float4 uv23, float4 rowX, float4 rowY,
                          float clipW, float2 edgeW, float2 lane) {
    // Use the same UV set as NxrTextureUv and differentiate its affine transform.
    const float channel = rowX.w;
    const float4 gradient = channel < 1.0
        ? NxrPrimitiveGradient(first, uv01.xy, clipW, edgeW, lane)
        : channel < 2.0 ? NxrPrimitiveGradient(first, uv01.zw, clipW, edgeW, lane, true)
        : channel < 3.0 ? NxrPrimitiveGradient(second, uv23.xy, clipW, edgeW, lane)
                        : NxrPrimitiveGradient(second, uv23.zw, clipW, edgeW, lane, true);
    if (channel < 0.0) {
        return gradient;
    }
    return float4(dot(rowX.xy, gradient.xy), dot(rowY.xy, gradient.xy),
                  dot(rowX.xy, gradient.zw), dot(rowY.xy, gradient.zw));
}
#endif

float3 NxrNormal(float3 vertexNormal, float3 position, float face) {
    if (dot(vertexNormal, vertexNormal) > 1e-20) {
        return NxrUnit(vertexNormal) * face;
    }
    // A flat primitive normal reconstructed from its world-space position.
    return NxrUnit(cross(NXR_DX(position), NXR_DY(position)));
}

float3 NxrAuthoredNormal(float3 n, float3 t, float3 b, float3 map, float face) {
    // The supplied axes are transformed at each vertex, then normalized after interpolation.
    return NxrUnit((NxrUnit(t) * map.x + NxrUnit(b) * map.y) * face + n * map.z);
}

float3 NxrCotangentNormal(float3 n, float2x3 position, float4 uv, float3 map, float face) {
    // Reconstruct the cotangent frame from the UV gradients, preserving mirrored UVs.
    // Metal raster Y increases downwards. The reference frame differentiates upwards.
    float3 x = cross(-position[1], n);
    float3 y = cross(n, position[0]);
    float3 tangent = x * uv.x - y * uv.z;
    float3 bitangent = x * uv.y - y * uv.w;
    float scale = rsqrt(max(max(dot(tangent, tangent), dot(bitangent, bitangent)), 1e-20));
    return NxrUnit((tangent * map.x + bitangent * map.y) * (scale * face) + n * map.z);
}

float3 NxrBumpedNormal(float3 n, float2x3 position, float2 heightGradient, float face) {
    // Project the height's screen-space gradient onto the surface (Mikkelsen's formulation).
    float3 dx = NxrUnit(position[0]);
    float3 dy = NxrUnit(-position[1]);
    float3 x = cross(dy, n);
    float3 y = cross(n, dx);
    float determinant = dot(dx, x) * face;
    return NxrUnit(abs(determinant) * n - sign(determinant) * (heightGradient.x * x + heightGradient.y * y));
}

)shader";

/**
 * @brief Read the packed Fresnel coefficients through this backend's material bindings.
 */
inline constexpr auto kMetalLitDfgSampling = R"shader(// Both Fresnel coefficients are stored as linearly filterable base-255 digit pairs.
float2 NxrDfgLookup(float4 packedDfg) {
    return packedDfg.rb + packedDfg.ga * (1.0 / 255.0);
}

)shader";

/**
 * @brief Address and sample the Metal environment atlas.
 */
inline constexpr auto metalLitEnvironmentSampling = R"shader(float3 NxrEnvironmentRay(float3 ray, float4 rotation) {
    /*
     * A level horizon stores cos(-yaw), sin(-yaw), 0, 0. For a tilted
     * panorama the same lanes hold the inverse quaternion in W Y X Z order.
     * Both paths are uniform across the draw, including the SSR fallback.
     */
    if (rotation.z == 0.0 && rotation.w == 0.0) {
        return float3(rotation.x * ray.x + rotation.y * ray.z, ray.y,
                      rotation.x * ray.z - rotation.y * ray.x);
    }
    float3 v = rotation.zyw;
    return ray + 2.0 * cross(v, cross(v, ray) + rotation.x * ray);
}

float3 NxrEnvironmentFace(float3 ray) {
    float3 axes = abs(ray);
    if (axes.x >= axes.y && axes.x >= axes.z) {
        bool positive = ray.x >= 0.0;
        float2 uv = float2(positive ? -ray.z : ray.z, -ray.y) * (0.5 / axes.x) + 0.5;
        return float3(uv, positive ? 0.0 : 1.0);
    }
    if (axes.y >= axes.z) {
        bool positive = ray.y >= 0.0;
        float2 uv = float2(ray.x, positive ? ray.z : -ray.z) * (0.5 / axes.y) + 0.5;
        return float3(uv, positive ? 2.0 : 3.0);
    }
    bool positive = ray.z >= 0.0;
    float2 uv = float2(positive ? ray.x : -ray.x, -ray.y) * (0.5 / axes.z) + 0.5;
    return float3(uv, positive ? 4.0 : 5.0);
}

// Uploaded cubes and rendered cubes both include a one-texel cross-face gutter.
float3 NxrMaterialCube(texture2d<float> map, sampler filterSampler, float3 ray, bool captured) {
    float3 location = NxrEnvironmentFace(ray);
    if (captured) {
        location.x = 1.0 - location.x;
    }
    float2 extent = float2(map.get_width(), map.get_height());
    float row = floor(location.z / 3.0);
    float2 tile = float2(location.z - 3.0 * row, row);
    float stride = extent.x / 3.0;
    float2 uv = (tile * stride + 1.0 + location.xy * (stride - 2.0)) / extent;
    return map.sample(filterSampler, uv, level(0.0)).rgb;
}

// Resolve texture metadata once and pass it to every tap of the lighting lobe.
struct NxrRadianceLayout {
    float2 extent;
    float base;
    float lastBand;
    bool linear;
};

NxrRadianceLayout NxrRadianceAtlas(texture2d<float> map, bool linear) {
    float2 extent = float2(map.get_width(), map.get_height());
    float base = float(int(extent.x) / 3 - 2);
    return NxrRadianceLayout{extent, base, base == 512.0 ? 6.0 : nxrEnvironmentMaxLevel, linear};
}

float4 NxrEnvironmentAddress(float3 ray, float4 rotation) {
    float3 location = NxrEnvironmentFace(NxrEnvironmentRay(ray, rotation));
    float row = floor(location.z / 3.0);
    float2 tile = float2(location.z - 3.0 * row, row);
    // Share the in-face coordinates and gutter offset between the two roughness taps.
    return float4(tile + clamp(location.xy, 0.0, 1.0), 2.0 * tile + 1.0);
}

float2 NxrEnvironmentUV(float4 address, float band, float nominal, NxrRadianceLayout atlas) {
    // A constant environment has no bands. A 128-texel capture can repeat its minimum face
    // size at the last level, but its row starts after the preceding geometric sequence.
    if (atlas.base < 0.0) {
        return float2(0.5);
    }
    float lower = 2.0 * (atlas.base + 2.0);
    float halfBase = atlas.base * 0.5;
    float2 origin = band < 2.0 ? float2(0.0, lower * band)
        : float2(3.0 * (halfBase + 2.0), lower + 2.0 * (halfBase - 2.0 * nominal + 2.0 * (band - 2.0)));
    return (origin + max(8.0, nominal) * address.xy + address.zw) / atlas.extent;
}

float3 NxrEnvironmentSample(texture2d<float> map, sampler filterSampler, float4 address,
                            float band, float nominal, NxrRadianceLayout atlas) {
    // Explicit level zero avoids implicit derivatives across faces and packed bands.
    float2 uv = NxrEnvironmentUV(address, band, nominal, atlas);
    float4 color = map.sample(filterSampler, uv, level(0.0));
    return atlas.linear ? color.rgb : color.rgb * color.a * 16.0;
}

float3 NxrEnvironmentIrradiance(texture2d<float> map, sampler filterSampler, float3 normal, float4 environment, float4 rotation) {
    NxrRadianceLayout atlas = NxrRadianceAtlas(map, environment.w < 0.0);
    float4 address = NxrEnvironmentAddress(normal, rotation);
    return NxrEnvironmentSample(map, filterSampler, address, atlas.lastBand,
                                atlas.base * exp2(-atlas.lastBand), atlas);
}

float3 NxrEnvironmentBands(texture2d<float> map, sampler filterSampler, float3 ray, float bandPosition,
                              float4 rotation, NxrRadianceLayout atlas) {
    float band = floor(bandPosition);
    float nominal = atlas.base * exp2(-band);
    float4 address = NxrEnvironmentAddress(ray, rotation);
    float3 sharp = NxrEnvironmentSample(map, filterSampler, address, band, nominal, atlas);
    // At an exact level or on a one-texel environment there is no second contributing tap.
    if (band >= atlas.lastBand || band == bandPosition || atlas.base < 0.0) {
        return sharp;
    }
    float3 soft = NxrEnvironmentSample(map, filterSampler, address, band + 1.0, nominal * 0.5, atlas);
    return mix(sharp, soft, bandPosition - band);
}

float3 NxrEnvironmentRadiance(texture2d<float> map, sampler filterSampler, float3 ray, float roughness,
                              float4 rotation, NxrRadianceLayout atlas) {
    float bandPosition = roughness * (2.0 - roughness) * atlas.lastBand;
    return NxrEnvironmentBands(map, filterSampler, ray, bandPosition, rotation, atlas);
}

float3 NxrEnvironmentRadiance(texture2d<float> map, sampler filterSampler, float3 ray, float roughness, float4 environment, float4 rotation) {
    return NxrEnvironmentRadiance(map, filterSampler, ray, roughness, rotation,
                                  NxrRadianceAtlas(map, environment.w < 0.0));
}

)shader";

/**
 * @brief Lighting evaluation shared by both fragment entry points.
 */
inline constexpr auto kMetalLitShadingBody = R"shader(
    // A shadow receiver uses only its geometric normal. Skip gradients and material samples.
    int materialMaps = int(material[5].w);
    float4 rasterCoverage = float4(float(alphaToCoverage), rasterMaterial.coverage.y, clipCoverage, 0.0);
    if (!nxrPbrMaterial && material[5].y < 0.0) {
        int outputMode = int(-material[5].y);
        float4 color;
        if (outputMode == 5) {
            color = NxrSpriteColor(NXR_BASE_ALPHA_ARGUMENTS material[0], uv, NXR_MAP_UV(4),
                input.position, lighting.raster.fog, materialMaps, material[7].w, material[3].z,
                material[5].x > 0.0, rasterCoverage);
        } else if (outputMode == 6) {
            // Baked unlit shading reuses forward samplers and returns before the light loops.
            float4 base = material[0] * input.vertexColor;
            if ((materialMaps & 1) != 0) {
                base *= NXR_SAMPLE(baseMap, uv);
            }
            float threshold = material[3].z;
            float opacity = material[7].w;
            float coverage = material[5].x > 0.0 ? base.a : 1.0;
            if ((materialMaps & 8) != 0) {
                coverage *= NXR_SAMPLE(aoMap, NXR_MAP_UV(4)).g;
            }
            bool blend = material[3].x > 0.0;
            bool hashed = rasterMaterial.coverage.z > 0.0;
            // Preserve a glTF-style MASK as the unfaded silhouette. Hashing includes the fade.
            float alpha = coverage * (hashed || threshold == 0.0 ? opacity : 1.0);
            if (alphaToCoverage) {
                alpha = NxrAlphaCoverage(alpha * clipCoverage, threshold);
            }
            // The hash needs object-position derivatives before any per-pixel discard.
            float hashThreshold = hashed ? NxrAlphaHashThreshold(input.hashPosition) : 0.0;
            if (alpha < hashThreshold || (alphaToCoverage ? alpha == 0.0 : alpha < threshold)) {
                NXR_DISCARD();
            }
            if (!alphaToCoverage) {
                alpha = blend ? (threshold > 0.0 && !hashed ? opacity : alpha) : 1.0;
            } else if (threshold > 0.0 && !hashed) {
                alpha *= opacity;
            }

            float3 irradiance = float3(1.0);
            if ((materialMaps & 64) != 0) {
                irradiance = NXR_SAMPLE(specularIntensityMap, NXR_MAP_UV(8)).rgb *
                             (material[9].x * nxrInvPi);
            }
            if ((materialMaps & 2) != 0) {
                float ao = NXR_SAMPLE(propertyMap, NXR_MAP_UV(1)).r;
                irradiance *= 1.0 + (ao - 1.0) * material[3].w;
            }
            float3 outgoing = base.rgb * irradiance;
            if (NxrBasicCubeEnabled(material[5].y, material[10])) {
                int flags = int(material[10].w);
                bool captured = (flags & 2) != 0;
                float3 ray = NxrBasicCubeLookup(worldTangent.xyz, worldBitangent, face, flags,
                    material[6].xyz, material[7].xyz, material[8].xyz);
                float3 cube = NxrMaterialCube(environmentMap, environmentMapSampler, ray, captured);
                float strength = (materialMaps & 128) != 0
                    ? NXR_SAMPLE(specularColorMap, NXR_MAP_UV(9)).r : 1.0;
                outgoing = NxrBasicCubeBlend(outgoing, cube, material[10].z, strength * material[10].x);
            }
            float visibility = NxrFogVisibility(input.position, lighting.raster.fog,
                                                (materialMaps & 524288) != 0);
#ifdef NXR_MULTISAMPLE_SRGB
            /*
             * The opaque mirror is drawn into a display-encoded target.
             * Convert the linear cube sample exactly once, before fog.
             */
            if (lighting.raster.fog.range.w < 0.0) {
                color = NxrFogged(float4(outgoing, 1.0), lighting.raster.fog, visibility);
                color.a = alpha;
            } else
#endif
            {
                color = NxrCoverageColor(float4(outgoing, alpha), lighting.raster.fog,
                                         visibility, blend || !alphaToCoverage);
            }
        } else {
            float opacity = outputMode == 1 ? material[7].w : 1.0;
            if (!NxrDepthMaterialCovers(NXR_BASE_ALPHA_ARGUMENTS uv, NXR_MAP_UV(4),
                                        materialMaps, opacity, material[3].z)) {
                NXR_DISCARD();
            }
            color = NxrDepthMaterialColor(input.clipDepth, outputMode, opacity);
        }
        float3 normal = NxrNormal(worldNormal, worldPosition, face);
        float roughness = 1.0;
        NXR_OUTPUT(color);
    }
    if (!nxrPbrMaterial && (materialMaps & 8388608) != 0) {
        float3 normal = NxrNormal(worldNormal, worldPosition, face);
        float roughness = 1.0;
        float4 color(0.0);
        // The unshadowed specialization has no atlas resources in its signature.
        if (NXR_RECEIVE_SHADOWS) {
            color = NxrShadowMaterialColor(lighting, shadowData, shadowMap, input.position,
                worldPosition, normal, material[0].rgb, material[7].w, (materialMaps & 524288) != 0);
        if (alphaToCoverage) {
            color *= clipCoverage;
        }
        }
        NXR_OUTPUT(color);
    }
#if __METAL_VERSION__ >= 230
    // Reuse the same primitive sample positions for roughness and all explicit texture gradients.
    const float4 leftNormal = input.worldNormalAndClipW.interpolate_at_offset(float2(0.0, 0.5));
    const float4 topNormal = input.worldNormalAndClipW.interpolate_at_offset(float2(0.5, 0.0));
    const float2 edgeW = float2(leftNormal.w, topNormal.w);
    const float2 lane = 1.0 - 2.0 * float2(uint2(input.position.xy) & 1u);
#endif
    // Missing maps evaluate to their exact white fallback.
    float4 base = material[0];
    if ((materialMaps & 1) != 0) {
#if __METAL_VERSION__ >= 230
        if (baseMap.get_num_mip_levels() > 1) {
            const float4 gradient = NxrPrimitiveGradient(
                input.uv, uv, worldNormalAndClipW.w, edgeW, lane);
            base *= NXR_SAMPLE_VOLUME(baseMap, uv, gradient);
        } else
#endif
        {
            base *= NXR_SAMPLE(baseMap, uv);
        }
    }
    base *= input.vertexColor;
    // Coverage is evaluated in the alpha map's own UV space, before hashing or testing.
    if (nxrHasSubstrateEffects && material[52].z > 0.0) {
        base.a *= NXR_SAMPLE_DATA(6, NXR_ALPHA_UV).g;
    }
    bool alphaHash = rasterMaterial.coverage.z > 0.0;
    if (alphaHash) {
        float threshold = NxrAlphaHashThreshold(input.hashPosition);
        if (!nxrPbrMaterial && (materialMaps & 1048576) != 0) {
            /*
             * View-space materials sample opacity inside their shared coverage path.
             */
            rasterCoverage.w = threshold;
        } else {
            if (!nxrPbrMaterial && material[2].w >= 0.0 && (materialMaps & 8) != 0) {
                base.a *= NXR_SAMPLE(aoMap, NXR_MAP_UV(4)).g;
            }
            float alpha = base.a * material[7].w * clipCoverage;
            if (alphaToCoverage) {
                alpha = NxrAlphaCoverage(alpha, material[3].z);
            }
            // Reject the rest of the lighting work for samples outside the stochastic cutout.
            if (alpha < threshold || (!alphaToCoverage && alpha < material[3].z)) {
                NXR_DISCARD();
            }
        }
    }
    float4 channels = float4(1.0);
    if ((materialMaps & 2) != 0) {
        channels = NXR_SAMPLE(propertyMap, NXR_MAP_UV(1));
    }
    bool flatNormal = (materialMaps & 131072) != 0;
    float3 geometricNormal;
#if __METAL_VERSION__ >= 230
    if (flatNormal) {
        // Sample two points on the same primitive so a neighboring face cannot flip the normal.
        const float3 left = input.worldPosition.interpolate_at_offset(float2(0.0, 0.5));
        const float3 top = input.worldPosition.interpolate_at_offset(float2(0.5, 0.0));
        geometricNormal = NxrUnit(cross(worldPosition - left, top - worldPosition));
    } else
#endif
    {
        geometricNormal = NxrNormal(flatNormal ? float3(0.0) : worldNormal, worldPosition, face);
    }
    float3 normal = geometricNormal;
    // These branches are uniform per draw and keep unmapped surfaces sampler-free here.
    if (material[1].w == 1.0) {
        float2 surfaceUv = NXR_MAP_UV(2);
        float3 mapped = NXR_SAMPLE(surfaceMap, surfaceUv).xyz * 2.0 - 1.0;
        mapped.xy *= material[3].xy;
        normal = abs(worldTangent.w) > 0.5
            ? NxrAuthoredNormal(normal, worldTangent.xyz, worldBitangent, mapped, face)
            : NxrCotangentNormal(normal, NXR_POSITION_GRADIENT, NXR_UV_GRADIENT(2, surfaceUv), mapped, face);
    } else if (material[1].w == 2.0) {
        float2 surfaceUv = NXR_MAP_UV(2);
        float3 mapped = NXR_SAMPLE(surfaceMap, surfaceUv).xyz * 2.0 - 1.0;
        normal = NxrUnit(NXR_TRANSFORM_NORMAL(mapped)) * face;
    } else if (material[1].w == 3.0) {
        float2 surfaceUv = NXR_MAP_UV(2);
        float4 uvGradient = NXR_UV_GRADIENT(2, surfaceUv);
        float height = NXR_SAMPLE(surfaceMap, surfaceUv).r;
        // The second height sample follows the upward derivative used by the bump frame.
        float2 gradient = float2(NXR_SAMPLE(surfaceMap, surfaceUv + uvGradient.xy).r - height,
                                 NXR_SAMPLE(surfaceMap, surfaceUv - uvGradient.zw).r - height);
        normal = NxrBumpedNormal(normal, NXR_POSITION_GRADIENT, gradient * material[4].x, face);
    }
    // Screen-lighting entry points also write a roughness guide, even for unlit normals.
    float roughness = 1.0;
    if (!nxrPbrMaterial && (materialMaps & 65536) != 0) {
        // MeshNormalMaterial encodes the fully mapped view-space normal without illumination.
        float3 encoded = NxrUnit((lighting.worldToView * float4(normal, 0.0)).xyz) * 0.5 + 0.5;
        float opacity = material[7].w;
        float alpha = alphaToCoverage ? opacity * clipCoverage : opacity;
        float rgbScale = alphaToCoverage && rasterCoverage.y <= 0.0 ? 1.0 : alpha;
        NXR_OUTPUT(float4(encoded * rgbScale, alpha));
    }
    if (!nxrPbrMaterial && (materialMaps & 1048576) != 0) {
        // The default zero response buffers preserve the baked shading under screen lighting.
        const float4 color = NxrViewColor(NXR_MATCAP_ARGUMENTS base, worldPosition, normal,
            material[2], lighting.eyeDirection.w > 0.0,
            NXR_MAP_UV(4), input.position, lighting.worldToView, lighting.raster.fog, materialMaps,
            material[7].w, material[3].z, material[5].x > 0.0, rasterCoverage);
        NXR_OUTPUT(color);
    }
    float3 view = lighting.eyeDirection.w > 0.0
        ? lighting.eyeDirection.xyz : NxrUnit(lighting.camera.xyz - worldPosition);
    // Use the unperturbed tangent frame. Perturbing the normal leaves the brush direction in
    // the material's UV frame, as in the reference anisotropic GGX model.
    float anisotropy = nxrHasSubstrateEffects ? material[49].z : 0.0;
    float3 anisotropicTangent = float3(0.0);
    float3 anisotropicBitangent = float3(0.0);
    float2 anisotropicView = float2(0.0);
    if (anisotropy > 0.0) {
        float2 brush = material[49].xy / anisotropy;
        if (material[49].w > 0.0) {
            float3 directionMap = NXR_SAMPLE_DATA(0, NXR_MAP_UV(13)).rgb;
            float2 direction = directionMap.rg * 2.0 - 1.0;
            float lengthSquared = dot(direction, direction);
            // Bilinear filtering can cancel opposite directions at the center of the texture.
            direction = lengthSquared > 1e-20 ? direction * rsqrt(lengthSquared)
                                               : float2(1.0, 0.0);
            brush = brush.x * direction + brush.y * float2(-direction.y, direction.x);
            anisotropy *= directionMap.b;
        }
        float3 tangent;
        float3 bitangent;
        if (abs(worldTangent.w) > 0.5) {
            // Normalize the interpolated axes individually to preserve the authored frame.
            tangent = NxrUnit(worldTangent.xyz) * face;
            bitangent = NxrUnit(worldBitangent) * face;
        } else {
            // A normal texture defines the UV chart when the glTF primitive omits tangents.
            float2 tangentUv = uv01.xy;
            if (material[1].w == 1.0) {
                tangentUv = NXR_MAP_UV(2);
            }
#ifdef NXR_CLEARCOAT
            else if ((materialMaps & 1024) != 0) {
                tangentUv = NXR_MAP_UV(12);
            }
#endif
            float3 x = cross(NXR_DY(worldPosition), geometricNormal);
            float3 y = cross(geometricNormal, NXR_DX(worldPosition));
            float2 du = NXR_DX(tangentUv);
            float2 dv = NXR_DY(tangentUv);
            tangent = (x * du.x + y * dv.x) * face;
            bitangent = (x * du.y + y * dv.y) * face;
            // One scale for both axes retains the relative gradients of the UV chart.
            float scale = rsqrt(max(max(dot(tangent, tangent), dot(bitangent, bitangent)), 1e-20));
            tangent *= scale;
            bitangent *= scale;
        }
        anisotropicTangent = tangent * brush.x + bitangent * brush.y;
        anisotropicBitangent = bitangent * brush.x - tangent * brush.y;
        // A degenerate UV chart has no defined direction, so preserve isotropic reflection.
        if (max(dot(tangent, tangent), dot(bitangent, bitangent)) < 1e-12) {
            anisotropy = 0.0;
        }
        anisotropicView = float2(dot(anisotropicTangent, view), dot(anisotropicBitangent, view));
    }
    const bool standard = nxrPbrMaterial;
    float fogVisibility = NxrFogVisibility(input.position, lighting.raster.fog,
                                          (materialMaps & 524288) != 0);
    float transmission = 0.0;
    if (NXR_MAY_TRANSMIT && standard) {
        transmission = material[6].x;
        if ((materialMaps & 16) != 0) {
#if __METAL_VERSION__ >= 230
            const float4 gradient = NxrPrimitiveGradient(
                input.volumeUv, volumeUv.xy, worldNormalAndClipW.w, edgeW, lane);
#endif
            transmission *= NXR_SAMPLE_VOLUME(transmissionMap, volumeUv.xy, gradient).r;
        }
        transmission = NxrSaturate(transmission);
    }
    float diffuseWeight = 1.0 - transmission;
    float opticalAlpha = 1.0;
    float nv = NxrSaturate(dot(normal, view));
    bool lambert = !standard && material[2].w == 0.0;
    bool toon = !standard && (materialMaps & 4194304) != 0;
    if (!alphaHash && !standard && (materialMaps & 8) != 0) {
        base.a *= NXR_SAMPLE(aoMap, NXR_MAP_UV(4)).g;
    }
    float3 diffuse = base.rgb * nxrInvPi;
    float diffuseRoughness = 0.0;
    float diffuseNorm = 1.0;
    float3 diffuseSingle = float3(0.0);
    float3 diffuseMultiple = float3(0.0);
    float3 dielectric = material[2].xyz;
    float3 f0 = dielectric;
    float dielectricF90 = 1.0;
    float f90 = 1.0;
    float3 ambientIrradiance = lighting.ambient.rgb;
    if (lighting.ambient.w > 0.0) {
        // View collection sums hemisphere lights and probes in world space before shading.
        ambientIrradiance += lighting.diffuseGradient[0].rgb * normal.x +
                             lighting.diffuseGradient[1].rgb * normal.y +
                             lighting.diffuseGradient[2].rgb * normal.z;
        if (lighting.ambient.w > 1.0) {
            // Only higher-order probe data needs the five quadratic terms.
            ambientIrradiance +=
                lighting.diffuseCurvature[0].rgb * (normal.x * normal.y) +
                lighting.diffuseCurvature[1].rgb * (normal.y * normal.z) +
                lighting.diffuseCurvature[2].rgb * (normal.z * normal.z) +
                lighting.diffuseCurvature[3].rgb * (normal.x * normal.z) +
                lighting.diffuseCurvature[4].rgb * (normal.x * normal.x - normal.y * normal.y);
        }
    }
    float3 indirect = ambientIrradiance * diffuse;
    float cubeBlend = standard ? 0.0 : material[10].z;
    float4 envRotation = float4(lighting.environment.yz,
        lighting.environmentBoxMinimum.w, lighting.environmentBoxMaximum.w);
    if (!standard && !toon && cubeBlend == 0.0 && lighting.environment.x > 0.0) {
        // The final atlas band is the cosine integral divided by pi, matching Lambert response.
        float3 irradiance = NxrEnvironmentIrradiance(
            environmentMap, radianceSampler, normal, lighting.environment, envRotation);
        float3 radiance = irradiance;
#ifdef NXR_RECEIVE_SHADOWS
        if (NXR_RECEIVE_SHADOWS && lighting.diffuseGradient[1].w > 0.0) {
            NxrEnvironmentVisibility(lighting, NXR_AREA_SHADOW_ARGUMENTS
                int(lighting.diffuseGradient[1].w), worldPosition, normal, normal, 1.0,
                irradiance, radiance);
        }
#endif
        indirect += base.rgb * lighting.environment.x * irradiance;
    }
    float classicOcclusion = 1.0;
    if (!standard) {
        // Classic light maps reuse the PBR specular-intensity sampler, with independent UVs.
        if (material[9].x != 0.0) {
            indirect += NXR_SAMPLE(specularIntensityMap, NXR_MAP_UV(8)).rgb *
                        (material[9].x * diffuse);
        }
        if (lambert) {
            classicOcclusion = mix(1.0, channels.r, material[3].w);
        } else if ((materialMaps & 128) != 0) {
            // Phong retains its separate gloss and alpha textures while borrowing this sampler.
            classicOcclusion = mix(
                1.0, NXR_SAMPLE(specularColorMap, NXR_MAP_UV(9)).r, material[3].w);
        }
        indirect *= classicOcclusion;
    }
    float3 ambientDiffuse = indirect;
    float3 compensation = float3(1.0);
    float3 broadReflection = float3(0.0);
    float filmCoverage = 0.0;
    float3 filmFresnel = float3(0.0);
    float3 sheenColor = float3(0.0);
    float sheenStrength = 0.0;
    float sheenViewAlbedo = 0.0;
    float sheenInverseAlpha = 0.0;
    float2 sheenCurve = float2(0.0);
#ifdef NXR_CLEARCOAT
    float coatCoverage = 0.0;
    float coatRoughness = 1.0;
    float coatNv = 0.0;
    float coatTransmittance = 1.0;
    float3 coatNormal = geometricNormal;
    float3 coatRadiance = float3(0.0);
#endif
    if (standard) {
        float metal = NxrSaturate(material[2].y * channels.b);
#if __METAL_VERSION__ >= 230
        // The fallback geometric normal is flat on its primitive, so its variance is zero.
        float3 derivative = float3(0.0);
        if (dot(worldNormal, worldNormal) > 1e-20) {
            derivative = NxrPrimitiveNormalDerivative(
                worldNormalAndClipW, leftNormal, topNormal, lane, geometricNormal * face,
                lighting.worldToView);
        }
#else
        // Older Metal language versions use hardware derivatives in view space.
        float3 viewNormal = (lighting.worldToView * float4(geometricNormal, 0.0)).xyz;
        float3 derivative = max(abs(NXR_DX(viewNormal)), abs(NXR_DY(viewNormal)));
#endif
        float variance = max(max(derivative.x, derivative.y), derivative.z);
        bool highQuality = lighting.diffuseGradient[0].w > 0.0;
        roughness = NxrFilteredRoughness(material[2].x * channels.g, variance, highQuality);
#ifdef NXR_CLEARCOAT
        // Authoring flags are uniform across the draw, so map derivatives remain defined
        // even where the clearcoat coverage texture fades the layer out.
        if (nxrHasClearcoat && material[10].x > 0.0) {
            coatCoverage = material[10].x;
            if ((materialMaps & 256) != 0) {
                coatCoverage *= NXR_SAMPLE(clearcoatMap, NXR_MAP_UV(10)).r;
            }
            coatCoverage = NxrSaturate(coatCoverage);
            coatRoughness = material[10].y;
            if ((materialMaps & 512) != 0) {
                coatRoughness *= NXR_SAMPLE(clearcoatRoughnessMap, NXR_MAP_UV(11)).g;
            }
            coatRoughness = NxrFilteredRoughness(coatRoughness, variance, highQuality);
            if ((materialMaps & 1024) != 0) {
                float2 coatUv = NXR_MAP_UV(12);
                float3 mapped = NXR_SAMPLE(clearcoatNormalMap, coatUv).xyz * 2.0 - 1.0;
                mapped.xy *= material[10].zw;
                if (abs(worldTangent.w) > 0.5) {
                    coatNormal = NxrAuthoredNormal(geometricNormal, worldTangent.xyz, worldBitangent, mapped, face);
                } else {
                    // This frame follows increasing image rows, so reverse the coating's Y input.
                    mapped.y = -mapped.y;
                    coatNormal = NxrCotangentNormal(geometricNormal, NXR_POSITION_GRADIENT,
                        NXR_UV_GRADIENT(12, coatUv), mapped, face);
                }
            }
            // The air-to-coating interface uses IOR 1.5 regardless of the substrate IOR.
            coatNv = NxrSaturate(dot(coatNormal, view));
            coatTransmittance = 1.0 - coatCoverage * NxrSchlick(float3(0.04), 1.0, coatNv).x;
            if (lighting.environment.x > 0.0) {
                float alpha = coatRoughness * coatRoughness;
                float3 ray = NxrUnit(mix(reflect(-view, coatNormal), coatNormal, alpha * alpha));
                ray = NxrEnvironmentBoxDirection(ray, worldPosition, lighting.environmentBoxOrigin,
                    lighting.environmentBoxMinimum.xyz, lighting.environmentBoxMaximum.xyz);
                float2 dfgCoat = NXR_DFG(float2(coatRoughness, coatNv));
                coatRadiance = lighting.environment.x * (0.04 * dfgCoat.x + dfgCoat.y) *
                    NxrEnvironmentRadiance(environmentMap, radianceSampler, ray, coatRoughness, lighting.environment, envRotation);
            }
        }
#endif
        float3 specularTint = material[9].rgb;
        dielectricF90 = material[9].w;
        if ((materialMaps & 64) != 0) {
            dielectricF90 *= NXR_SAMPLE(specularIntensityMap, NXR_MAP_UV(8)).a;
        }
        if ((materialMaps & 128) != 0) {
            specularTint *= NXR_SAMPLE(specularColorMap, NXR_MAP_UV(9)).rgb;
        }
        // Clamp the IOR-scaled tint before weighting the dielectric interface.
        dielectric = clamp(material[2].z * specularTint, float3(0.0), float3(1.0)) * dielectricF90;
        f0 = mix(dielectric, base.rgb, metal);
        f90 = mix(dielectricF90, 1.0, metal);
        diffuse *= 1.0 - metal;
        float3 indirectDiffuse = diffuse;
        // EON restores multiple scattering to the rough diffuse lobe. Precompute the terms
        // independent of the incident direction once, then use them for the light loop and IBL.
        if (nxrHasSubstrateEffects && material[52].x > 0.0) {
            float amount = material[52].x;
            if (material[52].y > 0.0) {
                amount *= NXR_SAMPLE_DATA(5, NXR_MAP_UV(18)).r;
            }
            diffuseRoughness = NxrSaturate(amount);
            if (diffuseRoughness > 1e-7) {
                float3 rho = clamp(base.rgb, float3(0.0), float3(1.0));
                diffuseNorm = 1.0 / (1.0 + (0.5 - 2.0 * nxrInvPi / 3.0) * diffuseRoughness);
                float average = diffuseNorm *
                    (1.0 + (2.0 / 3.0 - 28.0 * nxrInvPi / 15.0) * diffuseRoughness);
                float viewAlbedo = NxrRoughDiffuseAlbedo(nv, diffuseRoughness, diffuseNorm);
                float3 trapped = rho * rho * average /
                    max(float3(1e-7), float3(1.0) - rho * (1.0 - average));
                float weight = (1.0 - metal) * nxrInvPi;
                diffuseSingle = rho * (diffuseNorm * weight);
                diffuseMultiple = trapped *
                    (max(1e-7, 1.0 - viewAlbedo) / max(1e-7, 1.0 - average) * weight);
                indirectDiffuse = (rho * viewAlbedo + trapped * (1.0 - viewAlbedo)) * weight;
            }
        }
        // Each coefficient is split into two linearly filtered base-255 digits.
        float2 dfg = NXR_DFG(float2(roughness, nv));
        float ess = clamp(dfg.x + dfg.y, 0.001, 1.0);
        compensation += f0 * (1.0 / ess - 1.0);
        float occlusion = 1.0;
        float specularOcclusion = 1.0;
        if ((materialMaps & 8) != 0) {
            occlusion = mix(1.0, NXR_SAMPLE(aoMap, NXR_MAP_UV(4)).r, material[3].w);
            if (occlusion < 1.0) {
                // The base specular lobe needs a view-dependent occlusion term. Diffuse,
                // clearcoat and sheen still use the authored ambient-occlusion texture directly.
                float exponent = exp2(-16.0 * roughness - 1.0);
                specularOcclusion = NxrSaturate(
                    pow(max(nv + occlusion, 0.0), exponent) - 1.0 + occlusion);
            }
        }
#ifdef NXR_CLEARCOAT
        // AO attenuates the reflected environment. Punctual clearcoat is added separately below.
        if (nxrHasClearcoat) {
            coatRadiance *= occlusion;
        }
#endif
        float3 dielectricAlbedo = NxrAlbedo(dielectric, f90, dfg, ess);
        float3 diffuseEnergy = 1.0 - dielectricAlbedo;
        float3 filmSingle = float3(0.0);
        float3 filmMultiple = float3(0.0);
        if (nxrHasSubstrateEffects && material[50].x > 0.0) {
            filmCoverage = material[50].x;
            float filmThickness = material[50].w;
            if ((materialMaps & 2048) != 0) {
                filmCoverage *= NXR_SAMPLE_DATA(1, NXR_MAP_UV(14)).r;
            }
            if ((materialMaps & 4096) != 0) {
                float weight = NXR_SAMPLE_DATA(2, NXR_MAP_UV(15)).g;
                filmThickness = mix(material[50].z, material[50].w, weight);
            }
            // At zero thickness the interfaces coincide and the substrate is unchanged.
            if (filmCoverage > 0.0 && filmThickness > 0.0) {
                float3 filmDielectric = NxrThinFilm(material[50].y, nv, filmThickness, dielectric);
                float3 filmMetal = NxrThinFilm(material[50].y, nv, filmThickness, base.rgb);
                filmFresnel = mix(filmDielectric, filmMetal, metal);
                float3 dieF0 = mix(dielectric, NxrFilmF0(filmDielectric, nv), filmCoverage);
                float3 metalF0 = mix(base.rgb, NxrFilmF0(filmMetal, nv), filmCoverage);
                float3 dieSingle = dieF0 * dfg.x + f90 * dfg.y;
                float3 metalSingle = metalF0 * dfg.x + f90 * dfg.y;
                float3 dieMultiple = NxrFilmMultiScatter(dieF0, dieSingle, ess);
                float3 metalMultiple = NxrFilmMultiScatter(metalF0, metalSingle, ess);
                filmSingle = mix(dieSingle, metalSingle, metal);
                filmMultiple = mix(dieMultiple, metalMultiple, metal);
                diffuseEnergy = 1.0 - dieSingle - dieMultiple;
            } else {
                filmCoverage = 0.0;
            }
        }
        // Both map lookups run under the draw-uniform fiber color so mip derivatives stay valid.
        if (nxrHasSubstrateEffects && NxrMaxComponent(material[51].rgb) > 0.0) {
            sheenColor = material[51].rgb;
            float sheenRoughness = max(material[51].w, 0.0001);
            if ((materialMaps & 8192) != 0) {
                sheenColor *= NXR_SAMPLE_DATA(3, NXR_MAP_UV(16)).rgb;
            }
            if ((materialMaps & 16384) != 0) {
                sheenRoughness *= NXR_SAMPLE_DATA(4, NXR_MAP_UV(17)).a;
            }
            // A fully black alpha texel approaches a smooth fiber lobe without dividing by zero.
            sheenRoughness = max(sheenRoughness, 0.0001);
            sheenInverseAlpha = 1.0 / (sheenRoughness * sheenRoughness);
            sheenCurve = NxrSheenAlbedoCurve(sheenRoughness);
            sheenViewAlbedo = NxrSheenAlbedo(sheenCurve, nv);
            sheenStrength = NxrMaxComponent(sheenColor);
        }
        float sheenEnergy = 1.0 - sheenStrength * sheenViewAlbedo;
        float3 singleScatter = filmCoverage > 0.0 ? filmSingle : f0 * dfg.x + f90 * dfg.y;
        NXR_RECORD_REFLECTION(singleScatter * (specularOcclusion * coatTransmittance * sheenEnergy * fogVisibility));
        /*
         * Cosine-weighted indirect light supplies the broad multiple-scattering
         * term on metals. SSR handles only the directional single-scatter term.
         */
        /*
         * A partial metal mask mixes areas. Integrating the average F0
         * loses energy on rough surfaces because scattering is nonlinear.
         */
        float3 multiple = filmCoverage > 0.0 ? filmMultiple :
            mix(dielectricAlbedo, NxrAlbedo(base.rgb, f90, dfg, ess), metal) - singleScatter;
        broadReflection = multiple * (lighting.diffuseGradient[0].w * sheenEnergy);
        NXR_RECORD_DIFFUSE((indirectDiffuse * diffuseEnergy * (occlusion * diffuseWeight * sheenEnergy / nxrInvPi) +
            broadReflection * specularOcclusion) * (coatTransmittance * fogVisibility));
        indirect = ambientIrradiance * indirectDiffuse * diffuseEnergy * occlusion * diffuseWeight;
        if (sheenStrength > 0.0) {
            float3 sheenAmbient = ambientIrradiance * (nxrInvPi * sheenViewAlbedo * occlusion) * sheenColor;
            indirect = indirect * sheenEnergy + sheenAmbient;
        }
        ambientDiffuse = indirect;
        if (lighting.environment.x > 0.0) {
            // A constant environment can bypass cube projection and every secondary tap.
            NxrRadianceLayout atlas = NxrRadianceAtlas(environmentMap, lighting.environment.w < 0.0);
            bool uniformEnvironment = atlas.base < 0.0;
            float4 address = uniformEnvironment ? float4(0.0) :
                NxrEnvironmentAddress(normal, envRotation);
            float3 irradiance = NxrEnvironmentSample(
                environmentMap, radianceSampler, address, atlas.lastBand, atlas.base * exp2(-atlas.lastBand), atlas);
            // With full roughness the distant reflection uses the same direction and band
            // as the irradiance lookup. Box projection can still steer the specular ray.
            float3 radiance = irradiance;
            float3 skyRay = normal;
            if (!uniformEnvironment && (roughness < 1.0 || lighting.environmentBoxOrigin.w != 0.0)) {
                // Keep a broad lobe pointed into the receiver's visible hemisphere.
                float squaredRoughness = roughness * roughness;
                float3 reflectionNormal = normal;
                if (anisotropy > 0.0) {
                    // The displaced normal steers one PMREM sample along the narrow lobe.
                    float3 bent = NxrUnit(cross(cross(anisotropicBitangent, view), anisotropicBitangent));
                    float blend = 1.0 - anisotropy * (1.0 - roughness);
                    blend *= blend;
                    reflectionNormal = NxrUnit(mix(bent, normal, blend * blend));
                }
                skyRay = NxrUnit(mix(reflect(-view, reflectionNormal), reflectionNormal,
                                         squaredRoughness * squaredRoughness));
                skyRay = NxrEnvironmentBoxDirection(skyRay, worldPosition, lighting.environmentBoxOrigin,
                    lighting.environmentBoxMinimum.xyz, lighting.environmentBoxMaximum.xyz);
                radiance = NxrEnvironmentRadiance(
                    environmentMap, radianceSampler, skyRay, roughness, envRotation, atlas);
            }
#ifdef NXR_RECEIVE_SHADOWS
            if (NXR_RECEIVE_SHADOWS && lighting.diffuseGradient[1].w > 0.0) {
                NxrEnvironmentVisibility(lighting, NXR_AREA_SHADOW_ARGUMENTS
                    int(lighting.diffuseGradient[1].w), worldPosition, normal, skyRay, roughness,
                    irradiance, radiance);
            }
#endif
            float3 reflectedDiffuse = diffuseEnergy * indirectDiffuse / nxrInvPi;
            float skyGain = lighting.environment.x;
            float3 ambientSky = irradiance * (reflectedDiffuse * diffuseWeight * occlusion);
            float3 skyResponse = ambientSky +
                (irradiance * multiple + radiance * singleScatter) * specularOcclusion;
            if (sheenStrength > 0.0) {
                // The irradiance atlas stores the cosine integral divided by pi.
                float3 sheenSky = irradiance * sheenColor * (sheenViewAlbedo * occlusion);
                skyResponse = skyResponse * sheenEnergy + sheenSky;
                // AO attenuates the broad fiber reflection along with the substrate irradiance.
                ambientSky = ambientSky * sheenEnergy + sheenSky;
            }
            indirect += skyGain * skyResponse;
            ambientDiffuse += skyGain * ambientSky;
        }
        if (NXR_MAY_TRANSMIT && transmission > 0.0) {
            // Follow the ray through the thickness map and project its exit into opaque scene color.
            float thickness = material[6].y;
            if ((materialMaps & 32) != 0) {
#if __METAL_VERSION__ >= 230
                const float4 gradient = NxrPrimitiveGradient(
                    input.volumeUv, volumeUv.zw, worldNormalAndClipW.w, edgeW, lane, true);
#endif
                thickness *= NXR_SAMPLE_VOLUME(thicknessMap, volumeUv.zw, gradient).g;
            }
            // Ordinary zero opacity leaves no premultiplied color or alpha. Keep the
            // thickness lookup above this divergent branch so its implicit LOD is valid.
            bool invisible = !alphaHash && !alphaToCoverage &&
                (material[7].w == 0.0 || (material[5].x > 0.0 && base.a <= 0.0));
            if (!invisible) {
                float spread = (materialMaps & 32768) != 0 ? -material[2].w : 0.0;
                NxrTransmittedLight volume = NxrTransmitBackdrop(NXR_BACKDROP_ARGUMENTS
                    worldPosition, view, normal, NXR_GLASS_VIEW_ARGUMENT lighting.worldToClip, lighting.backdropUV,
                    material[8].xyz, thickness, material[6].z, roughness, spread, material[6].w,
                    material[7].rgb, base.rgb * (1.0 - metal));
                // The dielectric and metallic lobes share the energy removed from transmission.
                float3 reflection = f0 * dfg.x + f90 * dfg.y;
                indirect += (1.0 - reflection) * volume.attenuation * volume.incident.rgb * transmission;
                opticalAlpha -= (1.0 - volume.incident.a) *
                    dot(volume.attenuation, float3(1.0 / 3.0)) * transmission;
            }
        }
    }

    // Toon still needs light derivatives at the edge of an alpha cutout.
    float cutoffAlpha = toon ? base.a * material[7].w : base.a;
    float coverageAlpha = 1.0;
    if (alphaToCoverage) {
        coverageAlpha = NxrAlphaCoverage(base.a * material[7].w * clipCoverage, material[3].z);
    }
    bool masked = !alphaHash && (alphaToCoverage ? coverageAlpha == 0.0
                                                 : NXR_ALPHA_TEST && cutoffAlpha < material[3].z);
    if (!toon && masked) {
        NXR_DISCARD();
    }
    float3 reflected = indirect;
    if (standard) {
        float3 areaBroad = NxrAddAreaLights(
            areaWords, lighting, NXR_AREA_SHADOW_ARGUMENTS worldPosition, normal, view,
            roughness, f0, f90,
            diffuse * (diffuseWeight / nxrInvPi) + broadReflection,
            nxrHasClearcoat && coatCoverage > 0.0, coatNormal, coatRoughness, coatRadiance, reflected);
        ambientDiffuse += areaBroad * lighting.diffuseGradient[0].w;
    }
    for (int index = 0; index < int(lighting.camera.w); ++index) {
        float4 light = lighting.lights[index];
        NxrPunctualSample directLight = NxrEvaluatePunctualLight(
            worldPosition, light, lighting.cones[index], lighting.energy[index].w,
            lighting.lightDecay[index / 4][index % 4]);
        float3 direction = directLight.direction;
        float intensity = directLight.attenuation;
        float alignment = dot(normal, direction);
        // Evaluate this ramp before any fragment-dependent light or shadow rejection.
        float nl = toon ? NxrToonIrradiance(NXR_TOON_ARGUMENTS alignment, (materialMaps & 128) != 0)
                        : NxrSaturate(alignment);
        float coatNl = 0.0;
#ifdef NXR_CLEARCOAT
        if (nxrHasClearcoat && coatCoverage > 0.0) {
            coatNl = NxrSaturate(dot(coatNormal, direction));
        }
#endif
        // Layers can have different normals. Retain a light that reaches either surface.
        if (max(nl, coatNl) <= 0.0 || intensity <= 0.0) {
            continue;
        }
        if (NXR_RECEIVE_SHADOWS) {
            intensity *= NxrShadowVisibility(NXR_SHADOW_ARGUMENTS index, worldPosition,
                                             geometricNormal, light.xyz, NXR_SHADOW_PIXEL);
        }
        if (lambert) {
            // Pure diffuse reflection requires neither a half vector nor Fresnel.
            reflected += diffuse * lighting.energy[index].rgb * (nl * intensity);
            continue;
        }
        float3 halfway = NxrUnit(direction + view);
        float nh = NxrSaturate(dot(normal, halfway));
        float vh = NxrSaturate(dot(view, halfway));
        float3 specular = NxrSchlick(f0, f90, vh);
        float3 directDiffuse = diffuse;
        if (standard) {
            if (diffuseRoughness > 1e-7) {
                float tangentAlignment = dot(direction, view) - nl * nv;
                float angular = tangentAlignment > 0.0
                    ? tangentAlignment / max(1e-7, max(nl, nv)) : tangentAlignment;
                float lightAlbedo = NxrRoughDiffuseAlbedo(nl, diffuseRoughness, diffuseNorm);
                directDiffuse = diffuseSingle * (1.0 + diffuseRoughness * angular) +
                                diffuseMultiple * max(1e-7, 1.0 - lightAlbedo);
            }
            float lobe;
            if (anisotropy > 0.0) {
                float alphaB = roughness * roughness;
                float alphaT = mix(alphaB, 1.0, anisotropy * anisotropy);
                float2 tl = float2(dot(anisotropicTangent, direction), dot(anisotropicBitangent, direction));
                float2 th = float2(dot(anisotropicTangent, halfway), dot(anisotropicBitangent, halfway));
                lobe = NxrAnisotropicGGX(float2(alphaT, alphaB), anisotropicView, tl, th, nl, nv, nh);
            } else {
                lobe = NxrGGX(roughness, nl, nv, nh);
            }
            if (filmCoverage > 0.0) {
                specular = mix(specular, filmFresnel, filmCoverage);
                directDiffuse *= 1.0 - NxrSchlick(dielectric, f90, vh);
            } else {
                float3 reflectedEnergy = NxrSchlick(dielectric, dielectricF90, vh);
                directDiffuse *= diffuseRoughness > 1e-7
                    ? 1.0 - reflectedEnergy : float3(1.0 - NxrMaxComponent(reflectedEnergy));
            }
            specular *= lobe * compensation;
        } else {
            float exponent = material[2].w;
            specular *= nxrInvPi * 0.25 * (exponent * 0.5 + 1.0) * pow(nh, exponent) * channels.r;
        }
#ifdef NXR_CLEARCOAT
        if (nxrHasClearcoat && coatNl > 0.0) {
            float coatNh = NxrSaturate(dot(coatNormal, halfway));
            float fresnel = NxrSchlick(float3(0.04), 1.0, vh).x;
            float coatBrdf = fresnel * NxrGGX(coatRoughness, coatNl, coatNv, coatNh);
            coatRadiance += coatBrdf * lighting.energy[index].rgb * (coatNl * intensity);
        }
#endif
        float3 response = directDiffuse * diffuseWeight + specular;
        if (sheenStrength > 0.0 && nl > 0.0) {
            float absorbed = sheenStrength * max(sheenViewAlbedo, NxrSheenAlbedo(sheenCurve, nl));
            response = response * (1.0 - absorbed) +
                       sheenColor * NxrSheenBrdf(sheenInverseAlpha, nl, nv, nh);
        }
        reflected += response * lighting.energy[index].rgb * (nl * intensity);
    }
    if (toon && masked) {
        NXR_DISCARD();
    }
    float3 emission = material[1].rgb;
    if ((materialMaps & 4) != 0) {
        emission *= NXR_SAMPLE(emissiveMap, NXR_MAP_UV(3)).rgb;
    }
    // The compositor and both devices blend in premultiplied linear color.
    // Apply the uniform fade after the cutout test so the coverage boundary stays fixed.
    float opacity = material[7].w * (material[5].x > 0.0 ? NxrSaturate(base.a) : 1.0);
    float3 outgoing = reflected + emission;
    float3 classicResponse = diffuse * (classicOcclusion / nxrInvPi);
    if (cubeBlend > 0.0 && material[10].x != 0.0) {
        // Captured cubes stay in world axes. Uploaded cube faces use the loader's X flip.
        bool captured = material[10].w >= 2.0;
        float3 ray = fmod(material[10].w, 2.0) > 0.0
            ? refract(-view, normal, material[10].y) : reflect(-view, normal);
        ray = float3((captured ? 1.0 : -1.0) * dot(material[6].xyz, ray), dot(material[7].xyz, ray),
                     dot(material[8].xyz, ray));
        float3 cubeColor = NxrMaterialCube(environmentMap, environmentMapSampler, ray, captured);
        float strength = lambert ? 1.0 : channels.r;
        if (lambert && (materialMaps & 128) != 0) {
            strength = NXR_SAMPLE(specularColorMap, NXR_MAP_UV(9)).r;
        }
        float weight = strength * material[10].x;
        float3 attenuation = float3(1.0);
        float3 contribution = float3(0.0);
        if (cubeBlend == 1.0) {
            attenuation = mix(float3(1.0), cubeColor, weight);
        } else {
            // Mix removes part of the lit response. Add preserves it.
            attenuation = float3(cubeBlend == 2.0 ? 1.0 - weight : 1.0);
            contribution = cubeColor * weight;
        }
        outgoing = outgoing * attenuation + contribution;
        // Screen-space AO and GI only change the portion that came from lighting the surface.
        ambientDiffuse *= attenuation;
        classicResponse *= attenuation;
    }
    if (!standard) {
        NXR_RECORD_DIFFUSE(classicResponse * fogVisibility);
    }
    NXR_RECORD_AMBIENT(ambientDiffuse * (coatTransmittance * fogVisibility));
#ifdef NXR_CLEARCOAT
    // Attenuate all light exiting the substrate, then add the top layer's reflection.
    if (nxrHasClearcoat) {
        outgoing = outgoing * coatTransmittance + coatCoverage * coatRadiance;
    }
#endif
    if (alphaHash) {
        bool blend = rasterCoverage.y > 0.0;
        float alpha = blend ? (alphaToCoverage ? coverageAlpha : base.a * material[7].w) : 1.0;
        NXR_OUTPUT(NxrFogged(float4(outgoing * alpha, alpha * opticalAlpha),
                            lighting.raster.fog, fogVisibility));
    } else if (alphaToCoverage) {
        NXR_OUTPUT(NxrCoverageColor(float4(outgoing, coverageAlpha * opticalAlpha),
                                    lighting.raster.fog, fogVisibility, rasterCoverage.y > 0.0));
    } else {
        /*
         * On a private display canvas, convert straight radiance before applying
         * vertex opacity. Glass retains its separate optical coverage.
         */
        float4 surfaceColor = float4(outgoing * opacity, opacity * opticalAlpha);
#ifdef NXR_MULTISAMPLE_SRGB
        if (lighting.raster.fog.range.w < 0.0 && opacity < 1.0 && opticalAlpha == 1.0) {
            float4 straight = NxrFogged(float4(outgoing, 1.0), lighting.raster.fog, fogVisibility);
            surfaceColor = clamp(straight, 0.0, 1.0) * opacity;
        } else
#endif
        {
            surfaceColor = NxrFogged(surfaceColor, lighting.raster.fog, fogVisibility);
        }
        NXR_OUTPUT(surfaceColor);
    }
)shader";

}  // namespace XOS::Nerion::Detail
#endif
