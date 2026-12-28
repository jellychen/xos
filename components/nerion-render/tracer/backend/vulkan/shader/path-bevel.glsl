/**
 * @file path-bevel.glsl
 * @brief Estimate a smooth world normal from local triangle crossings.
 */

// The minimum scattering PDF is shared by the receiver and its sampled light.
bool pathBevelAllowed;

/**
 * @brief Crossings retained along one chord, including the total before thinning.
 */
struct BevelCrossings {
    TraceHit points[4];
    uint total;
};

/**
 * @brief Keep four equally likely distinct depths, including the receiver itself.
 * @param crossings Reservoir for one chord through the sampling sphere.
 * @param hit One eligible intersection in the receiver's placement.
 * @param state Random stream advanced only when the reservoir is full.
 */
void PathKeepCrossing(inout BevelCrossings crossings, TraceHit hit, inout uint state) {
    for (uint j = 0u; j < min(crossings.total, 4u); ++j) {
        if (crossings.points[j].distance == hit.distance) {
            return;
        }
    }
    uint slot = crossings.total++;
    if (slot >= 4u) {
        state = 1664525u * state + 1013904223u;
        slot = state % crossings.total;
    }
    if (slot < 4u) {
        crossings.points[slot] = hit;
    }
}

/**
 * @brief Enumerate all local crossings without shortening the interval.
 * @param ray Oriented chord with its near endpoint at zero.
 * @param table Scene attribute base of the placement identifiers.
 * @param owner Placement of the shaded point.
 * @param state Persistent reservoir stream for this node evaluation.
 * @param crossings Receives the distinct count and up to four sampled hits.
 */
void PathBevelQuery(TraceRay ray, uint table, uint owner, inout uint state,
                    out BevelCrossings crossings) {
    crossings.total = 0u;
#if NXR_TRACE_NATIVE
    // Never commit a candidate. A commitment would discard more distant surfaces.
    rayQueryEXT query;
    rayQueryInitializeEXT(query, scene, gl_RayFlagsNoOpaqueEXT, 255u,
                          ray.origin.xyz, 0.0, ray.direction.xyz, ray.direction.w);
    while (rayQueryProceedEXT(query)) {
        if (rayQueryGetIntersectionTypeEXT(query, false) != gl_RayQueryCandidateIntersectionTriangleEXT) {
            continue;
        }
        uint id = rayQueryGetIntersectionPrimitiveIndexEXT(query, false);
        float t = rayQueryGetIntersectionTEXT(query, false);
        if (t <= ray.direction.w && PathProbeOwner(table, id) == owner) {
            vec2 uv = rayQueryGetIntersectionBarycentricsEXT(query, false);
            PathKeepCrossing(crossings, TraceHit(t, uv.x, uv.y, id), state);
        }
    }
#else
    vec3 inverse = 1.0 / ray.direction.xyz;
    bool regular = all(lessThanEqual(abs(inverse), vec3(3.0e38))) &&
                   all(notEqual(ray.direction.xyz, vec3(0.0)));
    // TraceTriangle has an open far limit. Bevel counts both chord endpoints.
    float upper = uintBitsToFloat(floatBitsToUint(ray.direction.w) + 1u);
    for (uint cursor = 0u; cursor < dispatch.tile.w;) {
        TraceNode node = nodes[cursor++];
        if (!IntersectsBounds(node, ray, inverse, ray.direction.w, regular)) {
            cursor = floatBitsToUint(node.low.w);
            continue;
        }
        uint id = floatBitsToUint(node.high.w);
        if (id == kPathMiss) {
            continue;
        }
        TraceHit hit = TraceHit(upper, 0.0, 0.0, kPathMiss);
        if (TraceTriangle(ray, id, hit) && PathProbeOwner(table, id) == owner) {
            PathKeepCrossing(crossings, hit, state);
        }
    }
#endif
}

/**
 * @brief Invert the radial CDF of a disk with cubic falloff.
 * @param xi Uniform variate below one.
 * @return Fraction of the disk radius.
 */
float PathBevelRadius(float xi) {
    float x = 0.25;
    for (int j = 0; j < 10; ++j) {
        float error = x * x * (10.0 + x * (-20.0 + x * (15.0 - 4.0 * x))) - xi;
        float y = 1.0 - x;
        float slope = 20.0 * x * y * y * y;
        if (abs(error) < 1e-6 || slope == 0.0) {
            break;
        }
        x = clamp(x - error / slope, 0.0, 1.0);
    }
    return x;
}

/**
 * @brief Sample nearby surface normals with three orthogonal disk projections.
 * @param point Unbiased world-space surface position.
 * @param normal Original shading normal used on empty or disabled queries.
 * @param plane Oriented geometric normal of the current surface.
 * @param source Primitive identifying the receiver's object instance.
 * @param front True for a front-facing receiver.
 * @param radius World-space extent of the smoothing sphere.
 * @param count Number of stratified disk samples.
 * @return Signed shading normal on the receiver's side.
 */
vec3 PathBevel(vec3 point, vec3 normal, vec3 plane, uint source, bool front,
               float radius, uint count) {
    float squaredRadius = radius * radius;
    if (!pathBevelAllowed || !(radius > 0.0) || !(squaredRadius > 0.0) ||
        !PathIsFinite(squaredRadius) || count == 0u ||
        dispatch.tile.w == 0u || source == kPathMiss || !(dot(plane, plane) > 0.0)) {
        return normal;
    }
    uint table = uint(uintBitsToFloat(sceneWords[sceneWords[0] + 71u]));
    if (table == 0u) {
        return normal;
    }
    uint owner = PathProbeOwner(table, source);
    vec3 reference = all(equal(plane.xxx, plane)) ? vec3(-1, 1, 1) : vec3(1);
    vec3 tangent = normalize(cross(reference, plane));
    vec3 bitangent = cross(plane, tangent);
    uvec2 shifts = uvec2(PathPermute(pathOcclusionKey.x ^ 0x64c6a40eu),
                         PathPermute(pathOcclusionKey.x ^ 0xd1b54a35u));
    uint first = pathOcclusionKey.y * count;
    uint state = PathPermute(pathOcclusionKey.x ^ pathOcclusionKey.y ^ 0x92d68ca2u);
    vec3 sum = vec3(0.0);
#ifdef GL_EXT_control_flow_attributes
    [[dont_unroll]]
#endif
    for (uint i = 0u; i < count; ++i) {
        vec2 variates = vec2(PathProceduralPair(first + i, shifts) >> 8u) * 5.960464477539063e-8;
        // Columns are the projection normal, disk X and disk Y, respectively.
        mat3 axes = mat3(plane, tangent, bitangent);
        vec3 probability = vec3(0.5, 0.25, 0.25);
        float angle = variates.x * 2.0;
        if (variates.x >= 0.75) {
            axes = mat3(bitangent, tangent, plane);
            probability = probability.zyx;
            angle = (variates.x - 0.75) * 4.0;
        } else if (variates.x >= 0.5) {
            axes = mat3(tangent, plane, bitangent);
            probability = probability.yxz;
            angle = (variates.x - 0.5) * 4.0;
        }
        angle *= 2.0 * kPathPi;
        float disk = radius * PathBevelRadius(variates.y);
        float halfChord = sqrt(max(0.0, squaredRadius - disk * disk));
        if (!(halfChord > 0.0) || !(disk < radius)) {
            continue;
        }
        vec3 radial = axes[1] * (disk * cos(angle)) + axes[2] * (disk * sin(angle));
        TraceRay ray = TraceRay(vec4(point + axes[0] * halfChord + radial, 0.0),
                                vec4(-axes[0], 2.0 * halfChord));
        BevelCrossings crossings;
        PathBevelQuery(ray, table, owner, state, crossings);
        float correction = max(1.0, float(crossings.total) * 0.25);
        for (uint j = 0u; j < min(crossings.total, 4u); ++j) {
            TraceHit hit = crossings.points[j];
            vec3 hitPoint = ray.origin.xyz + ray.direction.xyz * hit.distance;
            float r = distance(hitPoint, point);
            if (!(r < radius)) {
                continue;
            }
            PathFace face = PathLoadFace(hit.primitiveIndex);
            vec3 geometric = uintBitsToFloat(face.geometricBits.xyz);
            vec3 pdf = probability * abs(geometric * axes);
            float power = dot(pdf, pdf);
            if (!(power > 0.0)) {
                continue;
            }
            // The cubic normalization and one factor of the chosen PDF cancel.
            float ratio = (radius - r) / (radius - disk);
            float weight = correction * (pdf.x / power) * (ratio * ratio * ratio);
            sum += PathProbeNormal(face, PathBarycentric(hit)) * weight;
        }
    }
    float norm = dot(sum, sum);
    if (!(norm > 0.0) || !PathIsFinite(norm)) {
        return normal;
    }
    return (front ? sum : -sum) * inversesqrt(norm);
}
