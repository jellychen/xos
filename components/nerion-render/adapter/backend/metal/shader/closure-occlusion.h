/**
 * @file closure-occlusion.h
 * @brief Integrate per-node visibility from a linear camera-depth view in Metal.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_CLOSURE_OCCLUSION_H
#define NXR_RENDER_ADAPTER_METAL_CLOSURE_OCCLUSION_H

namespace XOS::Nerion::Detail {

/**
 * @brief Metal fragment helpers used only by the textured closure interpreter.
 */
inline constexpr auto kMetalClosureOcclusion = R"msl(
/*
 * Reflect the lower hemisphere across the octahedron. Both zero components
 * must use the positive sign so that the south pole remains distinguishable.
 */
float2 NxrOcclusionFold(float2 xy) {
    return (1.0f - abs(xy.yx)) * select(float2(1.0f), float2(-1.0f), xy < 0.0f);
}

/*
 * Reserve code zero for the unperturbed shading normal. The scaled L1 norm
 * keeps large linked normal inputs finite before 9-bit quantization.
 */
float NxrPackOcclusionNormal(float3 value) {
    const float extent = max(max(abs(value.x), abs(value.y)), abs(value.z));
    if (extent == 0.0f) {
        return 262143.0f;
    }
    value /= extent;
    float2 uv = value.xy / dot(abs(value), float3(1.0f));
    if (value.z < 0.0f) {
        uv = NxrOcclusionFold(uv);
    }
    const float2 cell = round(uv * 255.0f) + 255.0f;
    return 1.0f + cell.x + 512.0f * cell.y;
}

/*
 * Rebuild the unit world-space normal after the caller handles both sentinels.
 */
float3 NxrUnpackOcclusionNormal(uint cell) {
    float2 uv = (float2(cell & 511u, cell >> 9u) - 255.0f) / 255.0f;
    const float z = 1.0f - abs(uv.x) - abs(uv.y);
    if (z < 0.0f) {
        uv = NxrOcclusionFold(uv);
    }
    return NxrUnit(float3(uv, z));
}

/*
 * Point-load the little-endian RGBA8 word shared by all camera-depth
 * queries. Interpolating bytes before the bit cast would corrupt the depth.
 */
float NxrGraphDepth(texture2d<float> depths, uint2 texel) {
    const uint4 bytes = uint4(round(depths.read(texel, 0u) * 255.0f));
    return as_type<float>(bytes.x | (bytes.y << 8u) | (bytes.z << 16u) | (bytes.w << 24u));
}

/*
 * Scan one side of a slice in camera space. Positions use positive forward depth.
 * A whole texel step along the dominant axis prevents repeated reads near the hit.
 */
float NxrOcclusionCosine(texture2d<float> depths, float2 size, float2 uv, float2 scale,
                          float3 camera, bool ortho, float2 direction, float jitter,
                          float radius, uint count, bool inside) {
    const float2 plane = direction / (ortho ? 1.0f : camera.z);
    const float2 pixels = abs(plane * scale * size);
    const float density = max(pixels.x, pixels.y);
    /*
     * Clip the projected ray to the visible rectangle before converting
     * its length to texels. Directions parallel to an edge impose no limit.
     */
    const float2 uvRay = plane * scale;
    const float2 edge = select(uv, 1.0f - uv, uvRay > 0.0f);
    const float2 reach = select(float2(radius), edge / max(abs(uvRay), float2(1e-20f)),
                                abs(uvRay) > 1e-20f);
    const float limit = min(radius, min(reach.x, reach.y)) * density - 1.0f;
    float horizon = inside ? 1.0f : -1.0f;
    if (limit <= 2.0f) {
        return horizon;
    }

    /*
     * Keep lateral displacements relative to the receiver. Subtracting two
     * reconstructed positions loses precision for narrow perspective views.
     */
    const float2 delta = plane / density;
    const float2 slope = ortho ? float2(0.0f) : camera.xy / camera.z;
    const float3 eye = ortho ? float3(0, 0, 1) : NxrUnit(float3(-camera.xy, camera.z));
    float time = 0.0f;
    for (uint i = 0u; i < count && time < limit; ++i) {
        if (inside) {
            /*
             * Place one midpoint per equal-area annulus. Stable radii avoid
             * flickering silhouettes without temporal history.
             */
            time = max(1.0f, sqrt((float(i) + 0.5f) / float(count)) * limit);
        } else {
            const float u = (float(i) + jitter) / float(count);
            time = 1.0f + float(i) + u * u * limit;
        }
        const float2 step = time * delta;
        const uint2 texel = uint2(min(saturate(uv + step * scale) * size, size - 1.0f));

        const float depth = NxrGraphDepth(depths, texel);
        if (depth == 0.f) {
            if (inside) {
                /*
                 * A missing surface gives no exact back horizon. Approximate
                 * three-quarter coverage while retaining a deeper valid hit.
                 */
                return min(horizon, -0.8660254f);
            }
            continue;
        }
        const float z = depth * (inside ? 0.999999523162842f : 1.000000476837158f);
        const float3 ray = float3(step * (ortho ? 1.0f : z) + slope * (z - camera.z),
                                  camera.z - z);
        const float squared = dot(ray, ray);
        const float cosine = dot(eye, ray) * rsqrt(max(squared, 1e-30f));
        if (inside) {
            horizon = min(horizon, cosine);
        } else {
            const float falloff = saturate(squared / (radius * radius));
            horizon += max(0.0f, cosine - horizon) * (1.0f - falloff);
        }
    }
    return clamp(horizon, -1.0f, 1.0f);
}

/*
 * Integrate the cosine-weighted arc in the plane spanned by the view and
 * a rotated screen direction. Clip against both smooth and triangle normals.
 */
float NxrOcclusionArc(float2 cosine, float3 along, float3 eye, float3 normal,
                       float3 geometric, bool inside) {
    const float3 tangent = NxrUnit(along - eye * dot(along, eye));
    const float2 n = float2(dot(normal, tangent), dot(normal, eye));
    const float2 g = float2(dot(geometric, tangent), dot(geometric, eye));
    const float projected = length(n);
    const float2 unit = n / max(projected, 1e-20f);
    const float facing = saturate(unit.y);
    const float a = sign(n.x) * acos(facing);
    const float b = sign(g.x) * acos(saturate(g.y / max(length(g), 1e-20f)));
    const float2 side = float2(1.0f, -1.0f);
    const float2 bias = float2(1.52079632679f);
    const float2 bound = inside ? max(a * side, b * side) : min(a * side, b * side);
    const float2 angles = acos(cosine);
    const float2 h = side * (inside ? max(angles, bias + bound) : min(angles, bias + bound));
    const float2 integral = facing + 2.0f * h * unit.x - cos(2.0f * h - a);
    return projected * (integral.x + integral.y) * 0.25f;
}

/*
 * The projection sign encodes orthographic views. Its vertical scale also
 * accounts for top-down rows. Rotate all slices together per depth texel.
 */
float NxrClosureVisibility(texture2d<float> depths, constant float4* projection, float3 camera,
                           NxrGeometryFrame hit, float radius, uint options) {
    const uint code = options & 262143u;
    if (code == 262143u || radius <= 0.0f) {
        return 1.0f;
    }
    const uint samples = 1u + ((options >> 18u) & 31u);
    const bool inside = (options & 8388608u) != 0u;
    /*
     * Inside searches trade radial steps for more azimuths at approximately
     * the same texture budget. Keep the minimum request at four directions.
     */
    const bool wide = inside && samples >= 2u;
    const uint count = wide ? (samples + 1u) / 2u : samples;
    const uint slices = wide ? 4u : 2u;
    const float3 normal = code == 0u ? hit.vectors[1] : NxrUnpackOcclusionNormal(code - 1u);
    const bool ortho = projection[0].x < 0.0f;
    const float2 scale = float2(abs(projection[0].x), projection[1].y);
    const float2 size = float2(depths.get_width(), depths.get_height());
    const float divisor = ortho ? 1.0f : camera.z;
    const float2 density = abs(scale * size) / divisor;
    const float baseline = 0.5f + 0.5f * dot(normal, hit.vectors[2]);
    /*
     * Even the longest projected direction cannot cross the three-pixel
     * self-occlusion threshold. Avoid all four searches and angular integrals.
     */
    if (radius * max(density.x, density.y) <= 3.0f) {
        return baseline;
    }
    const float2 offset = float2(projection[0].z, projection[1].z);
    const float2 uv = offset + scale * camera.xy / divisor;
    const float seed = dot(floor(uv * size), float2(0.06711056f, 0.00583715f));
    const float jitter = fract(52.9829189f * fract(seed));
    const float rotation = fract(jitter + 0.37f) * 1.57079632679f;
    float2 direction = float2(cos(rotation), sin(rotation));
    float result = 0.0f;
    bool empty = true;
    const bool frontal = all(normal == hit.vectors[3]) && all(hit.vectors[2] == hit.vectors[3]);
    for (uint slice = 0u; slice < slices; ++slice) {
        float2 h;
        h.x = NxrOcclusionCosine(depths, size, uv, scale, camera, ortho, direction, jitter,
                                 radius, count, inside);
        h.y = NxrOcclusionCosine(depths, size, uv, scale, camera, ortho, -direction, jitter,
                                 radius, count, inside);
        empty = empty && all(h == (inside ? 1.0f : -1.0f));
        if (frontal) {
            /*
             * Both normal angles vanish. Clip the cosines directly at sin(0.05)
             * and apply the double-angle identity to the remaining integral.
             */
            const float2 cap = float2(0.04997916927f);
            const float2 clipped = inside ? min(h, cap) : max(h, cap);
            result += 1.0f - 0.5f * dot(clipped, clipped);
        } else {
            result += NxrOcclusionArc(h, hit.screenAxes * direction, hit.vectors[3],
                                       normal, hit.vectors[2], inside);
        }
        const float2 perpendicular = float2(-direction.y, direction.x);
        direction = wide ? (direction + perpendicular) * 0.70710678118f : perpendicular;
    }
    return empty ? baseline : result / float(slices);
}
)msl";

}  // namespace XOS::Nerion::Detail

#endif
