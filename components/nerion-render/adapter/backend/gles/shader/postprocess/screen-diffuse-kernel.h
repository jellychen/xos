/**
 * @file screen-diffuse-kernel.h
 * @brief GLES screen diffuse kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_POSTPROCESS_SCREEN_DIFFUSE_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_POSTPROCESS_SCREEN_DIFFUSE_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Gather, filter and resolve diffuse light.
 */
inline constexpr auto kGlesScreenDiffuse = R"glsl(
#ifndef NXR_RENDER_GI_ENTRY
#define NXR_RENDER_GI_ENTRY void main()
#define NXR_RENDER_GI_RETURN(color) { outputColor = (color); return; }
#define NXR_RENDER_GI_CELL(extent) ViewCell(extent)
#define NXR_RENDER_GI_XFORM(matrix, position) ((matrix) * (position))
#define NXR_RENDER_GI_EXTENT textureSize(normalImage, 0)
#define NXR_RENDER_GI_INPUT_EXTENT textureSize(inputImage, 0)
#define NXR_RENDER_GI_OUTSIDE(q, size) (any(lessThan(q, ivec2(0, 0))) || any(greaterThanEqual(q, size)))
#endif
#ifndef NXR_RENDER_GI_LOOP
#define NXR_RENDER_GI_LOOP
#endif

vec3 Unit(vec3 v) {
    float lengthSquared = dot(v, v);
    return lengthSquared > 1e-20 ? v * inversesqrt(lengthSquared) : vec3(0.0, 0.0, 0.0);
}

ivec2 NativePixel(ivec2 p, ivec2 extent) {
    return ivec2(p.x, extent.y - 1 - p.y);
}

// Work in top-down View coordinates on both APIs, including the deterministic ray rotation.
#ifndef NXR_RENDER_GI_NATIVE_PIXEL
ivec2 ViewCell(ivec2 extent) {
    return NativePixel(ivec2(gl_FragCoord.xy), extent);
}
#endif

ivec2 GuidePixel(ivec2 p, ivec2 size, int stride) {
    return min(p * stride + stride / 2, size - 1);
}

float ReadDepth(ivec2 p, ivec2 extent) {
    return texelFetch(depthImage, NativePixel(p, extent), 0).r;
}

vec4 ReadNormal(ivec2 p, ivec2 extent) {
    return texelFetch(normalImage, NativePixel(p, extent), 0);
}

float EyeDepth(float depth) {
    return resolve.z > 0.0 ? mix(trace.x, trace.y, depth)
        : trace.x * trace.y / mix(trace.y, trace.x, depth);
}

#ifdef NXR_RENDER_GI_GATHER
float Phase(uvec2 cell) {
    uint hash = cell.x * 1597334677u ^ cell.y * 3812015801u;
    hash = (hash ^ (hash >> 16u)) * 2246822519u;
    return float((hash ^ (hash >> 13u)) & 65535u) * (1.0 / 65536.0);
}

float TraceLength(vec4 start, vec4 delta) {
    bool ortho = resolve.z > 0.0;
    float depth = ortho ? start.z : start.w;
    float direction = ortho ? delta.z : delta.w;
    float low = ortho ? 0.0 : trace.x;
    float high = ortho ? 1.0 : trace.y;
    if (depth < low || depth > high) {
        return 0.0;
    }
    if (direction < 0.0) {
        return min(trace.z, (depth - low) / -direction);
    }
    return direction > 0.0 ? min(trace.z, (high - depth) / direction) : trace.z;
}

vec3 Project(vec4 clip) {
    return clip.xyz / clip.w * vec3(0.5, -0.5, 1.0) + vec3(0.5, 0.5, 0.0);
}

ivec2 ProjectedPixel(vec2 uv, ivec2 extent) {
    return clamp(ivec2(uv * vec2(extent)), ivec2(0, 0), extent - 1);
}

vec3 TraceBounce(vec4 start, vec3 direction, ivec2 extent, inout float missing) {
    vec4 delta = NXR_RENDER_GI_XFORM(worldToClip, vec4(direction, 0.0));
    float distance = TraceLength(start, delta);
    if (distance <= 0.0) {
        return vec3(0.0, 0.0, 0.0);
    }
    vec4 finish = start + delta * distance;
    vec3 first = Project(start);
    vec3 projected = Project(finish) - first;
    vec2 border = vec2(projected.x > 0.0 ? 1.0 : 0.0, projected.y > 0.0 ? 1.0 : 0.0);
    vec2 limit = vec2(
        abs(projected.x) > 1e-6 ? (border.x - first.x) / projected.x : 1.0,
        abs(projected.y) > 1e-6 ? (border.y - first.y) / projected.y : 1.0);
    float end = clamp(min(limit.x, limit.y), 0.0, 1.0);
    float span = max(abs(projected.x) * float(extent.x), abs(projected.y) * float(extent.y));
    if (span * end < 2.0) {
        return vec3(0.0, 0.0, 0.0);
    }

    // Skip the receiver and concentrate the depth reads near the start of the ray.
    float skip = 1.25 / span;
    bool relay = abs(resolve.z) > 1.5;
    int steps = int(clamp(ceil(span * end * 0.5), 2.0, relay ? 12.0 : 8.0));
    float previous = skip;
    vec3 initial = first + projected * skip;
    bool inFront = initial.z < ReadDepth(ProjectedPixel(initial.xy, extent), extent);
    NXR_RENDER_GI_LOOP
    for (int stepIndex = 1; stepIndex <= steps; ++stepIndex) {
        float fraction = float(stepIndex) / float(steps);
        float t = mix(skip, end, fraction * (0.35 + 0.65 * fraction));
        vec3 p = first + projected * t;
        float stored = ReadDepth(ProjectedPixel(p.xy, extent), extent);
        if (inFront && p.z >= stored && stored < 1.0) {
            float low = previous;
            float high = t;
            for (int refinement = 0; refinement < (relay ? 6 : 3); ++refinement) {
                float mid = (low + high) * 0.5;
                vec3 rayPosition = first + projected * mid;
                if (rayPosition.z < ReadDepth(ProjectedPixel(rayPosition.xy, extent), extent)) {
                    low = mid;
                } else {
                    high = mid;
                }
            }
            vec3 hit = first + projected * high;
            ivec2 pixel = ProjectedPixel(hit.xy, extent);
            float hitDepth = ReadDepth(pixel, extent);
            float thickness = EyeDepth(hit.z) - EyeDepth(hitDepth);
            if (hitDepth < 1.0 && thickness >= 0.0 && thickness < trace.w) {
                vec4 surface = ReadNormal(pixel, extent);
                // Off-screen emissive integration already includes this surface.
                if (surface.w < 0.0) {
                    return vec3(0.0, 0.0, 0.0);
                }
                /*
                 * The camera sees a view-dependent highlight on a pure conductor.
                 * It cannot supply diffuse outgoing radiance along this bounce.
                 * Keep unlit and directly integrated emissive sources independent.
                 */
                vec3 albedo = NxrScreenDiffuse(texelFetch(responseImage, NativePixel(pixel, extent), 0));
                if (dot(surface.xyz, surface.xyz) > 0.5 && max(albedo.r, max(albedo.g, albedo.b)) <= 0.001) {
                    return vec3(0.0, 0.0, 0.0);
                }
                float facing = dot(surface.xyz, surface.xyz) > 0.5
                    ? smoothstep(0.0, 0.22, dot(surface.xyz, -direction)) : 1.0;
                vec2 edge = min(hit.xy, 1.0 - hit.xy);
                float boundary = smoothstep(0.0, 0.035, min(edge.x, edge.y));
                float travel = distance * high * start.w / mix(finish.w, start.w, high);
                float falloff = 1.0 - smoothstep(trace.z * 0.5, trace.z, travel);
                float confidence = 1.0 - smoothstep(trace.w * 0.2, trace.w, thickness);
                vec3 radiance = texelFetch(inputImage, NativePixel(pixel, extent), 0).rgb;
                /*
                 * For glossy conductors the guide can still contain a small
                 * multiple-scattering residual. Fade its camera-dependent
                 * reflection continuously, retaining rough and unlit surfaces.
                 */
                float transfer = dot(surface.xyz, surface.xyz) > 0.5 ?
                    max(smoothstep(0.0, 0.15, max(albedo.r, max(albedo.g, albedo.b))), smoothstep(0.25, 0.6, surface.w)) : 1.0;
                /*
                 * Approximate the next two returns with the local diffuse reflectance.
                 * Truncating after rho squared bounds the gain even for white surfaces.
                 * Unlit hits and the separate emissive integral keep their original energy.
                 */
                vec3 zero = vec3(0.0, 0.0, 0.0);
                vec3 rho = relay && dot(surface.xyz, surface.xyz) > 0.5
                    ? clamp(albedo, zero, vec3(1.0, 1.0, 1.0)) : zero;
                return max(radiance, zero) * (1.0 + rho * (1.0 + rho))
                    * (transfer * facing * boundary * falloff * confidence);
            }
        }
        inFront = p.z < stored;
        previous = t;
    }
    /*
     * Only a miss truncated by the viewport lacks information. Convert
     * the projected fraction back to travel in world units. Full-length
     * misses and known blockers still contribute their full sample weight.
     */
    if (relay && end < 1.0) {
        float observed = distance * end * start.w / mix(finish.w, start.w, end);
        missing += 1.0 - smoothstep(0.0, trace.z, observed);
    }
    return vec3(0.0, 0.0, 0.0);
}

NXR_RENDER_GI_ENTRY {
    ivec2 extent = NXR_RENDER_GI_EXTENT;
    int stride = int(resolve.y);
    ivec2 size = (extent + stride - 1) / stride;
    ivec2 cell = NXR_RENDER_GI_CELL(size);
    ivec2 pixel = GuidePixel(cell, extent, stride);
    float depth = ReadDepth(pixel, extent);
    vec3 response = NxrScreenDiffuse(texelFetch(responseImage, NativePixel(pixel, extent), 0));
    if (depth >= 1.0 || max(response.x, max(response.y, response.z)) <= 0.001) {
        NXR_RENDER_GI_RETURN(vec4(0.0, 0.0, 0.0, 0.0));
    }
    vec3 normal = Unit(ReadNormal(pixel, extent).xyz);
    vec2 uv = (vec2(pixel) + 0.5) / vec2(extent);
    vec2 ndc = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
    vec4 world = NXR_RENDER_GI_XFORM(clipToWorld, vec4(ndc, depth, 1.0));
    vec3 position = world.xyz / world.w;
    vec4 start = NXR_RENDER_GI_XFORM(worldToClip, vec4(position + normal * min(trace.w * 0.12, 0.03), 1.0));
    vec3 up = abs(normal.y) < 0.96 ? vec3(0, 1, 0) : vec3(1, 0, 0);
    vec3 tangent = Unit(cross(up, normal));
    vec3 bitangent = cross(normal, tangent);

    // Distribute the rays over cosine-weighted strata in the receiver hemisphere.
    const int rays = 6;
    float phase = Phase(uvec2(cell)) + resolve.w;
    vec3 incoming = vec3(0.0, 0.0, 0.0);
    float missing = 0.0;
    NXR_RENDER_GI_LOOP
    for (int ray = 0; ray < rays; ++ray) {
        float r2 = (float(ray) + 0.5) / float(rays);
        float angle = (float(ray) * 0.61803399 + phase) * 6.28318531;
        vec3 direction = (tangent * cos(angle) + bitangent * sin(angle)) * sqrt(r2) +
            normal * sqrt(1.0 - r2);
        incoming += TraceBounce(start, direction, extent, missing);
    }
    /*
     * In rooms without ambient fill, estimate half of the missing solid
     * angle from the visible strata. Bound the gain at two and fade it
     * near the viewport edge where the surviving directions are biased.
     * World emitters are integrated separately and never renormalized.
     */
    vec2 margin = min(uv, 1.0 - uv);
    float support = 0.5 * smoothstep(0.0, 0.125, min(margin.x, margin.y));
    NXR_RENDER_GI_RETURN(vec4(incoming / (float(rays) - support * missing) + EmissiveIrradiance(position, normal, trace.z), 1.0));
}
#endif

#ifdef NXR_RENDER_GI_FILTER
NXR_RENDER_GI_ENTRY {
    ivec2 size = NXR_RENDER_GI_INPUT_EXTENT;
    ivec2 cell = NXR_RENDER_GI_CELL(size);
    if (texelFetch(inputImage, NativePixel(cell, size), 0).a == 0.0) {
        NXR_RENDER_GI_RETURN(vec4(0.0, 0.0, 0.0, 0.0));
    }
    ivec2 extent = NXR_RENDER_GI_EXTENT;
    int stride = int(resolve.y);
    ivec2 pixel = GuidePixel(cell, extent, stride);
    float depth = EyeDepth(ReadDepth(pixel, extent));
    vec3 normal = Unit(ReadNormal(pixel, extent).xyz);
    vec4 filtered = vec4(0.0, 0.0, 0.0, 0.0);
    // Denoise only within continuous depth and normal neighborhoods.
    NXR_RENDER_GI_LOOP
    for (int tap = -4; tap <= 4; ++tap) {
        ivec2 q = cell + tap * ivec2(filterAxis);
        if (NXR_RENDER_GI_OUTSIDE(q, size)) {
            continue;
        }
        vec4 value = texelFetch(inputImage, NativePixel(q, size), 0);
        if (value.a == 0.0) {
            continue;
        }
        ivec2 guide = GuidePixel(q, extent, stride);
        float guideDepth = EyeDepth(ReadDepth(guide, extent));
        float orientation = dot(normal, Unit(ReadNormal(guide, extent).xyz));
        float depthWeight = 1.0 - smoothstep(0.0, 0.04 + 0.035 * depth, abs(depth - guideDepth));
        float spatial = 1.0 - 0.16 * float(abs(tap));
        float weight = smoothstep(0.85, 1.0, orientation) * depthWeight * value.a * spatial;
        filtered += vec4(value.rgb, 1.0) * weight;
    }
    NXR_RENDER_GI_RETURN(vec4(filtered.rgb / max(filtered.a, 0.05), 1.0));
}
#endif

#ifdef NXR_RENDER_GI_RESOLVE
NXR_RENDER_GI_ENTRY {
    ivec2 extent = NXR_RENDER_GI_EXTENT;
    ivec2 pixel = NXR_RENDER_GI_CELL(extent);
    vec3 response = NxrScreenDiffuse(texelFetch(responseImage, NativePixel(pixel, extent), 0));
    if (max(response.x, max(response.y, response.z)) <= 0.001) {
        NXR_RENDER_GI_RETURN(vec4(0.0, 0.0, 0.0, 0.0));
    }
    int stride = int(resolve.y);
    // The temporal atlas places receiver data beyond the right edge of the diffuse grid.
    ivec2 size = min((extent + stride - 1) / stride, NXR_RENDER_GI_INPUT_EXTENT);
    vec2 coordinate = (vec2(pixel) - float(stride / 2)) / float(stride);
    ivec2 first = ivec2(floor(coordinate));
    vec2 fraction = fract(coordinate);
    vec3 normal = Unit(ReadNormal(pixel, extent).xyz);
    float depth = EyeDepth(ReadDepth(pixel, extent));
    vec3 incident = vec3(0.0, 0.0, 0.0);
    float sum = 0.0;
    // Upsample with the full-resolution receiver guides to keep window and panel edges clean.
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            vec2 spatial = vec2(x != 0 ? fraction.x : 1.0 - fraction.x,
                                y != 0 ? fraction.y : 1.0 - fraction.y);
            if (spatial.x == 0.0 || spatial.y == 0.0) {
                continue;
            }
            ivec2 cell = clamp(first + ivec2(x, y), ivec2(0, 0), size - 1);
            vec4 value = texelFetch(inputImage, NativePixel(cell, size), 0);
            if (value.a == 0.0) {
                continue;
            }
            ivec2 guide = GuidePixel(cell, extent, stride);
            float guideDepth = EyeDepth(ReadDepth(guide, extent));
            float alignment = dot(normal, Unit(ReadNormal(guide, extent).xyz));
            float depthWeight = 1.0 - smoothstep(0.0, 0.045 + 0.03 * depth, abs(depth - guideDepth));
            float weight = smoothstep(0.8, 1.0, alignment) * depthWeight * spatial.x * spatial.y;
            incident += value.rgb * weight;
            sum += weight;
        }
    }
    NXR_RENDER_GI_RETURN(vec4(response * (incident / max(sum, 0.05)) * resolve.x, 0.0));
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_POSTPROCESS_SCREEN_DIFFUSE_KERNEL_H
