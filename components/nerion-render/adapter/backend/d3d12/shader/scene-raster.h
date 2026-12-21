/**
 * @file scene-raster.h
 * @brief D3D12 camera clipping and atmospheric attenuation for scene fragments.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_SCENE_RASTER_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_SCENE_RASTER_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Match SceneLighting layout and share its raster prefix across mesh shader entry points.
 */
inline constexpr char kSceneRasterShader[] = R"hlsl(
cbuffer LightView : register(b2) {
    float4 fogColor;
    float4 fogRange;
    float4 fogDepth;
    float4 clipViewport;
    float4 clipOffset;
    float4 clipPlanes[8];
    float4 camera;
    float4 ambient;
    float4 environment;
    float4 lights[64];
    float4 energy[64];
    float4 cones[64];
    float4 decay[16];
    column_major float4x4 worldToClip;
    float4 backdrop;
    float4 eyeDirection;
    column_major float4x4 worldToView;
    float4 gradient[3];
    float4 curvature[5];
    float4 captureOrigin;
    float4 captureLow;
    float4 captureHigh;
    float4 refractionMin[3];
    float4 refractionMax[3];
    float4 lineProjection;
    /*
     * XY describes the environment atlas. ZW describes the opaque capture before filtering.
     */
    float4 imageExtents;
};

cbuffer RasterMaterial : register(b4) {
    float4 baseUvX;
    float4 baseUvY;
    float4 rasterCoverage;
    float4 localClipViewport;
    float4 localClipOffset;
    float4 localClipPlanes[8];
#ifdef NXR_RENDER_SCALE_BLEND_SOURCE
    float4 blendSourceScale;
#endif
};

/*
 * Mixed RGB constants reserve the hardware factor for the stored color. Scale the
 * fragment term after all shading and leave its alpha intact for the output merger.
 */
float4 ScaleBlendSource(float4 color) {
#ifdef NXR_RENDER_SCALE_BLEND_SOURCE
    color.rgb = (blendSourceScale.w > 0.0 ? saturate(color.rgb) : color.rgb)
        * blendSourceScale.rgb;
#endif
    return color;
}

#ifdef NXR_RENDER_ALPHA_COVERAGE
static const bool kAlphaToCoverage = true;
#else
static const bool kAlphaToCoverage = false;
#endif

/*
 * World clip planes are all union planes. Their count lives in Z. A negative
 * W in the D3D12 view block encodes the height of a bottom-up MSAA surface.
 * Local material clipping keeps its independent intersection count.
 */
float RasterYSign() {
    return clipViewport.w < 0.0 ? -1.0 : 1.0;
}

float4 ViewPosition(float4 position) {
    if (clipViewport.w < 0.0) {
        position.y = -clipViewport.w - position.y;
    }
    return position;
}

float4 ClipPosition(float4 position, float4 viewport, float4 offset) {
    /*
     * Match Metal's fused viewport transform. Separately rounding the product changes
     * the sign of a plane evaluation when a cut crosses a pixel center exactly.
     */
    const float2 ndc = mad(ViewPosition(position).xy-offset.xy,viewport.xy,-1.0);
    return float4(ndc.x,-ndc.y,position.z,1.0);
}

void ClipMaterial(float4 samplePoint) {
    const int unionCount = int(localClipViewport.w);
    const int planeCount = int(localClipViewport.z);
    for (int i = 0; i < unionCount; ++i) {
        clip(dot(localClipPlanes[i],samplePoint));
    }
    if (unionCount < planeCount) {
        /*
         * Intersection cuts remove an intersection of outside half-spaces. Any plane
         * containing the fragment therefore keeps it visible.
         */
        float maximum = -3.0e38;
        for (int i = unionCount; i < planeCount; ++i) {
            maximum = max(maximum,dot(localClipPlanes[i],samplePoint));
        }
        clip(maximum);
    }
}

void ClipSceneProjected(float4 samplePoint) {
    for (int i = 0; i < int(clipViewport.z); ++i) {
        clip(dot(clipPlanes[i],samplePoint));
    }
    /*
     * The camera's planes include its sample jitter. Material planes are shared
     * across samples, so recover the original coordinates for that second test.
     */
    samplePoint.xy -= clipOffset.zw * samplePoint.w;
    ClipMaterial(samplePoint);
}

void ClipSceneMesh(float4 position) {
    /*
     * Planes are preprojected by the shared planner. D3D12 supplies top-down XY and
     * zero-to-one depth, so the half-space test needs only the inverse viewport.
     */
    if (clipViewport.z > 0 || localClipViewport.z > 0) {
        ClipSceneProjected(ClipPosition(position,clipViewport,clipOffset));
    }
}

/*
 * Integrate the plane across a pixel at the fragment's raster depth.
 * The projected XY gradient remains valid for helper lanes outside
 * thin triangles, where depth derivatives can be discontinuous.
 */
float ScenePlaneCoverage(float4 plane, float4 samplePoint) {
    const float distance = dot(plane, samplePoint);
    const float halfWidth = 0.5 * dot(abs(plane.xy), clipViewport.xy);
    return halfWidth > 0.0 ? smoothstep(-halfWidth, halfWidth, distance)
                           : float(distance >= 0.0);
}

/*
 * Apply local and camera clipping identically to the mesh and wide-line passes.
 * Normalized device coordinates match the pixel scale in clipViewport.
 */
float SceneClipCoverage(float4 position) {
    if (clipViewport.z == 0.0 && localClipViewport.z == 0.0) {
        return 1.0;
    }
    if (!kAlphaToCoverage) {
        ClipSceneProjected(ClipPosition(position, clipViewport, clipOffset));
        return 1.0;
    }

    float4 samplePoint = ClipPosition(position, clipViewport, clipOffset);
    float retained = 1.0;
    for (int i = 0; i < int(clipViewport.z); ++i) {
        retained *= ScenePlaneCoverage(clipPlanes[i], samplePoint);
    }
    samplePoint.xy -= clipOffset.zw * samplePoint.w;
    const int intersection = int(localClipViewport.w);
    const int planeCount = int(localClipViewport.z);
    for (int j = 0; j < intersection; ++j) {
        retained *= ScenePlaneCoverage(localClipPlanes[j], samplePoint);
    }
    /*
     * The intersecting cuts keep a fragment when any plane covers it.
     */
    if (intersection < planeCount) {
        float removed = 1.0;
        for (int k = intersection; k < planeCount; ++k) {
            removed *= 1.0 - ScenePlaneCoverage(localClipPlanes[k], samplePoint);
        }
        retained *= 1.0 - removed;
    }
    clip(retained > 0.0 ? 1.0 : -1.0);
    return retained;
}

/*
 * Resolve a positive alpha cutoff using the measured footprint of the source.
 */
float ResolveAlphaCoverage(float alpha, float cutoff, float width) {
    return width > 0.0 ? smoothstep(cutoff, cutoff + width, alpha) : float(alpha >= cutoff);
}

/*
 * A material without an alpha cutoff passes its authored scalar alpha to MSAA.
 */
float AlphaCoverage(float alpha, float cutoff) {
    if (cutoff <= 0.0) {
        return saturate(alpha);
    }
    return ResolveAlphaCoverage(alpha, cutoff, fwidth(alpha));
}

#ifdef NXR_RENDER_ALPHA_HASH
/*
 * Match the Metal and Three.js grid. Contracting the phase multiplies changes
 * the hash, so keep its intermediate arithmetic separate.
 */
float AlphaGridNoise(float x, float y) {
    precise float phase = x * 17.0 + y * 0.1;
    precise float envelopePhase = y * 13.0 + x;
    precise float noise = 10000.0 * sin(phase) * (0.1 + abs(sin(envelopePhase)));
    return frac(noise);
}

/*
 * Mix two adjacent object-space grids, then remap the weighted noise to a
 * uniform distribution so retained density stays proportional to opacity.
 */
float AlphaHashThreshold(float3 localPosition) {
    const float footprint = max(length(ddx(localPosition)), length(ddy(localPosition)));
    const float level = log2(20.0 / max(footprint, 1e-12));
    const float spacing = exp2(floor(level));
    const float blend = frac(level);
    const float3 lowerCell = floor(localPosition * spacing);
    const float3 upperCell = floor(localPosition * (2.0 * spacing));
    const float lower = AlphaGridNoise(AlphaGridNoise(lowerCell.x, lowerCell.y), lowerCell.z);
    const float upper = AlphaGridNoise(AlphaGridNoise(upperCell.x, upperCell.y), upperCell.z);
    const float noise = (1.0 - blend) * lower + blend * upper;
    const float tail = min(blend, 1.0 - blend);
    const float edge = min(noise, 1.0 - noise);
    const float probability = edge < tail
        ? edge * edge / (2.0 * tail * (1.0 - tail))
        : (edge - 0.5 * tail) / (1.0 - tail);
    return clamp(noise > 0.5 ? 1.0 - probability : probability, 1e-6, 1.0);
}
#endif

void ClipShadowMesh(float4 position) {
    if (localClipViewport.z > 0) {
        ClipMaterial(ClipPosition(position,localClipViewport,localClipOffset));
    }
}

float SceneFogVisibility(float4 position, float eyeDepth, bool disabled) {
    if (disabled || fogColor.w <= 0.0) {
        return 1.0;
    }

    /*
     * For orthographic cameras homogeneous W is constant. Reconstruct eye depth from
     * the supplied affine equation, which also accounts for an oblique projection.
     * A negative viewport height marks display-encoded color during MSAA resolve.
     */
    const float height = fogRange.w < 0.0 ? -fogRange.w-1.0 : fogRange.w;
    const float depth = height > 0.0 ? dot(fogDepth,float4(ViewPosition(position).xyz,1.0)) : eyeDepth;
    const float density = fogRange.z*depth;
    return fogColor.w == 2.0 ? exp(-density*density)
        : 1.0-smoothstep(fogRange.x,fogRange.y,depth);
}

float4 ApplySceneFog(float4 color, float4 position, float eyeDepth, bool disabled) {
    if (disabled || fogColor.w <= 0.0) {
        return color;
    }
    const float visibility = SceneFogVisibility(position, eyeDepth, disabled);
    return float4(lerp(fogColor.rgb*color.a,color.rgb,visibility),color.a);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
