#include <metal_stdlib>
using namespace metal;

struct TraceRay { float4 origin; float4 direction; };
struct TraceHit { float distance; float u; float v; uint primitiveIndex; };
struct TracePrimitive { float4 a; float4 b; float4 c; };
struct TraceNode { float4 low; float4 high; };

/**
 * @brief Binary32 spacing at unit barycentric weight.
 */
constant float kBarycentricEpsilon = 0x1p-23f;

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

/**
 * @brief Recheck a marginal rejection using symmetric Plücker edge functions.
 * @param triangle Candidate whose distance passed the original interval test.
 * @param ray World-space ray used to center all three vertices.
 * @param u Receives the weight of vertex B on acceptance.
 * @param v Receives the weight of vertex C on acceptance.
 * @return True for a consistent winding within one unit of relative roundoff.
 */
bool RecoverEdgeHit(thread const TracePrimitive& triangle, TraceRay ray,
                    thread float& u, thread float& v) {
    /*
     * Reversing an edge negates its difference while preserving its sum.
     * Adjacent triangles therefore agree even along the shared diagonal.
     */
    const float3 a = triangle.a.xyz - ray.origin.xyz;
    const float3 b = triangle.b.xyz - ray.origin.xyz;
    const float3 c = triangle.c.xyz - ray.origin.xyz;
    const float3 edge = float3(dot(cross(c - a, c + a), ray.direction.xyz),
                               dot(cross(a - b, a + b), ray.direction.xyz),
                               dot(cross(b - c, b + c), ray.direction.xyz));
    const float sum = edge.x + edge.y + edge.z;
    if (sum == 0.f || !isfinite(sum)) {
        return false;
    }
    const float tolerance = abs(sum) * kBarycentricEpsilon;
    if (!all(edge >= -tolerance) && !all(edge <= tolerance)) {
        return false;
    }

    /*
     * Preserve the implicit weight 1 - u - v when a tiny negative
     * component was accepted at an edge or vertex.
     */
    u = saturate(edge.x / sum);
    v = clamp(edge.y / sum, 0.f, 1.f - u);
    return true;
}

/**
 * @brief Test a leaf using the same triangle interval for shading and visibility.
 * @param primitive World-space positions of one leaf.
 * @param id Primitive index for a successful hit.
 * @param ray Segment with an inclusive lower bound.
 * @param hit Supplies the exclusive upper bound and receives the closest record.
 * @return Whether this triangle reduced the interval.
 */
bool IntersectsTriangle(TracePrimitive primitive, uint id, TraceRay ray, thread TraceHit& hit) {
    const float3 a = primitive.a.xyz;
    const float3 ab = primitive.b.xyz - a;
    const float3 ac = primitive.c.xyz - a;
    const float3 p = cross(ray.direction.xyz, ac);
    const float determinant = dot(ab, p);
    if (determinant == 0.0f) {
        return false;
    }
    const float3 delta = ray.origin.xyz - a;
    const float3 q = cross(delta, ab);
    float u = dot(delta, p) / determinant;
    float v = dot(ray.direction.xyz, q) / determinant;
    const float t = dot(ac, q) / determinant;
    if (!(t >= ray.origin.w && t < hit.distance)) {
        return false;
    }

    /*
     * Keep every ordinary hit intact. The wider band only selects
     * rejected candidates for a second, more accurate edge test.
     */
    if (!(u >= 0.f && v >= 0.f && u + v <= 1.f)) {
        const float margin = min(min(u, v), 1.f - u - v);
        if (!(margin >= -32.f * kBarycentricEpsilon) ||
            !RecoverEdgeHit(primitive, ray, u, v)) {
            return false;
        }
    }
    hit = {t, u, v, id};
    return true;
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
        IntersectsTriangle(primitives[id], id, ray, hit);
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
