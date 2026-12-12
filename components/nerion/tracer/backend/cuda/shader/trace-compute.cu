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
        TracePrimitive primitive = primitives[id];
        TraceFloat3 a = TraceXyz(primitive.a);
        TraceFloat3 ab = TraceXyz(primitive.b) - a;
        TraceFloat3 ac = TraceXyz(primitive.c) - a;
        TraceFloat3 p = cross(TraceXyz(ray.direction), ac);
        float determinant = dot(ab, p);
        if (determinant == 0.0) {
            continue;
        }
        TraceFloat3 delta = TraceXyz(ray.origin) - a;
        TraceFloat3 q = cross(delta, ab);
        float u = dot(delta, p) / determinant;
        float v = dot(TraceXyz(ray.direction), q) / determinant;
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

extern "C" __global__ void TraceRays(const TraceRay* rays, TraceHit* hits,
    const TraceNode* nodes, const TracePrimitive* primitives, unsigned nodeCount, unsigned rayCount) {
    const unsigned index = blockIdx.x * blockDim.x + threadIdx.x;
    if (index < rayCount) {
        hits[index] = QueryClosest(rays[index], nodeCount, nodes, primitives);
    }
}
