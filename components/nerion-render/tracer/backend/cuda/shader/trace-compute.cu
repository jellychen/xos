struct TraceFloat3 { float x; float y; float z; };
struct alignas(16) TraceFloat4 { float x; float y; float z; float w; };
__device__ TraceFloat3 TraceXyz(TraceFloat4 v) { return {v.x, v.y, v.z}; }
template <class Vector>
__device__ float TraceComponent(Vector v, int axis) {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}
__device__ TraceFloat3 operator/(float n, TraceFloat3 v) { return {n / v.x, n / v.y, n / v.z}; }
__device__ TraceFloat3 operator-(TraceFloat3 a, TraceFloat3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
__device__ TraceFloat3 cross(TraceFloat3 a, TraceFloat3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
__device__ float dot(TraceFloat3 a, TraceFloat3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct TraceRay { TraceFloat4 origin; TraceFloat4 direction; };
struct TraceHit { float distance; float u; float v; unsigned primitiveIndex; };
struct TracePrimitive { TraceFloat4 a; TraceFloat4 b; TraceFloat4 c; };
struct TraceNode { TraceFloat4 low; TraceFloat4 high; };

__device__ __forceinline__ bool IntersectsBounds(TraceNode node, TraceRay ray, TraceFloat3 inverse, float limit) {
    float nearDistance = ray.origin.w;
    float farDistance = limit;
    for (int axis = 0; axis < 3; ++axis) {
        float origin = TraceComponent(ray.origin, axis);
        float direction = TraceComponent(ray.direction, axis);
        if (direction == 0.0) {
            if (origin < TraceComponent(node.low, axis) || origin > TraceComponent(node.high, axis)) {
                return false;
            }
        } else {
            float lower = TraceComponent(node.low, axis) - origin;
            float upper = TraceComponent(node.high, axis) - origin;
            float reciprocal = TraceComponent(inverse, axis);
            float a = fabsf(reciprocal) <= 3.402823466e+38f ? lower * reciprocal : lower / direction;
            float b = fabsf(reciprocal) <= 3.402823466e+38f ? upper * reciprocal : upper / direction;
            nearDistance = max(nearDistance, min(a, b));
            farDistance = min(farDistance, max(a, b));
        }
    }
    return nearDistance <= farDistance;
}

/**
 * @brief Measure one oriented edge independently of the opposite vertex.
 * @param a First endpoint relative to the ray origin.
 * @param b Second endpoint in the same frame.
 * @param direction Ray direction used to project the signed area.
 * @return Projected area with the opposite sign when the endpoints are swapped.
 */
__device__ __forceinline__ float TraceEdgeArea(TraceFloat3 a, TraceFloat3 b, TraceFloat3 direction) {
    const TraceFloat3 sum{a.x + b.x, a.y + b.y, a.z + b.z};
    return dot(cross(a - b, sum), direction);
}

/**
 * @brief Recheck a rejected edge using the original endpoints of the triangle.
 * @param ray Query whose plane distance has already passed both limits.
 * @param primitive Candidate triangle in world space.
 * @param u Receives the vertex B weight on success.
 * @param v Receives the vertex C weight on success.
 * @return True for consistent oriented areas with a finite, nonzero sum.
 */
__device__ __forceinline__ bool TraceSharedEdge(
    TraceRay ray, const TracePrimitive& primitive, float& u, float& v) {
    const TraceFloat3 origin    = TraceXyz(ray.origin);
    const TraceFloat3 direction = TraceXyz(ray.direction);
    const TraceFloat3 a         = TraceXyz(primitive.a) - origin;
    const TraceFloat3 b         = TraceXyz(primitive.b) - origin;
    const TraceFloat3 c         = TraceXyz(primitive.c) - origin;
    const float       areaB     = TraceEdgeArea(c, a, direction);
    const float       areaC     = TraceEdgeArea(a, b, direction);
    const float       areaA     = TraceEdgeArea(b, c, direction);
    const float       total     = areaB + areaC + areaA;
    if (!(fabsf(total) > 0.f && fabsf(total) <= 3.402823466e+38f)) {
        return false;
    }

    /*
     * One unit of relative roundoff covers either winding. Clip the
     * second weight to the remaining interval to keep A nonnegative.
     */
    const float tolerance = 1.1920928955078125e-7f * fabsf(total);
    if (min(areaB, min(areaC, areaA)) < -tolerance &&
        max(areaB, max(areaC, areaA)) > tolerance) {
        return false;
    }
    u = min(1.f, max(0.f, areaB / total));
    v = min(1.f - u, max(0.f, areaC / total));
    return true;
}

/**
 * @brief Test the same half-open interval and shared edges in both query modes.
 * @param ray World-space ray including the inclusive near bound.
 * @param primitive Candidate triangle.
 * @param id Stable primitive index in the scene.
 * @param hit Current exclusive upper bound, replaced on a closer intersection.
 * @return True if this triangle is a blocker.
 */
__device__ __forceinline__ bool TraceTriangle(
    TraceRay ray, const TracePrimitive& primitive, unsigned id, TraceHit& hit) {
    const TraceFloat3 a  = TraceXyz(primitive.a);
    const TraceFloat3 ab = TraceXyz(primitive.b) - a;
    const TraceFloat3 ac = TraceXyz(primitive.c) - a;
    const TraceFloat3 p  = cross(TraceXyz(ray.direction), ac);
    const float determinant = dot(ab, p);
    if (determinant == 0.f) {
        return false;
    }
    const TraceFloat3 delta = TraceXyz(ray.origin) - a;
    const TraceFloat3 q     = cross(delta, ab);
    float u = dot(delta, p) / determinant;
    float v = dot(TraceXyz(ray.direction), q) / determinant;
    const float t = dot(ac, q) / determinant;
    if (!(t >= ray.origin.w && t < hit.distance)) {
        return false;
    }
    if (!(u >= 0.f && v >= 0.f && u + v <= 1.f)) {
        /*
         * Most rejected candidates are well outside the triangle.
         * Only a band of 32 float epsilons warrants the edge test.
         */
        constexpr float kMargin = 32.f * 1.1920928955078125e-7f;
        if (!(u >= -kMargin && v >= -kMargin && 1.f - u - v >= -kMargin) ||
            !TraceSharedEdge(ray, primitive, u, v)) {
            return false;
        }
    }
    hit = {t, u, v, id};
    return true;
}

__device__ __forceinline__ TraceHit QueryClosest(TraceRay ray, unsigned size, const TraceNode* nodes, const TracePrimitive* primitives) {
    TraceHit hit;
    hit.distance = ray.direction.w;
    hit.u = 0.0;
    hit.v = 0.0;
    hit.primitiveIndex = 0xffffffffu;
    TraceFloat3 inverse = 1.0 / TraceXyz(ray.direction);
    for (unsigned index = 0; index < size;) {
        TraceNode node = nodes[index];
        if (!IntersectsBounds(node, ray, inverse, hit.distance)) {
            index = __float_as_uint(node.low.w);
            continue;
        }
        unsigned id = __float_as_uint(node.high.w);
        ++index;
        if (id == 0xffffffffu) {
            continue;
        }
        TraceTriangle(ray, primitives[id], id, hit);
    }
    return hit;
}

extern "C" __global__ void TraceRays(const TraceRay* rays, TraceHit* hits,
    const TraceNode* nodes, const TracePrimitive* primitives, unsigned nodeCount, unsigned rayCount) {
    const unsigned index = blockIdx.x * blockDim.x + threadIdx.x;
    if (index < rayCount) {
        hits[index] = QueryClosest(rays[index], nodeCount, nodes, primitives);
    }
}
