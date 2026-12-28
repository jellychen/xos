/**
 * @brief Use a vector slab test unless a parallel or tiny ray component
 *        requires the explicit boundary and reciprocal overflow handling.
 */
bool IntersectsBounds(TraceNode node, TraceRay ray, vec3 inverse, float limit, bool regular) {
    if (regular) {
        vec3 a = (node.low.xyz - ray.origin.xyz) * inverse;
        vec3 b = (node.high.xyz - ray.origin.xyz) * inverse;
        vec3 entry = min(a, b);
        vec3 exitDistance = max(a, b);
        return max(max(entry.x, entry.y), max(entry.z, ray.origin.w)) <=
               min(min(exitDistance.x, exitDistance.y), min(exitDistance.z, limit));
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
            float a = abs(reciprocal) <= 3.0e38f ? lower * reciprocal : lower / direction;
            float b = abs(reciprocal) <= 3.0e38f ? upper * reciprocal : upper / direction;
            nearDistance = max(nearDistance, min(a, b));
            farDistance = min(farDistance, max(a, b));
        }
    }
    return nearDistance <= farDistance;
}

/**
 * @brief Relative precision of a float32 edge coordinate.
 */
const float kEdgeEpsilon = 1.1920928955078125e-7;

/**
 * @brief Project one oriented edge onto the ray using symmetric endpoint arithmetic.
 * @param start First vertex relative to the ray origin.
 * @param end Second vertex in the same frame.
 * @param direction World-space ray direction.
 * @return Signed edge value, negated when the endpoints are exchanged.
 */
float OrientedEdge(vec3 start, vec3 end, vec3 direction) {
    precise vec3 difference = start - end;
    precise vec3 sum = start + end;
    precise float area = dot(cross(difference, sum), direction);
    return area;
}

/**
 * @brief Test both triangle windings close to a shared edge.
 * @param ray Query with an already validated intersection distance.
 * @param primitive Triangle in the software hierarchy.
 * @param weights Receives the barycentric coordinates of the second and third vertices.
 * @return True if the projected area is valid and all edges agree within roundoff.
 */
bool ResolveTriangleEdge(TraceRay ray, TracePrimitive primitive, out vec2 weights) {
    precise vec3 a = primitive.a.xyz - ray.origin.xyz;
    precise vec3 b = primitive.b.xyz - ray.origin.xyz;
    precise vec3 c = primitive.c.xyz - ray.origin.xyz;
    vec3 projections = vec3(OrientedEdge(c, a, ray.direction.xyz),
                            OrientedEdge(a, b, ray.direction.xyz),
                            OrientedEdge(b, c, ray.direction.xyz));
    precise float area = projections.x + projections.y + projections.z;
    if (area == 0.0 || isinf(area) || isnan(area)) {
        return false;
    }
    float epsilon = kEdgeEpsilon * abs(area);
    if (any(lessThan(projections, vec3(-epsilon))) &&
        any(greaterThan(projections, vec3(epsilon)))) {
        return false;
    }

    /*
     * Roundoff at a vertex can move both coordinates. Constrain the second
     * to the remaining mass so interpolation stays inside the triangle.
     */
    vec2 normalized = projections.xy / area;
    weights.x = clamp(normalized.x, 0.0, 1.0);
    weights.y = clamp(normalized.y, 0.0, 1.0 - weights.x);
    return true;
}

/**
 * @brief Test a single leaf for primary, secondary and material probe rays.
 * @param ray World-space query with an inclusive near endpoint.
 * @param id Triangle index from the threaded BVH.
 * @param hit Current closest result, initially a miss at the open far endpoint.
 * @return True when the triangle is inside the interval and replaces the result.
 */
bool TraceTriangle(TraceRay ray, uint id, inout TraceHit hit) {
    TracePrimitive primitive = primitives[id];
    vec3 a = primitive.a.xyz;
    vec3 ab = primitive.b.xyz - a;
    vec3 ac = primitive.c.xyz - a;
    vec3 p = cross(ray.direction.xyz, ac);
    float determinant = dot(ab, p);
    if (determinant == 0.0) {
        return false;
    }
    vec3 delta = ray.origin.xyz - a;
    vec3 q = cross(delta, ab);
    float u = dot(delta, p) / determinant;
    float v = dot(ray.direction.xyz, q) / determinant;
    float t = dot(ac, q) / determinant;
    if (!(t >= ray.origin.w && t < hit.distance)) {
        return false;
    }
    if (u >= 0.0 && v >= 0.0 && u + v <= 1.0) {
        hit = TraceHit(t, u, v, id);
        return true;
    }

    /*
     * The coarse tolerance gates only the fallback. Both tests
     * share the original distance and exclusive upper endpoint.
     */
    vec2 refined;
    if (min(u, min(v, 1.0 - u - v)) >= -32.0 * kEdgeEpsilon &&
        ResolveTriangleEdge(ray, primitive, refined)) {
        hit = TraceHit(t, refined.x, refined.y, id);
        return true;
    }
    return false;
}

TraceHit QueryClosest(TraceRay ray, uint size) {
    TraceHit hit;
    hit.distance = ray.direction.w;
    hit.u = 0.0;
    hit.v = 0.0;
    hit.primitiveIndex = 0xffffffffu;
    vec3 inverse = 1.0 / ray.direction.xyz;
    bool regular = all(lessThanEqual(abs(inverse), vec3(3.0e38))) &&
                   all(notEqual(ray.direction.xyz, vec3(0.0)));
    for (uint index = 0; index < size;) {
        TraceNode node = nodes[index];
        if (!IntersectsBounds(node, ray, inverse, hit.distance, regular)) {
            index = floatBitsToUint(node.low.w);
            continue;
        }
        uint id = floatBitsToUint(node.high.w);
        ++index;
        if (id == 0xffffffffu) {
            continue;
        }
        TraceTriangle(ray, id, hit);
    }
    return hit;
}
