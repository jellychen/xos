struct TraceRay { float4 origin; float4 direction; };
struct TraceHit { float distance; float u; float v; uint primitiveIndex; };
struct TracePrimitive { float4 a; float4 b; float4 c; };
struct TraceNode { float4 low; float4 high; };

StructuredBuffer<TraceRay> rays : register(t0);
StructuredBuffer<TraceNode> nodes : register(t1);
StructuredBuffer<TracePrimitive> primitives : register(t2);
RWStructuredBuffer<TraceHit> hits : register(u0);
cbuffer QuerySize : register(b0) {
    uint rayCount;
    uint nodeCount;
    uint2 padding;
};

bool IntersectsBounds(TraceNode node, TraceRay ray, float3 inverse, float limit) {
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
 * @brief Recover weights for a ray within rounding distance of a shared edge.
 * @param primitive Original world vertices, including both ends of each edge.
 * @param ray Query with an accepted plane distance.
 * @param u Weight of vertex B, replaced only on success.
 * @param v Weight of vertex C, replaced only on success.
 * @return True if all three signed areas agree to one relative float epsilon.
 */
bool RefineEdgeHit(TracePrimitive primitive, TraceRay ray, inout float u, inout float v) {
    /*
     * Keep the endpoint sums and differences intact. Reassociating the
     * products can give adjacent triangles different results on the same edge.
     */
    precise float3 a = primitive.a.xyz - ray.origin.xyz;
    precise float3 b = primitive.b.xyz - ray.origin.xyz;
    precise float3 c = primitive.c.xyz - ray.origin.xyz;
    precise float3 area = float3(dot(cross(c - a, c + a), ray.direction.xyz),
                                 dot(cross(a - b, a + b), ray.direction.xyz),
                                 dot(cross(b - c, b + c), ray.direction.xyz));
    precise float total = area.x + area.y + area.z;
    float tolerance = 1.1920928955078125e-7 * abs(total);
    if (!(abs(total) > 0.0 && abs(total) <= 3.402823466e+38 &&
          (all(area >= -tolerance) || all(area <= tolerance)))) {
        return false;
    }
    float2 weights = saturate(area.xy / total);
    u = weights.x;
    v = min(weights.y, 1.0 - u);
    return true;
}

TraceHit QueryClosest(TraceRay ray, uint size) {
    TraceHit hit;
    hit.distance = ray.direction.w;
    hit.u = 0.0;
    hit.v = 0.0;
    hit.primitiveIndex = 0xffffffffu;
    float3 inverse = 1.0 / ray.direction.xyz;
    for (uint index = 0; index < size;) {
        TraceNode node = nodes[index];
        if (!IntersectsBounds(node, ray, inverse, hit.distance)) {
            index = asuint(node.low.w);
            continue;
        }
        uint id = asuint(node.high.w);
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
        if (!(t >= ray.origin.w && t < hit.distance)) {
            continue;
        }

        /*
         * Only refine rejected barycentrics near an edge. Keep the fast
         * result and the original half-open ray interval for every other hit.
         */
        [branch]
        if (!(u >= 0.0 && v >= 0.0 && u + v <= 1.0)) {
            const float margin = 32.0 * 1.1920928955078125e-7;
            if (!all(float3(u, v, 1.0 - u - v) >= -margin)) {
                continue;
            }
            if (!RefineEdgeHit(primitive, ray, u, v)) {
                continue;
            }
        }
        hit.distance = t;
        hit.u = u;
        hit.v = v;
        hit.primitiveIndex = id;
    }
    return hit;
}

[numthreads(64, 1, 1)]
void TraceRays(uint3 position : SV_DispatchThreadID) {
    if (position.x < rayCount) {
        hits[position.x] = QueryClosest(rays[position.x], nodeCount);
    }
}
