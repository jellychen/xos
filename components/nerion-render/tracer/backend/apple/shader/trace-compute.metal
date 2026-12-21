#include <metal_stdlib>
using namespace metal;

struct TraceRay { float4 origin; float4 direction; };
struct TraceHit { float distance; float u; float v; uint primitiveIndex; };
struct TracePrimitive { float4 a; float4 b; float4 c; };
struct TraceNode { float4 low; float4 high; };

/**
 * @brief Test the three slabs without per-axis control flow for ordinary rays.
 * @details Parallel directions and reciprocal overflow still need the scalar
 *          interval test to preserve hits on an exact bounding plane.
 */
bool IntersectsBounds(TraceNode node, TraceRay ray, float3 inverse, float limit, bool regular) {
    if (regular) {
        const float3 a = (node.low.xyz - ray.origin.xyz) * inverse;
        const float3 b = (node.high.xyz - ray.origin.xyz) * inverse;
        const float3 entry = min(a, b);
        const float3 exit = max(a, b);
        return max(max(entry.x, entry.y), max(entry.z, ray.origin.w)) <=
               min(min(exit.x, exit.y), min(exit.z, limit));
    }

    float nearDistance = ray.origin.w;
    float farDistance = limit;
    for (int axis = 0; axis < 3; ++axis) {
        float origin = ray.origin[axis];
        float direction = ray.direction[axis];
        if (direction == 0.0) {
            if (origin < node.low[axis] || origin > node.high[axis]) {
                return false;
            }
        } else {
            float lower = node.low[axis] - origin;
            float upper = node.high[axis] - origin;
            float reciprocal = inverse[axis];
            float a = abs(reciprocal) <= 3.402823466e+38f ? lower * reciprocal : lower / direction;
            float b = abs(reciprocal) <= 3.402823466e+38f ? upper * reciprocal : upper / direction;
            nearDistance = max(nearDistance, min(a, b));
            farDistance = min(farDistance, max(a, b));
        }
    }
    return nearDistance <= farDistance;
}

TraceHit QueryClosest(TraceRay ray, uint size, const device TraceNode* nodes, const device TracePrimitive* primitives) {
    TraceHit hit;
    hit.distance = ray.direction.w;
    hit.u = 0.0;
    hit.v = 0.0;
    hit.primitiveIndex = 0xffffffffu;
    const float3 inverse = 1.0 / ray.direction.xyz;
    const bool regular = all(isfinite(inverse));
    for (uint index = 0; index < size;) {
        TraceNode node = nodes[index];
        if (!IntersectsBounds(node, ray, inverse, hit.distance, regular)) {
            index = as_type<uint>(node.low.w);
            continue;
        }
        uint id = as_type<uint>(node.high.w);
        ++index;
        if (id == 0xffffffffu) {
            continue;
        }
        TracePrimitive primitive = primitives[id];
        float3 a = primitive.a.xyz;
        float3 ab = primitive.b.xyz - a;
        float3 ac = primitive.c.xyz - a;
        float3 p = cross(ray.direction.xyz, ac);
        float determinant = dot(ab, p);
        if (determinant == 0.0) {
            continue;
        }
        float3 delta = ray.origin.xyz - a;
        float3 q = cross(delta, ab);
        float u = dot(delta, p) / determinant;
        float v = dot(ray.direction.xyz, q) / determinant;
        float t = dot(ac, q) / determinant;
        if (u >= 0.0 && v >= 0.0 && u + v <= 1.0 && t >= ray.origin.w && t < hit.distance) {
            hit.distance = t;
            hit.u = u;
            hit.v = v;
            hit.primitiveIndex = id;
        }
    }
    return hit;
}

kernel void TraceRays(
    const device TraceRay* rays [[buffer(0)]],
    device TraceHit* hits [[buffer(1)]],
    const device TraceNode* nodes [[buffer(2)]],
    const device TracePrimitive* primitives [[buffer(3)]],
    constant uint& nodeCount [[buffer(4)]],
    constant uint& rayCount [[buffer(5)]],
    uint index [[thread_position_in_grid]]) {
    if (index >= rayCount) {
        return;
    }
    hits[index] = QueryClosest(rays[index], nodeCount, nodes, primitives);
}
