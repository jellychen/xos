#version 450
#define NXR_AMBIENT_GUIDES
#define NXR_VERTEX_COLORS
#define NXR_SHADOWS
#define NXR_MAX_LIGHTS 64

#define float2 vec2
#define float3 vec3
#define float4 vec4
#define float3x3 mat3
#define float4x4 mat4
#define int2 ivec2
#define NXR_CONSTANT const
#define NXR_AREA_BINDING(slot) layout(std140,set=2,binding=slot)
#define NXR_AREA_PARAMETERS
#define NXR_AREA_ARGUMENTS
#define NXR_AREA_VIEW
#define NXR_AREA_ACCUMULATOR inout float3
#define NXR_DX dFdx
#define NXR_DY(value) (-dFdy(value))
#define rsqrt inversesqrt
#define NXR_SAMPLE(map,coord) texture(map,coord)
#define NXR_DATA_PARAMETERS
#define NXR_DATA_ARGUMENTS
#define NXR_DATA_NATIVE(uv) NXR_SAMPLE(dfgMap,uv)
#define NXR_DATA_NATIVE_LOD(uv,lod) textureLod(dfgMap,uv,lod)
#define NXR_DATA_READ(pixel) texelFetch(dfgMap,pixel,0)
#define NXR_DATA_LOD(uv,extent) textureQueryLod(dfgMap, (uv) * vec2(extent) / vec2(textureSize(dfgMap, 0))).y
#define NXR_SAMPLE_DATA(slot,uv) NxrDataSample(NXR_DATA_ARGUMENTS uv, material[53+(slot)], int(material[59].x), int(material[59+((slot)+1)/4][((slot)+1)%4]))
#define NXR_DFG(uv) NxrDfgLookup(uv, nxrExtendedPbr && material[59].x >= 0.0)
#define NXR_MAP_UV(slot) NxrTextureUv(uv01, uv23, material[11+2*(slot)], material[12+2*(slot)])
#define NXR_TRANSFORM_NORMAL(value) (mat3(normalMatrix) * (value))
#define NXR_DISCARD() discard
#ifdef NXR_AMBIENT_GUIDES
#define NXR_OUTPUT(color) outputColor = color; guideNormal = vec4(normal, (materialMaps & 262144) != 0 ? -roughness : roughness); guideResponse = NxrPackScreenResponse(ambientDiffuse * coatTransmittance, diffuseResponse, specularResponse)
#else
#define NXR_OUTPUT(color) outputColor = color
#endif
#define NXR_ALPHA_TEST true
#define NXR_CLEARCOAT
// The pipeline selects the material family without changing the fragment interface.
layout(constant_id=0) const bool nxrExtendedPbr = true;
layout(constant_id=1) const bool nxrPbrMaterial = false;

struct NxrFogData {
    float4 color;
    float4 range;
    float4 depth;
};

float NxrFogVisibility(float4 rasterPosition, NxrFogData fog, bool disabled) {
    if (disabled || fog.color.w == 0.0) {
        return 1.0;
    }
    // Perspective fragment W is the reciprocal of positive eye depth. Orthographic W
    // is constant, so use the corresponding inverse projection on the raster coordinate.
    float depth;
    if (fog.range.w > 0.0) {
        float y = rasterPosition.y;
#ifdef NXR_FOG_BOTTOM_UP
        y = fog.range.w - y;
#endif
        depth = dot(fog.depth, float4(rasterPosition.x, y, rasterPosition.z, 1.0));
    } else {
        depth = 1.0 / rasterPosition.w;
    }
    if (fog.color.w == 2.0) {
        float scaled = fog.range.z * depth;
        return exp(-scaled * scaled);
    }
    return 1.0 - smoothstep(fog.range.x, fog.range.y, depth);
}

float4 NxrFogged(float4 premultiplied, NxrFogData fog, float visibility) {
    premultiplied.rgb = mix(fog.color.rgb * premultiplied.a, premultiplied.rgb, visibility);
    return premultiplied;
}

struct NxrRasterClipping {
    float4 viewport;
    float4 rasterOffset;
    float4 planes[8];
};

struct NxrSceneRaster {
    NxrFogData fog;
    NxrRasterClipping clipping;
};

struct NxrRasterMaterial {
    NxrRasterClipping clipping;
    float4 coverage;
};

#ifndef NXR_RASTER_TYPES_ONLY
#ifdef __METAL_VERSION__
#define NXR_CLIP_BLOCK constant NxrRasterClipping&
#else
#define NXR_CLIP_BLOCK NxrRasterClipping
#endif

bool NxrClipPosition(float4 position, NXR_CLIP_BLOCK clipping) {
    int count = int(clipping.viewport.z);
    int intersection = int(clipping.viewport.w);
    for (int i = 0; i < intersection; ++i) {
        if (dot(clipping.planes[i], position) < 0.0) {
            return true;
        }
    }
    if (intersection == count) {
        return false;
    }
    // The intersecting cut discards only fragments outside every local half-space.
    for (int i = intersection; i < count; ++i) {
        if (dot(clipping.planes[i], position) >= 0.0) {
            return false;
        }
    }
    return true;
}

float4 NxrClipFromRaster(float4 raster, NXR_CLIP_BLOCK clipping) {
    // Dividing by clip W preserves the sign inside the camera's visible frustum.
    // Raster Z already uses the common [0, 1] convention.
    float x = (raster.x - clipping.rasterOffset.x) * clipping.viewport.x - 1.0;
    float y = (raster.y - clipping.rasterOffset.y) * clipping.viewport.y - 1.0;
#ifndef NXR_FOG_BOTTOM_UP
    y = -y;
#endif
    return float4(x, y, raster.z, 1.0);
}

bool NxrSceneClipped(float4 raster, NXR_CLIP_BLOCK clipping) {
    return clipping.viewport.z != 0.0 && NxrClipPosition(NxrClipFromRaster(raster, clipping), clipping);
}

bool NxrCameraClipPosition(float4 position, NXR_CLIP_BLOCK scene, NXR_CLIP_BLOCK material) {
    if (NxrClipPosition(position, scene)) {
        return true;
    }
    if (material.viewport.z == 0.0) {
        return false;
    }
    // Local equations are shared by all jittered samples, so undo the active sample offset.
    position.xy -= position.w * scene.rasterOffset.zw;
    return NxrClipPosition(position, material);
}

bool NxrCameraClipped(float4 raster, NXR_CLIP_BLOCK scene, NXR_CLIP_BLOCK material) {
    if (scene.viewport.z == 0.0 && material.viewport.z == 0.0) {
        return false;
    }
    return NxrCameraClipPosition(NxrClipFromRaster(raster, scene), scene, material);
}

float NxrPlaneCoverage(float distance) {
    // The perspective-correct distance changes linearly across the derivative quad.
    float halfWidth = 0.5 * fwidth(distance);
    return halfWidth > 0.0 ? smoothstep(-halfWidth, halfWidth, distance)
                           : float(distance >= 0.0);
}

float NxrPlaneGroupCoverage(float4 position, NXR_CLIP_BLOCK clipping) {
    int count = int(clipping.viewport.z);
    int intersection = int(clipping.viewport.w);
    float retained = 1.0;
    for (int i = 0; i < intersection; ++i) {
        retained *= NxrPlaneCoverage(dot(clipping.planes[i], position));
    }
    if (intersection == count) {
        return retained;
    }
    // For intersecting cuts, a sample survives if any of those planes retains it.
    float removed = 1.0;
    for (int i = intersection; i < count; ++i) {
        removed *= 1.0 - NxrPlaneCoverage(dot(clipping.planes[i], position));
    }
    return retained * (1.0 - removed);
}

float NxrCameraCoverage(float4 raster, NXR_CLIP_BLOCK scene, NXR_CLIP_BLOCK material,
                        bool antialias) {
    if (scene.viewport.z == 0.0 && material.viewport.z == 0.0) {
        return 1.0;
    }
    if (!antialias) {
        return float(!NxrCameraClipped(raster, scene, material));
    }
    float4 position = NxrClipFromRaster(raster, scene) / raster.w;
    float globalCoverage = NxrPlaneGroupCoverage(position, scene);
    position.xy -= position.w * scene.rasterOffset.zw;
    return globalCoverage * NxrPlaneGroupCoverage(position, material);
}

float NxrAlphaCoverage(float alpha, float threshold) {
    if (threshold <= 0.0) {
        return clamp(alpha, 0.0, 1.0);
    }
    float width = fwidth(alpha);
    return width > 0.0 ? smoothstep(threshold, threshold + width, alpha)
                       : float(alpha >= threshold);
}

#ifdef __METAL_VERSION__
#define NXR_HASH_POSITION float3
#define NXR_HASH_DX dfdx
#define NXR_HASH_DY dfdy
#else
#define NXR_HASH_POSITION vec3
#define NXR_HASH_DX dFdx
#define NXR_HASH_DY dFdy
#endif

// Match the r187 noise grid. The two evaluations incorporate all three object axes.
float NxrGridNoise(float x, float y) {
    float carrier = sin(x * 17.0 + y * 0.1);
    float envelope = 0.1 + abs(sin(y * 13.0 + x));
    return fract(10000.0 * carrier * envelope);
}

float NxrCellNoise(NXR_HASH_POSITION cell) {
    return NxrGridNoise(NxrGridNoise(cell.x, cell.y), cell.z);
}

// Wyman and McGuire, Hashed Alpha Testing (2017). Keep the noise attached to the
// source mesh and blend two adjacent grid sizes so the pattern changes gradually.
float NxrAlphaHashThreshold(NXR_HASH_POSITION localPosition) {
    float footprint = max(length(NXR_HASH_DX(localPosition)), length(NXR_HASH_DY(localPosition)));
    float level = log2(20.0 / max(footprint, 1e-12));
    float spacing = exp2(floor(level));
    float fraction = fract(level);
    float lower = NxrCellNoise(floor(localPosition * spacing));
    float upper = NxrCellNoise(floor(localPosition * (2.0 * spacing)));
    float noise = (1.0 - fraction) * lower + fraction * upper;

    // The weighted sum is not uniform. Its CDF has two quadratic tails and a
    // linear center. Fold the high tail onto the low one to evaluate it once.
    float tail = min(fraction, 1.0 - fraction);
    float edge = min(noise, 1.0 - noise);
    float probability = edge < tail
        ? edge * edge / (2.0 * tail * (1.0 - tail))
        : (edge - 0.5 * tail) / (1.0 - tail);
    return clamp(noise > 0.5 ? 1.0 - probability : probability, 1e-6, 1.0);
}

float4 NxrCoverageColor(float4 color, NxrFogData fog, float visibility, bool blend) {
    color.rgb = mix(fog.color.rgb, color.rgb, visibility);
    // Replacing draws store straight RGB in the surviving samples. When blending is
    // requested, the source uses the renderer's premultiplied blend convention.
    if (blend) {
        color.rgb *= color.a;
    }
    return color;
}

#undef NXR_CLIP_BLOCK
#undef NXR_HASH_POSITION
#undef NXR_HASH_DX
#undef NXR_HASH_DY
#endif
layout(std140,set=2,binding=3) uniform RasterMaterialBlock { NxrRasterMaterial rasterMaterial; };

struct Lighting {
    NxrSceneRaster raster;
    float4 camera;
    float4 ambient;
    float4 environment;
    float4 lights[NXR_MAX_LIGHTS];
    float4 energy[NXR_MAX_LIGHTS];
    float4 cones[NXR_MAX_LIGHTS];
    float4 lightDecay[NXR_MAX_LIGHTS / 4];
    float4x4 worldToClip;
    float4 backdropUV;
    float4 eyeDirection;
    float4x4 worldToView;
    float4 diffuseGradient[3];
    float4 diffuseCurvature[5];
    float4 environmentBoxOrigin;
    float4 environmentBoxMinimum;
    float4 environmentBoxMaximum;
};

layout(std140,set=2,binding=0) uniform DrawMaterial {
    mat4 model;
    mat4 normalMatrix;
    vec4 material[61];
};

#ifdef NXR_AMBIENT_GUIDES
layout(location=1) out vec4 guideNormal;
layout(location=2) out uvec4 guideResponse;
#endif
layout(std140,set=2,binding=1) uniform Lights { Lighting lighting; };
layout(std140,set=2,binding=2) uniform DfgTable { uvec4 dfgTable[64]; };
#ifdef NXR_VERTEX_COLORS
layout(location=6) in vec4 interpolatedColor;
#endif
layout(set=1,binding=0) uniform sampler2D baseMap;
layout(set=1,binding=1) uniform sampler2D propertyMap;
layout(set=1,binding=2) uniform sampler2D surfaceMap;
layout(set=1,binding=3) uniform sampler2D emissiveMap;
layout(set=1,binding=4) uniform sampler2D aoMap;
layout(set=1,binding=5) uniform sampler2D dfgMap;
layout(set=1,binding=6) uniform sampler2D environmentMap;
layout(set=1,binding=7) uniform sampler2D specularIntensityMap;
layout(set=1,binding=8) uniform sampler2D specularColorMap;
layout(set=1,binding=12) uniform sampler2D clearcoatMap;
layout(set=1,binding=13) uniform sampler2D clearcoatRoughnessMap;
layout(set=1,binding=14) uniform sampler2D clearcoatNormalMap;
#ifdef NXR_TRANSMISSION
layout(set=1,binding=10) uniform sampler2D transmissionMap;
layout(set=1,binding=11) uniform sampler2D thicknessMap;
layout(set=3,binding=0) uniform sampler2D backdropMap;
#define NXR_BACKDROP_PARAMETERS
#define NXR_BACKDROP_ARGUMENTS
#define NXR_BACKDROP_SIZE(lod) vec2(textureSize(backdropMap, int(lod)))
// The shared projection is bottom-up, while Vulkan color captures use top-down image rows.
#define NXR_BACKDROP_SAMPLE(uv,lod) textureLod(backdropMap, vec2((uv).x, 1.0 - (uv).y), lod)
#endif
layout(location=0) in vec2 texcoord;
layout(location=4) in vec4 uv01;
layout(location=5) in vec4 uv23;
layout(location=1) in vec3 worldPosition;
layout(location=2) in vec3 worldNormal;
layout(location=3) in vec4 worldTangent;
layout(location=7) in vec3 worldBitangent;
layout(location=8) in vec2 clipDepth;
layout(location=9) in vec3 hashPosition;
layout(location=0) out vec4 outputColor;

vec2 NxrTextureUv(vec4 uv01, vec4 uv23, vec4 rowX, vec4 rowY) {
    // A material slot selects one complete channel before scaling or translating it.
    float channel = rowX.w;
    if (channel < 0.0) {
        return uv01.xy;
    }
    vec2 uv = channel < 1.0 ? uv01.xy :
        channel < 2.0 ? uv01.zw : channel < 3.0 ? uv23.xy : uv23.zw;
    vec3 point = vec3(uv, 1.0);
    return vec2(dot(rowX.xyz, point), dot(rowY.xyz, point));
}

NXR_CONSTANT float nxrInvPi = 0.3183098861837907;

float NxrSaturate(float x) {
    return clamp(x, 0.0, 1.0);
}

float3 NxrUnit(float3 vector) {
    return vector * rsqrt(max(dot(vector, vector), 1e-20));
}

float3 NxrNormal(float3 vertexNormal, float3 position, float face) {
    if (dot(vertexNormal, vertexNormal) > 1e-20) {
        return NxrUnit(vertexNormal) * face;
    }
    // A flat primitive normal reconstructed from its world-space position.
    return NxrUnit(cross(NXR_DX(position), NXR_DY(position)));
}

float3 NxrMappedNormal(float3 n, float4 t, float3 b, float3 position, float2 uv, float3 map, float face) {
    if (abs(t.w) > 0.5) {
        // The supplied axes are transformed at each vertex, then normalized after interpolation.
        return NxrUnit((NxrUnit(t.xyz) * map.x + NxrUnit(b) * map.y) * face + n * map.z);
    }
    // Reconstruct the cotangent frame from the UV gradients, preserving mirrored UVs.
    float3 dpdx = NXR_DX(position);
    float3 dpdy = NXR_DY(position);
    float2 duvdx = NXR_DX(uv);
    float2 duvdy = NXR_DY(uv);
    float3 x = cross(dpdy, n);
    float3 y = cross(n, dpdx);
    float3 tangent = x * duvdx.x + y * duvdy.x;
    float3 bitangent = x * duvdx.y + y * duvdy.y;
    float scale = rsqrt(max(max(dot(tangent, tangent), dot(bitangent, bitangent)), 1e-20));
    return NxrUnit((tangent * map.x + bitangent * map.y) * (scale * face) + n * map.z);
}

float3 NxrBumpedNormal(float3 n, float3 position, float2 heightGradient, float face) {
    // Project the height's screen-space gradient onto the surface (Mikkelsen's formulation).
    float3 dx = NxrUnit(NXR_DX(position));
    float3 dy = NxrUnit(NXR_DY(position));
    float3 x = cross(dy, n);
    float3 y = cross(n, dx);
    float determinant = dot(dx, x) * face;
    return NxrUnit(abs(determinant) * n - sign(determinant) * (heightGradient.x * x + heightGradient.y * y));
}

/**
 * @brief Fit the directional albedo of the Fujii Oren-Nayar single-scattering term.
 * @param cosine Cosine of the incident or outgoing angle to the normal.
 * @param roughness Diffuse lobe roughness.
 * @param normalization Material's rough-diffuse normalization factor.
 * @return Fraction of energy reflected into the hemisphere.
 */
float NxrRoughDiffuseAlbedo(float cosine, float roughness, float normalization) {
    float m = 1.0 - cosine;
    float polynomial = m * (0.0571085289 + m * (0.491881867 + m * (-0.332181442 + m * 0.0714429953)));
    return normalization * (1.0 + roughness * polynomial);
}

/**
 * @brief Approximate angular Fresnel reflectance for all color channels.
 * @param f0 Reflectance at normal incidence.
 * @param f90 Reflectance at grazing incidence.
 * @param cosine Cosine of the angle to the reflecting interface.
 * @return Angular reflectance in linear RGB.
 */
float3 NxrSchlick(float3 f0, float f90, float cosine) {
    // Exponential approximation used by the reference realtime material model.
    float grazing = exp2((-5.55473 * cosine - 6.98316) * cosine);
    return mix(f0, float3(f90), grazing);
}

/**
 * @brief Resolve one integer texel coordinate inside a packed data map.
 * @param index Source texel coordinate on one axis.
 * @param extent Number of source texels on that axis.
 * @param wrapping Encoded sampler wrap mode.
 * @return Texel index valid for the source mip.
 */
int NxrDataWrap(int index, int extent, int wrapping) {
    if (wrapping != 1) {
        // Clamp and reflected coordinates have matching edge texels across the boundary.
        return clamp(index, 0, extent - 1);
    }
    int isolated = index - (index / extent) * extent;
    return isolated < 0 ? isolated + extent : isolated;
}

/**
 * @brief Fold one normalized coordinate into the authored texture domain.
 * @param uv Unwrapped normalized coordinate.
 * @param wrapping Encoded sampler wrap mode.
 * @return Coordinate after clamp, repeat or mirrored repeat.
 */
float NxrDataAxis(float uv, int wrapping) {
    if (wrapping == 1) {
        return uv - floor(uv);
    }
    if (wrapping == 2) {
        float halfPeriod = uv * 0.5;
        return 1.0 - abs(2.0 * (halfPeriod - floor(halfPeriod)) - 1.0);
    }
    return clamp(uv, 0.0, 1.0);
}

/**
 * @brief Decode one sRGB component before filtering packed texels.
 * @param x Encoded component in the unit interval.
 * @return Component in linear light.
 */
float NxrDataLinear(float x) {
    return x <= 0.04045 ? x / 12.92 : pow((x + 0.055) / 1.055, 2.4);
}

/**
 * @brief Address one map texel in the shared material atlas.
 * @param pixel Integer texel coordinate in the selected mip.
 * @param extent Width and height of the selected mip.
 * @param offset Linear atlas offset of that mip.
 * @param shift Log2 of the atlas row width.
 * @param flags Encoded wrap modes and sRGB flag.
 * @return Texel with RGB decoded to linear light when flagged.
 */
float4 NxrDataTexel(NXR_DATA_PARAMETERS int2 pixel, int2 extent, int offset, int shift, int flags) {
    int x = NxrDataWrap(pixel.x, extent.x, flags & 3);
    int y = NxrDataWrap(pixel.y, extent.y, (flags >> 2) & 3);
    int index = offset + y * extent.x + x;
    float4 texel = NXR_DATA_READ(int2(index & ((1 << shift) - 1), index >> shift));
    if ((flags & 256) != 0) {
        // Filter in linear space when the caller supplied an sRGB texture.
        texel.rgb = float3(NxrDataLinear(texel.r), NxrDataLinear(texel.g), NxrDataLinear(texel.b));
    }
    return texel;
}

/**
 * @brief Recreate the source sampler at one mip in the atlas.
 * @param uv Wrapped coordinates in the source map.
 * @param extent Base level dimensions in texels.
 * @param offset Base level offset in linear atlas texels.
 * @param shift Log2 of the atlas row width.
 * @param flags Encoded filtering, wrap and color-space settings.
 * @param mip Selected source mip index.
 * @param linear Whether to interpolate between neighboring texels.
 * @return Filtered texel without sampling the surrounding atlas regions.
 */
float4 NxrDataLevel(NXR_DATA_PARAMETERS float2 uv, int2 extent, int offset,
                    int shift, int flags, int mip, bool linear) {
    // Each source owns a contiguous chain of successively smaller mips.
    for (int level = 0; level < mip; ++level) {
        offset += extent.x * extent.y;
        extent = max(extent / 2, int2(1));
    }
    float2 pixel = uv * float2(extent);
    if (!linear) {
        return NxrDataTexel(NXR_DATA_ARGUMENTS int2(floor(pixel)), extent, offset, shift, flags);
    }
    pixel -= 0.5;
    int2 first = int2(floor(pixel));
    float2 weight = pixel - floor(pixel);
    float4 tl = NxrDataTexel(NXR_DATA_ARGUMENTS first, extent, offset, shift, flags);
    float4 tr = NxrDataTexel(NXR_DATA_ARGUMENTS first + int2(1, 0), extent, offset, shift, flags);
    float4 bl = NxrDataTexel(NXR_DATA_ARGUMENTS first + int2(0, 1), extent, offset, shift, flags);
    float4 br = NxrDataTexel(NXR_DATA_ARGUMENTS first + int2(1, 1), extent, offset, shift, flags);
    return mix(mix(tl, tr, weight.x), mix(bl, br, weight.x), weight.y);
}

/**
 * @brief Choose the native or packed material texture path.
 * @param uv Authored coordinates before wrapping.
 * @param region Packed map offset and dimensions.
 * @param shift Log2 of the atlas row width.
 * @param flags Authored source sampler flags.
 * @return Filtered RGBA value using the source map's filtering and wrapping.
 */
float4 NxrDataSample(NXR_DATA_PARAMETERS float2 uv, float4 region, int shift, int flags) {
    if (shift == 0) {
#ifdef NXR_DATA_LOD
        return NXR_DATA_NATIVE(uv);
#else
        if (((flags >> 6) & 3) == 0) {
            return NXR_DATA_NATIVE(uv);
        }
#endif
    }
    int2 extent = int2(region.zw);
    int offset = int(region.x) + (int(region.y) << shift);
    int mipMode = (flags >> 6) & 3;
    bool magLinear = (flags & 16) != 0;
    bool minLinear = (flags & 32) != 0;
    float lod = 0.0;
    if (mipMode != 0 || magLinear != minLinear) {
        // Apply the source extent before measuring the footprint, independent of atlas size.
#ifdef NXR_DATA_LOD
        lod = NXR_DATA_LOD(uv, extent);
#else
        float2 x = NXR_DX(uv) * float2(extent);
        float2 y = NXR_DY(uv) * float2(extent);
        float xx = dot(x, x);
        float yy = dot(y, y);
        float xy = dot(x, y);
        float difference = xx - yy;
        // The major axis of the projected pixel footprint selects the coarser level.
        float major = 0.5 * (xx + yy + sqrt(difference * difference + 4.0 * xy * xy));
        lod = 0.5 * log2(max(major, 1e-20));
#endif
    }
#ifndef NXR_DATA_LOD
    // On devices without LOD queries, use the same footprint for separate and combined mip chains.
    if (shift == 0) {
        return NXR_DATA_NATIVE_LOD(uv, lod);
    }
#endif
    uv = float2(NxrDataAxis(uv.x, flags & 3), NxrDataAxis(uv.y, (flags >> 2) & 3));
    bool linear = lod <= 0.0 ? magLinear : minLinear;
    if (mipMode == 0 || lod <= 0.0) {
        return NxrDataLevel(NXR_DATA_ARGUMENTS uv, extent, offset, shift, flags, 0, linear);
    }
    float last = floor(log2(float(max(extent.x, extent.y))));
    lod = min(lod, last);
    if (mipMode == 1) {
        return NxrDataLevel(NXR_DATA_ARGUMENTS uv, extent, offset, shift, flags, int(floor(lod + 0.5)), linear);
    }
    int mip = int(lod);
    float4 near = NxrDataLevel(NXR_DATA_ARGUMENTS uv, extent, offset, shift, flags, mip, linear);
    if (lod == float(mip)) {
        return near;
    }
    float4 far = NxrDataLevel(NXR_DATA_ARGUMENTS uv, extent, offset, shift, flags, mip + 1, linear);
    return mix(near, far, lod - float(mip));
}

/**
 * @brief Evaluate the Fourier-domain sensor response of the Belcour/Barla model.
 * @param pathNm Optical path difference in nanometers.
 * @param phaseShift Wavelength-dependent phase shift.
 * @return Interference response in linear Rec. 709.
 */
float3 NxrFilmSensitivity(float pathNm, float3 phaseShift) {
    float phase = pathNm * 6.28318530718e-9;
    float phaseSq = phase * phase;
    float3 variance = float3(4.3278e9, 9.3046e9, 6.6121e9);
    float3 xyz = float3(5.4856e-13, 4.4201e-13, 5.2481e-13) *
                 sqrt(6.28318530718 * variance) *
                 exp(-phaseSq * variance) *
                 cos(phase * float3(1.6810e6, 1.7953e6, 2.2084e6) + phaseShift);
    xyz.x += (9.7470e-14 * sqrt(6.28318530718 * 4.5282e9)) *
             exp(-4.5282e9 * phaseSq) * cos(2.2399e6 * phase + phaseShift.x);
    xyz *= 1.0 / 1.0685e-7;
    // Convert CIE XYZ to the renderer's linear Rec. 709 working space.
    return float3(dot(xyz, float3(3.2404542, -1.5371385, -0.4985314)),
                  dot(xyz, float3(-0.9692660, 1.8760108, 0.0415560)),
                  dot(xyz, float3(0.0556434, -0.2040259, 1.0572252)));
}

/**
 * @brief Evaluate a dielectric film over a reflective substrate.
 * @param eta Film index of refraction.
 * @param cosine Cosine of the incident angle to the film normal.
 * @param thickness Film thickness in nanometers.
 * @param substrateF0 Substrate reflectance at normal incidence.
 * @return Thin-film Fresnel reflectance in linear RGB.
 */
float3 NxrThinFilm(float eta, float cosine, float thickness, float3 substrateF0) {
    // Snell's law determines both the phase distance and the second interface's Fresnel angle.
    eta = mix(1.0, eta, smoothstep(0.0, 0.03, thickness));
    float filmCosine = sqrt(max(0.0, 1.0 - (1.0 - cosine * cosine) / (eta * eta)));
    float filmRatio = (eta - 1.0) / (eta + 1.0);
    float surfaceR = NxrSchlick(float3(filmRatio * filmRatio), 1.0, cosine).x;
    float3 amplitude = sqrt(clamp(substrateF0, float3(0.0), float3(0.9999)));
    float3 substrateEta = (1.0 + amplitude) / (1.0 - amplitude);
    float3 ratio = (substrateEta - eta) / (substrateEta + eta);
    float3 substrateR = NxrSchlick(ratio * ratio, 1.0, filmCosine);
    float pathNm = 2.0 * eta * thickness * filmCosine;
    // Each transition from lower to higher index reverses the reflected phase.
    float3 phase = 3.14159265359 * (1.0 + (1.0 - step(float3(eta), substrateEta)));
    float pass = 1.0 - surfaceR;
    float3 cycle = clamp(surfaceR * substrateR, float3(0.00001), float3(0.9999));
    float3 root = sqrt(cycle);
    float3 dc = pass * pass * substrateR / (1.0 - cycle);
    float3 bounce = dc - pass;
    float3 harmonics = root * NxrFilmSensitivity(pathNm, phase) +
                       cycle * NxrFilmSensitivity(2.0 * pathNm, 2.0 * phase);
    return max(float3(0.0), surfaceR + dc + 2.0 * bounce * harmonics);
}

/**
 * @brief Infer normal-incidence reflectance for the preintegrated GGX lookup.
 * @param fresnel Film reflectance at the viewing angle.
 * @param nv Cosine of the angle between the normal and view.
 * @return Effective normal-incidence reflectance.
 */
float3 NxrFilmF0(float3 fresnel, float nv) {
    // Invert Schlick at the view angle to reuse the preintegrated isotropic GGX response.
    float grazing = 1.0 - nv;
    float squared = grazing * grazing;
    float fc = min(squared * squared * grazing, 0.9999);
    return (fresnel - fc) / (1.0 - fc);
}

/**
 * @brief Restore film energy lost to multiple microfacet scattering.
 * @param f0 Normal-incidence film reflectance.
 * @param singleScatter Single-scattered reflectance from the integrated lobe.
 * @param ess Fraction of energy in the single-scattering lobe.
 * @return Additional reflected energy in linear RGB.
 */
float3 NxrFilmMultiScatter(float3 f0, float3 singleScatter, float ess) {
    float3 meanFresnel = f0 + (1.0 - f0) / 21.0;
    return (1.0 - ess) * singleScatter * meanFresnel /
           max(1.0 - (1.0 - ess) * meanFresnel, float3(1e-6));
}

/**
 * @brief Read the strongest color channel for scalar attenuation.
 * @param color Linear RGB value.
 * @return Largest component of the input.
 */
float NxrMaxComponent(float3 color) {
    return max(color.r, max(color.g, color.b));
}

/**
 * @brief Evaluate Charlie's fiber distribution with the Neubelt masking term.
 * @param inverseAlpha Reciprocal of the sheen distribution's roughness parameter.
 * @param nl Cosine between the surface normal and light.
 * @param nv Cosine between the surface normal and view.
 * @param nh Cosine between the surface normal and half vector.
 * @return Direct sheen lobe weight.
 */
float NxrSheenBrdf(float inverseAlpha, float nl, float nv, float nh) {
    float sineSquared = max(1.0 - nh * nh, 0.0078125);
    float distribution = 0.5 * nxrInvPi * (2.0 + inverseAlpha) *
                         pow(sineSquared, 0.5 * inverseAlpha);
    float visibility = 0.25 / max(nl + nv - nl * nv, 0.25);
    return distribution * visibility;
}

/**
 * @brief Fit a curve for the hemisphere integral of the Charlie lobe.
 * @param roughness Authored sheen roughness.
 * @return Slope and offset used by the exponential albedo fit.
 */
float2 NxrSheenAlbedoCurve(float roughness) {
    // Fit the hemisphere integral of the Charlie lobe so the base layer loses the
    // energy reflected by the fibers. The coefficients are shared by all lights.
    float squared = roughness * roughness;
    float inverse = 1.0 / (roughness + 0.1);
    return float2(-1.9362 + 1.0678 * roughness + 0.4573 * squared - 0.8469 * inverse,
                  -0.6014 + 0.5538 * roughness - 0.4670 * squared - 0.1255 * inverse);
}

/**
 * @brief Evaluate the sheen energy that attenuates the underlying material.
 * @param curve Slope and offset of the integrated albedo fit.
 * @param cosine Cosine of the incident or outgoing angle to the normal.
 * @return Integrated sheen reflectance bounded by unity.
 */
float NxrSheenAlbedo(float2 curve, float cosine) {
    return min(exp(dot(curve, float2(cosine, 1.0))), 1.0);
}

/**
 * @brief Evaluate the isotropic GGX distribution and masking.
 * @param roughness Perceptual microfacet roughness.
 * @param nl Cosine between the surface normal and light.
 * @param nv Cosine between the surface normal and view.
 * @param nh Cosine between the surface normal and half vector.
 * @return Gross specular weight before Fresnel.
 */
float NxrGGX(float roughness, float nl, float nv, float nh) {
    // Correlated Smith visibility, multiplied by the isotropic GGX distribution.
    float alpha2 = roughness * roughness * roughness * roughness;
    float gv = nl * sqrt(alpha2 + (1.0 - alpha2) * nv * nv);
    float gl = nv * sqrt(alpha2 + (1.0 - alpha2) * nl * nl);
    float denominator = 1.0 + (alpha2 - 1.0) * nh * nh;
    return (nxrInvPi * alpha2) / (2.0 * max(gv + gl, 1e-6) * denominator * denominator);
}

/**
 * @brief Evaluate directional Smith masking and anisotropic GGX.
 * @param alpha Distribution roughness along the two tangent axes.
 * @param view Tangent-plane components of the view vector.
 * @param light Tangent-plane components of the light vector.
 * @param halfway Tangent-plane components of the half vector.
 * @param nl Cosine between the surface normal and light.
 * @param nv Cosine between the surface normal and view.
 * @param nh Cosine between the surface normal and half vector.
 * @return Anisotropic specular weight before Fresnel.
 */
float NxrAnisotropicGGX(float2 alpha, float2 view, float2 light, float2 halfway,
                        float nl, float nv, float nh) {
    float visibility = nl * length(float3(alpha * view, nv)) +
                       nv * length(float3(alpha * light, nl));
    float area = alpha.x * alpha.y;
    float3 projected = float3(alpha.yx * halfway, area * nh);
    float weight = area / max(dot(projected, projected), 1e-20);
    return (0.5 * nxrInvPi) * area * weight * weight / max(visibility, 1e-6);
}

// Interpolate the same base-255 coefficients as the hardware lookup. This path is used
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
        float4 packedDfg = NXR_SAMPLE(dfgMap, uv);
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

/**
 * @brief Combine single and multiple scattering for environment lighting.
 * @param f0 Reflectance at normal incidence.
 * @param f90 Reflectance at grazing incidence.
 * @param dfg Prefiltered Fresnel coefficients sampled by the backend.
 * @param ess Fraction of energy in the single-scattering lobe.
 * @return Reflected energy used to attenuate the diffuse layer.
 */
float3 NxrAlbedo(float3 f0, float f90, float2 dfg, float ess) {
    // Single and multiple scattering energy reflected before light enters the diffuse layer.
    float3 singleScatter = f0 * dfg.x + f90 * dfg.y;
    float3 meanFresnel = f0 + (f90 - f0) / 21.0;
    float missing = 1.0 - ess;
    return singleScatter + missing * singleScatter * meanFresnel / (1.0 - missing * meanFresnel);
}

#ifdef NXR_TRANSMISSION
/**
 * @brief Reconstruct one backdrop mip with a separable cubic B-spline.
 * @param uv Projected backdrop coordinates in the compositor's convention.
 * @param mip Integer backdrop level expressed as a floating-point value.
 * @return Filtered linear premultiplied RGBA.
 */
float4 NxrRefractionAtLevel(NXR_BACKDROP_PARAMETERS float2 uv, float mip) {
    float2 extent = NXR_BACKDROP_SIZE(mip);
    float2 pixel = clamp(uv, float2(0.0), float2(1.0)) * extent - 0.5;
    float2 cell = floor(pixel);
    float2 t = pixel - cell;
    float2 t2 = t * t;
    float2 t3 = t2 * t;
    float2 s = 1.0 - t;
    float2 left = (s * s * s) / 6.0;
    float2 center = (4.0 - 6.0 * t2 + 3.0 * t3) / 6.0;
    float2 right = t3 / 6.0;
    float2 nearWeight = left + center;
    float2 farWeight = 1.0 - nearWeight;
    float2 nearUV = (cell - 0.5 + center / nearWeight) / extent;
    float2 farUV = (cell + 1.5 + right / farWeight) / extent;
    // Pair the cubic weights into two bilinear fetches along each axis.
    float4 lower = mix(NXR_BACKDROP_SAMPLE(nearUV, mip),
                       NXR_BACKDROP_SAMPLE(float2(farUV.x, nearUV.y), mip), farWeight.x);
    float4 upper = mix(NXR_BACKDROP_SAMPLE(float2(nearUV.x, farUV.y), mip),
                       NXR_BACKDROP_SAMPLE(farUV, mip), farWeight.x);
    return mix(lower, upper, farWeight.y);
}

/**
 * @brief Filter each integer mip before blending so the cubic footprint stays in texels.
 * @param uv Projected backdrop coordinates.
 * @param mip Fractional level derived from material roughness and IOR.
 * @return Filtered linear premultiplied RGBA.
 */
float4 NxrRefractionSample(NXR_BACKDROP_PARAMETERS float2 uv, float mip) {
    float2 size = NXR_BACKDROP_SIZE(0);
    float maximum = floor(log2(max(size.x, size.y)));
    float lod = min(mip, maximum);
    float level = floor(lod);
    float4 nearValue = NxrRefractionAtLevel(NXR_BACKDROP_ARGUMENTS uv, level);
    // Integer requests can return without fetching the next level.
    if (lod == level) {
        return nearValue;
    }
    return mix(nearValue, NxrRefractionAtLevel(NXR_BACKDROP_ARGUMENTS uv, level + 1.0), lod - level);
}

/**
 * @brief Trace through the local thickness and convert the displacement to world units.
 * @param view Unit vector from the surface to the eye.
 * @param normal Unit interface normal.
 * @param ior Index of refraction for the current wavelength.
 * @param thickness Object-space thickness along the optical path.
 * @param modelScale World units per object unit along each axis.
 * @return Displacement to the exit point in world units.
 */
float3 NxrVolumeRay(float3 view, float3 normal, float ior, float thickness, float3 modelScale) {
    return NxrUnit(refract(-view, normal, 1.0 / ior)) * thickness * modelScale;
}

/**
 * @brief Project the exit of the transmission ray into the captured backdrop.
 * @param origin Entry point in world space.
 * @param ray Ray displacement in world space.
 * @param worldToClip Matrix used to capture the opaque view.
 * @param backdropUv Scale and offset of the view inside the backdrop texture.
 * @param mip Fractional backdrop level.
 * @return Premultiplied scene color under the displaced ray.
 */
float4 NxrVolumeBackdrop(NXR_BACKDROP_PARAMETERS float3 origin, float3 ray, float4x4 worldToClip,
                         float4 backdropUv, float mip) {
    float4 clip = worldToClip * float4(origin + ray, 1.0);
    // A ray behind the eye has no valid projection. Use the visible entry point instead.
    if (clip.w <= 0.0) {
        clip = worldToClip * float4(origin, 1.0);
    }
    float2 projected = clip.xy / clip.w * 0.5 + 0.5;
    return NxrRefractionSample(NXR_BACKDROP_ARGUMENTS projected * backdropUv.xy + backdropUv.zw, mip);
}

/**
 * @brief Evaluate Beer-Lambert attenuation along a transmitted ray.
 * @param color Transmittance at the material's reference attenuation distance.
 * @param depth World-space ray length divided by that reference distance.
 * @return Per-channel transmittance, or unity for a zero-length or unattenuated path.
 */
float3 NxrVolumeAbsorption(float3 color, float depth) {
    // The distance is measured along the actual wavelength's world-space ray.
    return depth > 0.0 ? pow(clamp(color, float3(1e-6), float3(1.0)), float3(depth))
                       : float3(1.0);
}
#endif


#ifndef NXR_MATCAP_PARAMETERS
#define NXR_MATCAP_PARAMETERS
#define NXR_MATCAP_ARGUMENTS
#endif

float4 NxrMatcapColor(NXR_MATCAP_PARAMETERS float4 base, float3 position, float3 normal,
                     float2 alphaUv, float4 raster, float4x4 worldToView, NxrFogData fog,
                     int maps, float opacity, float cutoff, bool transparent, float4 rasterCoverage) {
    // Even for an orthographic camera, the reference sphere is aligned with the direction
    // from the view-space surface point to the camera origin.
    float3 view = NxrUnit(-(worldToView * float4(position, 1.0)).xyz);
    float3 viewNormal = NxrUnit((worldToView * float4(normal, 0.0)).xyz);
    float3 across = NxrUnit(float3(view.z, 0.0, -view.x));
    float3 up = cross(view, across);
    float2 disk = float2(dot(across, viewNormal), dot(up, viewNormal)) * 0.495 + 0.5;
    // Reserve a small margin at the disk's rim and sample the engine's top-down image.
    float3 tint = (maps & 2097152) != 0
        ? NXR_SAMPLE(propertyMap, float2(disk.x, 1.0 - disk.y)).rgb
        : float3(mix(0.2, 0.8, disk.y));
    if ((maps & 8) != 0) {
        base.a *= NXR_SAMPLE(aoMap, alphaUv).g;
    }
    if (rasterCoverage.w > 0.0) {
        float alpha = base.a * opacity * rasterCoverage.z;
        if (rasterCoverage.x > 0.0) {
            alpha = NxrAlphaCoverage(alpha, cutoff);
        }
        if (alpha < rasterCoverage.w || (rasterCoverage.x <= 0.0 && alpha < cutoff)) {
            NXR_DISCARD();
        }
        float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
        bool blend = rasterCoverage.y > 0.0;
        return NxrCoverageColor(float4(base.rgb * tint, blend ? alpha : 1.0), fog, visibility, blend);
    }
    // Leave derivative-dependent texture sampling before the fragment-dependent cutoff.
    if (rasterCoverage.x > 0.0) {
        float alpha = NxrAlphaCoverage((base.a * opacity) * rasterCoverage.z, cutoff);
        if (alpha == 0.0) {
            NXR_DISCARD();
        }
        float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
        return NxrCoverageColor(float4(base.rgb * tint, alpha), fog, visibility, rasterCoverage.y > 0.0);
    }
    if (NXR_ALPHA_TEST && base.a * opacity < cutoff) {
        NXR_DISCARD();
    }
    float alpha = opacity * (transparent ? NxrSaturate(base.a) : 1.0);
    float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
    return NxrFogged(float4(base.rgb * tint * alpha, alpha), fog, visibility);
}

#ifndef NXR_TOON_PARAMETERS
#define NXR_TOON_PARAMETERS
#define NXR_TOON_ARGUMENTS
#endif

float NxrToonIrradiance(NXR_TOON_PARAMETERS float alignment, bool mapped) {
    // The whole signed cosine range addresses the ramp, including the side facing away.
    float coordinate = 0.5 + 0.5 * alignment;
    if (mapped) {
        return NXR_SAMPLE(specularColorMap, float2(coordinate, 0.0)).r;
    }
    // Keep the edge about one fragment wide and define the threshold for planar normals.
    float radius = max(0.5 * fwidth(coordinate), 1e-6);
    return 0.7 + 0.3 * smoothstep(0.7 - radius, 0.7 + radius, coordinate);
}

struct NxrPunctualSample {
    float3 direction;
    float attenuation;
};

NxrPunctualSample NxrEvaluatePunctualLight(
    float3 position, float4 light, float4 cone, float innerCos, float decay) {
    NxrPunctualSample result;
    result.direction = light.xyz;
    result.attenuation = 1.0;
    if (light.w < 0.0) {
        // A directional light has a pre-normalized vector and no distance attenuation.
        return result;
    }

    float3 separation = light.xyz - position;
    float squaredDistance = dot(separation, separation);
    result.direction = separation * rsqrt(max(squaredDistance, 1e-20));

    // Eliminate samples outside either support window before evaluating a custom exponent.
    float rangeWeight = 1.0;
    if (light.w > 0.0) {
        float ratioSquared = squaredDistance / (light.w * light.w);
        float edge = clamp(1.0 - ratioSquared * ratioSquared, 0.0, 1.0);
        rangeWeight = edge * edge;
    }
    float coneWeight = 1.0;
    if (innerCos > 0.0) {
        float alignment = dot(cone.xyz, -result.direction);
        // An equal cone and penumbra angle means a step edge, avoiding equal smoothstep bounds.
        coneWeight = innerCos > cone.w
            ? smoothstep(cone.w, innerCos, alignment) : step(cone.w, alignment);
    }
    if (rangeWeight <= 0.0 || coneWeight <= 0.0) {
        result.attenuation = 0.0;
        return result;
    }

    // The default path needs only the dot product. Squared distance also removes the
    // square root for authored exponents, and zero has a constant denominator.
    float distancePower = squaredDistance;
    if (decay != 2.0) {
        distancePower = decay == 0.0 ? 1.0 : pow(max(squaredDistance, 1e-20), 0.5 * decay);
    }
    result.attenuation = (1.0 / max(distancePower, 0.01)) * rangeWeight * coneWeight;
    return result;
}

NXR_AREA_BINDING(4) uniform NxrAreaTransformLowerBlock { uvec4 nxrAreaLower[1024]; };
NXR_AREA_BINDING(5) uniform NxrAreaTransformUpperBlock { uvec4 nxrAreaUpper[1024]; };
NXR_AREA_BINDING(6) uniform NxrAreaFresnelBlock { uvec4 nxrAreaFresnel[1024]; };

float4 NxrAreaMatrix(int index) {
    int vectorIndex = (index & 2047) >> 1;
    int word = (index & 1) * 2;
    uvec4 coefficients = index < 2048 ? nxrAreaLower[vectorIndex] : nxrAreaUpper[vectorIndex];
    return float4(unpackHalf2x16(coefficients[word]), unpackHalf2x16(coefficients[word + 1]));
}

float2 NxrAreaFresnel(int index) {
    return unpackHalf2x16(nxrAreaFresnel[index >> 2][index & 3]);
}

// Real-Time Polygonal-Light Shading with Linearly Transformed Cosines.
// Heitz, Dupuy, Hill and Neubelt, ACM Transactions on Graphics 35(4), 2016.
struct NxrAreaFit {
    float4 transform;
    float2 fresnel;
};

NxrAreaFit NxrSampleAreaFit(NXR_AREA_PARAMETERS float roughness, float cosineView) {
    // The fit is sampled at texel centers in roughness and sqrt(1 - n·v).
    float2 coordinate = float2(clamp(roughness, 0.0, 1.0),
                              sqrt(1.0 - clamp(cosineView, 0.0, 1.0))) * 63.0;
    int2 first = int2(coordinate);
    int2 last = min(first + int2(1), int2(63));
    float2 fraction = coordinate - float2(first);
    int a = first.y * 64 + first.x;
    int b = first.y * 64 + last.x;
    int c = last.y * 64 + first.x;
    int d = last.y * 64 + last.x;
    NxrAreaFit fit;
    fit.transform = mix(
        mix(NxrAreaMatrix(NXR_AREA_ARGUMENTS a), NxrAreaMatrix(NXR_AREA_ARGUMENTS b), fraction.x),
        mix(NxrAreaMatrix(NXR_AREA_ARGUMENTS c), NxrAreaMatrix(NXR_AREA_ARGUMENTS d), fraction.x),
        fraction.y);
    fit.fresnel = mix(
        mix(NxrAreaFresnel(NXR_AREA_ARGUMENTS a), NxrAreaFresnel(NXR_AREA_ARGUMENTS b), fraction.x),
        mix(NxrAreaFresnel(NXR_AREA_ARGUMENTS c), NxrAreaFresnel(NXR_AREA_ARGUMENTS d), fraction.x),
        fraction.y);
    return fit;
}

float3x3 NxrAreaFrame(float3 normal, float3 view) {
    float3 tangent = view - normal * dot(view, normal);
    if (dot(tangent, tangent) < 1e-12) {
        // A normal-incidence BRDF is rotationally symmetric around its normal.
        float3 axis = abs(normal.z) < 0.99 ? float3(0, 0, 1) : float3(0, 1, 0);
        tangent = cross(axis, normal);
    }
    tangent = NxrUnit(tangent);
    return transpose(float3x3(tangent, cross(tangent, normal), normal));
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
    float3 origin = frame * center;
    float3 x = frame * width;
    float3 y = frame * height;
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
    return float3x3(float3(fit.x, 0, fit.y), float3(0, 1, 0), float3(fit.z, 0, fit.w)) * basis;
}

void NxrAddAreaLights(
    NXR_AREA_PARAMETERS NXR_AREA_VIEW float3 worldPosition, float3 normal, float3 view,
    float roughness, float3 f0, float f90, float3 areaDiffuse,
#ifdef NXR_CLEARCOAT
    bool areaCoat, float3 coatNormal, float coatRoughness, NXR_AREA_ACCUMULATOR coatRadiance,
#endif
    NXR_AREA_ACCUMULATOR reflected) {
    float packedCount = lighting.environment.w;
    int rectangleCount = int(packedCount < 0.0 ? -packedCount - 1.0 : packedCount);
    if (rectangleCount > 0) {
        // The fit depends on the material and camera. Reuse it for all emitters at this pixel.
        float3x3 basis = NxrAreaFrame(normal, view);
        NxrAreaFit fit = NxrSampleAreaFit(NXR_AREA_ARGUMENTS roughness, dot(normal, view));
        float3x3 specularFrame = NxrAreaSpecularFrame(basis, fit.transform);
        float3 fresnel = f0 * fit.fresnel.x + (float3(f90) - f0) * fit.fresnel.y;
#ifdef NXR_CLEARCOAT
        float3x3 coatFrame;
        float coatFresnel = 0.0;
        if (areaCoat) {
            NxrAreaFit coatFit = NxrSampleAreaFit(
                NXR_AREA_ARGUMENTS coatRoughness, dot(coatNormal, view));
            coatFrame = NxrAreaSpecularFrame(NxrAreaFrame(coatNormal, view), coatFit.transform);
            coatFresnel = 0.04 * coatFit.fresnel.x + 0.96 * coatFit.fresnel.y;
        }
#endif
        for (int offset = 0; offset < rectangleCount; ++offset) {
            int index = NXR_MAX_LIGHTS - 1 - offset;
            float4 placement = lighting.lights[index];
            float4 luminance = lighting.energy[index];
            float4 orientation = lighting.cones[index];
            float3 center = placement.xyz - worldPosition;
            float3 width = float3(placement.w, luminance.w, orientation.w);
            float3 height = orientation.xyz;
            // The front of the emitter is local -Z. Coplanar points have no solid angle.
            if (dot(cross(width, height), center) <= 0.0) {
                continue;
            }
            float diffuseArea = NxrAreaFormFactor(basis, center, width, height);
            float specularArea = NxrAreaFormFactor(specularFrame, center, width, height);
            reflected += luminance.rgb * (areaDiffuse * diffuseArea + fresnel * specularArea);
#ifdef NXR_CLEARCOAT
            if (areaCoat) {
                coatRadiance += luminance.rgb *
                    (coatFresnel * NxrAreaFormFactor(coatFrame, center, width, height));
            }
#endif
        }
    }
}

const float nxrEnvironmentMaxLevel = 5.0;

float3 NxrEnvironmentFace(float3 ray, float2 rotation) {
    // Rotate in world space and choose the major cube face before sampling any roughness level.
    ray = float3(rotation.x * ray.x + rotation.y * ray.z, ray.y,
                 rotation.x * ray.z - rotation.y * ray.x);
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
float3 NxrMaterialCube(sampler2D map, float3 ray, bool captured, bool bottomUp) {
    float3 location = NxrEnvironmentFace(ray, float2(1.0, 0.0));
    if (captured) {
        location.x = 1.0 - location.x;
    }
    float2 extent = float2(textureSize(map, 0));
    float row = floor(location.z / 3.0);
    float2 tile = float2(location.z - 3.0 * row, row);
    float stride = extent.x / 3.0;
    float2 uv = (tile * stride + 1.0 + location.xy * (stride - 2.0)) / extent;
    if (bottomUp) {
        uv.y = 1.0 - uv.y;
    }
    return textureLod(map, uv, 0.0).rgb;
}

float2 NxrEnvironmentUV(float3 location, float level) {
    // The atlas stores three padded faces across each row. Lower levels share the lower band.
    float size = exp2(8.0 - level);
    float row = floor(location.z / 3.0);
    float2 face = float2(location.z - 3.0 * row, row);
    float2 origin = level < 2.0 ? float2(0.0, 516.0 * level)
        : float2(390.0, 516.0 + 2.0 * (128.0 - 2.0 * size + 2.0 * (level - 2.0)));
    return (origin + face * (size + 2.0) + 1.0 + clamp(location.xy, 0.0, 1.0) * size) /
        float2(774.0, 776.0);
}

float3 NxrDecodeHDR(float4 rgbm) {
    return rgbm.rgb * rgbm.a * 16.0;
}

// Live atlases store linear radiance in consecutive bands, with a gutter on every face.
float2 NxrLinearEnvironmentUV(float3 location, int level, float2 extent) {
    int base = int(extent.x) / 3 - 2;
    int top = 0;
    for (int i = 0; i < level; ++i) {
        top += 2 * (max(base >> i, 8) + 2);
    }
    float size = float(max(base >> level, 8));
    float row = floor(location.z / 3.0);
    float2 tile = float2(location.z - 3.0 * row, row);
    return (float2(0.0, float(top)) + tile * (size + 2.0) +
        1.0 + clamp(location.xy, 0.0, 1.0) * size) / extent;
}

// Each packed cube level lives in the base texture. Explicit sampling avoids implicit
// derivatives across atlas tiles when neighboring fragments reflect different cube faces.
float3 NxrEnvironmentSample(sampler2D environmentMap,
                            float3 location, float mip, bool linearAtlas) {
    if (linearAtlas) {
        return textureLod(environmentMap, NxrLinearEnvironmentUV(
            location, int(mip), float2(textureSize(environmentMap, 0))), 0.0).rgb;
    }
    float2 uv = NxrEnvironmentUV(location, mip);
    return NxrDecodeHDR(textureLod(environmentMap, uv, 0.0));
}

// Filter spatially within both cube levels before blending their decoded linear radiance.
float3 NxrEnvironmentRadiance(sampler2D environmentMap,
                              float3 ray, float roughness, float4 environment) {
    float level = roughness * (2.0 - roughness) * nxrEnvironmentMaxLevel;
    float band = floor(level);
    float3 location = NxrEnvironmentFace(ray, environment.yz);
    bool linearAtlas = environment.w < 0.0;
    float3 sharp = NxrEnvironmentSample(environmentMap, location, band, linearAtlas);
    float3 soft = NxrEnvironmentSample(
        environmentMap, location, min(band + 1.0, nxrEnvironmentMaxLevel), linearAtlas);
    return mix(sharp, soft, level - band);
}


bool NxrBasicCubeEnabled(float mode, float4 cube) {
    return mode == -6.0 && cube.z > 0.0 && cube.x != 0.0;
}

float3 NxrBasicCubeIncident(float3 position, float4 eye) {
    return eye.w > 0.0 ? normalize(position - eye.xyz) : eye.xyz;
}

float3 NxrBasicCubeRay(float3 incident, float3 normal, float4 cube) {
    int flags = int(cube.w);
    normal = (flags & 4) != 0 ? -normal : normal;
    return (flags & 1) != 0 ? refract(incident, normal, cube.y) : reflect(incident, normal);
}

float3 NxrBasicCubeLookup(float3 ray, float3 backRay, float face, int flags,
                         float3 axisX, float3 axisY, float3 axisZ) {
    // Only the back command of a split transparent material uses the alternate ray.
    if ((flags & 8) != 0 && (flags & 1) != 0 && face < 0.0) {
        ray = backRay;
    }
    // Hosted cube captures already share the world axes. Uploaded faces use the loader X flip.
    float handedness = (flags & 2) != 0 ? 1.0 : -1.0;
    return float3(handedness * dot(axisX, ray), dot(axisY, ray), dot(axisZ, ray));
}

float3 NxrBasicCubeBlend(float3 surface, float3 cube, float operation, float weight) {
    if (operation == 1.0) {
        return mix(surface, surface * cube, weight);
    }
    return operation == 2.0 ? mix(surface, cube, weight) : surface + weight * cube;
}

float3 NxrEnvironmentBoxDirection(float3 ray, float3 position, float4 capture,
                                  float3 low, float3 high) {
    if (capture.w == 0.0) {
        return ray;
    }
    // This probe represents the room from its interior. Other receivers use the distant lookup.
    float3 inside = step(low, position) * step(position, high);
    if (inside.x * inside.y * inside.z == 0.0) {
        return ray;
    }
    // Parallel axes cannot produce an exit, even if the receiver lies exactly on their planes.
    float3 magnitude = abs(ray);
    float3 face = mix(low, high, step(float3(0.0), ray));
    float3 distance = abs(face - position) / max(magnitude, float3(1e-7));
    distance += (1.0 - step(float3(1e-7), magnitude)) * 3e38;
    float exitDistance = min(distance.x, min(distance.y, distance.z));
    float3 direction = (position - capture.xyz) + ray * exitDistance;
    float3 absolute = abs(direction);
    // Face selection is scale-invariant. Keep a forward vector for a degenerate reflection.
    return exitDistance < 3e38 && max(absolute.x, max(absolute.y, absolute.z)) > 1e-20
        ? direction : ray;
}

uvec4 NxrPackScreenResponse(vec3 ambient, vec3 diffuse, vec3 specular) {
    // The diffuse response used an RGBA8 attachment before packing. Preserve its quantization.
    uvec3 bytes = uvec3(roundEven(clamp(diffuse, 0.0, 1.0) * 255.0));
    return uvec4(packHalf2x16(ambient.rg), packHalf2x16(vec2(ambient.b, specular.r)),
                 packHalf2x16(specular.gb), bytes.r | (bytes.g << 8u) | (bytes.b << 16u));
}

vec3 NxrScreenAmbient(uvec4 response) {
    return vec3(unpackHalf2x16(response.x), unpackHalf2x16(response.y).x);
}

vec3 NxrScreenSpecular(uvec4 response) {
    return vec3(unpackHalf2x16(response.y).y, unpackHalf2x16(response.z));
}

vec3 NxrScreenDiffuse(uvec4 response) {
    return vec3(uvec3(response.w, response.w >> 8u, response.w >> 16u) & 255u) * (1.0 / 255.0);
}
#ifdef NXR_SHADOWS
#define NXR_SHADOW_FACES 24

struct ShadowData {
    float4 atlas;
    float4 raster;
    float4 lights[NXR_MAX_LIGHTS];
    float4 strengths[NXR_SHADOW_FACES / 4];
    float4 penumbra[NXR_SHADOW_FACES / 4];
    float4x4 transforms[NXR_SHADOW_FACES];
};

layout(set=3,binding=1) uniform sampler2D shadowMap;
layout(std140,set=3,binding=2) uniform ShadowBlock { ShadowData shadowData; };

float NxrShadowCompare(float2 uv, float receiver) {
    // D32 linear filtering is optional. A gather returns four raw depths in comparison order.
    float2 weight = fract(uv * vec2(textureSize(shadowMap, 0)) - 0.5);
    float4 visibility = step(float4(receiver), textureGather(shadowMap, uv));
    return mix(mix(visibility.w, visibility.z, weight.x),
               mix(visibility.x, visibility.y, weight.x), weight.y);
}

#define NXR_SHADOW_PARAMETERS
#define NXR_SHADOW_ARGUMENTS
#define NXR_SHADOW_UV_Y(y) (0.5 - (y) * 0.5)
#define NXR_SHADOW_OFFSET_Y(y) (-(y))
#define NXR_SHADOW_DISK(a,b,c,d,e) vec2[5](a,b,c,d,e)
#define NXR_SHADOW_COMPARE(uv,depth) NxrShadowCompare(uv,depth)
#define NXR_SHADOW_READ(uv) textureLod(shadowMap, uv, 0.0).r
#define NXR_SHADOW_PIXEL vec2(gl_FragCoord.x, shadowData.raster.x - gl_FragCoord.y)

// Select the atlas face using the same axis order as the point shadow cameras.
int NxrShadowFace(float3 ray) {
    float3 magnitude = abs(ray);
    if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z) {
        return ray.x >= 0.0 ? 0 : 1;
    }
    if (magnitude.y >= magnitude.z) {
        return ray.y >= 0.0 ? 2 : 3;
    }
    return ray.z >= 0.0 ? 4 : 5;
}

// Use a pixel-centered tile clamp so a lookup cannot sample a neighboring light.
float2 NxrShadowUV(NXR_SHADOW_PARAMETERS int face, float3 clip, float2 offset, bool sharp) {
    float2 local = float2(clip.x * 0.5 + 0.5, NXR_SHADOW_UV_Y(clip.y)) * shadowData.atlas.w;
    if (sharp) {
        // Snap in bottom-up coordinates with the same interpolation tolerance as GLES.
        float tolerance = shadowData.atlas.w * 4e-7;
        float bottomUp = (clip.y * 0.5 + 0.5) * shadowData.atlas.w;
        local = float2(floor(local.x + tolerance) + 0.5,
                       shadowData.atlas.w - (floor(bottomUp + tolerance) + 0.5));
    }
    local = clamp(local + offset, float2(0.5), float2(shadowData.atlas.w - 0.5));
    int columns = int(shadowData.atlas.x);
    float2 tile = float2(float(face % columns), float(face / columns)) * shadowData.atlas.w;
    return (tile + local) * shadowData.atlas.yz;
}

float NxrShadowTap(NXR_SHADOW_PARAMETERS int face, float3 clip, float2 offset, bool sharp) {
    float2 uv = NxrShadowUV(NXR_SHADOW_ARGUMENTS face, clip, offset, sharp);
    if (sharp) {
        return step(clip.z, NXR_SHADOW_READ(uv));
    }
    return NXR_SHADOW_COMPARE(uv, clip.z);
}

// Rotate a five-tap disk per pixel. Bilinear depth comparisons supply subtexel filtering.
float NxrShadowVisibility(NXR_SHADOW_PARAMETERS int index, float3 position, float3 normal,
                          float3 lightPosition, float2 pixel) {
    float4 options = shadowData.lights[index];
    if (options.x == 0.0) {
        return 1.0;
    }
    position += normal * options.z;
    int first = abs(int(options.x)) - 1;
    bool point = options.x < 0.0;
    float3 ray = position - lightPosition;
    int face = first + (point ? NxrShadowFace(ray) : 0);
    float4 projection = shadowData.transforms[face] * float4(position, 1.0);
    if (projection.w <= 0.0) {
        return 1.0;
    }
    float3 clip = projection.xyz / projection.w;
    if (max(abs(clip.x), abs(clip.y)) > 1.00001 || clip.z < 0.0 || clip.z > 1.0) {
        return 1.0;
    }
    clip.z += options.y;
    float strength = shadowData.strengths[first / 4][first % 4];
    if (options.w == 0.0) {
        return mix(1.0, NxrShadowTap(NXR_SHADOW_ARGUMENTS face, clip, float2(0.0), true), strength);
    }

    float angle = fract(52.9829189 * fract(dot(pixel, float2(0.06711056, 0.00583715)))) * 6.28318530718;
    float2 rotation = float2(cos(angle), sin(angle));
    const float2 disk[5] = NXR_SHADOW_DISK(
        float2(0.3162278, 0.0), float2(-0.4039096, 0.3700142),
        float2(0.0618193, -0.7043993), float2(0.5090570, 0.6639887),
        float2(-0.9341812, -0.1652443));
    float radius = options.w;
    float penumbra = shadowData.penumbra[face / 4][face % 4];
    if (penumbra > 0.0) {
        // Measure blocker separation in the orthographic map. Contacts retain a one-texel edge.
        float blockers = 0.0;
        float separation = 0.0;
        for (int i = 0; i < 5; ++i) {
            float2 offset = float2(rotation.x * disk[i].x - rotation.y * disk[i].y,
                                   rotation.y * disk[i].x + rotation.x * disk[i].y) * radius;
            offset.y = NXR_SHADOW_OFFSET_Y(offset.y);
            float depth = NXR_SHADOW_READ(NxrShadowUV(NXR_SHADOW_ARGUMENTS face, clip, offset, false));
            float gap = clip.z - depth;
            separation += max(gap, 0.0);
            blockers += gap > 0.0 ? 1.0 : 0.0;
        }
        radius = min(radius, separation / max(1.0, blockers) * penumbra * shadowData.atlas.w);
        if (radius < 0.65) {
            // Reconstruct a compact, fixed contact footprint rather than snapping to one lookup.
            float d = min(0.55, options.w * 0.5);
            float visibility = (
                NxrShadowTap(NXR_SHADOW_ARGUMENTS face, clip, float2(-d, -d), false) +
                NxrShadowTap(NXR_SHADOW_ARGUMENTS face, clip, float2( d, -d), false) +
                NxrShadowTap(NXR_SHADOW_ARGUMENTS face, clip, float2(-d,  d), false) +
                NxrShadowTap(NXR_SHADOW_ARGUMENTS face, clip, float2( d,  d), false)) * 0.25;
            return mix(1.0, visibility, strength);
        }
    }
    float3 tangent = float3(0.0);
    float3 bitangent = float3(0.0);
    if (point) {
        float3 direction = NxrUnit(ray);
        float3 axis = abs(direction.x) > abs(direction.z) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
        tangent = NxrUnit(cross(direction, axis));
        bitangent = cross(direction, tangent);
    }
    float visibility = 0.0;
    for (int i = 0; i < 5; ++i) {
        float2 offset = float2(rotation.x * disk[i].x - rotation.y * disk[i].y,
                               rotation.y * disk[i].x + rotation.x * disk[i].y) * radius;
        if (point) {
            // Cross cube seams in direction space, selecting the face independently per tap.
            float3 tapRay = ray + (tangent * offset.x + bitangent * offset.y) * (length(ray) / shadowData.atlas.w);
            int tapFace = first + NxrShadowFace(tapRay);
            float4 tap = shadowData.transforms[tapFace] * float4(lightPosition + tapRay, 1.0);
            float3 tapClip = tap.xyz / tap.w;
            tapClip.z += options.y;
            visibility += NxrShadowTap(NXR_SHADOW_ARGUMENTS tapFace, tapClip, float2(0.0), false);
        } else {
            offset.y = NXR_SHADOW_OFFSET_Y(offset.y);
            visibility += NxrShadowTap(NXR_SHADOW_ARGUMENTS face, clip, offset, false);
        }
    }
    return mix(1.0, visibility * 0.2, strength);
}
#define NXR_RECEIVE_SHADOWS true
#define NXR_SHADOW_MATERIAL_TOP_DOWN
#endif

#ifndef NXR_SHADOW_MATERIAL_PARAMETERS
#define NXR_SHADOW_MATERIAL_PARAMETERS
#define NXR_SHADOW_MATERIAL_ARGUMENTS
#endif

/**
 * @brief Combine the scene's shadow coverage with the receiver's color and opacity.
 * @param raster Fragment position for fog and stable shadow taps.
 * @param position Receiver position in world space.
 * @param normal Oriented world normal used by the atlas normal bias.
 * @param tint Receiver color in linear light.
 * @param opacity Receiver opacity before shadow coverage.
 * @param fogDisabled Whether this material is excluded from view fog.
 * @return Premultiplied receiver color and shadow coverage.
 */
float4 NxrShadowMaterialColor(NXR_SHADOW_MATERIAL_PARAMETERS float4 raster,
                              float3 position, float3 normal, float3 tint,
                              float opacity, bool fogDisabled) {
    float visibility = 1.0;
#ifdef NXR_RECEIVE_SHADOWS
    if (NXR_RECEIVE_SHADOWS) {
        // Match the atlas filter's pixel origin before taking any per-light samples.
        float2 pixel = raster.xy;
#ifdef NXR_SHADOW_MATERIAL_TOP_DOWN
        pixel.y = shadowData.raster.x - pixel.y;
#endif
        int count = min(int(lighting.camera.w), NXR_MAX_LIGHTS);
        for (int index = 0; index < count; ++index) {
            visibility *= NxrShadowVisibility(NXR_SHADOW_ARGUMENTS index, position, normal,
                                              lighting.lights[index].xyz, pixel);
        }
    }
#endif
    float coverage = opacity * (1.0 - visibility);
    float fog = NxrFogVisibility(raster, lighting.raster.fog, fogDisabled);
    return NxrFogged(float4(tint * coverage, coverage), lighting.raster.fog, fog);
}

#ifndef NXR_BASE_ALPHA_PARAMETERS
#define NXR_BASE_ALPHA_PARAMETERS
#define NXR_BASE_ALPHA_ARGUMENTS
#endif

/**
 * @brief Check depth coverage before writing any color or depth.
 * @param uv Base map coordinates.
 * @param alphaUv Independent alpha map coordinates.
 * @param maps Packed mask indicating which textures are bound.
 * @param opacity Uniform opacity in basic mode, or one in the packed modes.
 * @param cutoff Minimum accepted coverage. Zero disables the map test.
 * @return True when the sample should be recorded.
 */
bool NxrDepthMaterialCovers(NXR_BASE_ALPHA_PARAMETERS float2 uv, float2 alphaUv,
                            int maps, float opacity, float cutoff) {
    // Maps influence the depth silhouette only when alpha testing is active.
    if (cutoff <= 0.0) {
        return true;
    }
    float coverage = opacity;
    if ((maps & 1) != 0) {
        coverage *= NXR_SAMPLE(baseMap, uv).a;
    }
    if ((maps & 8) != 0) {
        coverage *= NXR_SAMPLE(aoMap, alphaUv).g;
    }
    return coverage >= cutoff;
}

/**
 * @brief Encode projected depth using base-256 digits or inverted grayscale.
 * @param clipZW Perspective-correct clip coordinates in the renderer's zero-to-one convention.
 * @param packing Output layout in DepthPacking order.
 * @param opacity Coverage used only by the grayscale preview.
 * @return Premultiplied grayscale or a channel payload in the packed modes.
 */
float4 NxrDepthMaterialColor(float2 clipZW, int packing, float opacity) {
    float depth = clamp(clipZW.x / clipZW.y, 0.0, 1.0);
    if (packing == 1) {
        return float4(float3((1.0 - depth) * opacity), opacity);
    }
    // Keep both endpoints exactly representable without carrying beyond the most significant byte.
    if (depth == 0.0 || depth == 1.0) {
        return float4(depth, depth, packing == 2 ? 0.0 : depth, packing == 4 ? depth : 1.0);
    }
    if (packing == 2) {
        float digits = depth * 256.0;
        return float4(floor(digits) / 255.0, fract(digits), 0.0, 1.0);
    }

    // The final channel retains the fractional digit. Higher channels map an integer byte to UNORM.
    float digits = depth * (packing == 4 ? 16777216.0 : 65536.0);
    float low = fract(digits);
    float shifted = floor(digits) / 256.0;
    float next = fract(shifted) * (256.0 / 255.0);
    if (packing == 3) {
        return float4(floor(shifted) / 255.0, next, low, 1.0);
    }
    shifted = floor(shifted) / 256.0;
    return float4(floor(shifted) / 255.0, fract(shifted) * (256.0 / 255.0), next, low);
}

/**
 * @brief Resolve a sprite texel and convert its coverage to premultiplied color.
 * @param tint Linear sprite tint and tint alpha.
 * @param uv Base map coordinates.
 * @param alphaUv Independently transformed alpha map coordinates.
 * @param raster Fragment position used to evaluate scene fog.
 * @param fog Scene fog parameters for this view.
 * @param maps Packed presence and fog flags from the draw.
 * @param opacity Combined material and inherited opacity.
 * @param cutoff Minimum authored alpha, or zero to disable masking.
 * @param transparent Whether to preserve texture coverage for blending.
 * @param rasterCoverage Smoothing state, premultiplication and plane opacity in XYZ.
 * @return Premultiplied linear color for the current view.
 */
float4 NxrSpriteColor(NXR_BASE_ALPHA_PARAMETERS float4 tint, float2 uv, float2 alphaUv,
                      float4 raster, NxrFogData fog, int maps, float opacity, float cutoff,
                      bool transparent, float4 rasterCoverage) {
    if ((maps & 1) != 0) {
        tint *= NXR_SAMPLE(baseMap, uv);
    }
    if ((maps & 8) != 0) {
        tint.a *= NXR_SAMPLE(aoMap, alphaUv).g;
    }
    // Sampling comes first so surviving fragments use stable texture derivatives.
    float coverage = clamp(tint.a * opacity, 0.0, 1.0);
    if (rasterCoverage.x > 0.0) {
        float alpha = NxrAlphaCoverage((coverage) * rasterCoverage.z, cutoff);
        if (alpha == 0.0) {
            NXR_DISCARD();
        }
        float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
        return NxrCoverageColor(float4(tint.rgb, alpha), fog, visibility, rasterCoverage.y > 0.0);
    }
    if (NXR_ALPHA_TEST && coverage < cutoff) {
        NXR_DISCARD();
    }
    float alpha = transparent ? coverage : 1.0;
    float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
    return NxrFogged(float4(tint.rgb * alpha, alpha), fog, visibility);
}

void main() {
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        gl_FragCoord, lighting.raster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard;
    }
    const vec2 uv = texcoord;
    // The pipeline already reverses winding for mirrored transforms and culls single-sided backs.
    const float face = gl_FrontFacing ? 1.0 : -1.0;

    // These flags are uniform per draw. Missing maps evaluate to their exact white fallback.
    int materialMaps = int(material[5].w);
    float4 rasterCoverage = float4(float(alphaToCoverage), rasterMaterial.coverage.y, clipCoverage, 0.0);
    if (!nxrPbrMaterial && material[5].y < 0.0) {
        int outputMode = int(-material[5].y);
        float4 color;
        if (outputMode == 5) {
            color = NxrSpriteColor(NXR_BASE_ALPHA_ARGUMENTS material[0], uv, NXR_MAP_UV(4),
                gl_FragCoord, lighting.raster.fog, materialMaps, material[7].w, material[3].z,
                material[5].x > 0.0, rasterCoverage);
        } else if (outputMode == 6) {
            // Baked unlit shading reuses forward samplers and returns before the light loops.
            float4 base = material[0];
#ifdef NXR_VERTEX_COLORS
            base *= interpolatedColor;
#endif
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
            float hashThreshold = hashed ? NxrAlphaHashThreshold(hashPosition) : 0.0;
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
                float3 cube = NxrMaterialCube(environmentMap, ray, captured, false);
                float strength = (materialMaps & 128) != 0
                    ? NXR_SAMPLE(specularColorMap, NXR_MAP_UV(9)).r : 1.0;
                outgoing = NxrBasicCubeBlend(outgoing, cube, material[10].z, strength * material[10].x);
            }
            float visibility = NxrFogVisibility(gl_FragCoord, lighting.raster.fog,
                                                (materialMaps & 524288) != 0);
            color = NxrCoverageColor(float4(outgoing, alpha), lighting.raster.fog,
                                     visibility, blend || !alphaToCoverage);
        } else {
            float opacity = outputMode == 1 ? material[7].w : 1.0;
            if (!NxrDepthMaterialCovers(NXR_BASE_ALPHA_ARGUMENTS uv, NXR_MAP_UV(4),
                                        materialMaps, opacity, material[3].z)) {
                NXR_DISCARD();
            }
            color = NxrDepthMaterialColor(clipDepth, outputMode, opacity);
        }
#ifdef NXR_AMBIENT_GUIDES
        float3 normal = NxrNormal(worldNormal, worldPosition, face);
        float3 ambientDiffuse = float3(0.0);
        float3 diffuseResponse = float3(0.0);
        float3 specularResponse = float3(0.0);
        float roughness = 1.0;
        float coatTransmittance = 1.0;
#endif
        NXR_OUTPUT(color);
        return;
    }
    if (!nxrPbrMaterial && (materialMaps & 8388608) != 0) {
        // A shadow receiver uses the geometric normal for bias and skips surface textures.
        float3 normal = NxrNormal(worldNormal, worldPosition, face);
#ifdef NXR_AMBIENT_GUIDES
        float3 ambientDiffuse = float3(0.0);
        float3 diffuseResponse = float3(0.0);
        float3 specularResponse = float3(0.0);
        float roughness = 1.0;
        float coatTransmittance = 1.0;
#endif
        float4 color = NxrShadowMaterialColor(NXR_SHADOW_MATERIAL_ARGUMENTS gl_FragCoord,
            worldPosition, normal, material[0].rgb, material[7].w, (materialMaps & 524288) != 0);
        if (alphaToCoverage) {
            color *= clipCoverage;
        }
        NXR_OUTPUT(color);
        return;
    }
    float4 base = material[0];
    if ((materialMaps & 1) != 0) {
        base *= NXR_SAMPLE(baseMap, uv);
    }
#ifdef NXR_VERTEX_COLORS
    base *= interpolatedColor;
#endif
    bool alphaHash = rasterMaterial.coverage.z > 0.0;
    if (alphaHash) {
        float threshold = NxrAlphaHashThreshold(hashPosition);
        if (!nxrPbrMaterial && (materialMaps & 1048576) != 0) {
            // Matcap reads its alpha map in its own shading function.
            rasterCoverage.w = threshold;
        } else {
            if (!nxrPbrMaterial && (materialMaps & 8) != 0) {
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
    float3 geometricNormal = NxrNormal(flatNormal ? float3(0.0) : worldNormal, worldPosition, face);
    float3 normal = geometricNormal;
    // These branches are uniform per draw and keep unmapped surfaces sampler-free here.
    if (material[1].w == 1.0) {
        float2 surfaceUv = NXR_MAP_UV(2);
        float3 mapped = NXR_SAMPLE(surfaceMap, surfaceUv).xyz * 2.0 - 1.0;
        mapped.xy *= material[3].xy;
        normal = NxrMappedNormal(normal, worldTangent, worldBitangent, worldPosition, surfaceUv, mapped, face);
    } else if (material[1].w == 2.0) {
        float2 surfaceUv = NXR_MAP_UV(2);
        float3 mapped = NXR_SAMPLE(surfaceMap, surfaceUv).xyz * 2.0 - 1.0;
        normal = NxrUnit(NXR_TRANSFORM_NORMAL(mapped)) * face;
    } else if (material[1].w == 3.0) {
        float2 surfaceUv = NXR_MAP_UV(2);
        float height = NXR_SAMPLE(surfaceMap, surfaceUv).r;
        float2 gradient = float2(NXR_SAMPLE(surfaceMap, surfaceUv + NXR_DX(surfaceUv)).r - height,
                                 NXR_SAMPLE(surfaceMap, surfaceUv + NXR_DY(surfaceUv)).r - height);
        normal = NxrBumpedNormal(normal, worldPosition, gradient * material[4].x, face);
    }
    if (!nxrPbrMaterial && (materialMaps & 65536) != 0) {
        // MeshNormalMaterial encodes the fully mapped view-space normal without illumination.
        float3 encoded = NxrUnit((lighting.worldToView * float4(normal, 0.0)).xyz) * 0.5 + 0.5;
        float opacity = material[7].w;
#ifdef NXR_AMBIENT_GUIDES
        float3 ambientDiffuse = float3(0.0);
        float3 diffuseResponse = float3(0.0);
        float3 specularResponse = float3(0.0);
        float roughness = 1.0;
        float coatTransmittance = 1.0;
#endif
        float alpha = alphaToCoverage ? opacity * clipCoverage : opacity;
        float rgbScale = alphaToCoverage && rasterCoverage.y <= 0.0 ? 1.0 : alpha;
        NXR_OUTPUT(float4(encoded * rgbScale, alpha));
        return;
    }
    if (!nxrPbrMaterial && (materialMaps & 1048576) != 0) {
#ifdef NXR_AMBIENT_GUIDES
        // Baked shading writes depth and normals without adding a scene-lighting response.
        float3 ambientDiffuse = float3(0.0);
        float3 diffuseResponse = float3(0.0);
        float3 specularResponse = float3(0.0);
        float roughness = 1.0;
        float coatTransmittance = 1.0;
#endif
        float4 color = NxrMatcapColor(NXR_MATCAP_ARGUMENTS base, worldPosition, normal,
            NXR_MAP_UV(4), gl_FragCoord, lighting.worldToView, lighting.raster.fog, materialMaps,
            material[7].w, material[3].z, material[5].x > 0.0, rasterCoverage);
        NXR_OUTPUT(color);
        return;
    }
    float3 view = lighting.eyeDirection.w > 0.0
        ? lighting.eyeDirection.xyz : NxrUnit(lighting.camera.xyz - worldPosition);
    // Use the unperturbed tangent frame. Perturbing the normal leaves the brush direction in
    // the material's UV frame, as in the reference anisotropic GGX model.
    float anisotropy = nxrExtendedPbr ? material[49].z : 0.0;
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
#ifdef NXR_TRANSMISSION
    float transmission = standard ? material[6].x : 0.0;
    if ((materialMaps & 16) != 0) {
        transmission *= NXR_SAMPLE(transmissionMap, NXR_MAP_UV(6)).r;
    }
    transmission = NxrSaturate(transmission);
    float diffuseWeight = 1.0 - transmission;
    float opticalAlpha = 1.0;
#else
    const float diffuseWeight = 1.0;
    const float opticalAlpha = 1.0;
#endif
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
    if (!standard && !toon && cubeBlend == 0.0 && lighting.environment.x > 0.0) {
        // The final atlas band is the cosine integral divided by pi, matching Lambert response.
        float3 location = NxrEnvironmentFace(normal, lighting.environment.yz);
        indirect += base.rgb * lighting.environment.x * NxrEnvironmentSample(
            environmentMap, location, nxrEnvironmentMaxLevel, lighting.environment.w < 0.0);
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
#ifdef NXR_AMBIENT_GUIDES
    float3 ambientDiffuse = indirect;
    float3 diffuseResponse = diffuse * (classicOcclusion / nxrInvPi);
    float3 specularResponse = float3(0.0);
#endif
    float3 compensation = float3(1.0);
    float filmCoverage = 0.0;
    float3 filmFresnel = float3(0.0);
    float3 sheenColor = float3(0.0);
    float sheenStrength = 0.0;
    float sheenViewAlbedo = 0.0;
    float sheenInverseAlpha = 0.0;
    float2 sheenCurve = float2(0.0);
    float roughness = 1.0;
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
        // Match the reference normal derivative in view space before taking the maximum lane.
        float3 viewNormal = (lighting.worldToView * float4(geometricNormal, 0.0)).xyz;
        float3 derivative = max(abs(NXR_DX(viewNormal)), abs(NXR_DY(viewNormal)));
        float variance = max(max(derivative.x, derivative.y), derivative.z);
        roughness = min(max(material[2].x * channels.g, 0.045) + variance, 1.0);
#ifdef NXR_CLEARCOAT
        // Authoring flags are uniform across the draw, so map derivatives remain defined
        // even where the clearcoat coverage texture fades the layer out.
        if (nxrExtendedPbr && material[10].x > 0.0) {
            coatCoverage = material[10].x;
            if ((materialMaps & 256) != 0) {
                coatCoverage *= NXR_SAMPLE(clearcoatMap, NXR_MAP_UV(10)).r;
            }
            coatCoverage = NxrSaturate(coatCoverage);
            coatRoughness = material[10].y;
            if ((materialMaps & 512) != 0) {
                coatRoughness *= NXR_SAMPLE(clearcoatRoughnessMap, NXR_MAP_UV(11)).g;
            }
            coatRoughness = min(max(coatRoughness, 0.045) + variance, 1.0);
            if ((materialMaps & 1024) != 0) {
                float2 coatUv = NXR_MAP_UV(12);
                float3 mapped = NXR_SAMPLE(clearcoatNormalMap, coatUv).xyz * 2.0 - 1.0;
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
                float2 dfgCoat = NXR_DFG(float2(coatRoughness, coatNv));
                coatRadiance = lighting.environment.x * (0.04 * dfgCoat.x + dfgCoat.y) *
                    NxrEnvironmentRadiance(environmentMap, ray, coatRoughness, lighting.environment);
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
        if (nxrExtendedPbr && material[52].x > 0.0) {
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
        coatRadiance *= occlusion;
#endif
        float3 dielectricAlbedo = NxrAlbedo(dielectric, dielectricF90, dfg, ess);
        float3 diffuseEnergy = diffuseRoughness > 1e-7
            ? 1.0 - dielectricAlbedo : float3(1.0 - NxrMaxComponent(dielectricAlbedo));
        float3 filmSingle = float3(0.0);
        float3 filmMultiple = float3(0.0);
        if (nxrExtendedPbr && material[50].x > 0.0) {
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
        sheenColor = nxrExtendedPbr ? material[51].rgb : float3(0.0);
        if (nxrExtendedPbr && NxrMaxComponent(sheenColor) > 0.0) {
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
        indirect = ambientIrradiance * indirectDiffuse * diffuseEnergy * occlusion * diffuseWeight;
        if (sheenStrength > 0.0) {
            float3 sheenAmbient = ambientIrradiance * (nxrInvPi * sheenViewAlbedo * occlusion) * sheenColor;
            indirect = indirect * sheenEnergy + sheenAmbient;
        }
    #ifdef NXR_AMBIENT_GUIDES
        // Keep the removable diffuse and sheen response separate from direct and specular light.
        ambientDiffuse = indirect;
        float3 singleScatterResponse = filmCoverage > 0.0 ? filmSingle : f0 * dfg.x + f90 * dfg.y;
        specularResponse = singleScatterResponse * (specularOcclusion * coatTransmittance * sheenEnergy);
        diffuseResponse = indirectDiffuse *
            (coatTransmittance * diffuseEnergy * occlusion * diffuseWeight * sheenEnergy / nxrInvPi);
    #endif
        if (lighting.environment.x > 0.0) {
            float2 rotation = lighting.environment.yz;
            float3 normalFace = NxrEnvironmentFace(normal, rotation);
            float3 irradiance = NxrEnvironmentSample(
                environmentMap, normalFace, nxrEnvironmentMaxLevel, lighting.environment.w < 0.0);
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
            float3 ray = NxrUnit(mix(reflect(-view, reflectionNormal), reflectionNormal,
                                     squaredRoughness * squaredRoughness));
            ray = NxrEnvironmentBoxDirection(ray, worldPosition, lighting.environmentBoxOrigin,
                lighting.environmentBoxMinimum.xyz, lighting.environmentBoxMaximum.xyz);
            float3 radiance = NxrEnvironmentRadiance(
                environmentMap, ray, roughness, lighting.environment);
            float3 singleScatter = filmCoverage > 0.0 ? filmSingle : f0 * dfg.x + f90 * dfg.y;
            float3 multiScatter = filmCoverage > 0.0 ? filmMultiple : NxrAlbedo(f0, f90, dfg, ess) - singleScatter;
            float3 reflectedDiffuse = diffuseEnergy * indirectDiffuse / nxrInvPi;
            float skyGain = lighting.environment.x;
            float3 ambientSky = irradiance * (reflectedDiffuse * diffuseWeight * occlusion);
            float3 skyResponse = ambientSky +
                (irradiance * multiScatter + radiance * singleScatter) * specularOcclusion;
            if (sheenStrength > 0.0) {
                // The irradiance atlas stores the cosine integral divided by pi.
                float3 sheenSky = irradiance * sheenColor * (sheenViewAlbedo * occlusion);
                skyResponse = skyResponse * sheenEnergy + sheenSky;
            #ifdef NXR_AMBIENT_GUIDES
                ambientSky = ambientSky * sheenEnergy + sheenSky;
            #endif
            }
            indirect += skyGain * skyResponse;
        #ifdef NXR_AMBIENT_GUIDES
            ambientDiffuse += skyGain * ambientSky;
        #endif
        }
#ifdef NXR_TRANSMISSION
        if (transmission > 0.0) {
            // Follow the ray through the thickness map and project its exit into opaque scene color.
            float thickness = material[6].y;
            if ((materialMaps & 32) != 0) {
                thickness *= NXR_SAMPLE(thicknessMap, NXR_MAP_UV(7)).g;
            }
            float ior = material[6].z;
            float3 modelScale = material[8].xyz;
            float lodScale = log2(NXR_BACKDROP_SIZE(0).x) * roughness;
            float3 attenuation = base.rgb * (1.0 - metal);
            float4 incident = float4(0.0);
            if (nxrExtendedPbr && (materialMaps & 32768) != 0) {
                // Spectral RGB uses the authored IOR at green and the half spread on either side.
                float spread = -material[2].w;
                float3 indices = float3(max(1.0, ior - spread), ior, ior + spread);
                for (int channel = 0; channel < 3; ++channel) {
                    float index = indices[channel];
                    float3 ray = NxrVolumeRay(view, normal, index, thickness, modelScale);
                    float mip = lodScale * NxrSaturate(2.0 * index - 2.0);
                    float4 sampleColor = NxrVolumeBackdrop(
                        worldPosition, ray, lighting.worldToClip, lighting.backdropUV, mip);
                    float depth = length(ray) * material[6].w;
                    if (depth > 0.0) {
                        // Only the wavelength that exits on this ray contributes to the pixel.
                        attenuation[channel] *= pow(clamp(material[7][channel], 1e-6, 1.0), depth);
                    }
                    incident[channel] = sampleColor[channel];
                    incident.a += sampleColor.a;
                }
                // One optical coverage value represents the three refracted background footprints.
                incident.a *= 1.0 / 3.0;
            } else {
                // Ordinary glass still reads the backdrop once.
                float3 ray = NxrVolumeRay(view, normal, ior, thickness, modelScale);
                float mip = lodScale * NxrSaturate(2.0 * ior - 2.0);
                incident = NxrVolumeBackdrop(
                    worldPosition, ray, lighting.worldToClip, lighting.backdropUV, mip);
                attenuation *= NxrVolumeAbsorption(material[7].rgb, length(ray) * material[6].w);
            }
            float3 reflection = dielectric * dfg.x + dielectricF90 * dfg.y;
            indirect += (1.0 - reflection) * attenuation * incident.rgb * transmission;
            opticalAlpha -= (1.0 - incident.a) * dot(attenuation, float3(1.0 / 3.0)) * transmission;
        }
#endif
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
        NxrAddAreaLights(worldPosition, normal, view, roughness, f0, f90,
            diffuse * (diffuseWeight / nxrInvPi),
#ifdef NXR_CLEARCOAT
            coatCoverage > 0.0, coatNormal, coatRoughness, coatRadiance,
#endif
            reflected);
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
        if (coatCoverage > 0.0) {
            coatNl = NxrSaturate(dot(coatNormal, direction));
        }
#endif
        // Layers can have different normals. Retain a light that reaches either surface.
        if (max(nl, coatNl) <= 0.0 || intensity <= 0.0) {
            continue;
        }
#ifdef NXR_SHADOWS
        // The depth atlas modulates punctual light only, leaving IBL and emission untouched.
        intensity *= NxrShadowVisibility(index, worldPosition, geometricNormal, light.xyz, NXR_SHADOW_PIXEL);
#endif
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
    if (toon && masked) {
        NXR_DISCARD();
    }
    float3 emission = material[1].rgb;
    if ((materialMaps & 4) != 0) {
        emission *= NXR_SAMPLE(emissiveMap, NXR_MAP_UV(3)).rgb;
    }
    // The compositor and the Vulkan color pipeline blend in premultiplied linear color.
    // Apply the uniform fade after the cutout test so the coverage boundary stays fixed.
    float opacity = material[7].w * (material[5].x > 0.0 ? NxrSaturate(base.a) : 1.0);
    float3 outgoing = reflected + emission;
    if (cubeBlend > 0.0 && material[10].x != 0.0) {
        // Captured cubes stay in world axes. Uploaded cube faces use the loader's X flip.
        bool captured = material[10].w >= 2.0;
        float3 ray = mod(material[10].w, 2.0) > 0.0
            ? refract(-view, normal, material[10].y) : reflect(-view, normal);
        ray = float3((captured ? 1.0 : -1.0) * dot(material[6].xyz, ray), dot(material[7].xyz, ray),
                     dot(material[8].xyz, ray));
        float3 cubeColor = NxrMaterialCube(environmentMap, ray, captured, false);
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
#ifdef NXR_AMBIENT_GUIDES
        // Screen-space AO and GI only change the portion that came from lighting the surface.
        ambientDiffuse *= attenuation;
        diffuseResponse *= attenuation;
#endif
    }
#ifdef NXR_CLEARCOAT
    // Attenuate all light exiting the substrate, then add the top layer's reflection.
    outgoing = outgoing * coatTransmittance + coatCoverage * coatRadiance;
#endif
    float fogVisibility = NxrFogVisibility(gl_FragCoord, lighting.raster.fog,
                                          (materialMaps & 524288) != 0);
#ifdef NXR_AMBIENT_GUIDES
    // Any screen-lighting additions also travel through the fog in front of the surface.
    ambientDiffuse *= fogVisibility;
    diffuseResponse *= fogVisibility;
    specularResponse *= fogVisibility;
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
        NXR_OUTPUT(NxrFogged(float4(outgoing * opacity, opacity * opticalAlpha),
                            lighting.raster.fog, fogVisibility));
    }
}
