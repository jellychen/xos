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
        TracePrimitive primitive = primitives[id];
        vec3 a = primitive.a.xyz;
        vec3 ab = primitive.b.xyz - a;
        vec3 ac = primitive.c.xyz - a;
        vec3 p = cross(ray.direction.xyz, ac);
        float determinant = dot(ab, p);
        if (determinant == 0.0) {
            continue;
        }
        vec3 delta = ray.origin.xyz - a;
        vec3 q = cross(delta, ab);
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
