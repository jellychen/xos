/**
 * @file path-occlusion.glsl
 * @brief Query material rays and ambient visibility at one Vulkan path vertex.
 */

/**
 * @brief Per-invocation pixel and bounce seed followed by the absolute sample.
 * @details Receiver and sampled emitter share these dimensions. Replaying a
 * branch for a BSDF weight must leave the transport generator untouched.
 */
uvec2 pathOcclusionKey;

/**
 * @brief Fold a lower octahedral hemisphere with a positive sign at zero.
 * @param uv Signed planar coordinates before the fold.
 * @return Mirrored coordinates for encoding or decoding.
 */
vec2 PathFoldDirection(vec2 uv) {
    vec2 orientation = mix(vec2(1.0), vec2(-1.0), lessThan(uv, vec2(0.0)));
    return orientation * (1.0 - abs(uv.yx));
}

/**
 * @brief Pack a procedural normal into a single scalar machine register.
 * @param axis Signed unnormalized world-space vector.
 * @return Exactly representable pair of 12-bit coordinates or -2 for a zero axis.
 */
float PathPackDirection(vec3 axis) {
    vec3 extent = abs(axis);
    float scale = max(extent.x, max(extent.y, extent.z));
    if (!(scale > 0.0) || !PathIsFinite(scale)) {
        return -2.0;
    }
    axis /= scale;
    vec2 uv = axis.xy / (abs(axis.x) + abs(axis.y) + abs(axis.z));
    if (axis.z < 0.0) {
        uv = PathFoldDirection(uv);
    }
    vec2 code = sign(uv) * floor(abs(uv) * 2047.0 + 0.5) + 2047.0;
    return code.x + code.y * 4096.0;
}

/**
 * @brief Recover a unit hemisphere axis from the normal operand.
 * @param code Packed, nonnegative normal coordinates.
 * @return World-space unit direction.
 */
vec3 PathUnpackDirection(uint code) {
    vec2 uv = (vec2(code & 4095u, code >> 12u) - 2047.0) / 2047.0;
    float z = 1.0 - abs(uv.x) - abs(uv.y);
    return normalize(vec3(z < 0.0 ? PathFoldDirection(uv) : uv, z));
}

/**
 * @brief Resolve the placement owning a triangle independently of material groups.
 * @param table First packed attribute row of the placement table.
 * @param triangle Primitive in original capture order.
 * @return Draw index of the first group of this mesh instance.
 */
uint PathProbeOwner(uint table, uint triangle) {
    uint draw = sceneWords[sceneWords[2] + triangle * 8u + 3u];
    return uint(PathLoadAttribute(table + draw).x);
}

/**
 * @brief Traverse geometry without invoking material shading recursively.
 * @param ray World-space interval with the authored direction and exclusive upper bound.
 * @param source Global primitive to exclude, or the miss sentinel for a displaced ray.
 * @param table Placement table base for local probes, zero for unrestricted probes.
 * @param owner Placement of the receiver for local probes.
 * @param anyHit Stop at the first blocker for ambient visibility.
 * @return Closest eligible hit for a material ray, any blocker for visibility, or a miss.
 */
TraceHit PathProbe(TraceRay ray, uint source, uint table, uint owner, bool anyHit) {
    TraceHit hit = TraceHit(ray.direction.w, 0.0, 0.0, kPathMiss);
#if NXR_TRACE_NATIVE
    /*
     * The BLAS normally commits opaque triangles automatically. Request
     * candidates so a rejected source or other instance cannot hide the
     * first eligible surface, even when two intersections share a distance.
     */
    rayQueryEXT query;
    uint flags = gl_RayFlagsNoOpaqueEXT;
    if (anyHit) {
        flags |= gl_RayFlagsTerminateOnFirstHitEXT;
    }
    rayQueryInitializeEXT(query, scene, flags, 255u, ray.origin.xyz, ray.origin.w,
                          ray.direction.xyz, ray.direction.w);
    while (rayQueryProceedEXT(query)) {
        if (rayQueryGetIntersectionTypeEXT(query, false) != gl_RayQueryCandidateIntersectionTriangleEXT) {
            continue;
        }
        uint id = rayQueryGetIntersectionPrimitiveIndexEXT(query, false);
        if (id != source && rayQueryGetIntersectionTEXT(query, false) < ray.direction.w &&
            (table == 0u || PathProbeOwner(table, id) == owner)) {
            rayQueryConfirmIntersectionEXT(query);
        }
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) == gl_RayQueryCommittedIntersectionTriangleEXT) {
        hit.primitiveIndex = rayQueryGetIntersectionPrimitiveIndexEXT(query, true);
        if (!anyHit) {
            vec2 weights = rayQueryGetIntersectionBarycentricsEXT(query, true);
            hit.distance = rayQueryGetIntersectionTEXT(query, true);
            hit.u = weights.x;
            hit.v = weights.y;
        }
    }
#else
    /*
     * The software path uses the same threaded tree, parallel slab handling
     * and shared-edge predicate as ordinary intersections. Tighten the
     * interval on every eligible hit when the nearest surface is required.
     */
    vec3 inverse = 1.0 / ray.direction.xyz;
    bool regular = all(lessThanEqual(abs(inverse), vec3(3.0e38))) &&
                   all(notEqual(ray.direction.xyz, vec3(0.0)));
    for (uint i = 0u; i < dispatch.tile.w;) {
        TraceNode node = nodes[i];
        if (!IntersectsBounds(node, ray, inverse, hit.distance, regular)) {
            i = floatBitsToUint(node.low.w);
            continue;
        }
        ++i;
        uint id = floatBitsToUint(node.high.w);
        if (id == kPathMiss || id == source) {
            continue;
        }
        if (table != 0u && PathProbeOwner(table, id) != owner) {
            continue;
        }
        if (TraceTriangle(ray, id, hit) && anyHit) {
            break;
        }
    }
#endif
    return hit;
}

/**
 * @brief Average cosine-weighted hemisphere accessibility at a surface or mesh light.
 * @param origin Unbiased hit position.
 * @param normal Shading normal before per-leaf perturbations.
 * @param source Triangle emitting the probe rays.
 * @param radius Maximum distance in world units.
 * @param settings Branch count in bits 0..7, inside and local in bits 8 and 9.
 * @param code Packed custom axis, -1 for the original normal or -2 for a zero vector.
 * @return Unoccluded fraction in [0, 1].
 */
float PathAmbientOcclusion(vec3 origin, vec3 normal, uint source, float radius, uint settings, float code) {
    uint count = settings & 255u;
    if (count == 0u || !(radius > 0.0) || code == -2.0) {
        return 1.0;
    }
    vec3 n = normal;
    if (code >= 0.0) {
        n = PathUnpackDirection(uint(code));
    }
    if (!(dot(n, n) > 0.0)) {
        return 1.0;
    }
    if ((settings & 256u) != 0u) {
        n = -n;
    }
    vec3 axis = all(equal(n.xxx, n)) ? vec3(-1, 1, 1) : vec3(1);
    vec3 tangent = normalize(cross(axis, n));
    vec3 bitangent = cross(n, tangent);
    uint table = 0u;
    uint owner = 0u;
    if ((settings & 512u) != 0u) {
        table = uint(uintBitsToFloat(sceneWords[sceneWords[0] + 71u]));
        owner = PathProbeOwner(table, source);
    }

    /*
     * Adjacent triangles can hit a rounded origin on a shared edge. Keep
     * the original line and reject a short, radius-limited interval in both
     * traversal modes, including probes far from the world origin.
     */
    vec3 extent = abs(origin);
    float scale = max(max(extent.x, extent.y), max(extent.z, radius));
    float minimum = min(radius * 0.00006103515625, scale * 0.000000476837158203125);

    /*
     * Branch indices advance across camera samples and batches. Projecting
     * a uniform disk onto the hemisphere supplies the cosine distribution.
     */
    uvec2 shifts = uvec2(PathPermute(pathOcclusionKey.x ^ 0x94d32ad1u),
                         PathPermute(pathOcclusionKey.x ^ 0xe41c6a07u));
    uint first = pathOcclusionKey.y * count;
    uint visible = 0u;
#ifdef GL_EXT_control_flow_attributes
    [[dont_unroll]]
#endif
    for (uint i = 0u; i < count; ++i) {
        vec2 square = vec2(PathProceduralPair(first + i, shifts) >> 8u) / 8388608.0 - 1.0;
        vec2 polar = PathConcentricDiskPolar(square);
        vec2 disk = polar.x * vec2(cos(polar.y), sin(polar.y));
        float height = sqrt(max(0.0, 1.0 - dot(disk, disk)));
        vec3 direction = tangent * disk.x + bitangent * disk.y + n * height;
        TraceRay ray = TraceRay(vec4(origin, minimum), vec4(direction, radius));
        visible += uint(PathProbe(ray, source, table, owner, true).primitiveIndex == kPathMiss);
    }
    return float(visible) / float(count);
}
