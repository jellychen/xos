#include <metal_stdlib>
#include <metal_raytracing>

using namespace metal;
using namespace metal::raytracing;

struct TraceRay { float4 origin; float4 direction; };
struct TraceHit { float distance; float u; float v; uint primitiveIndex; };

TraceHit QueryHardwareClosest(TraceRay input, primitive_acceleration_structure structure) {
    ray query(input.origin.xyz, input.direction.xyz, input.origin.w, input.direction.w);
    intersector<triangle_data> intersector;
    intersector.assume_geometry_type(geometry_type::triangle);
    const auto result = intersector.intersect(query, structure);
    TraceHit hit = {input.direction.w, 0.0, 0.0, 0xffffffffu};
    if (result.type == intersection_type::triangle && result.distance < input.direction.w) {
        hit = {result.distance, result.triangle_barycentric_coord.x,
               result.triangle_barycentric_coord.y, result.primitive_id};
    }
    return hit;
}

kernel void TraceRays(
    const device TraceRay* rays [[buffer(0)]],
    device TraceHit* hits [[buffer(1)]],
    primitive_acceleration_structure structure [[buffer(2)]],
    constant uint& rayCount [[buffer(5)]],
    uint index [[thread_position_in_grid]]) {
    if (index < rayCount) {
        hits[index] = QueryHardwareClosest(rays[index], structure);
    }
}
