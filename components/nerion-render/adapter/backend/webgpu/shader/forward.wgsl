// Forward pass for WebGPU. Clip depth is zero to one and texture coordinates are top down.
struct Light {
    position: vec4f,
    energy: vec4f,
    cone: vec4f,
    decay: vec4f,
}

struct Frame {
    projection: mat4x4f,
    eye: vec4f,
    ambient: vec4f,
    gradient: array<vec4f, 3>,
    environmentRotation: vec4f,
    skyRotation: vec4f,
    gain: vec4f,
    lights: array<Light, 64>,
    right: vec4f,
    up: vec4f,
    forward: vec4f,
}

@group(0) @binding(0) var<uniform> frame: Frame;
@group(0) @binding(1) var radiance: texture_2d<f32>;
@group(0) @binding(2) var sky: texture_2d<f32>;
@group(0) @binding(3) var linearSampler: sampler;
@group(0) @binding(4) var<storage, read> angular: array<vec4f>;
@group(0) @binding(5) var<storage, read> optical: array<u32>;
@group(0) @binding(6) var closureLookup: texture_2d<f32>;
@group(1) @binding(0) var baseMap: texture_2d<f32>;
@group(1) @binding(1) var baseSampler: sampler;
@group(1) @binding(2) var glowMap: texture_2d<f32>;
@group(1) @binding(3) var glowSampler: sampler;
@group(1) @binding(4) var normalMap: texture_2d<f32>;
@group(1) @binding(5) var normalSampler: sampler;
@group(1) @binding(6) var parametersMap: texture_2d<f32>;
@group(1) @binding(7) var parametersSampler: sampler;

// Keep the CPU ShadowUniforms layout intact. A signed one-based face selects
// one planar map, a pair of cascades or a six-face point light.
struct ShadowAtlas {
    atlas: vec4f,
    raster: vec4f,
    lights: array<vec4f, 64>,
    strength: array<vec4f, 6>,
    penumbra: array<vec4f, 6>,
    projection: array<mat4x4f, 24>,
    cascade: array<vec4f, 24>,
    viewDepth: vec4f,
    bounds: array<vec4f, 24>,
}

@group(0) @binding(7) var<uniform> shadows: ShadowAtlas;
@group(0) @binding(8) var shadowDepth: texture_depth_2d;

// Both passes consume the same world-space triangle stream. Each caster
// instance selects a tile and face policy. Only masked or clipped casters
// need auxiliary rows, indexed after all vertex attribute planes.
struct Caster {
    @builtin(position) clip: vec4f,
    @location(0) world: vec3f,
    @location(1) @interpolate(flat) command: u32,
    @location(2) maskUV: vec4f,
}

@vertex fn projectCaster(@location(0) position: vec4f, @builtin(vertex_index) vertexId: u32,
                @builtin(instance_index) command: u32) -> Caster {
    let face = command & 31u;
    let rows = command >> 7u;
    var uv = vec4f(0);
    if rows != 0u {
        let mask = angular[rows - 1u];
        if mask.y > 0 {
            uv = angular[rows + u32(abs(mask.w)) + (vertexId - u32(mask.z))];
        }
    }
    let clip = shadows.projection[face] * vec4f(position.xyz, 1);
    return Caster(clip, position.xyz, command, uv);
}

@fragment fn cover(v: Caster, @builtin(front_facing) front: bool) {
    let side = (v.command >> 5u) & 3u;
    if side < 2u && front != (side == 0u) { discard; }
    let rows = v.command >> 7u;
    if rows == 0u { return; }
    let mask = angular[rows - 1u];
    let count = u32(abs(mask.w));
    var outside = 0u;
    for (var i = 0u; i < count; i++) {
        let plane = angular[rows + i];
        if dot(plane, vec4f(v.world, 1)) < 0 { outside++; }
    }
    if outside != 0u && (mask.w > 0 || outside == count) { discard; }
    if mask.y > 0 {
        let alpha = textureSampleLevel(baseMap, baseSampler, v.maskUV.xy, 0).a;
        let coverage = textureSampleLevel(glowMap, glowSampler, v.maskUV.zw, 0).g;
        if alpha * coverage * mask.x < mask.y { discard; }
    }
}

fn cubeFace(ray: vec3f) -> u32 {
    let d = abs(ray);
    if d.x >= max(d.y, d.z) { return select(1u, 0u, ray.x >= 0); }
    if d.y >= d.z { return select(3u, 2u, ray.y >= 0); }
    return select(5u, 4u, ray.z >= 0);
}

// Map from positive-up NDC to a top-down texel, snapping before flipping Y.
// Integer fetches keep a depth comparison inside its own tile at every edge.
fn atlasDepth(face: u32, ndc: vec2f) -> f32 {
    let columns = u32(shadows.atlas.x);
    let size = shadows.atlas.w;
    let inset = shadows.cascade[face].w;
    let texel = floor((ndc * 0.5 + 0.5) * (size - 2 * inset) + inset + size * 4e-7);
    let local = clamp(texel, vec2f(0), vec2f(size - 1));
    let base = vec2u(face % columns, face / columns) * u32(size);
    return textureLoad(shadowDepth, base + vec2u(vec2f(local.x, size - 1 - local.y)), 0);
}

// Use equal-area disk samples in the plane perpendicular to the light.
// Lift the disk into a cone bounded at 45 degrees on steep receivers.
fn shadowLayer(first: u32, layer: u32, options: vec4f, p: vec3f, ng: vec3f,
               l: vec3f, origin: vec3f, pixel: vec2f) -> f32 {
    let cube = options.x < 0;
    let face = layer + select(0u, cubeFace(p - origin), cube);
    let transform = shadows.projection[face];
    let center = transform * vec4f(p, 1);
    if center.w <= 0 { return 1; }
    let ndc = center.xyz / center.w;
    if max(abs(ndc.x), abs(ndc.y)) > 1.00001 || ndc.z < 0 || ndc.z > 1 { return 1; }
    let strength = shadows.strength[first / 4u][first % 4u];
    let slope = saturate(abs(dot(ng, l)));
    let sine = sqrt(max(0.0, 1 - slope * slope));
    let axis = select(ng, reflect(ng, l), dot(ng, l) < 0);
    let width = shadows.atlas.w - 2 * shadows.cascade[face].w;
    let scale = length(vec3f(transform[0].x, transform[1].x, transform[2].x));
    let radius = 1.41421356 * center.w / (width * scale);
    // Conservative surface offset for quantized normals and adjacent polygons.
    let start = p + axis * (options.z + radius * (sine / cos(0.534) + 0.195));
    // Orthographic bounds include the nominal PCF disk and two spare texels.
    // Test the displaced center, leaving another radius for the steep-slope
    // correction. Unbounded geometry and perspective lights always sample.
    if (u32(shadows.raster.y) & (1u << face)) != 0u {
        let anchor = transform * vec4f(start, 1);
        let bounds = shadows.bounds[face];
        let outside = max(bounds.xy - anchor.xy, anchor.xy - bounds.zw);
        if anchor.z + options.y <= 1 && max(outside.x, outside.y) > 2 * options.w / width {
            return 1;
        }
    }
    var filterWidth = options.w;
    let penumbra = shadows.penumbra[face / 4u][face % 4u];
    if penumbra > 0 && filterWidth > 0 {
        // Estimate the distance to the first blocker in the sun projection.
        // A clear center can still have blockers within the light footprint.
        var separation = 0.0;
        var hits = 0.0;
        let step = 1.41421356 * filterWidth / width;
        for (var j = 0u; j < 5u; j++) {
            let d = select(vec2f(0), vec2f(select(-step, step, (j & 1u) != 0u),
                            select(-step, step, (j & 2u) != 0u)), j != 4u);
            let gap = ndc.z + options.y - atlasDepth(face, ndc.xy + d);
            separation += max(gap, 0.0);
            hits += select(0.0, 1.0, gap > 0);
        }
        filterWidth = min(filterWidth, separation * penumbra * width / max(hits, 1.0));
    }
    let basis = select(vec3f(0, 1, 0), vec3f(1, 0, 0), abs(l.y) > 0.9);
    let xAxis = normalize(cross(l, basis));
    let yAxis = cross(l, xAxis);
    let cone = min(1.0, sine / max(slope, 1e-6));
    let count = select(select(5u, 12u, shadows.raster.w > 0), 1u, filterWidth == 0);
    let angle = 6.28318531 * fract(52.9829189 * fract(dot(pixel, vec2f(0.06711056, 0.00583715))));
    var blocked = 0.0;
    for (var i = 0u; i < count; i++) {
        let phi = angle + 2.39996323 * f32(i);
        let r = sqrt((f32(i) + 0.5) / f32(count));
        let offset = (cos(phi) * xAxis + sin(phi) * yAxis + cone * l) * r;
        let tap = start + (offset + axis * max(sine - slope, 0.0)) * (filterWidth * radius);
        // A disk that straddles a point-light seam projects into two tiles.
        let tile = layer + select(0u, cubeFace(tap - origin), cube);
        let clip = shadows.projection[tile] * vec4f(tap, 1);
        if clip.w > 0 {
            let coord = clip.xyz / clip.w;
            if coord.z + options.y > atlasDepth(tile, coord.xy) { blocked += 1; }
        }
    }
    return 1 - strength * blocked / f32(count);
}

fn shadowVisibility(index: u32, p: vec3f, ng: vec3f, l: vec3f, pixel: vec2f) -> f32 {
    let options = shadows.lights[index];
    if options.x == 0 { return 1; }
    let first = u32(abs(options.x)) - 1u;
    let origin = frame.lights[index].position.xyz;
    if shadows.cascade[first].w == 0 {
        return shadowLayer(first, first, options, p, ng, l, origin, pixel);
    }
    // Composite far to near, fading out at the final cascade boundary.
    let depth = dot(shadows.viewDepth, vec4f(p, 1));
    var value = 1.0;
    for (var i = 2u; i > 0u; i--) {
        let face = first + i - 1u;
        let limits = shadows.cascade[face].xyz;
        if depth >= limits.x && depth < limits.y {
            let local = shadowLayer(first, face, options, p, ng, l, origin, pixel);
            value = mix(local, value, smoothstep(limits.z, limits.y, depth));
        }
    }
    return value;
}

struct Vertex {
    @location(0) position: vec4f,
    @location(1) normal: vec4f,
    @location(2) tint: vec4f,
    @location(3) emission: vec4f,
    @location(4) uv: vec4f,
    @location(5) bump: vec4f,
    @location(6) detail: vec4f,
}

struct Projected {
    @builtin(position) clip: vec4f,
    @location(0) position: vec4f,
    @location(1) normal: vec4f,
    @location(2) tint: vec4f,
    @location(3) emission: vec4f,
    @location(4) uv: vec4f,
    @location(5) bump: vec4f,
    @location(6) detail: vec4f,
    @location(7) @interpolate(flat) root: u32,
    @location(8) cornerAndUV: vec4f,
    @location(9) generator: vec3f,
    @location(10) layerColor: vec4f,
    @location(11) @interpolate(flat) layerAndMirror: u32,
    @location(12) uvTangent: vec4f,
    @location(13) restPosition: vec3f,
}

@vertex fn project(v: Vertex, @builtin(vertex_index) vertexId: u32) -> Projected {
    var clip = frame.projection * vec4f(v.position.xyz, 1);
    if v.position.w < 0 {
        clip = vec4f(v.position.xy, 1, 1);
    }
    let slot = vertexId % 3u;
    let corner = vec2f(select(0.0,1.0,slot == 0u),select(0.0,1.0,slot == 1u));
    let planes = u32(frame.forward.w);
    let uvMask = u32(frame.up.w);
    let uvPlanes = uvMask & 1u;
    let stride = planes + countOneBits(uvMask);
    let offset = vertexId * stride;
    var rest = vec3f(0);
    if (uvMask & 4u) != 0u { rest = angular[offset + stride - 1u].xyz; }
    var primary = vec2f(0);
    if uvPlanes != 0u { primary = angular[offset + planes].xy; }
    var uvTangent = vec4f(0);
    if (uvMask & 2u) != 0u { uvTangent = angular[offset + planes + uvPlanes]; }
    var attributes = vec4f(0);
    var layerColor = vec4f(0);
    if planes > 0u { attributes = angular[offset]; }
    if planes == 2u { layerColor = angular[offset + 1u]; }
    /*
     * A reflection reverses primitive winding. Preserve the layer slot in
     * the low bits and correct front_facing without reordering the corners.
     */
    var detail = v.detail;
    let receiver = detail.w >= 15.0;
    detail.w -= select(0.0, 16.0, receiver);
    let mirrored = detail.w >= 7.0;
    detail.w -= select(0.0, 8.0, mirrored);
    let layerAndMirror = u32(attributes.w) | select(0u, 0x80000000u, mirrored)
                         | select(0u, 0x40000000u, receiver);
    return Projected(clip, v.position, v.normal, v.tint, v.emission, v.uv, v.bump, detail,
                     select(0u, u32(detail.z), detail.w < 0), vec4f(corner,primary), attributes.xyz, layerColor, layerAndMirror, uvTangent, rest);
}

// Project the world direction into one padded face of the prefiltered environment atlas.
fn lookup(atlas: texture_2d<f32>, direction: vec3f, rotation: vec4f, blur: f32, gain: f32) -> vec3f {
    let turn = 2 * cross(rotation.xyz, direction);
    let d = direction + rotation.w * turn + cross(rotation.xyz, turn);
    let a = abs(d);
    var face: i32;
    var point: vec2f;
    if a.x >= a.y && a.x >= a.z {
        face = select(1, 0, d.x >= 0);
        point = vec2f(select(d.z, -d.z, d.x >= 0), -d.y) / a.x;
    } else if a.y >= a.z {
        face = select(3, 2, d.y >= 0);
        point = vec2f(d.x, select(-d.z, d.z, d.y >= 0)) / a.y;
    } else {
        face = select(5, 4, d.z >= 0);
        point = vec2f(select(-d.x, d.x, d.z >= 0), -d.y) / a.z;
    }
    let size = vec2i(textureDimensions(atlas));
    let base = size.x / 3 - 2;
    var uv = vec2f(0.5);
    if base > 0 {
        let last = select(0, max(0, firstLeadingBit(base) - 3), size.y > 2 * (base + 2));
        let level = i32(round(blur * f32(last)));
        let extent = base >> u32(level);
        var origin = vec2i(0);
        if level > 0 { origin.y = 2 * (base + 2); }
        if level > 1 {
            origin.x = 3 * (base / 2 + 2);
            origin.y += 2 * (base / 2 - 2 * extent + 2 * (level - 2));
        }
        origin += vec2i(face % 3, face / 3) * (extent + 2);
        uv = (vec2f(origin) + 1 + (point * 0.5 + 0.5) * f32(extent)) / vec2f(size);
    }
    let texel = textureSampleLevel(atlas, linearSampler, uv, 0);
    return texel.rgb * abs(gain) * select(1.0, texel.a * 16, gain < 0);
}

fn display(rgb: vec3f, alpha: f32) -> vec4f {
    let c = max(rgb * frame.eye.w, vec3f(0));
    if frame.right.w == 0.0 { return vec4f(c, alpha); }
    let encoded = select(1.055 * pow(c, vec3f(1.0 / 2.4)) - 0.055, 12.92 * c, c <= vec3f(0.0031308));
    return vec4f(encoded, alpha);
}

/*
 * @brief Resolve a signed Layer Weight or Fresnel control at the fragment normal.
 * @param curve Signed exponent control or positive exterior IOR.
 * @param c Magnitude of the view cosine.
 * @param front Whether the viewer is on the exterior.
 * @return Linear incidence factor.
 */
fn incidenceCoefficient(curve: f32, c: f32, front: bool) -> f32 {
    if curve < 0 {
        if curve == -1 { return 0; }
        return 1 - pow(c, -curve - 1);
    }
    let eta = select(1 / curve, curve, front);
    let q = eta * eta - 1 + c * c;
    if q <= 0 { return 1; }
    let t = sqrt(q);
    let v = vec2f(c, c * eta * eta);
    let coefficient = (v - t) / (v + t);
    return 0.5 * dot(coefficient, coefficient);
}

/*
 * Evaluate every branch with the same derivatives, even when adjacent pixels
 * choose different masks. Each UV binding applies its own affine transform.
 */
struct SurfaceUV {
    camera: vec3f,
    position: vec3f,
    originalNormal: vec3f,
    trueNormal: vec3f,
    incoming: vec3f,
    weights: vec3f,
    cornerDx: vec3f,
    cornerDy: vec3f,
    planeDx: vec3f,
    planeDy: vec3f,
    primary: vec2f,
    uvTangent: vec4f,
    restPosition: vec3f,
    generator: vec3f,
    layerColor: vec4f,
    layer: u32,
    uv01: vec4f,
    uv23: vec4f,
    dx01: vec4f,
    dy01: vec4f,
    dx23: vec4f,
    dy23: vec4f,
}

struct MapSample {
    value: vec4f,
    dx: vec2f,
    dy: vec2f,
}

fn wrapTexel(i: i32, extent: i32, mode: u32) -> i32 {
    if mode == 0u { return clamp(i, 0, extent - 1); }
    let period = select(extent, extent * 2, mode == 2u);
    let r = i % period;
    let p = select(r, r + period, r < 0);
    return select(p, period - 1 - p, p >= extent);
}

/*
 * Wrap taps inside the logical source before applying its atlas origin.
 * The page format performs sRGB decoding before bilinear interpolation.
 */
fn pageTexel(slot: u32, flags: u32, origin: vec2i, size: vec2i, p: vec2i) -> vec4f {
    let ij = origin + vec2i(wrapTexel(p.x, size.x, flags & 3u),
                            wrapTexel(p.y, size.y, (flags >> 2u) & 3u));
    switch slot {
        case 0u: { return textureLoad(baseMap, ij, 0); }
        case 1u: { return textureLoad(glowMap, ij, 0); }
        case 2u: { return textureLoad(normalMap, ij, 0); }
        default: { return textureLoad(parametersMap, ij, 0); }
    }
}

fn readMap(offset: u32, fields: SurfaceUV) -> MapSample {
    if offset == 0u { return MapSample(vec4f(1), vec2f(0), vec2f(0)); }
    let route = vec4u(angular[offset]);
    let slot = route.x;
    let x = angular[offset + 1u];
    let y = angular[offset + 2u];
    let high = route.y >= 2u;
    let pair = select(fields.uv01, fields.uv23, high);
    let ddx = select(fields.dx01, fields.dx23, high);
    let ddy = select(fields.dy01, fields.dy23, high);
    let odd = (route.y & 1u) != 0u;
    let m = transpose(mat2x2f(x.xy, y.xy));
    let uv = m * select(pair.xy, pair.zw, odd) + vec2f(x.z, y.z);
    let dx = m * select(ddx.xy, ddx.zw, odd);
    let dy = m * select(ddy.xy, ddy.zw, odd);
    var color: vec4f;
    if route.w == 0u {
        switch slot {
            case 0u: { color = textureSampleGrad(baseMap, baseSampler, uv, dx, dy); }
            case 1u: { color = textureSampleGrad(glowMap, glowSampler, uv, dx, dy); }
            case 2u: { color = textureSampleGrad(normalMap, normalSampler, uv, dx, dy); }
            default: { color = textureSampleGrad(parametersMap, parametersSampler, uv, dx, dy); }
        }
    } else {
        let size = vec2f(x.w, y.w);
        let origin = vec2i(angular[offset + 3u].xy);
        let flags = route.z;
        let minify = max(dot(dx * size, dx * size), dot(dy * size, dy * size)) > 1;
        let linear = (flags & select(32u, 16u, minify)) != 0u;
        let pos = uv * size - select(0.0, 0.5, linear);
        let p = vec2i(floor(pos));
        let extent = vec2i(size);
        color = pageTexel(slot, flags, origin, extent, p);
        if linear {
            let t = fract(pos);
            let right = pageTexel(slot, flags, origin, extent, p + vec2i(1, 0));
            let bottom = pageTexel(slot, flags, origin, extent, p + vec2i(0, 1));
            let diagonal = pageTexel(slot, flags, origin, extent, p + vec2i(1));
            color = mix(mix(color, right, t.x), mix(bottom, diagonal, t.x), t.y);
        }
    }
    return MapSample(color, dx, dy);
}

/*
 * @brief Evaluate the linked scalar program from the forward storage buffer.
 * @param first Row of the first instruction.
 * @param count Number of validated instructions.
 * @param c Magnitude of the view cosine.
 * @param front Exterior boundary selector.
 * @param travel World distance from the fragment to the eye.
 * @param fields Interpolated UV channels and gradients for spatial weight masks.
 * @return Result of the final operation.
 */
fn evaluateSignal(first: u32, count: u32, c: f32, front: bool, travel: f32, fields: SurfaceUV) -> vec3f {
    var lanes: array<f32, 16>;
    var result = 0.0;
    for (var i = 0u; i < count; i++) {
        let row = angular[first + i];
        let flags = u32(row.x);
        var a = row.y;
        var b = row.z;
        if (flags & 64u) != 0u { a = lanes[u32(a)]; }
        if (flags & 128u) != 0u { b = lanes[u32(b)]; }
        var third = row.w;
        if (flags & 256u) != 0u { third = lanes[u32(third)]; }
        let op = flags & 63u;
        switch op {
            case 4u: { result = a + b; }
            case 5u: { result = a - b; }
            case 6u: { result = a * b; }
            case 7u: { result = select(a / b, 0, b == 0); }
            case 8u: { result = min(a, b); }
            case 9u: { result = max(a, b); }
            case 10u: { result = abs(a); }
            case 11u: { result = sqrt(max(a, 0)); }
            case 12u: { result = select(0.0, 1.0, a < b); }
            case 13u: { result = select(0.0, 1.0, a > b); }
            case 51u: { result = incidenceCoefficient(a, b, front); }
            case 14u: { result = incidenceCoefficient(a, c, front); }
            case 15u: { result = a * b + third; }
            case 16u: {
                if b == 0.0 {
                    result = 1.0;
                } else if a == 0.0 || (a < 0 && b != trunc(b)) {
                    result = 0.0;
                } else {
                    result = pow(abs(a), b);
                    if a < 0 && abs(b) % 2.0 == 1.0 { result = -result; }
                }
            }
            case 17u: {
                result = 0.0;
                if a > 0 && b > 0 && b != 1 { result = log(a) / log(b); }
            }
            case 18u: {
                result = 0;
                if a > 0 { result = inverseSqrt(a); }
            }
            case 19u: { result = exp(a); }
            case 20u: { result = sign(a); }
            case 21u: {
                let tolerance = max(third, 1.192092896e-7);
                result = select(0.0, 1.0, a == b || abs(a - b) <= tolerance);
            }
            case 22u, 23u: {
                let lower = op == 22u;
                result = select(max(a, b), min(a, b), lower);
                let d = third - abs(a - b);
                if d > 0 {
                    let ratio = d / third;
                    result += select(d, -d, lower) * ratio * ratio / 6;
                }
            }
            case 24u: { result = floor(a + 0.5); }
            case 25u: { result = floor(a); }
            case 26u: { result = ceil(a); }
            case 27u: { result = trunc(a); }
            case 28u: { result = fract(a); }
            case 29u: {
                result = 0;
                if b != 0 { result = a % b; }
            }
            case 30u, 32u: {
                result = 0;
                if b != 0 {
                    let lower = b * floor(a / b);
                    result = select(lower, a - lower, op == 30u);
                }
            }
            case 31u: {
                result = third;
                if b != third { result = a - (b - third) * floor((a - third) / (b - third)); }
            }
            case 33u: {
                result = 0;
                if b != 0 { result = abs(fract((a - b) / (2 * b)) * 2 * b - b); }
            }
            case 34u: { result = sin(a); }
            case 35u: { result = cos(a); }
            case 36u: { result = tan(a); }
            case 37u: { result = asin(clamp(a, -1.0, 1.0)); }
            case 38u: { result = acos(clamp(a, -1.0, 1.0)); }
            case 39u: { result = atan(a); }
            case 40u: {
                result = 0;
                if a != 0 || b != 0 { result = atan2(a, b); }
            }
            case 41u: { result = sinh(a); }
            case 42u: { result = cosh(a); }
            case 43u: { result = tanh(a); }
            case 44u: { result = radians(a); }
            case 45u: { result = degrees(a); }
            case 46u: { return vec3f(a, b, third); }
            case 47u: { result = select(select(0.0, 1.0, a == 0), travel, a == 8); }
            case 50u: {
                let axis = u32(a) % 3u;
                if a < 3 { result = fields.position[axis]; }
                else if a < 6 { result = fields.originalNormal[axis]; }
                else if a < 9 { result = fields.trueNormal[axis]; }
                else if a < 12 { result = fields.incoming[axis]; }
                else if a == 12 { result = select(1.0, 0.0, front); }
                else if a < 15 { result = fields.weights[u32(a) - 13u]; }
                else if a == 15 {
                    let u = fields.cornerDx;
                    let v = fields.cornerDy;
                    var widths = vec3f(0);
                    if b == 2 {
                        widths = fields.weights * 3.0 / max(sqrt(u * u + v * v), vec3f(1e-30));
                    } else if b == 1 {
                        let rate = (length(fields.planeDx) + length(fields.planeDy)) /
                                   max(length(u) + length(v), 1e-30);
                        widths = fields.weights * (rate * (vec3f(1) - fields.weights)) * 2.0;
                    }
                    result = min(widths.x, min(widths.y, widths.z));
                }
                else if a < 19 {
                    let side = cross(fields.generator,fields.originalNormal);
                    let axisT = cross(fields.originalNormal, side / max(length(side), 1e-30));
                    result = axisT[u32(a) - 16u];
                } else if a == 31 {
                    result = fields.restPosition[u32(b)];
                } else if a >= 27 {
                    result = fields.uvTangent[u32(a) - 27u];
                } else if a >= 25 {
                    result = fields.primary[u32(a) - 25u];
                } else if a >= 21 {
                    let selected = fields.layer >= 2u && (b == 0 || fields.layer == u32(b) + 2u);
                    result = select(select(0.0,1.0,a == 24), fields.layerColor[u32(a) - 21u], selected);
                } else { result = select(0.0,0.5,a == 19); }
            }
            case 49u: {
                let axis = fields.camera[min(u32(a), 2u)] / max(travel, 1e-30);
                result = select(axis, select(abs(fields.camera.z), travel, a == 4), a >= 3);
            }
            case 48u: { result = readMap(u32(a), fields).value.r; }
            default: { return vec3f(0); }
        }
        if (flags & 512u) != 0u { result = saturate(result); }
        lanes[flags >> 10u] = result;
    }
    return vec3f(result);
}

/**
 * @brief Apply a material's three-row response to the current fragment.
 * @param offset Zero-based row address of the channel.
 * @param normal Oriented world normal.
 * @param eye View vector toward the eye.
 * @param front Exterior boundary selector.
 * @param travel World distance to the camera in the forward pass.
 * @param fields Camera coordinates and texture derivatives at the fragment.
 * @return Linear angular gain or one for an unconnected channel.
 */
fn angularGain(offset: u32, normal: vec3f, eye: vec3f, front: bool, travel: f32, fields: SurfaceUV) -> vec3f {
    let control = angular[offset];
    if control.w == 0 { return vec3f(1); }
    let a = angular[offset + 1u];
    let b = angular[offset + 2u].xyz;
    if control.w == -0.25 {
        let value = evaluateSignal(offset + u32(control.x), u32(control.y), abs(dot(normal, eye)), front, travel, fields);
        if a.w == 0 { return value; }
        return mix(a.xyz, b, select(value, saturate(value), a.w > 0));
    }
    var axis = normal;
    if a.w != 0 {
        axis = control.xyz * inverseSqrt(max(1e-20, dot(control.xyz, control.xyz)));
    }
    let c = abs(dot(axis, eye));
    return mix(a.xyz, b, incidenceCoefficient(control.w, c, front));
}

// Each word stores two half coefficients. The matrix and split sum use
// different resolutions but the same nonlinear view coordinate.
fn matrixAt(i: u32) -> vec4f {
    return vec4f(unpack2x16float(optical[2*i]), unpack2x16float(optical[2*i+1]));
}

fn graphMatrix(r: f32, nv: f32) -> vec4f {
    let p = vec2f(r, sqrt(1-nv)) * 63;
    let ij = min(vec2u(p), vec2u(62));
    let i = ij.x + 64 * ij.y;
    let t = p - vec2f(ij);
    return mix(mix(matrixAt(i), matrixAt(i+1), t.x),
               mix(matrixAt(i+64), matrixAt(i+65), t.x), t.y);
}

fn integral(i: u32) -> vec2f {
    return unpack2x16float(optical[8192+i]);
}

fn scalarAt(i: u32) -> f32 {
    return integral(i/2)[i & 1u];
}

fn sampleGrid(i: u32, width: u32, t: vec2f) -> f32 {
    return mix(mix(scalarAt(i), scalarAt(i+1), t.x),
               mix(scalarAt(i+width), scalarAt(i+width+1), t.x), t.y);
}

fn transmissionGrid(power: f32, horizon: f32, r: f32) -> f32 {
    let p = vec3f(15 * sqrt(sqrt(power)), 15 * horizon, min(16 * r, 15.0));
    let ijk = min(vec3u(p), vec3u(14));
    let t = p - vec3f(ijk);
    let i = 3072u + ijk.x + ijk.y * 16 + ijk.z * 256;
    return mix(sampleGrid(i, 16, t.xy), sampleGrid(i+256, 16, t.xy), t.z);
}

struct Boundary {
    reflection: vec3f,
    transmission: vec3f,
}

fn dielectric(basis: vec2f, horizon: f32, r: f32, power: f32, tint: vec3f,
              through: vec3f, multi: bool) -> Boundary {
    if power <= 0 { return Boundary(vec3f(0), through); }
    let grazing = min(1.0, (2.33 / 0.33) * sqrt(power));
    let f0 = saturate(tint * power);
    let btdf = transmissionGrid(power, horizon, r);
    var gain = vec3f(1);
    if multi {
        let loss = 1 - (power * basis.x + basis.y + (1-power) * btdf);
        let average = select(f0 + (vec3f(grazing)-f0) / 21, through, dot(through, through) > 0);
        gain /= max(1 - loss * average, vec3f(1e-6));
    }
    return Boundary((f0*basis.x + vec3f(grazing*basis.y)) * gain,
                    (1-f0) * btdf * through * gain);
}

struct GraphLight {
    reflection: vec3f,
    transmission: vec3f,
    diffuse: vec3f,
    matrix: vec4f,
}

fn evaluateGraph(color: vec3f, metal: f32, r: f32, nv: f32, spec: vec4f,
                 controls: vec4f) -> GraphLight {
    var result: GraphLight;
    let code = u32(spec.w);
    if code == 9u {
        result.transmission = max(color, vec3f(0));
        return result;
    }
    if code == 4u {
        result.diffuse = color;
        return result;
    }
    // Reflection width passes through the ten-bit deferred parameter channel.
    // The material itself uses the full grid already resident in optical storage.
    result.matrix = graphMatrix(round(r * 1023.0) / 1023.0, nv);
    let horizon = sqrt(1-nv);
    /*
     * Interpolate the half-float split-sum grid at texel centers. Leave the
     * independent rank channel unfiltered when selecting a closure below.
     */
    let uv = (vec2f(r, horizon) * 63.0 + 0.5) / 64.0;
    let full = textureSampleLevel(closureLookup, linearSampler, uv, 0).rgb;
    let basis = full.xy;
    let edge = full.z;
    let multi = code < 4u;
    let model = code & 3u;
    let loss = 1 - basis.x - basis.y;
    let rho = saturate(color);
    let amplitude = (controls.x - 1) / (controls.x + 1);
    let power = amplitude * amplitude;
    if model == 1u {
        result.reflection = color * (basis.x + basis.y);
        if multi { result.reflection /= max(1 - loss * rho, vec3f(1e-6)); }
    } else if model == 3u {
        let glass = dielectric(basis, horizon, r, power, vec3f(1), vec3f(1), multi);
        result.reflection = color * glass.reflection;
        result.transmission = color * glass.transmission;
    } else {
        if metal > 0 {
            var conductor = rho * basis.x + vec3f(basis.y);
            if multi { conductor /= max(1 - loss * (rho + (1 - rho) / 21), vec3f(1e-6)); }
            let atPeak = rho + (1 - rho) * 0.462664366;
            conductor -= (1 - spec.rgb) * atPeak * (17.6513846 * edge);
            result.reflection = metal * max(conductor, vec3f(0));
        }
        if metal < 1 && controls.y < 1 {
            let paint = dielectric(basis, horizon, r, saturate(power * controls.z), spec.rgb, vec3f(0), multi);
            let weight = (1-metal) * (1-controls.y);
            result.reflection += weight * paint.reflection;
            let a = paint.reflection;
            result.diffuse = color * weight * max(0.0, 1-max(a.x, max(a.y, a.z)));
        }
        if metal < 1 && controls.y > 0 {
            let solid = dielectric(basis, horizon, r, power, spec.rgb, sqrt(rho), multi);
            let weight = (1-metal) * controls.y;
            result.reflection += weight * solid.reflection;
            result.transmission = weight * solid.transmission;
        }
    }
    return result;
}

// Combine the shared-exponent lighting and ten-bit closure without allocating
// intermediate render targets. Preserve highlights outside the packed range.
fn packedLight(color: vec3f, light: vec3f, twoSurfaces: bool) -> vec3f {
    let peak = max(color.x, max(color.y, color.z));
    let flux = max(light.x, max(light.y, light.z));
    if peak > 8 || flux > 65408 || any(light < vec3f(0)) {
        return select(color, color * color, twoSurfaces) * light;
    }
    let scale = select(select(1.0, 2.0, peak > 1), select(4.0, 8.0, peak > 4), peak > 2);
    var unit = exp2(max(-16.0, floor(log2(max(flux, 1e-8)))) - 8);
    if flux >= 511.5 * unit { unit *= 2; }
    let rounded = floor(color * (1023 / scale) + vec3f(0.5));
    let incident = floor(light / unit + vec3f(0.5));
    if twoSurfaces {
        let albedo = rounded * (scale / 1023);
        return albedo * albedo * (unit * incident);
    }
    return rounded * incident * (scale * unit / 1023);
}

fn resolveDirect(color: vec3f, light: vec3f) -> vec3f {
    return packedLight(color, light, false);
}

fn diskResponse(m: vec4f, x: f32, z: f32) -> f32 {
    let v = m.xy * x + m.zw * z;
    let length2 = dot(v, v) + max(0.0, 1 - x*x - z*z);
    let projected = max(0.0, v.y) * abs(m.x*m.w - m.y*m.z);
    return (0.318309886 * projected) / max(1e-20, length2 * length2 + 1e-6 * projected);
}

// Diffuse reflection and transmission use independent slots. Each keeps
// the illumination evaluated with the selected normal and roughness.
struct DirectSlot {
    illumination: vec3f,
    tint: vec3f,
    total: f32,
    xi: f32,
    refractive: bool,
}

struct LayerLighting {
    base: DirectSlot,
    transmitted: DirectSlot,
    first: DirectSlot,
    second: DirectSlot,
    emission: vec3f,
    alternate: bool,
    // Geometric visibility is common to all leaves, even with normal maps.
    visibility: vec4f,
}

fn layerSeed(position: vec2f) -> f32 {
    let pixel = vec2u(position);
    let row = (u32(frame.gain.w) - 1u - pixel.y) & 63u;
    let rank = textureLoad(closureLookup, vec2u(pixel.x & 63u, row), 0).a;
    return fract(rank + 1.0 / 3.0);
}

fn accumulate(slot: ptr<function,DirectSlot>, color: vec3f, flux: vec3f, weight: f32, refractive: bool) {
    let mean = dot(abs(color), vec3f(1.0 / 3.0));
    let mass = weight * mean;
    if mass < 1e-5 { return; }
    (*slot).total += mass;
    let p = mass / (*slot).total;
    var u = (*slot).xi;
    if u < p {
        (*slot).refractive = refractive;
        (*slot).illumination = flux;
        (*slot).tint = color / mean;
        u /= p;
    } else {
        u = (u - p) / (1 - p);
    }
    (*slot).xi = min(u, 0.99999994);
}

fn directSlot(slot: DirectSlot) -> vec3f {
    if slot.total == 0 { return vec3f(0); }
    return packedLight(slot.tint * slot.total, slot.illumination, slot.refractive);
}

// Each leaf can perturb the surface independently before light selection.
fn shadeLeaf(v: Projected, fields: SurfaceUV, front: bool, view: vec3f, travel: f32, color: vec4f, lightColor: vec3f,
             parameters: vec4f, bumpMap: MapSample, dx: vec3f, dy: vec3f,
             weight: f32, layered: bool, layers: ptr<function,LayerLighting>) -> vec3f {
    var secondary = parameters.b;
    var base = color;
    var glow = lightColor;
    let encoded = bumpMap.value;
    let du = bumpMap.dx;
    let dv = bumpMap.dy;
    var n = normalize(v.normal.xyz) * select(-1.0, 1.0, front);
    let mapSpace = u32(round(v.detail.w));
    if mapSpace == 3u {
        let slope = (encoded.rg * 65280 + encoded.ba * 255 - 32768) * v.bump.w;
        let rx = cross(dy, n);
        let ry = cross(n, dx);
        let det = dot(dx, rx);
        if abs(det) > 1e-20 {
            let shift = rx * dot(du, slope) + ry * dot(dv, slope);
            let tilted = normalize(n - shift * (select(-1.0, 1.0, front) / det));
            n = normalize(mix(n, tilted, v.bump.z));
        }
    } else if mapSpace == 2u {
        let face = select(-1.0, 1.0, front);
        let orientation = sign(du.x * dv.y - dv.x * du.y);
        let axis = (dx * dv.y - dy * du.y) * orientation;
        let projected = axis - n * dot(n, axis);
        if dot(projected, projected) > 1e-20 {
            let tangent = normalize(projected);
            let perpendicular = cross(n * face, tangent);
            let bitangent = perpendicular * sign(dot(perpendicular, (dy * du.x - dx * dv.x) * orientation));
            let bump = encoded.xyz * 2 - 1;
            let z = mix(1.0, bump.z, saturate(v.bump.z));
            n = normalize(n * z + (tangent * bump.x * v.bump.z + bitangent * bump.y * v.bump.w) * face);
        }
    } else if any(v.bump.zw != vec2f(0)) {
        let bump = encoded.xyz * 2 - 1;
        let t = cross(dy, n) * du.x + cross(n, dx) * dv.x;
        let b = cross(dy, n) * du.y + cross(n, dx) * dv.y;
        let inv = inverseSqrt(max(max(dot(t,t), dot(b,b)), 1e-15));
        n = normalize(n * bump.z + (t * bump.x * v.bump.z + b * bump.y * v.bump.w) * inv);
    }
    var roughnessGain = 1.0;
    let graph = v.detail.z < 0;
    let slot = u32(round(abs(v.detail.z)));
    var index = slot - 1u;
    var spec = vec4f(0);
    var controls = vec4f(1,0,1,0);
    if graph {
        spec = angular[index];
        controls = angular[index + 1];
        index += 2;
    }
    if slot > 0u && (!graph || controls.w > 0) {
        base *= vec4f(angularGain(index, n, view, front, travel, fields), 1);
        glow *= angularGain(index + 3u, n, view, front, travel, fields);
        roughnessGain = angularGain(index + 6u, n, view, front, travel, fields).x;
        secondary *= angularGain(index + 9u, n, view, front, travel, fields).x;
    }
    /*
     * Pure transmission owns the second scalar channel. Keep the
     * unclamped index until the deferred ten-bit encoding below.
     */
    let metalness = v.normal.w * secondary;
    let spherical = graph && spec.w == 8;
    if spherical { spec.w = 4; }
    let nv = clamp(dot(n, view), 0.0001, 1.0);
    let roughness = clamp(v.position.w * parameters.g * roughnessGain, select(0.06, 0.045, graph), 1.0);
    let alpha2 = pow(roughness, 4.0);
    let f0 = mix(vec3f(v.emission.w), base.rgb, metalness);
    var diffuse = base.rgb * (1 - metalness);
    var reflection = f0;
    var weights: GraphLight;
    var ior = controls.x;
    var spread = roughness;
    if spec.w == 9 {
        ior = max(1e-5, ior * secondary);
        let index = select(ior, 2 - 1/ior, ior > 1);
        let storedIndex = round(index * 511.5) / 1023;
        ior = select(storedIndex * 2, 0.5 / max(1 - storedIndex, 1e-6), storedIndex > 0.5);
        spread = round(saturate(v.position.w * parameters.g * roughnessGain) * 1023) / 1023;
    }
    let eta = 1 / max(ior, 1e-5);
    let projected = select(1-eta, 0.64*(1-ior), eta>1);
    let fitted = bitcast<f32>(0x1fbd1df5u + (bitcast<u32>(projected) >> 1u));
    let blur = spread * select(sqrt(projected), fitted, spec.w == 9);
    if graph {
        weights = evaluateGraph(base.rgb, saturate(metalness), roughness, nv, spec, controls);
        reflection = weights.reflection;
        diffuse = weights.diffuse;
    }
    let indirect = frame.ambient.xyz + frame.gradient[0].xyz * n.x +
                   frame.gradient[1].xyz * n.y + frame.gradient[2].xyz * n.z;
    if layered {
        (*layers).emission += glow * weight;
        glow = vec3f(0);
    }
    // Drop the extra thirteen significand bits at the emission boundary.
    let stored = bitcast<vec3f>(bitcast<vec3u>(glow) & vec3u(0xffffe000u));
    let tint = select(diffuse, diffuse * diffuse, spherical);
    let ambientFlux = select(indirect, frame.ambient.xyz, spherical);
    var outgoing = stored + tint * max(ambientFlux, vec3f(0)) / 3.14159265;
    if frame.gain.x != 0 {
        outgoing += tint * lookup(radiance, n, frame.environmentRotation, 1, frame.gain.x);
        outgoing += reflection * lookup(radiance, reflect(-view, n), frame.environmentRotation,
                                roughness * (2 - roughness), frame.gain.x);
        if controls.y > 0 {
            let filterColor = select(weights.transmission, weights.transmission * weights.transmission, spec.w == 9);
            outgoing += filterColor * lookup(radiance, refract(-view,n,eta),
                frame.environmentRotation, blur * (2-blur), frame.gain.x);
        }
    }
    var matteLight = vec3f(0);
    var glossyLight = vec3f(0);
    var throughLight = vec3f(0);
    for (var i = 0u; i < u32(frame.ambient.w); i++) {
        let light = frame.lights[i];
        var l = light.position.xyz;
        var energy = light.energy.xyz;
        if light.position.w >= 0 {
            let delta = l - v.position.xyz;
            let distance = max(length(delta), 0.0001);
            l = delta / distance;
            energy /= max(pow(distance, light.decay.x), 0.01);
            if light.position.w > 0 {
                let falloff = max(0.0, 1 - pow(distance / light.position.w, 4.0));
                energy *= falloff * falloff;
            }
            if light.cone.w > 0 {
                energy *= smoothstep(light.cone.w, max(light.energy.w, light.cone.w + 1e-6), -dot(l, light.cone.xyz));
            }
        }
        let nl = dot(n, l);
        if (v.layerAndMirror & 0x40000000u) != 0u && any(energy > vec3f(0)) {
            // Keep the first four light responses in registers. Beyond that
            // evaluate on demand without allocating a per-pixel light array.
            if layered && i < 4u && (*layers).visibility[i] >= 0 {
                energy *= (*layers).visibility[i];
            } else {
                let visibility = shadowVisibility(i, v.position.xyz, fields.trueNormal, l, v.clip.xy);
                if layered && i < 4u { (*layers).visibility[i] = visibility; }
                energy *= visibility;
            }
        }
        if graph {
            let x = (dot(view, l) - nl * nv) * inverseSqrt(max(1e-6, 1 - nv * nv));
            if spec.w != 4 && spec.w != 9 { glossyLight += energy * diskResponse(weights.matrix, x, nl); }
            // A spherical transmitter uses the light direction as its incident normal.
            let cosine = select(max(nl, 0.0), 0.318309886, spherical);
            matteLight += energy * (cosine / 3.14159265);
            if controls.y > 0 && nl < 0 {
                let inside = sqrt(max(0.0, 1 - eta * eta * (1 - nv * nv)));
                throughLight += energy * diskResponse(graphMatrix(blur, inside), x, -nl);
            }
            continue;
        }
        if nl <= 0 { continue; }
        let h = normalize(view + l);
        let nh = clamp(dot(n, h), 0.0, 1.0);
        let fresnel = f0 + (1 - f0) * pow(1 - clamp(dot(view, h), 0.0, 1.0), 5.0);
        let d = nh * nh * (alpha2 - 1) + 1;
        let distribution = alpha2 / max(3.14159265 * d * d, 1e-10);
        let visibility = 0.5 / (nl * sqrt(alpha2 + (1 - alpha2) * nv * nv) +
                                nv * sqrt(alpha2 + (1 - alpha2) * nl * nl));
        outgoing += energy * nl * ((1 - fresnel) * diffuse / 3.14159265 + fresnel * distribution * visibility);
    }
    if layered && graph && frame.ambient.w > 0 {
        if spherical {
            accumulate(&(*layers).transmitted, diffuse, matteLight, weight, false);
        } else if (u32(spec.w) & 1u) == 0u {
            accumulate(&(*layers).base, diffuse, matteLight, weight, false);
        }
        if spec.w != 4 && spec.w != 9 {
            if (*layers).alternate {
                accumulate(&(*layers).second, reflection, glossyLight, weight, false);
            } else {
                accumulate(&(*layers).first, reflection, glossyLight, weight, false);
            }
            (*layers).alternate = !(*layers).alternate;
        }
        if controls.y > 0 {
            accumulate(&(*layers).base, weights.transmission, throughLight, weight, spec.w == 9);
        }
    } else if graph && frame.ambient.w > 0 {
        if (u32(spec.w) & 1u) == 0u { outgoing += packedLight(diffuse, matteLight, spherical); }
        if spec.w != 4 && spec.w != 9 { outgoing += resolveDirect(reflection, glossyLight); }
        if controls.y > 0 { outgoing += packedLight(weights.transmission, throughLight, spec.w == 9); }
    }
    // Resolve the emission composite after collecting direct illumination.
    if graph && any(stored != vec3f(0)) {
        let combined = bitcast<vec3u>(outgoing);
        outgoing = bitcast<vec3f>(combined & vec3u(0xffffe000u));
    }
    return outgoing;
}

/*
 * A draw carries either ordinary vertex material values or a flat closure
 * table address. Sample the inputs in each leaf's own frame. Apply exposure
 * and transfer encoding only after accumulating all linear contributions.
 */
@fragment fn shade(v: Projected, @builtin(front_facing) winding: bool) -> @location(0) vec4f {
    let front = winding != ((v.layerAndMirror & 0x80000000u) != 0u);
    let dx = dpdx(v.position.xyz);
    let dy = dpdy(v.position.xyz);
    let delta = v.position.xyz - frame.eye.xyz;
    let camera = vec3f(dot(delta,frame.right.xyz),dot(delta,frame.up.xyz),dot(delta,frame.forward.xyz));
    // Uniform control flow is required for derivative operations.
    let bary = vec3f(v.cornerAndUV.xy, 1.0 - v.cornerAndUV.x - v.cornerAndUV.y);
    var fields = SurfaceUV(camera, v.position.xyz, vec3f(0), vec3f(0), vec3f(0),
                           bary, dpdx(bary), dpdy(bary), dx, dy, v.cornerAndUV.zw, v.uvTangent, v.restPosition, v.generator, v.layerColor, v.layerAndMirror & 0x3fffffffu,
                           v.uv, v.bump, dpdx(v.uv), dpdy(v.uv), dpdx(v.bump), dpdy(v.bump));
    let dxParams = dpdx(v.detail.xy);
    let dyParams = dpdy(v.detail.xy);
    if v.position.w < 0 {
        return display(lookup(sky, normalize(v.normal.xyz), frame.skyRotation, frame.gain.z, frame.gain.y), 1);
    }
    if v.tint.a <= 0 { discard; }
    var view = vec3f(frame.gradient[0].w, frame.gradient[1].w, frame.gradient[2].w);
    if dot(view, view) == 0 { view = normalize(frame.eye.xyz - v.position.xyz); }
    let plane = cross(dx,dy);
    let oriented = select(plane, -plane, dot(plane, view) < 0);
    fields.trueNormal = oriented / max(length(plane), 1e-30);
    fields.originalNormal = fields.trueNormal;
    if dot(v.normal.xyz, v.normal.xyz) > 1e-20 {
        fields.originalNormal = normalize(v.normal.xyz) * select(-1.0, 1.0, front);
    }
    fields.incoming = view;
    let travel = distance(frame.eye.xyz, v.position.xyz);
    let layered = v.root > 0u;
    var count = 1u;
    var layers: LayerLighting;
    if layered {
        count = u32(angular[v.root - 1u].x);
        let xi = layerSeed(v.clip.xy);
        layers.visibility = vec4f(-1);
        layers.base.xi = xi;
        layers.transmitted.xi = xi;
        layers.first.xi = xi;
        layers.second.xi = xi;
    }
    var sum = vec3f(0);
    var alpha = v.tint.a;
    for (var i = 0u; i < count; i++) {
        var leaf = v;
        var weight = 1.0;
        var base: vec4f;
        var glow: vec3f;
        var bump: MapSample;
        var parameters: vec4f;
        if layered {
            let entry = angular[v.root + i];
            weight = entry.x;
            if entry.z > 0 {
                weight = evaluateSignal(u32(entry.y), u32(entry.z), abs(dot(normalize(v.normal.xyz), view)),
                                        front, travel, fields).x;
            }
            if !(weight > 0) { continue; }
            let index = u32(entry.w);
            let tint = angular[index];
            let emission = angular[index + 1u];
            let info = angular[index + 2u];
            let maps = vec4u(angular[index + 3u]);
            leaf.position.w = tint.w;
            leaf.normal.w = emission.w;
            leaf.emission.w = angular[index + 4u].x;
            leaf.bump = vec4f(0, 0, info.xy);
            leaf.detail = vec4f(0, 0, info.w, info.z);
            base = vec4f(tint.rgb * v.tint.rgb * readMap(maps.x, fields).value.rgb, alpha);
            glow = emission.rgb * readMap(maps.y, fields).value.rgb;
            bump = readMap(maps.z, fields);
            parameters = readMap(maps.w, fields).value;
        } else {
            base = v.tint * textureSampleGrad(baseMap, baseSampler, v.uv.xy, fields.dx01.xy, fields.dy01.xy);
            if base.a <= 0 { discard; }
            if v.emission.w < 0 { return display(base.rgb, base.a); }
            alpha = base.a;
            glow = v.emission.rgb * textureSampleGrad(glowMap, glowSampler, v.uv.zw, fields.dx01.zw, fields.dy01.zw).rgb;
            bump.dx = fields.dx23.xy;
            bump.dy = fields.dy23.xy;
            bump.value = textureSampleGrad(normalMap, normalSampler, v.bump.xy, bump.dx, bump.dy);
            parameters = textureSampleGrad(parametersMap, parametersSampler, v.detail.xy, dxParams, dyParams);
        }
        sum += weight * shadeLeaf(leaf, fields, front, view, travel, base, glow, parameters, bump, dx, dy,
                                  weight, layered, &layers);
    }
    if layered {
        let scatter = layers.transmitted;
        if scatter.total > 0 {
            sum += packedLight(scatter.total * scatter.tint, scatter.illumination, true);
        }
        sum += directSlot(layers.base) + directSlot(layers.first) + directSlot(layers.second);
        sum += bitcast<vec3f>(bitcast<vec3u>(layers.emission) & vec3u(0xffffe000u));
        sum = bitcast<vec3f>(bitcast<vec3u>(sum) & vec3u(0xffffe000u));
    }
    return display(sum, alpha);
}
