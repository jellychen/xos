TraceHit QueryHardwareClosest(TraceRay ray) {
    rayQueryEXT query;
    rayQueryInitializeEXT(query, scene, gl_RayFlagsOpaqueEXT, 255u,
        ray.origin.xyz, ray.origin.w, ray.direction.xyz, ray.direction.w);
    while (rayQueryProceedEXT(query)) {
    }
    TraceHit hit = TraceHit(ray.direction.w, 0.0, 0.0, 0xffffffffu);
    if (rayQueryGetIntersectionTypeEXT(query, true) == gl_RayQueryCommittedIntersectionTriangleEXT) {
        float distance = rayQueryGetIntersectionTEXT(query, true);
        if (distance < ray.direction.w) {
            vec2 barycentric = rayQueryGetIntersectionBarycentricsEXT(query, true);
            hit = TraceHit(distance, barycentric.x, barycentric.y,
                rayQueryGetIntersectionPrimitiveIndexEXT(query, true));
        }
    }
    return hit;
}
