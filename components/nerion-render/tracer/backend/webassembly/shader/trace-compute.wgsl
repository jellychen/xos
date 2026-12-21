struct TraceRay { origin: vec4f, direction: vec4f }
struct TraceHit { distance: f32, u: f32, v: f32, primitiveIndex: u32 }
struct TraceNode { low: vec4f, high: vec4f }
struct TracePrimitive { a: vec4f, b: vec4f, c: vec4f }
struct QuerySize { rays: u32, nodes: u32, padding: vec2u }

@group(0) @binding(0) var<storage, read> rays: array<TraceRay>;
@group(0) @binding(1) var<storage, read_write> hits: array<TraceHit>;
@group(0) @binding(2) var<storage, read> nodes: array<TraceNode>;
@group(0) @binding(3) var<storage, read> primitives: array<TracePrimitive>;
@group(0) @binding(4) var<uniform> size: QuerySize;

fn IntersectsBounds(node: TraceNode, ray: TraceRay, inverse: vec3f, limit: f32) -> bool {
    var nearDistance = ray.origin.w;
    var farDistance = limit;
    for (var axis: u32 = 0; axis < 3; axis++) {
        let origin = ray.origin[axis];
        let heading = ray.direction[axis];
        if (heading == 0) {
            if (origin < node.low[axis] || origin > node.high[axis]) { return false; }
        } else {
            let low = node.low[axis] - origin;
            let high = node.high[axis] - origin;
            let inv = inverse[axis];
            var a = low / heading;
            var b = high / heading;
            if (abs(inv) <= 3.402823466e+38) {
                a = low * inv;
                b = high * inv;
            }
            nearDistance = max(nearDistance, min(a, b));
            farDistance = min(farDistance, max(a, b));
        }
    }
    return nearDistance <= farDistance;
}

@compute @workgroup_size(64)
fn TraceRays(@builtin(global_invocation_id) invocation: vec3u) {
    let index = invocation.x;
    if (index >= size.rays) { return; }
    let ray = rays[index];
    let inverse = vec3f(1) / ray.direction.xyz;
    var hit = TraceHit(ray.direction.w, 0, 0, 0xffffffffu);
    var cursor = 0u;
    while (cursor < size.nodes) {
        let node = nodes[cursor];
        if (!IntersectsBounds(node, ray, inverse, hit.distance)) {
            cursor = bitcast<u32>(node.low.w);
            continue;
        }
        cursor++;
        let primitiveIndex = bitcast<u32>(node.high.w);
        if (primitiveIndex == 0xffffffffu) { continue; }
        let primitive = primitives[primitiveIndex];
        let ab = primitive.b.xyz - primitive.a.xyz;
        let ac = primitive.c.xyz - primitive.a.xyz;
        let p = cross(ray.direction.xyz, ac);
        let determinant = dot(ab, p);
        if (determinant == 0) { continue; }
        let delta = ray.origin.xyz - primitive.a.xyz;
        let q = cross(delta, ab);
        let u = dot(delta, p) / determinant;
        let v = dot(ray.direction.xyz, q) / determinant;
        let t = dot(ac, q) / determinant;
        if (u >= 0 && v >= 0 && u + v <= 1 && t >= ray.origin.w && t < hit.distance) {
            hit = TraceHit(t, u, v, primitiveIndex);
        }
    }
    hits[index] = hit;
}
