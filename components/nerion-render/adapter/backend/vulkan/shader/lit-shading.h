/**
 * @file lit-shading.h
 * @brief Vulkan forward lighting and material evaluation in GLSL.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_LIT_SHADING_H
#define NXR_RENDER_ADAPTER_VULKAN_LIT_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Define normalization, derivatives and normal mapping for this backend.
 */
inline constexpr auto kVulkanLitNormalFunctions = R"shader(
NXR_RENDER_CONSTANT float nxrInvPi = 0.3183098861837907;

float NxrSaturate(float x) {
    return clamp(x, 0.0, 1.0);
}

float3 NxrUnit(float3 vector) {
    return vector * rsqrt(max(dot(vector, vector), 1e-20));
}

/*
 * @brief Resolve a view binding using incoming light polarization amplitudes.
 * @param control World axis and positive IOR or negative facing control.
 * @param first Low color with explicit axis selector.
 * @param last High color.
 * @param n Shading normal.
 * @param v View direction.
 * @return Interpolated color or white for an unused channel.
 */
vec3 NxrAngleMix(float value, vec3 start, vec3 last, float c) {
    if (value < 0.0) {
        return value == -1.0 ? start : mix(last, start, pow(c, -value - 1.0));
    }
    float ratio = gl_FrontFacing ? value : 1.0 / value;
    float k = ratio * ratio - 1.0 + c * c;
    if (k <= 0.0) {
        return last;
    }
    float t = sqrt(k);
    vec2 a = vec2(c, c * ratio * ratio);
    vec2 reflection = (a - t) / (a + t);
    return mix(start, last, dot(reflection, reflection) * 0.5);
}

vec3 NxrSurfaceAngle(vec4 control, vec4 first, vec3 last, vec3 n, vec3 v) {
    if (control.w == 0.0) return vec3(1.0);
    vec3 axis = first.w == 0.0 ? n : NxrUnit(control.xyz);
    return NxrAngleMix(control.w, first.rgb, last, abs(dot(v, axis)));
}

float3 NxrNormal(float3 vertexNormal, float3 position, float face) {
    if (dot(vertexNormal, vertexNormal) > 1e-20) {
        return NxrUnit(vertexNormal) * face;
    }
    // A flat primitive normal reconstructed from its world-space position.
    return NxrUnit(cross(NXR_RENDER_DX(position), NXR_RENDER_DY(position)));
}

float3 NxrMappedNormal(float3 n, float4 t, float3 b, float3 position, float2 uv, float3 map, float face) {
    if (abs(t.w) > 0.5) {
        // The supplied axes are transformed at each vertex, then normalized after interpolation.
        return NxrUnit((NxrUnit(t.xyz) * map.x + NxrUnit(b) * map.y) * face + n * map.z);
    }
    // Reconstruct the cotangent frame from the UV gradients, preserving mirrored UVs.
    float3 dpdx = NXR_RENDER_DX(position);
    float3 dpdy = NXR_RENDER_DY(position);
    float2 duvdx = NXR_RENDER_DX(uv);
    float2 duvdy = NXR_RENDER_DY(uv);
    float3 x = cross(dpdy, n);
    float3 y = cross(n, dpdx);
    float3 tangent = x * duvdx.x + y * duvdy.x;
    float3 bitangent = x * duvdx.y + y * duvdy.y;
    float scale = rsqrt(max(max(dot(tangent, tangent), dot(bitangent, bitangent)), 1e-20));
    return NxrUnit((tangent * map.x + bitangent * map.y) * (scale * face) + n * map.z);
}

float3 NxrBumpedNormal(float3 n, float3 position, float2 heightGradient, float face) {
    // Project the height's screen-space gradient onto the surface (Mikkelsen's formulation).
    float3 dx = NxrUnit(NXR_RENDER_DX(position));
    float3 dy = NxrUnit(NXR_RENDER_DY(position));
    float3 x = cross(dy, n);
    float3 y = cross(n, dx);
    float determinant = dot(dx, x) * face;
    return NxrUnit(abs(determinant) * n - sign(determinant) * (heightGradient.x * x + heightGradient.y * y));
}

)shader";

/**
 * @brief Read the packed Fresnel coefficients through this backend's material bindings.
 */
inline constexpr auto kVulkanLitDfgSampling =
    R"shader(// Interpolate the same base-255 coefficients as the hardware lookup. This path is used
// when the direction map borrows its texture slot on hardware with 16 fragment samplers.
float2 NxrDfgTexel(ivec2 texel) {
    ivec2 edge = clamp(texel, ivec2(0), ivec2(15));
    int index = edge.y * 16 + edge.x;
    uint rgba = dfgTable[index >> 2][index & 3];
    uvec2 high = uvec2(rgba, rgba >> 16u) & 255u;
    uvec2 low = uvec2(rgba >> 8u, rgba >> 24u) & 255u;
    return float2(high * 255u + low) * (1.0 / 65025.0);
}

float2 NxrDfgLookup(float2 uv, bool mappedAnisotropy) {
    if (!mappedAnisotropy) {
        float4 packedDfg = NXR_RENDER_SAMPLE(dfgMap, uv);
        return packedDfg.rb + packedDfg.ga * (1.0 / 255.0);
    }
    float2 texel = uv * 16.0 - 0.5;
    ivec2 first = ivec2(floor(texel));
    float2 fraction = fract(texel);
    float2 lower = mix(NxrDfgTexel(first), NxrDfgTexel(first + ivec2(1, 0)), fraction.x);
    float2 upper = mix(NxrDfgTexel(first + ivec2(0, 1)),
                       NxrDfgTexel(first + ivec2(1, 1)), fraction.x);
    return mix(lower, upper, fraction.y);
}

)shader";

/**
 * @brief Evaluate both supported lit material models in the fragment shader.
 */
inline constexpr auto kVulkanLitShadingBody = R"shader(
    // These flags are uniform per draw. Missing maps evaluate to their exact white fallback.
    int materialMaps = int(material[5].w);
    float4 rasterCoverage = float4(float(alphaToCoverage), rasterMaterial.coverage.y, clipCoverage, 0.0);
    if (!nxrPbrMaterial && material[5].y < 0.0) {
        int outputMode = int(-material[5].y);
        float4 color;
        if (outputMode == 5) {
            color = NxrSpriteColor(NXR_RENDER_BASE_ALPHA_ARGUMENTS material[0], uv, NXR_RENDER_MAP_UV(4),
                gl_FragCoord, lighting.raster.fog, materialMaps, material[7].w, material[3].z,
                material[5].x > 0.0, rasterCoverage);
        } else if (outputMode == 6) {
            // Baked unlit shading reuses forward samplers and returns before the light loops.
            float4 base = material[0];
#ifdef NXR_RENDER_VERTEX_COLORS
            base *= interpolatedColor;
#endif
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
            float hashThreshold = hashed ? NxrAlphaHashThreshold(hashPosition) : 0.0;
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
                float3 cube = NxrMaterialCube(environmentMap, ray, captured, false);
                float strength = (materialMaps & 128) != 0
                    ? NXR_RENDER_SAMPLE(specularColorMap, NXR_RENDER_MAP_UV(9)).r : 1.0;
                outgoing = NxrBasicCubeBlend(outgoing, cube, material[10].z, strength * material[10].x);
            }
            float visibility = NxrFogVisibility(gl_FragCoord, lighting.raster.fog,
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
            color = NxrDepthMaterialColor(clipDepth, outputMode, opacity);
        }
#ifdef NXR_RENDER_AMBIENT_GUIDES
        float3 normal = NxrNormal(worldNormal, worldPosition, face);
        float3 ambientDiffuse = float3(0.0);
        float3 diffuseResponse = float3(0.0);
        float3 specularResponse = float3(0.0);
        float roughness = 1.0;
        float coatTransmittance = 1.0;
#endif
        NXR_RENDER_OUTPUT(color);
        return;
    }
    if (!nxrPbrMaterial && (materialMaps & 8388608) != 0) {
        // A shadow receiver uses the geometric normal for bias and skips surface textures.
        float3 normal = NxrNormal(worldNormal, worldPosition, face);
#ifdef NXR_RENDER_AMBIENT_GUIDES
        float3 ambientDiffuse = float3(0.0);
        float3 diffuseResponse = float3(0.0);
        float3 specularResponse = float3(0.0);
        float roughness = 1.0;
        float coatTransmittance = 1.0;
#endif
        float4 color = NxrShadowMaterialColor(gl_FragCoord,
            worldPosition, normal, material[0].rgb, material[7].w, (materialMaps & 524288) != 0);
        if (alphaToCoverage) {
            color *= clipCoverage;
        }
        NXR_RENDER_OUTPUT(color);
        return;
    }
    float4 base = material[0];
    if ((materialMaps & 1) != 0) {
        base *= NXR_RENDER_SAMPLE(baseMap, uv);
    }
#ifdef NXR_RENDER_VERTEX_COLORS
    base *= interpolatedColor;
#endif
    // Coverage is evaluated in the alpha map's own UV space, before hashing or testing.
    if (nxrExtendedPbr && material[52].z > 0.0) {
        base.a *= NXR_RENDER_SAMPLE_DATA(6, NXR_RENDER_ALPHA_UV).g;
    }
    bool alphaHash = rasterMaterial.coverage.z > 0.0;
    if (alphaHash) {
        float threshold = NxrAlphaHashThreshold(hashPosition);
        if (!nxrPbrMaterial && (materialMaps & 1048576) != 0) {
            // Matcap reads its alpha map in its own shading function.
            rasterCoverage.w = threshold;
        } else {
            if (!nxrPbrMaterial && (materialMaps & 8) != 0) {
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
    float3 geometricNormal = NxrNormal(flatNormal ? float3(0.0) : worldNormal, worldPosition, face);
    float3 view = lighting.eyeDirection.w > 0.0
        ? lighting.eyeDirection.xyz : NxrUnit(lighting.camera.xyz - worldPosition);
    /*
     * Branch count and instruction offsets are uniform across the draw.
     * Keep all derivative-dependent shading in the uniform loop, even for
     * fragments whose local weight happens to be zero.
     */
    vec3 polygonNormal = NxrNormal(vec3(0.0), worldPosition, face);
    if (dot(polygonNormal, view) < 0.0) polygonNormal = -polygonNormal;
    mat2x3 sourceNormals = mat2x3(geometricNormal, polygonNormal);
    bool layered = nxrPbrMaterial && material[64].w == -0.75;
    int branchCount = layered ? int(material[64].x) : 1;
    vec3 tint = base.rgb;
    vec3 radianceSum = vec3(0.0);
    vec3 glowTotal = vec3(0.0);
    float threshold = 0.0;
    if (layered) {
        /*
         * Table addresses are absolute in the instruction image. Evaluate
         * all shared lanes in the unperturbed frame before the branch loop.
         */
        vec4 root = VkRecord(0);
        if (root.z > 0.0) {
            VkSignal(int(root.y), int(root.z), geometricNormal, view, sourceNormals);
        }
        int height = int(round(2.0 / abs(lighting.raster.clipping.viewport.y)));
        ivec2 pixel = ivec2(gl_FragCoord.xy);
        ivec2 tile = ivec2(pixel.x, height - pixel.y - 1) & 63;
        threshold = fract(texelFetch(specularColorMap, tile, 0).a + 1.0 / 3.0);
    }
    VkScattering substrate = VkScattering(vec3(0.0), vec3(0.0), 0.0, threshold, false);
    VkScattering backscatter = substrate;
    VkScattering shine = substrate;
    VkScattering coat = substrate;
    bool onCoat = false;
    float loss = 0.0;
    float portalTransmission = 0.0;
    float holdout = 0.0;
    float opacity = 1.0;
    float coverageAlpha = 1.0;
#ifdef NXR_RENDER_AMBIENT_GUIDES
    vec3 mainNormal = geometricNormal;
    float mainRoughness = 1.0;
    float largest = -1.0;
    vec3 ambientSum = vec3(0.0);
    vec3 diffuseSum = vec3(0.0);
    vec3 specularSum = vec3(0.0);
#endif
    for (int branch = 0; branch < branchCount; ++branch) {
        float branchWeight = 1.0;
        vec4 finish = material[2];
        vec4 medium = material[6];
        vec4 highlights = material[9];
        vec3 glow = material[1].rgb;
        vec2 normalScale = material[3].xy;
        float normalKind = material[1].w;
        vec2 graphUv = vec2(0.0);
        vec4 detailTexel = vec4(0.0);
        int response = material[64].w == -0.875 ? 0 : -1;
        if (layered) {
            vec4 entry = VkRecord(1 + branch);
            branchWeight = entry.x;
            if (entry.z == -1.0) {
                branchWeight = vkSignalSlots[int(entry.y)];
            } else if (entry.z > 0.0) {
                branchWeight *= VkSignal(int(entry.y), int(entry.z), geometricNormal, view, sourceNormals).r;
            }
            int leaf = int(entry.w);
            vec4 albedo = VkRecord(leaf);
            vec4 radiant = VkRecord(leaf + 1);
            vec4 bump = VkRecord(leaf + 2);
            vec4 maps = VkRecord(leaf + 3);
            vec2 unusedUv;
            base.rgb = tint * albedo.rgb * VkReadView(maps.x, unusedUv).rgb;
            glow = radiant.rgb * VkReadView(maps.y, unusedUv).rgb;
            detailTexel = VkReadView(maps.z, graphUv);
            channels = VkReadView(maps.w, unusedUv);
            normalScale = bump.xy;
            normalKind = maps.z == 0.0 ? 0.0 : bump.z + (bump.z >= 2.0 ? 2.0 : 1.0);
            finish = vec4(albedo.w, radiant.w, VkRecord(leaf + 4).x, -1.0);
            medium = vec4(0.0);
            highlights = vec4(1.0);
            response = int(abs(bump.w)) - 1;
            if (bump.w < 0.0) {
                vec4 reflectance = VkRecord(response);
                vec4 optics = VkRecord(response + 1);
                float fresnel = (optics.x - 1.0) / (optics.x + 1.0);
                finish.zw = vec2(fresnel * fresnel, -1.0 - reflectance.w);
                medium = vec4(optics.y, 0.0, optics.x, 0.0);
                highlights = vec4(reflectance.xyz, optics.z);
                /*
                 * A volume tint can follow the optical controls with or
                 * without an angular response. Its presence is bit one.
                 */
                int flags = int(optics.w);
                response = (flags & 1) != 0 ? response + 2 + (flags >> 1) : -1;
            }
        }
        float3 normal = geometricNormal;
        // These branches are uniform per draw and keep unmapped surfaces sampler-free here.
        if (normalKind == 1.0 || normalKind == 4.0) {
            float2 surfaceUv = layered ? graphUv : NXR_RENDER_MAP_UV(2);
            float3 mapped = (layered ? detailTexel : NXR_RENDER_SAMPLE(surfaceMap, surfaceUv)).xyz * 2.0 - 1.0;
            if (normalKind == 4.0) mapped.z = mix(1.0, mapped.z, clamp(normalScale.x, 0.0, 1.0));
            mapped.xy *= normalScale.xy;
            if (normalKind == 4.0 && abs(worldTangent.w) <= 0.5) {
                float3 dx = NXR_RENDER_DX(worldPosition);
                float3 dy = NXR_RENDER_DY(worldPosition);
                float2 du = NXR_RENDER_DX(surfaceUv);
                float2 dv = NXR_RENDER_DY(surfaceUv);
                float handedness = sign(du.x * dv.y - dv.x * du.y);
                // Remove chart stretch while preserving mirrored V coordinates.
                float3 axis = (dv.y * dx - du.y * dy) * handedness;
                float3 tangent = axis - normal * dot(axis, normal);
                if (dot(tangent, tangent) > 1e-20) {
                    tangent = NxrUnit(tangent);
                    float3 bitangent = cross(normal * face, tangent);
                    float3 second = (du.x * dy - dv.x * dx) * handedness;
                    bitangent *= sign(dot(bitangent, second));
                    normal = NxrUnit((mapped.x * tangent + mapped.y * bitangent) * face + mapped.z * normal);
                }
            } else {
                normal = NxrMappedNormal(normal, worldTangent, worldBitangent, worldPosition, surfaceUv, mapped, face);
            }
        } else if (normalKind == 2.0) {
            float2 surfaceUv = layered ? graphUv : NXR_RENDER_MAP_UV(2);
            float3 mapped = (layered ? detailTexel : NXR_RENDER_SAMPLE(surfaceMap, surfaceUv)).xyz * 2.0 - 1.0;
            normal = NxrUnit(NXR_RENDER_TRANSFORM_NORMAL(mapped)) * face;
        } else if (normalKind == 5.0) {
            float2 uvHeight = layered ? graphUv : NXR_RENDER_MAP_UV(2);
            float4 bytes = layered ? detailTexel : NXR_RENDER_SAMPLE(surfaceMap, uvHeight);
            float2 slope = (bytes.rg * 65280.0 + bytes.ba * 255.0 - 32768.0) * normalScale.y;
            // Use the same raster orientation for both position and UV differentials.
            float3 dp = NXR_RENDER_DX(worldPosition);
            float3 dualX = cross(NXR_RENDER_DY(worldPosition), normal);
            float3 dualY = cross(normal, dp);
            float det = dot(dp, dualX);
            float3 gradient = dot(slope, NXR_RENDER_DX(uvHeight)) * dualX + dot(slope, NXR_RENDER_DY(uvHeight)) * dualY;
            if (abs(det) > 1e-20) {
                normal = NxrUnit(mix(normal, NxrUnit(normal - (face / det) * gradient), normalScale.x));
            }
        } else if (normalKind == 3.0) {
            float2 surfaceUv = layered ? graphUv : NXR_RENDER_MAP_UV(2);
            float height = NXR_RENDER_SAMPLE(surfaceMap, surfaceUv).r;
            float2 gradient = float2(NXR_RENDER_SAMPLE(surfaceMap, surfaceUv + NXR_RENDER_DX(surfaceUv)).r - height,
                                     NXR_RENDER_SAMPLE(surfaceMap, surfaceUv + NXR_RENDER_DY(surfaceUv)).r - height);
            normal = NxrBumpedNormal(normal, worldPosition, gradient * material[4].x, face);
        }
        if (!nxrPbrMaterial && (materialMaps & 65536) != 0) {
            // MeshNormalMaterial encodes the fully mapped view-space normal without illumination.
            float3 encoded = NxrUnit((lighting.worldToView * float4(normal, 0.0)).xyz) * 0.5 + 0.5;
            float opacity = material[7].w;
#ifdef NXR_RENDER_AMBIENT_GUIDES
            float3 ambientDiffuse = float3(0.0);
            float3 diffuseResponse = float3(0.0);
            float3 specularResponse = float3(0.0);
            float roughness = 1.0;
            float coatTransmittance = 1.0;
#endif
            float alpha = alphaToCoverage ? opacity * clipCoverage : opacity;
            float rgbScale = alphaToCoverage && rasterCoverage.y <= 0.0 ? 1.0 : alpha;
            NXR_RENDER_OUTPUT(float4(encoded * rgbScale, alpha));
            return;
        }
        if (!nxrPbrMaterial && (materialMaps & 1048576) != 0) {
#ifdef NXR_RENDER_AMBIENT_GUIDES
            // Baked shading writes depth and normals without adding a scene-lighting response.
            float3 ambientDiffuse = float3(0.0);
            float3 diffuseResponse = float3(0.0);
            float3 specularResponse = float3(0.0);
            float roughness = 1.0;
            float coatTransmittance = 1.0;
#endif
            float4 color = NxrMatcapColor(NXR_RENDER_MATCAP_ARGUMENTS base, worldPosition, normal,
                NXR_RENDER_MAP_UV(4), gl_FragCoord, lighting.worldToView, lighting.raster.fog, materialMaps,
                material[7].w, material[3].z, material[5].x > 0.0, rasterCoverage);
            NXR_RENDER_OUTPUT(color);
            return;
        }
        float anisotropy = nxrExtendedPbr ? material[49].z : 0.0;
        float3 anisotropicTangent = float3(0.0);
        float3 anisotropicBitangent = float3(0.0);
        float2 anisotropicView = float2(0.0);
        const bool standard = nxrPbrMaterial;
        vec3 emissionScale = vec3(1.0);
        if (standard && response >= 0) {
            base.rgb *= VkResponse(response, 0, normal, view, sourceNormals);
            emissionScale = VkResponse(response, 1, normal, view, sourceNormals);
            channels.g *= VkResponse(response, 2, normal, view, sourceNormals).x;
            channels.b *= VkResponse(response, 3, normal, view, sourceNormals).x;
            normal = VkLinkedNormal(response, normal, view, sourceNormals);
        } else if (standard && !layered && (materialMaps & 2097152) != 0) {
            base.rgb *= NxrSurfaceAngle(material[64], material[65], material[66].xyz, normal, view);
            emissionScale = NxrSurfaceAngle(material[67], material[68], material[69].xyz, normal, view);
            channels.g *= NxrSurfaceAngle(material[70], material[71], material[72].xyz, normal, view).x;
            channels.b *= NxrSurfaceAngle(material[73], material[74], material[75].xyz, normal, view).x;
        }
#ifdef NXR_RENDER_TRANSMISSION
        float transmission = standard ? medium.x : 0.0;
        if ((materialMaps & 16) != 0) {
            transmission *= NXR_RENDER_SAMPLE(transmissionMap, NXR_RENDER_MAP_UV(6)).r;
        }
        transmission = NxrSaturate(transmission);
        float thickness = medium.y;
        if (transmission > 0.0 && (materialMaps & 32) != 0) {
            thickness *= NXR_RENDER_SAMPLE(thicknessMap, NXR_RENDER_MAP_UV(7)).g;
        }
        float diffuseWeight = 1.0 - transmission;
        float opticalAlpha = 1.0;
#else
        const float transmission = 0.0;
        const float thickness = 0.0;
        const float diffuseWeight = 1.0;
        const float opticalAlpha = 1.0;
#endif
        float nv = NxrSaturate(dot(normal, view));
        // The graph model is draw data. Changing the GGX distribution never changes the PSO.
        int closureCode = standard && (materialMaps & 32768) == 0 ? int(-finish.w) - 1 : 0;
        bool spherical = closureCode == 8;
        if (closureCode == 13) {
            holdout += branchWeight;
            closureCode = 4;
        }
        if (spherical) closureCode = 4;
        bool graph = closureCode > 0;
        NxrGraphLight weights = NxrEmptyGraphLight();
        bool graphTransmission = graph && transmission > 0.0;
        float depthLimit = lighting.refractionMax[1].w;
        bool throughSky = graphTransmission && depthLimit >= 0.0 &&
            -(lighting.worldToView * float4(worldPosition, 1.0)).z >= depthLimit;
        bool glass = closureCode == 3 || closureCode == 7;
        /*
         * Preserve the blue metalness multiplier on Principled. A solid
         * surface still uses the same deferred exit as a glass closure.
         * Graph table entries carry the default spherical thickness.
         */
        bool optical = glass || closureCode == 9;
        bool solid = graphTransmission && (closureCode == 2 || closureCode == 6) &&
                     (layered || thickness > 0.0);
        bool boundary = optical || solid;
        float surfaceIor = optical ? max(1e-5, medium.z * channels.b) : medium.z;
        float eta = graphTransmission ? 1.0 / max(1e-5, surfaceIor) : 1.0;
        float mediumIndex = surfaceIor;
        if (boundary) {
            float packedIndex = surfaceIor <= 1.0 ? surfaceIor * 0.5 : 1.0 - eta * 0.5;
            packedIndex = roundEven(packedIndex * 1023.0) / 1023.0;
            mediumIndex = packedIndex <= 0.5 ? 2.0 * packedIndex : 0.5 / max(1.0 - packedIndex, 1e-6);
            eta = 1.0 / max(1e-5, mediumIndex);
        }
        float blurVariance = eta > 1.0 ? 0.64 * (1.0 - mediumIndex) : 1.0 - eta;
        float transmittedWidth = boundary ?
            uintBitsToFloat((floatBitsToUint(blurVariance) >> 1u) + 0x1fbd1df5u) : sqrt(blurVariance);
        bool lambert = !standard && finish.w == 0.0;
        bool toon = !standard && (materialMaps & 4194304) != 0;
        if (!alphaHash && !standard && (materialMaps & 8) != 0) {
            base.a *= NXR_RENDER_SAMPLE(aoMap, NXR_RENDER_MAP_UV(4)).g;
        }

        /*
         * Resolve raster coverage before a portal skips the lighting stages.
         * The uniform fade leaves the threshold of a cutout unchanged.
         */
        opacity = material[7].w * (material[5].x > 0.0 ? NxrSaturate(base.a) : 1.0);
        float cutoffAlpha = toon ? base.a * material[7].w : base.a;
        coverageAlpha = alphaToCoverage
            ? NxrAlphaCoverage(base.a * material[7].w * clipCoverage, material[3].z) : 1.0;
        bool masked = !alphaHash && (alphaToCoverage ? coverageAlpha == 0.0
                                         : NXR_RENDER_ALPHA_TEST && cutoffAlpha < material[3].z);
        if (closureCode == 17) {
            /*
             * Rasterization transmits a scalar fraction of the backdrop.
             * Sum the mapped RGB means before saturation so Add and Mix
             * keep their original weights, including HDR tints.
             */
            if (masked) {
                NXR_RENDER_DISCARD();
            }
            portalTransmission += branchWeight * dot(max(base.rgb, vec3(0)), vec3(1.0 / 3.0));
            continue;
        }
        float3 diffuse = base.rgb * nxrInvPi;
        float diffuseRoughness = 0.0;
        float diffuseNorm = 1.0;
        float3 diffuseSingle = float3(0.0);
        float3 diffuseMultiple = float3(0.0);
        float3 dielectric = finish.xyz;
        float3 f0 = dielectric;
        float dielectricF90 = 1.0;
        float f90 = 1.0;
        float3 ambientIrradiance = lighting.ambient.rgb;
        if (lighting.ambient.w > 0.0 && !spherical) {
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
                environmentMap, normal, lighting.environment, envRotation);
            float3 radiance = irradiance;
#ifdef NXR_RENDER_RECEIVE_SHADOWS
            if (NXR_RENDER_RECEIVE_SHADOWS && lighting.diffuseGradient[1].w > 0.0) {
                NxrEnvironmentVisibility(NXR_RENDER_AREA_SHADOW_ARGUMENTS
                    int(lighting.diffuseGradient[1].w), worldPosition, normal, normal, 1.0,
                    irradiance, radiance);
            }
#endif
            indirect += base.rgb * lighting.environment.x * irradiance;
        }
        float classicOcclusion = 1.0;
        if (!standard) {
            // Classic light maps reuse the PBR specular-intensity sampler, with independent UVs.
            if (highlights.x != 0.0) {
                indirect += NXR_RENDER_SAMPLE(specularIntensityMap, NXR_RENDER_MAP_UV(8)).rgb *
                            (highlights.x * diffuse);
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
#ifdef NXR_RENDER_AMBIENT_GUIDES
        float3 ambientDiffuse = indirect;
        float3 diffuseResponse = diffuse * (classicOcclusion / nxrInvPi);
        float3 specularResponse = float3(0.0);
#endif
        float3 compensation = float3(1.0);
        float3 broadReflection = float3(0.0);
        float filmCoverage = 0.0;
        float3 filmFresnel = float3(0.0);
        float3 sheenColor = float3(0.0);
        float sheenStrength = 0.0;
        float sheenViewAlbedo = 0.0;
        float sheenInverseAlpha = 0.0;
        float2 sheenCurve = float2(0.0);
        float roughness = 1.0;
#ifdef NXR_RENDER_CLEARCOAT
        float coatCoverage = 0.0;
        float coatRoughness = 1.0;
        float coatNv = 0.0;
        float coatTransmittance = 1.0;
        float3 coatNormal = geometricNormal;
        float3 coatRadiance = float3(0.0);
#endif
        if (standard) {
            float metal = NxrSaturate(finish.y * channels.b);
            // Match the reference normal derivative in view space before taking the maximum lane.
            float3 viewNormal = (lighting.worldToView * float4(geometricNormal, 0.0)).xyz;
            float3 derivative = max(abs(NXR_RENDER_DX(viewNormal)), abs(NXR_RENDER_DY(viewNormal)));
            float variance = max(max(derivative.x, derivative.y), derivative.z);
            bool highQuality = lighting.diffuseGradient[0].w > 0.0;
            float width = finish.x * channels.g;
            roughness = glass ? clamp(width, 0.0, 1.0) : closureCode == 9 ? roundEven(1023.0 * clamp(width, 0.0, 1.0)) / 1023.0 :
                NxrFilteredRoughness(width, variance, highQuality);
#ifdef NXR_RENDER_TRANSMISSION
            /*
             * Resolve refraction before the direct and environment lobes need
             * live registers. Only the attenuated color and coverage cross them.
             */
            float3 transmitted = float3(0.0);
            if (transmission > 0.0 && !throughSky) {
                /*
                 * Fully transparent fragments have no premultiplied backdrop contribution.
                 */
                bool invisible = !alphaHash && !alphaToCoverage &&
                    (material[7].w == 0.0 || (material[5].x > 0.0 && base.a <= 0.0));
                if (!invisible) {
                    float spread = nxrExtendedPbr && (materialMaps & 32768) != 0 ? -finish.w : 0.0;
                    NxrTransmittedLight volume = NxrTransmitBackdrop(
                        worldPosition, view, normal, NXR_RENDER_GLASS_VIEW_ARGUMENT lighting.worldToClip, lighting.backdropUV,
                        material[8].xyz, thickness, surfaceIor, roughness, spread, max(medium.w, 0.0),
                        material[7].rgb, graph ? float3(1.0) : base.rgb * (1.0 - metal));
                    transmitted = volume.attenuation * volume.incident.rgb * transmission;
                    opticalAlpha -= (1.0 - volume.incident.a) *
                        dot(volume.attenuation, float3(1.0 / 3.0)) * transmission;
                }
            }
#endif
#ifdef NXR_RENDER_CLEARCOAT
            // Authoring flags are uniform across the draw, so map derivatives remain defined
            // even where the clearcoat coverage texture fades the layer out.
            if (nxrExtendedPbr && material[10].x > 0.0) {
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
                    // Authored tangent signs already express the glTF normal-map convention.
                    // A UV-derivative frame follows increasing image rows, so reverse its Y input.
                    mapped.y *= abs(worldTangent.w) > 0.5 ? 1.0 : -1.0;
                    coatNormal = NxrMappedNormal(geometricNormal, worldTangent, worldBitangent,
                        worldPosition, coatUv, mapped, face);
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
                        NxrEnvironmentRadiance(environmentMap, ray, coatRoughness, lighting.environment, envRotation);
                }
            }
#endif
            float3 specularTint = highlights.rgb;
            dielectricF90 = highlights.w;
            if ((materialMaps & 64) != 0) {
                dielectricF90 *= NXR_RENDER_SAMPLE(specularIntensityMap, NXR_RENDER_MAP_UV(8)).a;
            }
            if ((materialMaps & 128) != 0) {
                specularTint *= NXR_RENDER_SAMPLE(specularColorMap, NXR_RENDER_MAP_UV(9)).rgb;
            }
            // Clamp the IOR-scaled tint before weighting the dielectric interface.
            dielectric = clamp(finish.z * specularTint, float3(0.0), float3(1.0)) * dielectricF90;
            f0 = mix(dielectric, base.rgb, metal);
            f90 = mix(dielectricF90, 1.0, metal);
            diffuse *= 1.0 - metal;
            float3 indirectDiffuse = spherical ? base.rgb * diffuse : diffuse;
            // EON restores multiple scattering to the rough diffuse lobe. Precompute the terms
            // independent of the incident direction once, then use them for the light loop and IBL.
            if (nxrExtendedPbr && !graph && material[52].x > 0.0) {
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
            coatRadiance *= occlusion;
#endif
            float3 dielectricAlbedo = NxrAlbedo(dielectric, f90, dfg, ess);
            float3 diffuseEnergy = 1.0 - dielectricAlbedo;
            float3 filmSingle = float3(0.0);
            float3 filmMultiple = float3(0.0);
            if (nxrExtendedPbr && material[50].x > 0.0) {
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
            sheenColor = nxrExtendedPbr ? material[51].rgb : float3(0.0);
            if (nxrExtendedPbr && NxrMaxComponent(sheenColor) > 0.0) {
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

            /*
             * Reuse the environment split sum. GI and area lights integrate the
             * broad residual over the cosine hemisphere. SSR samples the first bounce.
             */
            bool grid = layered || ((closureCode == 2 || closureCode == 6) && (materialMaps & 128) == 0);
            weights = NxrGraphWeights(NXR_RENDER_AREA_ARGUMENTS closureCode, base.rgb, metal,
                roughness, nv, finish.z, dielectricF90, specularTint, transmission, grid, surfaceIor);
            /*
             * The root medium is shared by the transmitted leaves. Apply half
             * the optical depth to each side of a solid boundary.
             */
            if (graphTransmission && material[6].w < 0.0) {
                vec3 filterColor = material[7].rgb;
                weights.transmission *= boundary ? sqrt(filterColor) : filterColor;
            }
            if (graph) {
                diffuseEnergy = float3(weights.diffuse);
            }
            float3 singleScatter = graph ? weights.reflection :
                (filmCoverage > 0.0 ? filmSingle : f0 * dfg.x + f90 * dfg.y);
            /*
             * A partial metal mask mixes areas. Integrating the average F0
             * loses energy on rough surfaces because scattering is nonlinear.
             */
            float3 multiScatter = graph ? float3(0.0) : filmCoverage > 0.0 ? filmMultiple :
                mix(dielectricAlbedo, NxrAlbedo(base.rgb, f90, dfg, ess), metal) - singleScatter;
            broadReflection = multiScatter * (lighting.diffuseGradient[0].w * sheenEnergy);
            indirect = ambientIrradiance * indirectDiffuse * diffuseEnergy * occlusion * diffuseWeight;
            if (sheenStrength > 0.0) {
                float3 sheenAmbient = ambientIrradiance * (nxrInvPi * sheenViewAlbedo * occlusion) * sheenColor;
                indirect = indirect * sheenEnergy + sheenAmbient;
            }
        #ifdef NXR_RENDER_AMBIENT_GUIDES
            // Keep the removable diffuse and sheen response separate from direct and specular light.
            ambientDiffuse = indirect;
            specularResponse = singleScatter * (specularOcclusion * coatTransmittance * sheenEnergy);
            diffuseResponse = indirectDiffuse *
                (coatTransmittance * diffuseEnergy * occlusion * diffuseWeight * sheenEnergy / nxrInvPi);
            diffuseResponse += broadReflection * (specularOcclusion * coatTransmittance);
        #endif
            /*
             * Build the original UV frame only after evaluating the other layers.
             * Keeping both tangent axes live through clearcoat and atlas filtering
             * can exceed the native compiler's register budget on Apple GPUs.
             */
            if (anisotropy > 0.0) {
                float2 brush = material[49].xy / anisotropy;
                if (material[49].w > 0.0) {
                    float3 directionMap = NXR_RENDER_SAMPLE_DATA(0, NXR_RENDER_MAP_UV(13)).rgb;
                    float2 direction = directionMap.rg * 2.0 - 1.0;
                    float lengthSquared = dot(direction, direction);
                    /*
                     * Bilinear filtering can cancel opposite directions at the center of the texture.
                     */
                    direction = lengthSquared > 1e-20 ? direction * rsqrt(lengthSquared)
                                                       : float2(1.0, 0.0);
                    brush = brush.x * direction + brush.y * float2(-direction.y, direction.x);
                    anisotropy *= directionMap.b;
                }
                float3 tangent;
                float3 bitangent;
                if (abs(worldTangent.w) > 0.5) {
                    /*
                     * Normalize the interpolated axes individually to preserve the authored frame.
                     */
                    tangent = NxrUnit(worldTangent.xyz) * face;
                    bitangent = NxrUnit(worldBitangent) * face;
                } else {
                    /*
                     * A normal texture defines the UV chart when the glTF primitive omits tangents.
                     */
                    float2 tangentUv = uv01.xy;
                    if (normalKind == 1.0 || normalKind == 4.0) {
                        tangentUv = layered ? graphUv : NXR_RENDER_MAP_UV(2);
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
                    /*
                     * One scale for both axes retains the relative gradients of the UV chart.
                     */
                    float scale = rsqrt(max(max(dot(tangent, tangent), dot(bitangent, bitangent)), 1e-20));
                    tangent *= scale;
                    bitangent *= scale;
                }
                anisotropicTangent = tangent * brush.x + bitangent * brush.y;
                anisotropicBitangent = bitangent * brush.x - tangent * brush.y;
                /*
                 * A degenerate UV chart has no defined direction, so preserve isotropic reflection.
                 */
                if (max(dot(tangent, tangent), dot(bitangent, bitangent)) < 1e-12) {
                    anisotropy = 0.0;
                }
                anisotropicView = float2(dot(anisotropicTangent, view), dot(anisotropicBitangent, view));
            }
            if (lighting.environment.x > 0.0) {
                // A constant environment can bypass cube projection and every secondary tap.
                NxrRadianceLayout atlas = NxrRadianceAtlas(environmentMap, lighting.environment.w < 0.0);
                bool uniformEnvironment = atlas.base < 0.0;
                float4 address = uniformEnvironment ? float4(0.0) :
                    NxrEnvironmentAddress(normal, envRotation);
                float3 irradiance = NxrEnvironmentSample(
                    environmentMap, address, atlas.lastBand, atlas.base * exp2(-atlas.lastBand), atlas);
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
                        environmentMap, skyRay, roughness, envRotation, atlas);
                }
#ifdef NXR_RENDER_RECEIVE_SHADOWS
                if (NXR_RENDER_RECEIVE_SHADOWS && lighting.diffuseGradient[1].w > 0.0) {
                    NxrEnvironmentVisibility(NXR_RENDER_AREA_SHADOW_ARGUMENTS
                        int(lighting.diffuseGradient[1].w), worldPosition, normal, skyRay, roughness,
                        irradiance, radiance);
                }
#endif
                float3 reflectedDiffuse = diffuseEnergy * indirectDiffuse / nxrInvPi;
                float skyGain = lighting.environment.x;
                float3 ambientSky = irradiance * (reflectedDiffuse * diffuseWeight * occlusion);
                float3 skyResponse = ambientSky +
                    (irradiance * multiScatter + radiance * singleScatter) * specularOcclusion;
                if (sheenStrength > 0.0) {
                    // The irradiance atlas stores the cosine integral divided by pi.
                    float3 sheenSky = irradiance * sheenColor * (sheenViewAlbedo * occlusion);
                    skyResponse = skyResponse * sheenEnergy + sheenSky;
                #ifdef NXR_RENDER_AMBIENT_GUIDES
                    ambientSky = ambientSky * sheenEnergy + sheenSky;
                #endif
                }
                if (throughSky) {
                    float3 incoming = refract(-view, normal, eta);
                    float blur = roughness * transmittedWidth;
                    float3 behind = uniformEnvironment ? irradiance : NxrEnvironmentRadiance(
                        environmentMap, incoming, blur, envRotation, atlas);
                    float3 tint = weights.transmission;
                    if (boundary) tint *= weights.transmission;
                    skyResponse += tint * transmission * behind;
                }
                indirect += skyGain * skyResponse;
            #ifdef NXR_RENDER_AMBIENT_GUIDES
                ambientDiffuse += skyGain * ambientSky;
            #endif
            }
#ifdef NXR_RENDER_TRANSMISSION
            float3 reflection = f0 * dfg.x + f90 * dfg.y;
            float3 passColor = graph ? weights.transmission : 1.0 - reflection;
            if (boundary) passColor *= weights.transmission;
            indirect += passColor * transmitted;
#endif
        }

        /*
         * Toon still needs light derivatives at the edge of an alpha cutout.
         */
        if (!toon && masked) {
            NXR_RENDER_DISCARD();
        }
        vec3 matteLight = vec3(0);
        float3 reflected = indirect;
        if (standard) {
            float3 areaBroad = NxrAddAreaLights(
                NXR_RENDER_AREA_SHADOW_ARGUMENTS worldPosition, normal, view, roughness, f0, f90,
                diffuse * (weights.diffuse * diffuseWeight / nxrInvPi) + broadReflection,
                graph, weights.reflection, spherical, matteLight,
#ifdef NXR_RENDER_CLEARCOAT
                coatCoverage > 0.0, coatNormal, coatRoughness, coatRadiance,
#endif
                reflected);
#ifdef NXR_RENDER_AMBIENT_GUIDES
            ambientDiffuse += areaBroad * lighting.diffuseGradient[0].w;
#endif
        }
        float3 glossyLight = float3(0.0);
        float3 throughLight = float3(0.0);
        vec3 exitNormal = -normal;
        vec3 exitAxis = vec3(0);
        /*
         * Keep the reflection matrix intact when the glass node also transmits.
         */
        vec4 exitFit = vec4(0.0);
        if (graphTransmission && boundary && lighting.camera.w > 0.0) {
            float transmissionRoughness = roundEven(1023.0 * roughness) / 1023.0;
            exitFit = VkTransmissionFit(normal, view, mediumIndex,
                transmissionRoughness * transmittedWidth, exitNormal, exitAxis);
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
            if (coatCoverage > 0.0) {
                coatNl = NxrSaturate(dot(coatNormal, direction));
            }
#endif
            // Layers can have different normals. Retain a light that reaches either surface.
            if ((max(nl, coatNl) <= 0.0 && !spherical && !graphTransmission) || intensity <= 0.0) {
                continue;
            }
#ifdef NXR_RENDER_SHADOWS
            // The depth atlas modulates punctual light only, leaving IBL and emission untouched.
            intensity *= NxrShadowVisibility(index, worldPosition, geometricNormal, light.xyz, NXR_RENDER_SHADOW_PIXEL);
#endif
            if (lambert) {
                // Pure diffuse reflection requires neither a half vector nor Fresnel.
                reflected += diffuse * lighting.energy[index].rgb * (nl * intensity);
                continue;
            }
            if (graph) {
                float x = nv < 0.999999 ? (dot(view, direction) - nv * alignment) / sqrt(1.0 - nv * nv) : 0.0;
                float3 flux = lighting.energy[index].rgb * intensity;
                /* Integrate two Lambertian scattering events for spherical thickness. */
                matteLight += flux * (spherical ? nxrInvPi * nxrInvPi : nl * nxrInvPi);
                if (closureCode != 4 && closureCode != 9) {
                    glossyLight += flux * VkVisibleLight(weights.transform, x, alignment);
                }
                if (graphTransmission && boundary) {
                    throughLight += flux * VkVisibleLight(exitFit, dot(exitAxis, direction),
                                                          dot(exitNormal, direction));
                } else if (graphTransmission && alignment < 0.0) {
                    float inside = sqrt(max(0.0, 1.0 - eta * eta * (1.0 - nv * nv)));
                    float4 back = NxrSampleAreaFit(NXR_RENDER_AREA_ARGUMENTS
                        roughness * transmittedWidth, inside).transform;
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
                float exponent = finish.w;
                specular *= nxrInvPi * 0.25 * (exponent * 0.5 + 1.0) * pow(nh, exponent) * channels.r;
            }
#ifdef NXR_RENDER_CLEARCOAT
            if (coatNl > 0.0) {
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
        if (graph && (spherical || lighting.camera.w > 0.0)) {
            vec3 matte = diffuse * (weights.diffuse * diffuseWeight / nxrInvPi);
            /*
             * Allocate transmission first so the subsequent diffuse lobe
             * owns the lower rank interval. A single transmitting Principled
             * leaf uses the same sampler as a branch in a closure table.
             */
            bool mixed = graphTransmission && (closureCode == 2 || closureCode == 6) &&
                         (materialMaps & 128) == 0;
            if (layered || mixed) {
                if (!layered) {
                    int height = int(round(2.0 / abs(lighting.raster.clipping.viewport.y)));
                    ivec2 pixel = ivec2(gl_FragCoord.xy);
                    ivec2 tile = ivec2(pixel.x, height - pixel.y - 1) & 63;
                    substrate.threshold = fract(texelFetch(specularColorMap, tile, 0).a + 1.0 / 3.0);
                }
                if (graphTransmission) {
                    VkConsider(substrate, weights.transmission * transmission, throughLight,
                               branchWeight, boundary);
                }
                if (spherical) VkConsider(backscatter, matte, matteLight, branchWeight, false);
                else if ((closureCode & 1) == 0) VkConsider(substrate, matte, matteLight, branchWeight, false);
                if (!layered && substrate.mass > 0.0) {
                    reflected += VkResolveLighting(substrate.chroma * substrate.mass,
                                                   substrate.direct, substrate.twoInterfaces);
                }
            } else {
                if ((closureCode & 1) == 0) reflected += VkResolveLighting(matte, matteLight, spherical);
                if (graphTransmission) reflected += VkResolveLighting(weights.transmission * transmission, throughLight, boundary);
            }
            if (layered) {
                if (closureCode != 4 && closureCode != 9) {
                    if (onCoat) VkConsider(coat, weights.reflection, glossyLight, branchWeight, false);
                    else VkConsider(shine, weights.reflection, glossyLight, branchWeight, false);
                    onCoat = !onCoat;
                }
            } else if (closureCode != 4 && closureCode != 9) {
                reflected += NxrResolveDirect(weights.reflection, glossyLight);
            }
        }
        if (toon && masked) {
            NXR_RENDER_DISCARD();
        }
        float3 emission = glow * emissionScale;
        if ((materialMaps & 4) != 0) {
            emission *= NXR_RENDER_SAMPLE(emissiveMap, NXR_RENDER_MAP_UV(3)).rgb;
        }
        // The compositor and the Vulkan color pipeline blend in premultiplied linear color.
        if (layered) {
            glowTotal += branchWeight * emission;
            emission = vec3(0.0);
        }
        // Resolve the emission attachment at ten fractional bits before lighting.
        uvec3 lightBits = floatBitsToUint(emission);
        const uvec3 mantissaMask = uvec3(0xffffe000u);
        vec3 additive = uintBitsToFloat(lightBits & mantissaMask);
        float3 outgoing = reflected + additive;
        /*
         * Diffuse and refraction cross the same half-float color boundary as
         * emission. Layered draws perform this store after lobe selection.
         */
        if (graph && ((!layered && (closureCode == 4 || graphTransmission || boundary)) || any(notEqual(additive, vec3(0))))) {
            outgoing = uintBitsToFloat(floatBitsToUint(outgoing) & mantissaMask);
        }
        if (cubeBlend > 0.0 && material[10].x != 0.0) {
            // Captured cubes stay in world axes. Uploaded cube faces use the loader's X flip.
            bool captured = material[10].w >= 2.0;
            float3 ray = mod(material[10].w, 2.0) > 0.0
                ? refract(-view, normal, material[10].y) : reflect(-view, normal);
            ray = float3((captured ? 1.0 : -1.0) * dot(medium.xyz, ray), dot(material[7].xyz, ray),
                         dot(material[8].xyz, ray));
            float3 cubeColor = NxrMaterialCube(environmentMap, ray, captured, false);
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
#ifdef NXR_RENDER_AMBIENT_GUIDES
            // Screen-space AO and GI only change the portion that came from lighting the surface.
            ambientDiffuse *= attenuation;
            diffuseResponse *= attenuation;
#endif
        }
#ifdef NXR_RENDER_CLEARCOAT
        // Attenuate all light exiting the substrate, then add the top layer's reflection.
        outgoing = outgoing * coatTransmittance + coatCoverage * coatRadiance;
#endif
        radianceSum += branchWeight * outgoing;
        loss += branchWeight * (1.0 - opticalAlpha);
#ifdef NXR_RENDER_AMBIENT_GUIDES
        ambientSum += branchWeight * ambientDiffuse * coatTransmittance;
        diffuseSum += branchWeight * diffuseResponse;
        specularSum += branchWeight * specularResponse;
        if (branchWeight > largest) {
            mainNormal = normal;
            mainRoughness = roughness;
            largest = branchWeight;
        }
#endif
    }
    vec3 outgoing = radianceSum;
    if (layered) {
        if (backscatter.mass > 0.0) {
            outgoing += VkResolveLighting(backscatter.chroma * backscatter.mass, backscatter.direct, true);
        }
        if (substrate.mass > 0.0) {
            outgoing += VkResolveLighting(substrate.chroma * substrate.mass, substrate.direct, substrate.twoInterfaces);
        }
        if (shine.mass > 0.0) outgoing += NxrResolveDirect(shine.chroma * shine.mass, shine.direct);
        if (coat.mass > 0.0) outgoing += NxrResolveDirect(coat.chroma * coat.mass, coat.direct);
        const uvec3 keep = uvec3(0xffffe000u);
        outgoing += uintBitsToFloat(floatBitsToUint(glowTotal * clamp(1.0 - holdout, 0.0, 1.0)) & keep);
        outgoing = uintBitsToFloat(floatBitsToUint(outgoing) & keep);
    }
    float opticalAlpha = clamp(1.0 - loss - portalTransmission, 0.0, 1.0);

    /*
     * The matte modulates emission before storage. Scattering already
     * contains the branch weights, including for Add Shader.
     */
    opticalAlpha *= clamp(1.0 - holdout, 0.0, 1.0);
#ifdef NXR_RENDER_AMBIENT_GUIDES
    vec3 normal = mainNormal;
    float roughness = mainRoughness;
    float coatTransmittance = 1.0;
    vec3 ambientDiffuse = ambientSum;
    vec3 diffuseResponse = diffuseSum;
    vec3 specularResponse = specularSum;
#endif
    float fogVisibility = NxrFogVisibility(gl_FragCoord, lighting.raster.fog,
                                          (materialMaps & 524288) != 0);
#ifdef NXR_RENDER_AMBIENT_GUIDES
    // Any screen-lighting additions also travel through the fog in front of the surface.
    ambientDiffuse *= fogVisibility;
    diffuseResponse *= fogVisibility;
    specularResponse *= fogVisibility;
#endif
    if (alphaHash) {
        bool blend = rasterCoverage.y > 0.0;
        float alpha = blend ? (alphaToCoverage ? coverageAlpha : base.a * material[7].w) : 1.0;
        NXR_RENDER_OUTPUT(NxrFogged(float4(outgoing * alpha, alpha * opticalAlpha),
                            lighting.raster.fog, fogVisibility));
    } else if (alphaToCoverage && portalTransmission > 0.0 && rasterCoverage.y > 0.0) {
        /*
         * Only geometric coverage scales the accumulated light. Portal
         * transmission attenuates the destination through the alpha channel.
         */
        NXR_RENDER_OUTPUT(NxrFogged(vec4(outgoing * coverageAlpha, coverageAlpha * opticalAlpha),
                                   lighting.raster.fog, fogVisibility));
    } else if (alphaToCoverage) {
        NXR_RENDER_OUTPUT(NxrCoverageColor(float4(outgoing, coverageAlpha * opticalAlpha),
                                    lighting.raster.fog, fogVisibility, rasterCoverage.y > 0.0));
    } else {
#ifdef NXR_RENDER_TRANSMISSION
        NXR_RENDER_OUTPUT(NxrFogged(float4(outgoing * opacity, opacity * opticalAlpha),
                            lighting.raster.fog, fogVisibility));
#else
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
#endif
    }
)shader";

}  // namespace XOS::Nerion::Detail
#endif
