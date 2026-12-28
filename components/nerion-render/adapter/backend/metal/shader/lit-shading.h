/**
 * @file lit-shading.h
 * @brief Metal forward material evaluation and light accumulation.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_LIT_SHADING_H
#define NXR_RENDER_ADAPTER_METAL_LIT_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Define normalization, derivatives and normal mapping for this backend.
 */
inline constexpr auto kMetalLitNormalFunctions = R"shader(
NXR_RENDER_CONSTANT float nxrInvPi = 0.3183098861837907;
NXR_RENDER_CONSTANT float nxrEnvironmentMaxLevel = 5.0;

struct NxrGeometryFrame {
    float4x3 vectors;
    float2 bary;
    float2x2 baryChange;
    float2x3 positionChange;
    float3 generator;
    float4 layerColor;
    float layer;
    float2 uv;
    float4 uvTangent;
    float3 restPosition;
    /*
     * Unit world directions of the two view-plane axes used by horizon integration.
     */
    float2x3 screenAxes;
};

float NxrReadGeometry(uint field, float requested, bool front, NxrGeometryFrame hit) {
    if (field < 12u) return hit.vectors[field / 3u][field % 3u];
    if (field == 12u) return float(!front);
    if (field < 15u) return hit.bary[field - 13u];
    if (field == 15u) {
        if (requested == 0.0f) return 0.0f;
        const float3 weights(hit.bary, 1.0f - hit.bary.x - hit.bary.y);
        float3 dx(hit.baryChange[0], -hit.baryChange[0].x - hit.baryChange[0].y);
        float3 dy(hit.baryChange[1], -hit.baryChange[1].x - hit.baryChange[1].y);
        float3 widths;
        float scale;
        if (requested == 2.0f) {
            scale = 3.0f;
            widths = weights / max(sqrt(dx * dx + dy * dy), float3(1e-30f));
        } else {
            // The mesh surface metric uses one rate across the three corners.
            float span = length(hit.positionChange[0]) + length(hit.positionChange[1]);
            scale = 2.0f * span / max(length(dx) + length(dy), 1e-30f);
            widths = weights * (1.0f - weights);
        }
        return scale * min(widths.x, min(widths.y, widths.z));
    }
    if (field == 31u) return hit.restPosition[uint(requested)];
    if (field >= 27u) return hit.uvTangent[field - 27u];
    if (field >= 25u) return hit.uv[field - 25u];
    if (field >= 21u) {
        bool found = hit.layer >= 2.0f && (requested == 0.0f || hit.layer == requested + 2.0f);
        return found ? hit.layerColor[field - 21u] : float(field == 24u);
    }
    if (field > 18u) return field == 19u ? 0.5f : 0.0f;
    float3 side = cross(hit.generator,hit.vectors[1]);
    float length2 = dot(side,side);
    return length2 > 0.0f ? cross(hit.vectors[1], side * rsqrt(length2))[field - 16u] : 0.0f;
}

float NxrSaturate(float x) {
    return clamp(x, 0.0, 1.0);
}

float3 NxrUnit(float3 vector) {
    return vector * rsqrt(max(dot(vector, vector), 1e-20));
}

/*
 * @brief Compute a shared angular coefficient for direct and generated channels.
 * @param code Exterior IOR or encoded facing exponent.
 * @param c Absolute incident cosine.
 * @param front Exterior boundary selector.
 * @return Linear reflectance or facing weight.
 */
float NxrIncidence(float code, float c, bool front) {
    float weight = 1.0f;
    if (code < 0.0f) {
        const float exponent = -code - 1.0f;
        weight = exponent == 0.0f ? 0.0f : 1.0f - pow(c, exponent);
    } else {
        const float ratio = front ? code : 1.0f / code;
        const float square = ratio * ratio;
        const float projected = square - 1.0f + c * c;
        if (projected > 0.0f) {
            const float t = sqrt(projected);
            const float2 incident(c, square * c);
            const float2 amplitude = (incident - t) / (incident + t);
            weight = 0.5f * dot(amplitude, amplitude);
        }
    }
    return weight;
}

/*
 * @brief Evaluate a three-row material binding using the fragment view direction.
 * @param rows Normal and angular code followed by the two endpoint colors.
 * @param normal Oriented world shading normal.
 * @param view Unit direction toward the camera.
 * @param front Whether the primitive faces the camera.
 * @param travel World distance to the camera, unused for angular-only channels.
 * @param cameraPosition Unused in this angular-only implementation.
 * @param hitFields World-space attributes supplied to interpreted or specialized channels.
 * @return Linear multiplier with a unit default for absent bindings.
 */
float3 NxrAngularTint(constant float4* rows, float3 normal, float3 view, bool front, float travel, float3 cameraPosition, NxrGeometryFrame hitFields) {
    const float code = rows[0].w;
    if (code == 0.0f) {
        return float3(1.0f);
    }
    const float3 axis = rows[1].w > 0.0f ? NxrUnit(rows[0].xyz) : normal;
    const float c = abs(dot(axis, view));
    return mix(rows[1].xyz, rows[2].xyz, NxrIncidence(code, c, front));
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
    return NxrUnit(cross(NXR_RENDER_DX(position), NXR_RENDER_DY(position)));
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
inline constexpr auto kMetalLitDfgSampling =
    R"shader(// Both Fresnel coefficients are stored as linearly filterable base-255 digit pairs.
float2 NxrDfgLookup(float4 packedDfg) {
    return packedDfg.rb + packedDfg.ga * (1.0 / 255.0);
}

)shader";

/**
 * @brief Address and sample the Metal environment atlas.
 */
inline constexpr auto metalLitEnvironmentSampling =
    R"shader(float3 NxrEnvironmentRay(float3 ray, float4 rotation) {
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
    float holdout = 0.0f;
    /*
     * Raster coverage and the guide fallback survive the layer loop. Resolve
     * them even when its last entry contributes only background transmission.
     */
    float4 rasterCoverage = float4(float(alphaToCoverage), rasterMaterial.coverage.y,
                                   clipCoverage, 0.0);
    bool alphaHash = rasterMaterial.coverage.z > 0.0;
    float4 base = float4(1);
    float3 normal = float3(0);
    float roughness = 1.0f;
    float coverageAlpha = 1.0f;
    float fogVisibility = 1.0f;
    float portalTransmission = 0.0f;
#ifdef NXR_RENDER_LAYERED
    float choice = NxrFilmRank(specularColorMap, input.position.xy, lighting.raster.clipping.viewport.y);
    NxrDirectSample diffuseBin = {float3(0), float3(0), 0, choice, false};
    NxrDirectSample transmittedBin = diffuseBin;
    NxrDirectSample glossyA = diffuseBin;
    NxrDirectSample glossyB = diffuseBin;
    bool secondGloss = false;
    float3 totalEmission = float3(0);
    float3 combined = float3(0);
    float3 guide = float3(0);
    float guideWeight = 0.0f;
    float guideRoughness = 0.0f;
    float combinedAlpha = 0.0f;
    bool hasPortal = false;
    NxrClosureLanes closureLanes;
    constant float4* material = root;
    for (uint index = 0; index < uint(root[0].x); ++index) {
        const float4 entry = root[1u + index];
        material = root + uint(entry.x);
        const device NxrClosureImage* maps = images + index * 4u;
        const texture2d<float> baseMap = maps[0].image, propertyMap = maps[1].image;
        const texture2d<float> surfaceMap = maps[2].image, emissiveMap = maps[3].image;
        const sampler baseMapSampler = maps[0].filter, propertyMapSampler = maps[1].filter;
        const sampler surfaceMapSampler = maps[2].filter, emissiveMapSampler = maps[3].filter;
        const float2 uv = NXR_RENDER_MAP_UV(0);
#endif
    // A shadow receiver uses only its geometric normal. Skip gradients and material samples.
    int materialMaps = int(material[5].w);
    if (!nxrPbrMaterial && material[5].y < 0.0) {
        int outputMode = int(-material[5].y);
        float4 color;
        if (outputMode == 5) {
            color = NxrSpriteColor(NXR_RENDER_BASE_ALPHA_ARGUMENTS material[0], uv, NXR_RENDER_MAP_UV(4),
                input.position, lighting.raster.fog, materialMaps, material[7].w, material[3].z,
                material[5].x > 0.0, rasterCoverage);
        } else if (outputMode == 6) {
            // Baked unlit shading reuses forward samplers and returns before the light loops.
            float4 base = material[0] * input.vertexColor;
            if ((materialMaps & 1) != 0) {
                base *= NXR_RENDER_SAMPLE(baseMap, uv);
            }
            float threshold = material[3].z;
            float opacity = material[7].w;
            float coverage = material[5].x > 0.0 ? base.a : 1.0;
            if ((materialMaps & 8) != 0) {
                coverage *= NXR_RENDER_SAMPLE(aoMap, NXR_RENDER_MAP_UV(4)).g;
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
                NXR_RENDER_DISCARD();
            }
            if (!alphaToCoverage) {
                alpha = blend ? (threshold > 0.0 && !hashed ? opacity : alpha) : 1.0;
            } else if (threshold > 0.0 && !hashed) {
                alpha *= opacity;
            }

            float3 irradiance = float3(1.0);
            if ((materialMaps & 64) != 0) {
                irradiance = NXR_RENDER_SAMPLE(specularIntensityMap, NXR_RENDER_MAP_UV(8)).rgb *
                             (material[9].x * nxrInvPi);
            }
            if ((materialMaps & 2) != 0) {
                float ao = NXR_RENDER_SAMPLE(propertyMap, NXR_RENDER_MAP_UV(1)).r;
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
                    ? NXR_RENDER_SAMPLE(specularColorMap, NXR_RENDER_MAP_UV(9)).r : 1.0;
                outgoing = NxrBasicCubeBlend(outgoing, cube, material[10].z, strength * material[10].x);
            }
            float visibility = NxrFogVisibility(input.position, lighting.raster.fog,
                                                (materialMaps & 524288) != 0);
#ifdef NXR_RENDER_MULTISAMPLE_SRGB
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
            if (!NxrDepthMaterialCovers(NXR_RENDER_BASE_ALPHA_ARGUMENTS uv, NXR_RENDER_MAP_UV(4),
                                        materialMaps, opacity, material[3].z)) {
                NXR_RENDER_DISCARD();
            }
            color = NxrDepthMaterialColor(input.clipDepth, outputMode, opacity);
        }
        float3 normal = NxrNormal(worldNormal, worldPosition, face);
        float roughness = 1.0;
        NXR_RENDER_OUTPUT(color);
    }
    if (!nxrPbrMaterial && (materialMaps & 8388608) != 0) {
        float3 normal = NxrNormal(worldNormal, worldPosition, face);
        float roughness = 1.0;
        float4 color(0.0);
        // The unshadowed specialization has no atlas resources in its signature.
        if (NXR_RENDER_RECEIVE_SHADOWS) {
            color = NxrShadowMaterialColor(lighting, shadowData, shadowMap, input.position,
                worldPosition, normal, material[0].rgb, material[7].w, (materialMaps & 524288) != 0);
        if (alphaToCoverage) {
            color *= clipCoverage;
        }
        }
        NXR_RENDER_OUTPUT(color);
    }
#if __METAL_VERSION__ >= 230
    // Reuse the same primitive sample positions for roughness and all explicit texture gradients.
    const float4 leftNormal = input.worldNormalAndClipW.interpolate_at_offset(float2(0.0, 0.5));
    const float4 topNormal = input.worldNormalAndClipW.interpolate_at_offset(float2(0.5, 0.0));
    const float2 edgeW = float2(leftNormal.w, topNormal.w);
    const float2 lane = 1.0 - 2.0 * float2(uint2(input.position.xy) & 1u);
#endif
    // Missing maps evaluate to their exact white fallback.
    base = material[0];
    if ((materialMaps & 1) != 0) {
#if __METAL_VERSION__ >= 230
        if (baseMap.get_num_mip_levels() > 1) {
            const float4 gradient = NxrPrimitiveGradient(
                input.uv, uv, worldNormalAndClipW.w, edgeW, lane);
            base *= NXR_RENDER_SAMPLE_VOLUME(baseMap, uv, gradient);
        } else
#endif
        {
            base *= NXR_RENDER_SAMPLE(baseMap, uv);
        }
    }
    base *= input.vertexColor;
    // Coverage is evaluated in the alpha map's own UV space, before hashing or testing.
    if (nxrHasSubstrateEffects && material[52].z > 0.0) {
        base.a *= NXR_RENDER_SAMPLE_DATA(6, NXR_RENDER_ALPHA_UV).g;
    }
    if (alphaHash) {
        float threshold = NxrAlphaHashThreshold(input.hashPosition);
        if (!nxrPbrMaterial && (materialMaps & 1048576) != 0) {
            // Matcap reads its alpha map in its own shading function.
            rasterCoverage.w = threshold;
        } else {
            if (!nxrPbrMaterial && material[2].w >= 0.0 && (materialMaps & 8) != 0) {
                base.a *= NXR_RENDER_SAMPLE(aoMap, NXR_RENDER_MAP_UV(4)).g;
            }
            float alpha = base.a * material[7].w * clipCoverage;
            if (alphaToCoverage) {
                alpha = NxrAlphaCoverage(alpha, material[3].z);
            }
            // Reject the rest of the lighting work for samples outside the stochastic cutout.
            if (alpha < threshold || (!alphaToCoverage && alpha < material[3].z)) {
                NXR_RENDER_DISCARD();
            }
        }
    }
    float4 channels = float4(1.0);
    if ((materialMaps & 2) != 0) {
        channels = NXR_RENDER_SAMPLE(propertyMap, NXR_RENDER_MAP_UV(1));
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
    normal = geometricNormal;
    // These branches are uniform per draw and keep unmapped surfaces sampler-free here.
    if (material[1].w == 1.0 || material[1].w == 4.0) {
        float2 surfaceUv = NXR_RENDER_MAP_UV(2);
        float3 mapped = NXR_RENDER_SAMPLE(surfaceMap, surfaceUv).xyz * 2.0 - 1.0;
        if (material[1].w == 4.0) mapped.z = mix(1.0f, mapped.z, saturate(material[3].x));
        mapped.xy *= material[3].xy;
        if (abs(worldTangent.w) > 0.5) {
            normal = NxrAuthoredNormal(normal, worldTangent.xyz, worldBitangent, mapped, face);
        } else if (material[1].w == 4.0) {
            // Invert the UV chart before projecting onto the smooth tangent plane.
            // Scaling an object must not scale either tangent-space component.
            float2x3 dp = NXR_RENDER_POSITION_GRADIENT;
            float4 uv = NXR_RENDER_UV_GRADIENT(2, surfaceUv);
            float determinant = uv.x * uv.w - uv.y * uv.z;
            float3 t = (dp[0] * uv.w - dp[1] * uv.y) * sign(determinant);
            t -= normal * dot(normal, t);
            if (dot(t, t) > 1e-20f) {
                float3 b = cross(normal * face, t);
                float3 v = (dp[1] * uv.x - dp[0] * uv.z) * sign(determinant);
                normal = NxrAuthoredNormal(normal, t, b * sign(dot(b, v)), mapped, face);
            }
        } else {
            normal = NxrCotangentNormal(normal, NXR_RENDER_POSITION_GRADIENT,
                                        NXR_RENDER_UV_GRADIENT(2, surfaceUv), mapped, face);
        }
    } else if (material[1].w == 2.0) {
        float2 surfaceUv = NXR_RENDER_MAP_UV(2);
        float3 mapped = NXR_RENDER_SAMPLE(surfaceMap, surfaceUv).xyz * 2.0 - 1.0;
        normal = NxrUnit(NXR_RENDER_TRANSFORM_NORMAL(mapped)) * face;
    } else if (material[1].w == 5.0) {
        // Raw position derivatives keep distance in scene units across viewport sizes.
        float2 surfaceUv = NXR_RENDER_MAP_UV(2);
        float4 packedSlope = NXR_RENDER_SAMPLE(surfaceMap, surfaceUv);
        float2 slope = (packedSlope.rg * 65280.0f + packedSlope.ba * 255.0f - 32768.0f) * material[3].y;
        float4 chart = NXR_RENDER_UV_GRADIENT(2, surfaceUv);
        float2x3 dp = NXR_RENDER_POSITION_GRADIENT;
        float3 rx = cross(dp[1], normal);
        float3 ry = cross(normal, dp[0]);
        float area = dot(dp[0], rx);
        if (abs(area) > 1e-20f) {
            float3 delta = rx * dot(chart.xy, slope) + ry * dot(chart.zw, slope);
            float3 target = NxrUnit(normal - delta * (face / area));
            normal = NxrUnit(mix(normal, target, material[3].x));
        }
    } else if (material[1].w == 3.0) {
        float2 surfaceUv = NXR_RENDER_MAP_UV(2);
        float4 uvGradient = NXR_RENDER_UV_GRADIENT(2, surfaceUv);
        float height = NXR_RENDER_SAMPLE(surfaceMap, surfaceUv).r;
        // The second height sample follows the upward derivative used by the bump frame.
        float2 gradient = float2(NXR_RENDER_SAMPLE(surfaceMap, surfaceUv + uvGradient.xy).r - height,
                                 NXR_RENDER_SAMPLE(surfaceMap, surfaceUv - uvGradient.zw).r - height);
        normal = NxrBumpedNormal(normal, NXR_RENDER_POSITION_GRADIENT, gradient * material[4].x, face);
    }
    // Screen-lighting entry points also write a roughness guide, even for unlit normals.
    roughness = 1.0;
    if (!nxrPbrMaterial && (materialMaps & 65536) != 0) {
        // MeshNormalMaterial encodes the fully mapped view-space normal without illumination.
        float3 encoded = NxrUnit((lighting.worldToView * float4(normal, 0.0)).xyz) * 0.5 + 0.5;
        float opacity = material[7].w;
        float alpha = alphaToCoverage ? opacity * clipCoverage : opacity;
        float rgbScale = alphaToCoverage && rasterCoverage.y <= 0.0 ? 1.0 : alpha;
        NXR_RENDER_OUTPUT(float4(encoded * rgbScale, alpha));
    }
    if (!nxrPbrMaterial && (materialMaps & 1048576) != 0) {
        // The default zero response buffers preserve the baked shading under screen lighting.
        const float4 color = NxrMatcapColor(NXR_RENDER_MATCAP_ARGUMENTS base, worldPosition, normal,
            NXR_RENDER_MAP_UV(4), input.position, lighting.worldToView, lighting.raster.fog, materialMaps,
            material[7].w, material[3].z, material[5].x > 0.0, rasterCoverage);
        NXR_RENDER_OUTPUT(color);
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
            float3 directionMap = NXR_RENDER_SAMPLE_DATA(0, NXR_RENDER_MAP_UV(13)).rgb;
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
            if (material[1].w == 1.0 || material[1].w == 4.0) {
                tangentUv = NXR_RENDER_MAP_UV(2);
            }
#ifdef NXR_RENDER_CLEARCOAT
            else if ((materialMaps & 1024) != 0) {
                tangentUv = NXR_RENDER_MAP_UV(12);
            }
#endif
            float3 x = cross(NXR_RENDER_DY(worldPosition), geometricNormal);
            float3 y = cross(geometricNormal, NXR_RENDER_DX(worldPosition));
            float2 du = NXR_RENDER_DX(tangentUv);
            float2 dv = NXR_RENDER_DY(tangentUv);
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
    /*
     * Recover a face normal independently of material normal maps. The columns
     * are selected by program data, so changing a socket keeps the same PSO.
     */
    float3 faceNormal = NxrNormal(float3(0), worldPosition, face);
    if (dot(faceNormal, view) < 0) faceNormal = -faceNormal;
    const NxrGeometryFrame hitFields = {float4x3(worldPosition, geometricNormal, faceNormal, view),
                                        input.cornerWeights, float2x2(dfdx(input.cornerWeights),dfdy(input.cornerWeights)),
                                        float2x3(dfdx(worldPosition),dfdy(worldPosition)),
                                        input.generatedDirection, input.layerColor, material[22].w, uv01.xy,
                                        float4(input.graphTangent, worldTangent.w), input.hashPosition,
                                        float2x3(transpose(lighting.worldToView)[0].xyz,
                                                 transpose(lighting.worldToView)[1].xyz)};
    const float3 cameraPosition = (lighting.worldToView * float4(worldPosition, 1)).xyz * float3(1, 1, -1);
    const bool standard = nxrPbrMaterial;
    const bool hasResponse = standard && (materialMaps & 2097152) != 0;
    float3 lightTint = float3(1.0f);
    /*
     * Travel is measured from the eye even when projection is orthographic.
     * The direction stays parallel in that case.
     */
    const float travel = distance(lighting.camera.xyz, worldPosition);
#ifdef NXR_RENDER_LAYERED
    float3 candidate = float3(0);
    const float closureWeight = NxrApplyClosure(root, images, index, entry, uv01, uv23, hasResponse,
        normal, geometricNormal, view, front, face > 0.0f, travel, cameraPosition, hitFields,
        closureLanes, base, channels, lightTint, candidate);
#else
    if (hasResponse) {
#define NXR_RENDER_GAIN(slot, offset) NxrMaterialChannel##slot(material + offset, normal, view, \
    face > 0.0f, travel, cameraPosition, hitFields)
        base.rgb *= NXR_RENDER_GAIN(0, 64);
        lightTint = NXR_RENDER_GAIN(1, 67);
        channels.g *= NXR_RENDER_GAIN(2, 70).x;
        channels.b *= NXR_RENDER_GAIN(3, 73).x;
#undef NXR_RENDER_GAIN
    }
#endif
#if defined(NXR_RENDER_LAYERED) || defined(NXR_RENDER_MATERIAL_NORMAL)
    if (hasResponse && material[66].w > 0.0f) {
#ifndef NXR_RENDER_LAYERED
        const float3 candidate = NxrMaterialSignal(material + 76, uint(material[66].w),
            abs(dot(geometricNormal, view)), face > 0.0f, travel, cameraPosition, hitFields);
#endif
        const float squared = dot(candidate, candidate);
        if (squared > 0.0f && as_type<uint>(squared) < 0x7f800000u &&
            dot(candidate, faceNormal) > 0.0f && dot(candidate, view) > 0.0f) {
            normal = candidate * rsqrt(squared);
        }
    }
#endif
    fogVisibility = NxrFogVisibility(input.position, lighting.raster.fog,
                                     (materialMaps & 524288) != 0);

    /*
     * Resolve the dynamic graph model after the tint program. A raster portal
     * transmits the channel mean without generating a light or guide lobe.
     */
    int closureCode = standard && (materialMaps & 32768) == 0 ? int(-material[2].w) - 1 : 0;
    if (closureCode == 17) {
        const float pass = dot(max(base.rgb, float3(0)), float3(1.0f / 3.0f));
        if (alphaToCoverage) {
            coverageAlpha = NxrAlphaCoverage(base.a * material[7].w * clipCoverage, material[3].z);
        }
        if (!alphaHash && (alphaToCoverage ? coverageAlpha == 0.0f
                                            : NXR_RENDER_ALPHA_TEST && base.a < material[3].z)) {
            NXR_RENDER_DISCARD();
        }
#ifdef NXR_RENDER_LAYERED
        portalTransmission += closureWeight * pass;
        hasPortal = true;
        continue;
#else
        const float coverage = alphaToCoverage ? coverageAlpha : material[7].w * saturate(base.a);
        const float alpha = coverage * saturate(1.0f - pass);
        NXR_RENDER_OUTPUT(NxrFogged(float4(0, 0, 0, alpha), lighting.raster.fog, fogVisibility));
#endif
    }
    float transmission = 0.0;
    if (NXR_RENDER_MAY_TRANSMIT && standard) {
        transmission = material[6].x;
        if ((materialMaps & 16) != 0) {
#if __METAL_VERSION__ >= 230
            const float4 gradient = NxrPrimitiveGradient(
                input.volumeUv, volumeUv.xy, worldNormalAndClipW.w, edgeW, lane);
#endif
            transmission *= NXR_RENDER_SAMPLE_VOLUME(transmissionMap, volumeUv.xy, gradient).r;
        }
        transmission = NxrSaturate(transmission);
    }
    float diffuseWeight = 1.0 - transmission;
    float opticalAlpha = 1.0;
    float nv = NxrSaturate(dot(normal, view));
    /* The default spherical thickness integrates both hemispheres. */
    bool translucent = closureCode == 8;
    if (closureCode == 13) {
#ifdef NXR_RENDER_LAYERED
        holdout += closureWeight;
#else
        holdout = 1.0f;
#endif
        closureCode = 4;
    }
    if (translucent) closureCode = 4;
    bool graph = closureCode > 0;
    NxrGraphLight weights = NxrEmptyGraphLight();
    bool graphTransmission = graph && transmission > 0.0;
    float depthLimit = lighting.refractionMax[1].w;
    bool throughSky = graphTransmission && depthLimit >= 0.0 &&
        -(lighting.worldToView * float4(worldPosition, 1.0)).z >= depthLimit;
    /*
     * Read the medium once for both the direct exit lobe and the backdrop.
     * Only standalone optical nodes interpret the blue gain as the IOR.
     * Principled uses it for metalness, including at a transmitting hit.
     */
    float thickness = material[6].y;
    if (NXR_RENDER_MAY_TRANSMIT && transmission > 0.0f && (materialMaps & 32) != 0) {
#if __METAL_VERSION__ >= 230
        const float4 gradient = NxrPrimitiveGradient(
            input.volumeUv, volumeUv.zw, worldNormalAndClipW.w, edgeW, lane, true);
#endif
        thickness *= NXR_RENDER_SAMPLE_VOLUME(thicknessMap, volumeUv.zw, gradient).g;
    }
    const bool glass = closureCode == 3 || closureCode == 7;
    const bool optical = glass || closureCode == 9;
    const bool solid = graphTransmission && (closureCode == 2 || closureCode == 6) && thickness > 0;
    const bool boundary = optical || solid;
    float surfaceIor = optical ? max(1e-5f, material[6].z * channels.b) : material[6].z;
    float eta = graphTransmission ? 1.0 / max(1e-5f, surfaceIor) : 1.0;
    float transmittedIor = surfaceIor;
    if (boundary) {
        /*
         * The deferred refraction lobe stores IOR and linear roughness in RGB10.
         */
        float encoded = transmittedIor > 1 ? 1 - eta * 0.5f : transmittedIor * 0.5f;
        float level = rint(encoded * 1023.0f) / 1023.0f;
        transmittedIor = level > 0.5f ? 0.5f / max(1 - level, 1e-6f) : level * 2;
        eta = 1 / max(1e-5f, transmittedIor);
    }

    /*
     * Preserve the apparent roughness used when sampling the EEVEE light fit.
     */
    float widthSquared = eta > 1.0f ? (1.0f - transmittedIor) * 0.64f : 1.0f - eta;
    float transmissionWidth = boundary ?
        as_type<float>(0x1fbd1df5u + (as_type<uint>(widthSquared) >> 1)) : sqrt(widthSquared);
    bool lambert = !standard && material[2].w == 0.0;
    bool toon = !standard && (materialMaps & 4194304) != 0;
    if (!alphaHash && !standard && (materialMaps & 8) != 0) {
        base.a *= NXR_RENDER_SAMPLE(aoMap, NXR_RENDER_MAP_UV(4)).g;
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
    if (!translucent && lighting.ambient.w > 0.0) {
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
#ifdef NXR_RENDER_RECEIVE_SHADOWS
        if (NXR_RENDER_RECEIVE_SHADOWS && lighting.diffuseGradient[1].w > 0.0) {
            NxrEnvironmentVisibility(lighting, NXR_RENDER_AREA_SHADOW_ARGUMENTS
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
            indirect += NXR_RENDER_SAMPLE(specularIntensityMap, NXR_RENDER_MAP_UV(8)).rgb *
                        (material[9].x * diffuse);
        }
        if (lambert) {
            classicOcclusion = mix(1.0, channels.r, material[3].w);
        } else if ((materialMaps & 128) != 0) {
            // Phong retains its separate gloss and alpha textures while borrowing this sampler.
            classicOcclusion = mix(
                1.0, NXR_RENDER_SAMPLE(specularColorMap, NXR_RENDER_MAP_UV(9)).r, material[3].w);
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
#ifdef NXR_RENDER_CLEARCOAT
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
        float3 derivative = max(abs(NXR_RENDER_DX(viewNormal)), abs(NXR_RENDER_DY(viewNormal)));
#endif
        float variance = max(max(derivative.x, derivative.y), derivative.z);
        bool highQuality = lighting.diffuseGradient[0].w > 0.0;
        float authored = material[2].x * channels.g;
        roughness = glass ? saturate(authored) : closureCode == 9 ? rint(saturate(authored) * 1023.0f) / 1023.0f :
            NxrFilteredRoughness(authored, variance, highQuality);
#ifdef NXR_RENDER_CLEARCOAT
        // Authoring flags are uniform across the draw, so map derivatives remain defined
        // even where the clearcoat coverage texture fades the layer out.
        if (nxrHasClearcoat && material[10].x > 0.0) {
            coatCoverage = material[10].x;
            if ((materialMaps & 256) != 0) {
                coatCoverage *= NXR_RENDER_SAMPLE(clearcoatMap, NXR_RENDER_MAP_UV(10)).r;
            }
            coatCoverage = NxrSaturate(coatCoverage);
            coatRoughness = material[10].y;
            if ((materialMaps & 512) != 0) {
                coatRoughness *= NXR_RENDER_SAMPLE(clearcoatRoughnessMap, NXR_RENDER_MAP_UV(11)).g;
            }
            coatRoughness = NxrFilteredRoughness(coatRoughness, variance, highQuality);
            if ((materialMaps & 1024) != 0) {
                float2 coatUv = NXR_RENDER_MAP_UV(12);
                float3 mapped = NXR_RENDER_SAMPLE(clearcoatNormalMap, coatUv).xyz * 2.0 - 1.0;
                mapped.xy *= material[10].zw;
                if (abs(worldTangent.w) > 0.5) {
                    coatNormal = NxrAuthoredNormal(geometricNormal, worldTangent.xyz, worldBitangent, mapped, face);
                } else {
                    // This frame follows increasing image rows, so reverse the coating's Y input.
                    mapped.y = -mapped.y;
                    coatNormal = NxrCotangentNormal(geometricNormal, NXR_RENDER_POSITION_GRADIENT,
                        NXR_RENDER_UV_GRADIENT(12, coatUv), mapped, face);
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
                float2 dfgCoat = NXR_RENDER_DFG(float2(coatRoughness, coatNv));
                coatRadiance = lighting.environment.x * (0.04 * dfgCoat.x + dfgCoat.y) *
                    NxrEnvironmentRadiance(environmentMap, radianceSampler, ray, coatRoughness, lighting.environment, envRotation);
            }
        }
#endif
        float3 specularTint = material[9].rgb;
        dielectricF90 = material[9].w;
        if ((materialMaps & 64) != 0) {
            dielectricF90 *= NXR_RENDER_SAMPLE(specularIntensityMap, NXR_RENDER_MAP_UV(8)).a;
        }
        if ((materialMaps & 128) != 0) {
            specularTint *= NXR_RENDER_SAMPLE(specularColorMap, NXR_RENDER_MAP_UV(9)).rgb;
        }
        // Clamp the IOR-scaled tint before weighting the dielectric interface.
        dielectric = clamp(material[2].z * specularTint, float3(0.0), float3(1.0)) * dielectricF90;
        f0 = mix(dielectric, base.rgb, metal);
        f90 = mix(dielectricF90, 1.0, metal);
        diffuse *= 1.0 - metal;
        float3 indirectDiffuse = translucent ? diffuse * base.rgb : diffuse;
        // EON restores multiple scattering to the rough diffuse lobe. Precompute the terms
        // independent of the incident direction once, then use them for the light loop and IBL.
        if (nxrHasSubstrateEffects && !graph && material[52].x > 0.0) {
            float amount = material[52].x;
            if (material[52].y > 0.0) {
                amount *= NXR_RENDER_SAMPLE_DATA(5, NXR_RENDER_MAP_UV(18)).r;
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
        float2 dfg = NXR_RENDER_DFG(float2(roughness, nv));
        float ess = clamp(dfg.x + dfg.y, 0.001, 1.0);
        compensation += f0 * (1.0 / ess - 1.0);
        float occlusion = 1.0;
        float specularOcclusion = 1.0;
        if ((materialMaps & 8) != 0) {
            occlusion = mix(1.0, NXR_RENDER_SAMPLE(aoMap, NXR_RENDER_MAP_UV(4)).r, material[3].w);
            if (occlusion < 1.0) {
                // The base specular lobe needs a view-dependent occlusion term. Diffuse,
                // clearcoat and sheen still use the authored ambient-occlusion texture directly.
                float exponent = exp2(-16.0 * roughness - 1.0);
                specularOcclusion = NxrSaturate(
                    pow(max(nv + occlusion, 0.0), exponent) - 1.0 + occlusion);
            }
        }
#ifdef NXR_RENDER_CLEARCOAT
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
                filmCoverage *= NXR_RENDER_SAMPLE_DATA(1, NXR_RENDER_MAP_UV(14)).r;
            }
            if ((materialMaps & 4096) != 0) {
                float weight = NXR_RENDER_SAMPLE_DATA(2, NXR_RENDER_MAP_UV(15)).g;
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
                sheenColor *= NXR_RENDER_SAMPLE_DATA(3, NXR_RENDER_MAP_UV(16)).rgb;
            }
            if ((materialMaps & 16384) != 0) {
                sheenRoughness *= NXR_RENDER_SAMPLE_DATA(4, NXR_RENDER_MAP_UV(17)).a;
            }
            // A fully black alpha texel approaches a smooth fiber lobe without dividing by zero.
            sheenRoughness = max(sheenRoughness, 0.0001);
            sheenInverseAlpha = 1.0 / (sheenRoughness * sheenRoughness);
            sheenCurve = NxrSheenAlbedoCurve(sheenRoughness);
            sheenViewAlbedo = NxrSheenAlbedo(sheenCurve, nv);
            sheenStrength = NxrMaxComponent(sheenColor);
        }
        float sheenEnergy = 1.0 - sheenStrength * sheenViewAlbedo;
        float3 splitSum = float3(-1.0f);
        if (glass) {
            splitSum.xy = NxrGlassWeights(specularColorMap, radianceSampler, surfaceIor,
                                          roughness, nv, closureCode == 3);
        }
#ifdef NXR_RENDER_LAYERED
        else if (graph && closureCode != 4 && closureCode != 9) {
#else
        else if ((closureCode == 2 || closureCode == 6) && (materialMaps & 128) == 0) {
#endif
            float2 grid = float2(roughness, sqrt(1.0f - nv));
            splitSum = specularColorMap.sample(radianceSampler,
                (grid * 63.0f + 0.5f) / float2(64, 1088), level(0)).rgb;
        }
        weights = NxrGraphWeights(NXR_RENDER_AREA_ARGUMENTS specularColorMap, radianceSampler,
            closureCode, base.rgb, metal,
            roughness, nv, material[2].z, dielectricF90, specularTint, transmission, splitSum);
        /*
         * Only the transmitted lobe crosses the medium. Boundary models
         * evaluate their tint twice, once for each optical interface.
         */
        if (graphTransmission && material[6].w < 0.0f) {
            weights.transmission *= boundary ? sqrt(material[7].rgb) : material[7].rgb;
        }
        if (graph) {
            diffuseEnergy = float3(weights.diffuse);
        }
        float3 singleScatter = graph ? weights.reflection :
            (filmCoverage > 0.0 ? filmSingle : f0 * dfg.x + f90 * dfg.y);
        NXR_RENDER_RECORD_REFLECTION(singleScatter * (specularOcclusion * coatTransmittance * sheenEnergy * fogVisibility));
        /*
         * Cosine-weighted indirect light supplies the broad multiple-scattering
         * term on metals. SSR handles only the directional single-scatter term.
         */
        /*
         * A partial metal mask mixes areas. Integrating the average F0
         * loses energy on rough surfaces because scattering is nonlinear.
         */
        float3 multiple = graph ? float3(0.0) : filmCoverage > 0.0 ? filmMultiple :
            mix(dielectricAlbedo, NxrAlbedo(base.rgb, f90, dfg, ess), metal) - singleScatter;
        broadReflection = multiple * (lighting.diffuseGradient[0].w * sheenEnergy);
        NXR_RENDER_RECORD_DIFFUSE((indirectDiffuse * diffuseEnergy * (occlusion * diffuseWeight * sheenEnergy / nxrInvPi) +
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
#ifdef NXR_RENDER_RECEIVE_SHADOWS
            if (NXR_RENDER_RECEIVE_SHADOWS && lighting.diffuseGradient[1].w > 0.0) {
                NxrEnvironmentVisibility(lighting, NXR_RENDER_AREA_SHADOW_ARGUMENTS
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
            if (throughSky) {
                float3 incoming = refract(-view, normal, eta);
                float blur = roughness * transmissionWidth;
                float3 behind = uniformEnvironment ? irradiance : NxrEnvironmentRadiance(
                    environmentMap, radianceSampler, incoming, blur, envRotation, atlas);
                skyResponse += weights.transmission * transmission * behind * (boundary ? weights.transmission : float3(1));
            }
            indirect += skyGain * skyResponse;
            ambientDiffuse += skyGain * ambientSky;
        }
        if (NXR_RENDER_MAY_TRANSMIT && transmission > 0.0 && !throughSky) {
            /*
             * A fully transparent fragment has no premultiplied backdrop contribution.
             */
            bool invisible = !alphaHash && !alphaToCoverage &&
                (material[7].w == 0.0 || (material[5].x > 0.0 && base.a <= 0.0));
            if (!invisible) {
                float spread = (materialMaps & 32768) != 0 ? -material[2].w : 0.0;
                NxrTransmittedLight volume = NxrTransmitBackdrop(NXR_RENDER_BACKDROP_ARGUMENTS
                    worldPosition, view, normal, NXR_RENDER_GLASS_VIEW_ARGUMENT lighting.worldToClip, lighting.backdropUV,
                    material[8].xyz, thickness, surfaceIor, roughness, spread, max(0.0f, material[6].w),
                    material[7].rgb, graph ? float3(1.0) : base.rgb * (1.0 - metal));
                // The dielectric and metallic lobes share the energy removed from transmission.
                float3 reflection = f0 * dfg.x + f90 * dfg.y;
                float3 throughput = graph ? weights.transmission : 1.0 - reflection;
                if (boundary) throughput *= weights.transmission;
                indirect += throughput * volume.attenuation * volume.incident.rgb * transmission;
                opticalAlpha -= (1.0 - volume.incident.a) *
                    dot(volume.attenuation, float3(1.0 / 3.0)) * transmission;
            }
        }
    }

    // Toon still needs light derivatives at the edge of an alpha cutout.
    float cutoffAlpha = toon ? base.a * material[7].w : base.a;
    if (alphaToCoverage) {
        coverageAlpha = NxrAlphaCoverage(base.a * material[7].w * clipCoverage, material[3].z);
    }
    bool masked = !alphaHash && (alphaToCoverage ? coverageAlpha == 0.0
                                                 : NXR_RENDER_ALPHA_TEST && cutoffAlpha < material[3].z);
    if (!toon && masked) {
        NXR_RENDER_DISCARD();
    }
    float3 matteLight = float3(0);
    float3 reflected = indirect;
    if (standard) {
        float3 areaBroad = NxrAddAreaLights(
            areaWords, lighting, NXR_RENDER_AREA_SHADOW_ARGUMENTS worldPosition, normal, view,
            roughness, f0, f90,
            diffuse * (weights.diffuse * diffuseWeight / nxrInvPi) + broadReflection,
            graph, weights.reflection, translucent, matteLight,
            nxrHasClearcoat && coatCoverage > 0.0, coatNormal, coatRoughness, coatRadiance, reflected);
        ambientDiffuse += areaBroad * lighting.diffuseGradient[0].w;
    }
    float3 glossyLight = float3(0.0);
    float3 throughLight = float3(0.0);
    float3 exitNormal = -normal;
    float3 exitAxis = float3(0);
    float4 exitFit = float4(0);
    if (graphTransmission && boundary && lighting.camera.w > 0.0f) {
        const float width = rint(roughness * 1023.0f) / 1023.0f;
        exitFit = NxrExitFit(areaWords, normal, view, transmittedIor,
                            width * transmissionWidth, exitNormal, exitAxis);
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
        float nl = toon ? NxrToonIrradiance(NXR_RENDER_TOON_ARGUMENTS alignment, (materialMaps & 128) != 0)
                        : NxrSaturate(alignment);
        float coatNl = 0.0;
#ifdef NXR_RENDER_CLEARCOAT
        if (nxrHasClearcoat && coatCoverage > 0.0) {
            coatNl = NxrSaturate(dot(coatNormal, direction));
        }
#endif
        // Layers can have different normals. Retain a light that reaches either surface.
        if ((max(nl, coatNl) <= 0.0 && !graphTransmission && !translucent) || intensity <= 0.0) {
            continue;
        }
        if (NXR_RENDER_RECEIVE_SHADOWS) {
            intensity *= NxrShadowVisibility(NXR_RENDER_SHADOW_ARGUMENTS index, worldPosition,
                                             geometricNormal, light.xyz, NXR_RENDER_SHADOW_PIXEL);
        }
        if (lambert) {
            // Pure diffuse reflection requires neither a half vector nor Fresnel.
            reflected += diffuse * lighting.energy[index].rgb * (nl * intensity);
            continue;
        }
        if (graph) {
            float x = nv < 0.999999 ? (dot(view, direction) - nv * alignment) / sqrt(1.0 - nv * nv) : 0.0;
            float3 flux = lighting.energy[index].rgb * intensity;
            matteLight += flux * ((translucent ? nxrInvPi : nl) * nxrInvPi);
            if (closureCode != 4 && closureCode != 9) {
                glossyLight += flux * NxrVisibleDisk(weights.transform, x, alignment);
            }
            if (graphTransmission && boundary) {
                throughLight += flux * NxrVisibleDisk(exitFit, dot(exitAxis, direction),
                                                      dot(exitNormal, direction));
            } else if (graphTransmission && alignment < 0.0) {
                float inside = sqrt(max(0.0f, 1.0f - eta * eta * (1.0f - nv * nv)));
                float4 back = NxrSampleAreaFit(NXR_RENDER_AREA_ARGUMENTS
                    roughness * transmissionWidth, inside).transform;
                throughLight += flux * NxrDiskResponse(back, x, -alignment);
            }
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
#ifdef NXR_RENDER_CLEARCOAT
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
    if (graph && (lighting.camera.w > 0.0 || translucent)) {
#ifdef NXR_RENDER_LAYERED
        /*
         * Principled submits refraction before diffuse reflection to the
         * shared base slot. The order fixes each candidate's rank interval.
         */
        if (graphTransmission) {
            NxrConsider(diffuseBin, weights.transmission * transmission, throughLight,
                        closureWeight, boundary);
        }
        if ((closureCode & 1) == 0) {
            float3 albedo = diffuse * (weights.diffuse * diffuseWeight / nxrInvPi);
            if (translucent) {
                NxrConsider(transmittedBin, albedo, matteLight, closureWeight);
            } else {
                NxrConsider(diffuseBin, albedo, matteLight, closureWeight);
            }
        }
        if (closureCode != 4 && closureCode != 9) {
            if (secondGloss) {
                NxrConsider(glossyB, weights.reflection, glossyLight, closureWeight);
            } else {
                NxrConsider(glossyA, weights.reflection, glossyLight, closureWeight);
            }
            secondGloss = !secondGloss;
        }
#else
        float3 albedo = diffuse * (weights.diffuse * diffuseWeight / nxrInvPi);
        if (graphTransmission && (closureCode == 2 || closureCode == 6) &&
            (materialMaps & 128) == 0) {
            float rank = NxrFilmRank(specularColorMap, input.position.xy, lighting.raster.clipping.viewport.y);
            NxrDirectSample substrate = {float3(0), float3(0), 0, rank, false};
            NxrConsider(substrate, weights.transmission * transmission, throughLight, 1.0f, solid);
            NxrConsider(substrate, albedo, matteLight, 1.0f);
            reflected += NxrFinishSample(substrate);
        } else {
            if ((closureCode & 1) == 0) {
                reflected += NxrResolveDirect(albedo, matteLight, translucent);
            }
            if (graphTransmission) {
                reflected += NxrResolveDirect(weights.transmission * transmission, throughLight, boundary);
            }
        }
        if (closureCode != 4 && closureCode != 9) {
            reflected += NxrResolveDirect(weights.reflection, glossyLight);
        }
#endif
    }
    if (toon && masked) {
        NXR_RENDER_DISCARD();
    }
    float3 emission = material[1].rgb * lightTint;
    if ((materialMaps & 4) != 0) {
        emission *= NXR_RENDER_SAMPLE(emissiveMap, NXR_RENDER_MAP_UV(3)).rgb;
    }
    // Preserve ten fractional bits at the linear emission boundary. Metal stores
    // normal half-float render-target values toward zero before adding illumination.
#ifdef NXR_RENDER_LAYERED
    totalEmission += emission * closureWeight;
    float3 outgoing = reflected;
#else
    const uint3 glowWords = as_type<uint3>(emission);
    const float3 storedGlow = as_type<float3>(glowWords & uint3(0xffffe000u));
    float3 outgoing = reflected + storedGlow;
    /*
     * Unlayered diffuse and transmission cross the half-float
     * lighting target before conversion to the destination transfer.
     */
    if (graph && (closureCode == 4 || graphTransmission || boundary || any(storedGlow != float3(0.0)))) {
        outgoing = as_type<float3>(as_type<uint3>(outgoing) & uint3(0xffffe000u));
    }
#endif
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
            strength = NXR_RENDER_SAMPLE(specularColorMap, NXR_RENDER_MAP_UV(9)).r;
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
        NXR_RENDER_RECORD_DIFFUSE(classicResponse * fogVisibility);
    }
    NXR_RENDER_RECORD_AMBIENT(ambientDiffuse * (coatTransmittance * fogVisibility));
#ifdef NXR_RENDER_CLEARCOAT
    // Attenuate all light exiting the substrate, then add the top layer's reflection.
    if (nxrHasClearcoat) {
        outgoing = outgoing * coatTransmittance + coatCoverage * coatRadiance;
    }
#endif
#ifdef NXR_RENDER_LAYERED
    /*
     * Keep energy additive. Normalize the guides and optical coverage only.
     */
    combined += closureWeight * outgoing;
    combinedAlpha += closureWeight * opticalAlpha;
    guide += closureWeight * normal;
    guideRoughness += closureWeight * roughness;
    guideWeight += closureWeight;
    }
    /*
     * Encode direct light only once, after energy selection. Emission has
     * independent additive coverage and never enters a scattering bin.
     */
    float3 outgoing = combined + NxrFinishSample(diffuseBin) +
                      NxrFinishSample(glossyA) + NxrFinishSample(glossyB);
    if (transmittedBin.mass > 0) {
        outgoing += NxrResolveDirect(transmittedBin.chroma * transmittedBin.mass, transmittedBin.incident, true);
    }
    float3 glow = as_type<float3>(as_type<uint3>(totalEmission * saturate(1.0f - holdout)) & uint3(0xffffe000u));
    outgoing = as_type<float3>(as_type<uint3>(outgoing + glow) & uint3(0xffffe000u));
    /*
     * With portals, accumulate weighted losses against unit coverage. The
     * other lobes retain their established normalized optical coverage.
     */
    float opticalAlpha = 1.0f;
    if (hasPortal) {
        opticalAlpha = saturate(1.0f - (guideWeight - combinedAlpha) - portalTransmission);
    } else if (guideWeight > 0.0f) {
        opticalAlpha = combinedAlpha / guideWeight;
    }
    if (guideWeight > 0) {
        roughness = guideRoughness / guideWeight;
        if (dot(guide, guide) > 0) {
            normal = normalize(guide);
        }
    }
#endif

    /*
     * The matte modulates emission before storage. Scattering already
     * contains the branch weights, including for Add Shader.
     */
    const float opacity = material[7].w * (material[5].x > 0.0 ? NxrSaturate(base.a) : 1.0);
    opticalAlpha *= saturate(1.0f - holdout);
    if (alphaHash) {
        bool blend = rasterCoverage.y > 0.0;
        float alpha = blend ? (alphaToCoverage ? coverageAlpha : base.a * material[7].w) : 1.0;
        NXR_RENDER_OUTPUT(NxrFogged(float4(outgoing * alpha, alpha * opticalAlpha),
                            lighting.raster.fog, fogVisibility));
    } else if (alphaToCoverage && portalTransmission > 0.0f && rasterCoverage.y > 0.0f) {
        /*
         * Preserve additive radiance from sibling leaves. The transmitted
         * fraction affects the destination blend factor only.
         */
        NXR_RENDER_OUTPUT(NxrFogged(float4(outgoing * coverageAlpha, coverageAlpha * opticalAlpha),
                                    lighting.raster.fog, fogVisibility));
    } else if (alphaToCoverage) {
        NXR_RENDER_OUTPUT(NxrCoverageColor(float4(outgoing, coverageAlpha * opticalAlpha),
                                    lighting.raster.fog, fogVisibility, rasterCoverage.y > 0.0));
    } else {
        /*
         * On a private display canvas, convert straight radiance before applying
         * vertex opacity. Glass retains its separate optical coverage.
         */
        float4 surfaceColor = float4(outgoing * opacity, opacity * opticalAlpha);
#ifdef NXR_RENDER_MULTISAMPLE_SRGB
        if (lighting.raster.fog.range.w < 0.0 && opacity < 1.0 && opticalAlpha == 1.0) {
            float4 straight = NxrFogged(float4(outgoing, 1.0), lighting.raster.fog, fogVisibility);
            surfaceColor = clamp(straight, 0.0, 1.0) * opacity;
        } else
#endif
        {
            surfaceColor = NxrFogged(surfaceColor, lighting.raster.fog, fogVisibility);
        }
        NXR_RENDER_OUTPUT(surfaceColor);
    }
)shader";

}  // namespace XOS::Nerion::Detail
#endif
