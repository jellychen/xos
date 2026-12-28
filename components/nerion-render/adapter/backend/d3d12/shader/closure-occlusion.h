/**
 * @file closure-occlusion.h
 * @brief Integrate screen-space material visibility in Shader Model 5 pixel shaders.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_CLOSURE_OCCLUSION_H
#define NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_CLOSURE_OCCLUSION_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Resolve graph normals and search the depth image bound through the closure table.
 */
inline constexpr char kClosureOcclusion[] = R"hlsl(
/*
 * Reflect the back hemisphere across the octahedron edges. Zero has a
 * positive sign so the south pole lands in the upper right corner.
 */
float2 FoldClosureOct(float2 uv) {
    float2 quadrant = float2(uv.x < 0 ? -1 : 1, uv.y < 0 ? -1 : 1);
    return quadrant * (1 - abs(uv.yx));
}

/*
 * The low 18 bits of the options operand hold two octahedral coordinates.
 * Reserve the endpoints for the smooth mesh normal and an explicit zero.
 */
float ClosureOctCode(float3 n) {
    float magnitude = max(abs(n.x), max(abs(n.y), abs(n.z)));
    if (!(magnitude > 0) || !isfinite(magnitude)) {
        return 262143;
    }
    n /= magnitude;
    float2 oct = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
    if (n.z < 0) {
        oct = FoldClosureOct(oct);
    }
    uint2 digits = uint2(round(255 * oct) + 255);
    return float(1u + digits.x + (digits.y << 9u));
}

/*
 * Reconstruct a connected world normal or retain the original mesh frame.
 */
float3 ClosureOctNormal(uint digits, float3 mesh) {
    if (!digits) {
        return mesh;
    }
    uint index = digits - 1;
    float2 xy = (float2(index & 511u, index >> 9u) - 255) / 255;
    float z = 1 - abs(xy.x) - abs(xy.y);
    return normalize(float3(z < 0 ? FoldClosureOct(xy) : xy, z));
}

/*
 * Carry the original texel rectangle, top-down projection, viewing ray
 * and radial sampling parameters unchanged through every half slice.
 */
struct HorizonView {
    uint slot, count;
    int2 base, size;
    float2 center, scale;
    float3 eye, camera;
    float radius, jitter;
    bool parallel, inside;
};

/*
 * Decode one clamped texel of the projected depth rectangle. Both kinds
 * of material ray read the same little-endian bytes through native Load.
 */
float ClosureDepth(uint page, int2 origin, int2 size, int2 pixel) {
    uint4 bytes = uint4(round(255 * ClosureTap(page, 0u, origin, size, pixel)));
    return asfloat(bytes.r | (bytes.g << 8u) | (bytes.b << 16u) | (bytes.a << 24u));
}

/*
 * Sample a level-zero CPU depth page. The projection uses top-down UVs
 * and positive camera depth, whereas the integral uses view-space vectors.
 */
float ClosureTraceArc(HorizonView view, float2 axis) {
    float2 pixelRate = abs(axis * view.scale * float2(view.size));
    float rate = max(pixelRate.x, pixelRate.y);
    float2 duv = axis * view.scale / rate;
    float2 bounds = lerp(view.center, 1 - view.center, step(0, duv)) / max(abs(duv), 1e-20);
    float endTime = min(view.radius * rate, min(bounds.x, bounds.y)) - 1;
    float extreme = view.inside ? 1 : -1;
    if (endTime <= 2) {
        return extreme;
    }

    /*
     * The inverse query uses equally sized disk annuli. Concentrate the
     * regular query near its origin to retain short contact shadows.
     */
    float time = 0;
    [loop]
    for (uint i = 0; i < view.count && time < endTime; ++i) {
        if (view.inside) {
            time = max(1, endTime * sqrt((i + 0.5) / view.count));
        } else {
            float progress = (float(i) + view.jitter) / view.count;
            time = mad(progress * progress, endTime, i + 1);
        }
        int2 cell = int2(mad(time, duv, view.center) * view.size);
        float z = ClosureDepth(view.slot, view.base, view.size, cell);
        if (z == 0) {
            /*
             * Use approximate 3/4 sky coverage at silhouettes when the
             * inverted search cannot rely on temporal integration.
             */
            if (view.inside) {
                return min(extreme, -0.8660254);
            }
            continue;
        }
        z = mad(z, view.inside ? -4.8e-7 : 4.8e-7, z);
        float2 plane = (time / rate) * axis;
        if (!view.parallel) {
            plane = mad(view.camera.xy, z - view.camera.z, plane * z) / view.camera.z;
        }
        float3 ray = float3(plane, view.camera.z - z);
        float norm2 = dot(ray, ray);
        float cosine = dot(ray, view.eye) * rsqrt(max(norm2, 1e-30));
        float falloff = saturate(1 - norm2 / (view.radius * view.radius));
        extreme = view.inside ? min(extreme, cosine) : lerp(extreme, max(cosine, extreme), falloff);
    }
    return extreme;
}

/*
 * Project both normals onto the slice and integrate the cosine-weighted arc.
 */
float ClosureVisibleArc(float2 axis, float2 horizons, float3 eye,
                        float3 shading, float3 face, bool inside) {
    float3 span = normalize(float3(axis, 0) - eye * dot(axis, eye.xy));
    float2 sine = float2(dot(span, shading), dot(span, face));
    float2 cosine = float2(dot(eye, shading), dot(eye, face));
    float2 lengths = sqrt(sine * sine + cosine * cosine);
    cosine = saturate(cosine / max(lengths, 1e-20));
    float2 tilt = sign(sine) * acos(cosine);
    float2 arc = acos(clamp(horizons, -1, 1)) * float2(1, -1);

    /*
     * Apply both hemisphere bounds. Inside searches expand each arc.
     */
    float lower = min(tilt.x, tilt.y), upper = max(tilt.x, tilt.y);
    arc.x = inside ? max(arc.x, upper + 1.52079633) : min(arc.x, lower + 1.52079633);
    arc.y = inside ? min(arc.y, lower - 1.52079633) : max(arc.y, upper - 1.52079633);
    float2 integral = lengths.x * (cosine.x - cos(2 * arc - tilt.x)) + 2 * arc * sine.x;
    return dot(integral, float2(0.25, 0.25));
}

/*
 * The six option bits above the encoded normal select the sample count
 * and the hemisphere. Allocate twice as many directions to inverted searches.
 */
float ClosureAmbient(uint row, float radius, uint state, ClosureCoordinates fields) {
    uint digits = state & 262143u;
    if (!row || digits == 262143u || !(radius > 0)) {
        return 1;
    }
    float3 n = ClosureOctNormal(digits, fields.smoothNormal);
    float3 g = fields.primitiveNormal;
    float open = 0.5 + 0.5 * dot(n, g);
    if (!(fields.cameraPosition.z > 0)) {
        return open;
    }
    float4 horizontal = ClosureRow(row + 1);
    float4 vertical = ClosureRow(row + 2);
    HorizonView view;
    view.slot = uint(ClosureRow(row).x);
    view.base = int2(ClosureRow(row + 3).xy);
    view.size = int2(horizontal.w, vertical.w);
    view.camera = fields.cameraPosition;
    view.parallel = horizontal.x < 0;
    view.inside = (state & 8388608u) != 0;
    view.count = 1u + ((state >> 18u) & 31u);
    uint slices = view.inside && view.count >= 2u ? 4u : 2u;
    if (slices == 4u) {
        view.count = (view.count + 1u) >> 1u;
    }
    view.radius = radius;
    view.scale = float2(abs(horizontal.x), vertical.y) / (view.parallel ? 1 : view.camera.z);
    view.center = mad(view.scale, view.camera.xy, float2(horizontal.z, vertical.z));
    view.eye = view.parallel ? float3(0, 0, 1) : normalize(float3(-view.camera.xy, view.camera.z));
    float2 pixel = floor(view.center * view.size);
    view.jitter = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
    float2 dir;
    sincos(frac(view.jitter + 0.37) * 1.57079633, dir.y, dir.x);
    n = mul(worldToView, float4(n, 0)).xyz;
    g = mul(worldToView, float4(g, 0)).xyz;
    bool headOn = min(dot(n, view.eye), dot(g, view.eye)) > 0.999999;
    float total = 0;
    bool empty = true;
    [loop]
    for (uint slice = 0; slice < slices; ++slice) {
        float2 pair = float2(ClosureTraceArc(view, dir), ClosureTraceArc(view, -dir));
        empty = empty && all(pair == (view.inside ? 1 : -1));

        /*
         * For a camera-facing plane, clipping cosines at sin(0.05)
         * avoids trigonometric projection and integration.
         */
        [branch]
        if (headOn) {
            float2 c = view.inside ? min(pair, 0.04997917) : max(pair, 0.04997917);
            total += 1 - 0.5 * dot(c, c);
        } else {
            total += ClosureVisibleArc(dir, pair, view.eye, n, g, view.inside);
        }
        float2 turn = float2(-dir.y, dir.x);
        dir = slices == 4u ? (dir + turn) * 0.70710678 : turn;
    }
    return empty ? open : total / slices;
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D

#endif
