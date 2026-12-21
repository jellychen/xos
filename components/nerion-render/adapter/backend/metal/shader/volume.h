/**
 * @file volume.h
 * @brief Depth-correct ray marching for opaque scalar grids on Metal.
 */

#ifndef NXR_RENDER_METAL_SHADER_VOLUME_H
#define NXR_RENDER_METAL_SHADER_VOLUME_H

namespace XOS::Nerion::Detail {

/**
 * @brief Generate a conservative screen rectangle for each placement and trace to its first hit.
 */
inline constexpr auto metalVolume = R"msl(
struct NxrVolumeControls {
    /*
     * Camera transform, inverse and ray derivative in node space.
     */
    float4x4 forward, inverse, direction;
    /*
     * Grid offset, physical extent, pixel scale and transfer bounds.
     */
    float4 offset, span, raster;
    /*
     * Classification mode, step count, interpolation and refinement.
     */
    uint4 settings;
};

struct NxrVolumeVertex {
    float4 position [[position]];
    uint placement [[flat]];
};

struct NxrVolumeResult {
    float4 color [[color(0)]];
    float depth [[depth(any)]];
};

/*
 * A box crossing the eye plane has no finite projected rectangle. Let
 * the slab test clip those rays so a camera can also enter a volume.
 */
vertex NxrVolumeVertex VolumeVertex(
    uint vertexId [[vertex_id]], uint id [[instance_id]],
    constant NxrVolumeControls& camera [[buffer(12)]],
    device const float4x4* placements [[buffer(18)]]) {
    float4x4 box = camera.forward * placements[2 * id];
    /*
     * Cull in homogeneous coordinates before expanding eye-plane boxes.
     * Most straddlers in a large batch lie outside a side plane.
     */
    float4 extent = abs(box[0]) + abs(box[1]) + abs(box[2]);
    float4 center = box[3] * 2.0 + box[0] + box[1] + box[2];
    if (any(abs(center.xy) - extent.xy > center.w + extent.w) ||
        center.z + extent.z < 0.0 || center.z - extent.z > center.w + extent.w) {
        return {float4(2, 2, 0, 1), id};
    }
    float2 lo = float2(1.0), hi = float2(-1.0);
    float nearW = INFINITY, farW = -INFINITY;
    for (uint i = 0; i < 8; ++i) {
        float4 p = box * float4(i & 1u, (i >> 1u) & 1u, i >> 2u, 1.0);
        nearW = min(nearW, p.w);
        farW = max(farW, p.w);
        float2 xy = p.xy / max(p.w, 1e-20f);
        lo = min(lo, xy);
        hi = max(hi, xy);
    }
    if (farW <= 0.0) {
        return {float4(2, 2, 0, 1), id};
    }
    float2 corner = float2(vertexId & 1u, vertexId >> 1u);
    /*
     * Bound the dispatch by whole pixels. The slab test defines coverage,
     * so an MSAA sample outside the strip must not darken an accepted ray
     * compared with a later fullscreen resolve of its stored hit.
     */
    float2 pitch = abs(camera.raster.xy);
    float2 lower = floor((lo + 1.0) / pitch);
    float2 upper = ceil((hi + 1.0) / pitch);
    float2 xy = nearW <= 0.0 ? 2.0 * corner - 1.0 : mix(lower, upper, corner) * pitch - 1.0;
    return {float4(clamp(xy, -1.0, 1.0), 0, 1), id};
}

/*
 * Explicit LOD keeps implicit derivatives out of nonuniform loops.
 * Normalized sampler coordinates include the half-voxel center offset.
 */
float NxrVolumeSample(texture3d<float> field, float3 p, bool interpolate) {
    constexpr sampler smoothFilter(address::clamp_to_edge, filter::linear);
    constexpr sampler pointFilter(address::clamp_to_edge, filter::nearest);
    return interpolate ? field.sample(smoothFilter, p, level(0)).x
                       : field.sample(pointFilter, p, level(0)).x;
}

/*
 * Make classification and filtering compile-time constants for common
 * fields. Small instances then skip all transfer and gradient machinery.
 */
template<int Class, int Filter>
NxrVolumeResult TraceVolume(
    NxrVolumeVertex in,
    constant NxrVolumeControls& camera,
    constant NxrSceneRaster& scene,
    constant NxrRasterMaterial& material,
    device const float4x4* placements,
    texture3d<float> field, texture2d<float> ramp) {
    float2 xy = in.position.xy * camera.raster.xy + float2(-1, 1);
    float4 screen = float4(xy, 0, 1);
    float4x4 local = placements[2 * in.placement + 1];
    float4 h = local * (camera.inverse * screen);
    float3 origin = h.xyz / h.w;
    float3 ray = (local * (camera.direction * screen)).xyz;
    /*
     * Parallel axes contribute an unbounded interval when inside the box.
     * Avoid zero times infinity at voxel-aligned camera positions.
     */
    bool3 parallel = ray == 0.0;
    if (any(parallel & ((origin < 0.0) | (origin > 1.0)))) {
        discard_fragment();
    }
    float3 reciprocal = 1.0 / select(ray, float3(1.0), parallel);
    float3 a = -origin * reciprocal, b = (1.0 - origin) * reciprocal;
    float3 lower = select(min(a, b), float3(-INFINITY), parallel);
    float3 upper = select(max(a, b), float3(INFINITY), parallel);
    float entry = max(max(lower.x, lower.y), max(lower.z, 0.0));
    float exitTime = min(min(upper.x, upper.y), upper.z);
    if (exitTime <= entry) {
        discard_fragment();
    }
    float3 start = origin + ray * entry;
    float3 segment = (origin + ray * exitTime) - start;
    float3 size = float3(field.get_width(), field.get_height(), field.get_depth());
    uint mode = Class < 0 ? camera.settings.x : uint(Class);
    uint steps = camera.settings.y;
    if (!steps) {
        steps = uint(clamp(length(segment * size) + 0.5, 1.0, 4096.0));
    }
    bool interpolate = Filter < 0 ? camera.settings.z != 0 : Filter != 0;
    bool refine = camera.settings.w != 0;
    float limit = camera.offset.w;
    float3 offset = camera.offset.xyz;
    float3 delta = segment / float(steps);
    float3 hit = start;
    float density = -INFINITY;
    bool found = false;
    uint layer = 0;

    /*
     * A peak projection needs the entire segment. For first-hit surfaces
     * stop immediately after the crossing, including entry-face samples.
     */
    /*
     * Group adjacent trilinear requests before the threshold branch. All
     * four use the original step indices and a short final group cannot hit
     * beyond the interval. Nearest lookups on tiny instances stay scalar.
     */
    constexpr uint batch = Filter == 1 ? 4u : 1u;
    for (uint first = 0; first < steps; first += batch) {
        float values[batch];
        for (uint j = 0; j < batch; ++j) {
            float3 p = start + float(first + j) * delta;
            values[j] = NxrVolumeSample(field, p + offset, interpolate);
        }
        for (uint k = 0; k < batch && first + k < steps; ++k) {
            uint i = first + k;
            float3 p = start + float(i) * delta;
            float value = values[k];
            if (mode == 3) {
                if (value > density) {
                    density = value;
                    hit = p;
                    found = true;
                }
                continue;
            }
            if (mode == 2 && refine) {
                if (value <= limit - 0.02 * (camera.raster.w - camera.raster.z)) {
                    continue;
                }
                for (int j = -2; j < 2; ++j) {
                    hit = p + (float(j) * 0.25) * delta;
                    density = NxrVolumeSample(field, hit + offset, interpolate);
                    if (density > limit) {
                        layer = 4 * i + uint(j + 2);
                        found = true;
                        break;
                    }
                }
                if (found) {
                    break;
                }
                continue;
            }
            if (value <= limit) {
                continue;
            }
            found = true;
            hit = p;
            density = value;
            if (refine && i > 0) {
                float3 before = p - delta;
                for (int j = 0; j < 4; ++j) {
                    float3 mid = (before + hit) * 0.5;
                    if (NxrVolumeSample(field, mid + offset, interpolate) > limit) {
                        hit = mid;
                    } else {
                        before = mid;
                    }
                }
            }
            break;
        }
        if (mode != 3 && found) {
            break;
        }
    }
    float4 clip = camera.forward * (placements[2 * in.placement] * float4(hit, 1));
    float z = clip.z / clip.w;
    if (!found || clip.w <= 0 || z < 0 || z > 1 ||
        NxrCameraClipPosition(clip, scene.clipping, material.clipping)) {
        discard_fragment();
    }

    /*
     * Use the scalar gradient for lighting, with a unit face normal at
     * the support boundary. Position mode needs no neighbor samples.
     */
    float3 normal = float3(0);
    float3 coord = hit + offset;
    if (mode == 0 || mode == 2) {
        for (int axis = 0; axis < 3; ++axis) {
            if (mode == 0 && (coord[axis] < 0.0001 || coord[axis] > 0.9999)) {
                normal = float3(0);
                normal[axis] = coord[axis] < 0.5 ? 1.0 : -1.0;
                break;
            }
            float3 shift = float3(0);
            shift[axis] = mode == 0 ? 0.01 : 1.5 / size[axis];
            float left = NxrVolumeSample(field, coord - shift, interpolate);
            float right = NxrVolumeSample(field, coord + shift, interpolate);
            normal[axis] = left - right;
            density = max(density, max(left, right));
        }
        normal /= max(length(normal), 1e-12f);
    }
    float3 rgb = mode == 1 ? saturate(hit * 2.0 - 1.0)
                          : saturate(normal * 0.5 + hit * 1.5 - 0.5);
    if (mode >= 2) {
        float t = saturate((density - camera.raster.z) / (camera.raster.w - camera.raster.z));
        rgb = float3(t);
        if (camera.span.w > 0) {
            constexpr sampler transfer(address::clamp_to_edge, filter::linear, mip_filter::linear);
            float last = camera.span.w - 1.0;
            float2 footprint = abs(float2(dfdx(t), dfdy(t)));
            float2 layers = float2(dfdx(float(layer)), dfdy(float(layer)));
            footprint = select(footprint, float2(t), layers != 0.0);
            float lod = log2(max(1.0, max(footprint.x, footprint.y) * last));
            float u = (t * last + 0.5) / camera.span.w;
            rgb = ramp.sample(transfer, float2(u, 0.5), level(lod)).rgb;
        }
        if (mode == 2) {
            rgb *= abs(dot(normal, normalize(segment * camera.span.xyz)));
        }
    }
    float4 raster = float4(in.position.xy, z, 1.0 / clip.w);
    float visibility = NxrFogVisibility(raster, scene.fog, false);
    return {NxrFogged(float4(rgb, 1.0), scene.fog, visibility), z};
}
#define NXR_RENDER_VOLUME_STAGE(name, kind, interpolation) \
fragment NxrVolumeResult name( \
    NxrVolumeVertex in [[stage_in]], \
    constant NxrVolumeControls& camera [[buffer(0)]], \
    constant NxrSceneRaster& scene [[buffer(4)]], \
    constant NxrRasterMaterial& material [[buffer(5)]], \
    device const float4x4* placements [[buffer(12)]], \
    texture3d<float> field [[texture(0)]], texture2d<float> ramp [[texture(1)]]) { \
    return TraceVolume<kind, interpolation>(in, camera, scene, material, placements, field, ramp); \
}

NXR_RENDER_VOLUME_STAGE(VolumeFragment, -1, -1)
NXR_RENDER_VOLUME_STAGE(VolumeGradient, 0, 1)
NXR_RENDER_VOLUME_STAGE(VolumePosition, 1, 0)
NXR_RENDER_VOLUME_STAGE(VolumeSurface, 2, 1)
#undef NXR_RENDER_VOLUME_STAGE

/*
 * Read exactly one previously traced texel at the same raster coordinate.
 * Misses leave both the active scene color and depth untouched.
 */
fragment NxrVolumeResult VolumeResolve(
    Varying in [[stage_in]], texture2d<float, access::read> color [[texture(0)]],
    depth2d<float, access::read> depth [[texture(1)]]) {
    uint2 xy = uint2(in.position.xy);
    float4 sampleColor = color.read(xy);
    if (sampleColor.a == 0) {
        discard_fragment();
    }
    return {sampleColor, depth.read(xy)};
}
)msl";

}  // namespace XOS::Nerion::Detail

#endif
