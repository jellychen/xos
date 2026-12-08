/**
 * @file scene-raster-uniforms.h
 * @brief Common View data consumed by lit and unlit scene fragment shaders.
 */

#ifndef NXR_ADAPTER_SCENE_RASTER_UNIFORMS_H
#define NXR_ADAPTER_SCENE_RASTER_UNIFORMS_H

#include "fog-uniforms.h"
#include "raster-clipping.h"

namespace XOS::Nerion::Detail {

/**
 * @brief The shared prefix of SceneLighting read by camera fragment shaders.
 */
struct alignas(16) SceneRasterUniforms {
    /**
     * @brief Atmospheric attenuation and depth reconstruction.
     */
    FogUniforms fog_{};

    /**
     * @brief World half-spaces projected into the current camera's clip volume.
     */
    RasterClipping clipping_{};
};

static_assert(sizeof(SceneRasterUniforms) == sizeof(FogUniforms) + sizeof(RasterClipping));

/**
 * @brief Declare the native view prefix and test world planes using homogeneous raster depth.
 */
inline constexpr auto sceneRasterShading = R"shader(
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
)shader";

}  // namespace XOS::Nerion::Detail
#endif
