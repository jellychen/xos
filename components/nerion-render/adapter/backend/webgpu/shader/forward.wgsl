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
    /*
     * Graph inputs read interpolated high-quality mesh normals. Quantize
     * each endpoint to signed normalized 16-bit precision before raster
     * interpolation. Leave sky directions and the metallic factor intact.
     */
    var normal = v.normal;
    if v.position.w >= 0 && (detail.z < 0 || detail.w < 0) {
        normal = vec4f(round(clamp(v.normal.xyz, vec3f(-1), vec3f(1)) * 32767) / 32767, v.normal.w);
    }
    return Projected(clip, v.position, normal, v.tint, v.emission, v.uv, v.bump, detail,
                     select(0u, u32(detail.z), detail.w < 0), vec4f(corner,primary), attributes.xyz, layerColor, layerAndMirror, uvTangent, rest);
}

// Decode each RGBM tap before interpolating the two radiance values.
fn readRadiance(atlas: texture_2d<f32>, uv: vec2f, gain: f32) -> vec3f {
    let texel = textureSampleLevel(atlas, linearSampler, uv, 0);
    return texel.rgb * abs(gain) * select(1.0, texel.a * 16, gain < 0);
}

// The first two cube bands are stacked. The remaining bands sit beside band one.
fn bandUV(size: vec2i, base: i32, tile: vec2i, point: vec2f, level: i32) -> vec2f {
    let extent = base >> u32(level);
    var origin = vec2i(0);
    if level > 0 { origin.y = 2 * (base + 2); }
    if level > 1 {
        origin.x = 3 * (base / 2 + 2);
        origin.y += 2 * (base / 2 - 2 * extent + 2 * (level - 2));
    }
    origin += tile * (extent + 2);
    return (vec2f(origin) + 1 + point * f32(extent)) / vec2f(size);
}

// Project a direction once and share its padded face coordinates across both bands.
fn lookup(atlas: texture_2d<f32>, direction: vec3f, rotation: vec4f, blur: f32, gain: f32) -> vec3f {
    let size = vec2i(textureDimensions(atlas));
    let base = size.x / 3 - 2;
    if base <= 0 { return readRadiance(atlas, vec2f(0.5), gain); }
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
    let tile = vec2i(face % 3, face / 3);
    let uv = point * 0.5 + 0.5;
    let last = select(0, max(0, firstLeadingBit(base) - 3), size.y > 2 * (base + 2));
    let lod = saturate(blur) * f32(last);
    let level = i32(lod);
    let sharp = readRadiance(atlas, bandUV(size, base, tile, uv, level), gain);
    if level >= last || f32(level) == lod { return sharp; }
    let soft = readRadiance(atlas, bandUV(size, base, tile, uv, level + 1), gain);
    return mix(sharp, soft, lod - f32(level));
}

fn transfer(c: vec3f, alpha: f32) -> vec4f {
    if (u32(frame.right.w) & 1u) == 0u { return vec4f(c, alpha); }
    let encoded = select(1.055 * pow(c, vec3f(1.0 / 2.4)) - 0.055, 12.92 * c, c <= vec3f(0.0031308));
    return vec4f(encoded, alpha);
}

fn display(rgb: vec3f, alpha: f32) -> vec4f {
    return transfer(max(rgb * frame.eye.w, vec3f(0)), alpha);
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

/*
 * Keep generated coordinates inside one signed period before converting
 * atlas positions to i32. The sampler handles the final tap at each edge.
 */
fn pageCoordinate(value: f32, mode: u32) -> f32 {
    if (bitcast<u32>(value) & 0x7f800000u) == 0x7f800000u { return 0.0; }
    if mode == 0u { return saturate(value); }
    return value % select(1.0, 2.0, mode == 2u);
}

/*
 * A computed position is already in image space. Base-level sampling
 * requires no derivatives inside the nonuniform instruction loop.
 */
fn readMapAt(offset: u32, fields: SurfaceUV, computed: bool, position: vec2f) -> MapSample {
    if offset == 0u { return MapSample(vec4f(1), vec2f(0), vec2f(0)); }
    let route = vec4u(angular[offset]);
    let slot = route.x;
    let x = angular[offset + 1u];
    let y = angular[offset + 2u];
    var uv = position;
    var dx = vec2f(0);
    var dy = vec2f(0);
    if !computed {
        let high = route.y >= 2u;
        let pair = select(fields.uv01, fields.uv23, high);
        let ddx = select(fields.dx01, fields.dx23, high);
        let ddy = select(fields.dy01, fields.dy23, high);
        let odd = (route.y & 1u) != 0u;
        let m = transpose(mat2x2f(x.xy, y.xy));
        uv = m * select(pair.xy, pair.zw, odd) + vec2f(x.z, y.z);
        dx = m * select(ddx.xy, ddx.zw, odd);
        dy = m * select(ddy.xy, ddy.zw, odd);
    }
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
        if computed {
            uv = vec2f(pageCoordinate(uv.x, flags & 3u),
                       pageCoordinate(uv.y, (flags >> 2u) & 3u));
        }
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

fn readMap(offset: u32, fields: SurfaceUV) -> MapSample {
    return readMapAt(offset, fields, false, vec2f(0));
}

struct IesInterval {
    index: i32,
    weight: f32,
}

/*
 * @brief Find the first measured interval whose upper bound includes the angle.
 * @param slot Physical image binding.
 * @param origin First texel of the profile inside its page.
 * @param size Logical profile dimensions.
 * @param axis Unit step along the row of azimuths or column of polar angles.
 * @param count Number of intervals, zero for an axial distribution.
 * @param angle Clipped angle in radians.
 * @return Interval and local interpolation weight.
 */
fn iesInterval(slot: u32, origin: vec2i, size: vec2i, axis: vec2i, count: i32, angle: f32) -> IesInterval {
    if count == 0 { return IesInterval(0, 0); }
    var first = 0;
    var last = count - 1;
    loop {
        let mid = (first + last) / 2;
        let record = pageTexel(slot, 0u, origin, size, axis * (mid + 1));
        let bounds = record.rb + record.ga / 4096.0;
        if angle <= bounds.x && mid > first {
            last = mid - 1;
        } else if angle > bounds.y && mid < last {
            first = mid + 1;
        } else {
            let span = bounds.y - bounds.x;
            let t = select(0.0, (angle - bounds.x) / span, span > 0.0);
            return IesInterval(mid, clamp(t, 0.0, 1.0));
        }
    }
}

/*
 * @brief Evaluate the two angular cubics in a normalized IES table.
 * @param offset Relocated nearest-filtered RGBA16F descriptor.
 * @param azimuth Clipped horizontal angle in radians.
 * @param polar Clipped vertical angle in radians.
 * @return Nonnegative intensity before the outer program restores scale and coverage.
 */
fn iesIntensity(offset: u32, azimuth: f32, polar: f32) -> f32 {
    let route = vec4u(angular[offset]);
    var origin = vec2i(0);
    if route.w != 0u { origin = vec2i(angular[offset + 3u].xy); }
    /*
     * An atlas view retains the original dimensions for integer coefficient loads.
     */
    let size = vec2i(i32(angular[offset + 1u].w), i32(angular[offset + 2u].w));
    let x = iesInterval(route.x, origin, size, vec2i(1, 0), max(0, size.x - 4), azimuth);
    let y = iesInterval(route.x, origin, size, vec2i(0, 1), size.y / 2, polar);
    let columns = select(4, 1, size.x == 2);
    var taps = vec4f(0);
    for (var i = 0; i < columns; i++) {
        let p = vec2i(x.index + i + 1, 2 * y.index + 1);
        let high = pageTexel(route.x, 0u, origin, size, p);
        let low = pageTexel(route.x, 0u, origin, size, p + vec2i(0, 1));
        let c = high + low / 4096.0;
        taps[i] = c.r + y.weight * (c.g + y.weight * (c.b + y.weight * c.a));
    }
    var value = taps.x;
    if columns == 4 {
        let slope = 0.5 * (taps.z - taps.x);
        let delta = taps.z - taps.y;
        let bend = 0.5 * (taps.w - taps.y) + slope - 2.0 * delta;
        let inner = (x.weight - 1.0) * bend + (delta - slope);
        value = taps.y + x.weight * (slope + x.weight * inner);
    }
    return max(value, 0.0) / 2048.0;
}

/*
 * @brief Fold the negative octahedron onto the square, preserving both axes at zero.
 * @param p Two signed octahedral coordinates.
 * @return Coordinates reflected through the edge of the upper hemisphere.
 */
fn occlusionFold(p: vec2f) -> vec2f {
    let polarity = select(vec2f(1), vec2f(-1), p < vec2f(0));
    return polarity * (vec2f(1) - abs(p.yx));
}

/*
 * @brief Store a linked world normal in the low eighteen bits of a float register.
 * @param n Unnormalized normal from the operand lanes.
 * @return Two nine-bit coordinates plus one or the explicit zero-vector sentinel.
 */
fn occlusionNormalCode(n: vec3f) -> f32 {
    let peak = max(abs(n.x), max(abs(n.y), abs(n.z)));
    if peak == 0.0 {
        return 262143.0;
    }
    let scaled = n / peak;
    let plane = scaled.xy / dot(abs(scaled), vec3f(1));
    let encoded = select(plane, occlusionFold(plane), n.z < 0.0);
    let cell = round(255.0 * encoded) + vec2f(255);
    return 1.0 + dot(cell, vec2f(1, 512));
}

/*
 * @brief Decode the custom normal after removing the reserved default code.
 * @param cell Zero-based octahedral grid index.
 * @return Unit vector in the same world frame as the geometry fields.
 */
fn occlusionNormal(cell: u32) -> vec3f {
    let p = (vec2f(vec2u(cell & 511u, cell >> 9u)) - vec2f(255)) / 255.0;
    let height = 1.0 - abs(p.x) - abs(p.y);
    return normalize(vec3f(select(p, occlusionFold(p), height < 0.0), height));
}

/*
 * Each invocation addresses a logical depth image inside one of the four
 * existing closure pages. The UV scale includes the top-down row direction.
 */
struct OcclusionView {
    slot: u32,
    origin: vec2i,
    extent: vec2i,
    center: vec2f,
    scale: vec2f,
    camera: vec3f,
    orthographic: bool,
    radius: f32,
    samples: u32,
    inverted: bool,
    jitter: f32,
}

/*
 * @brief Find a single signed-side horizon at the requested graph sample count.
 * @param surface Logical image and receiver state shared by the four searches.
 * @param axis Unit direction on the view plane.
 * @return Cosine of the selected horizon relative to the view vector.
 */
fn occlusionHorizon(surface: OcclusionView, axis: vec2f) -> f32 {
    let camera = surface.camera;
    let factor = select(camera.z, 1.0, surface.orthographic);
    let rate = axis / factor;
    let footprint = abs(rate * surface.scale * vec2f(surface.extent));
    let density = max(footprint.x, footprint.y);
    /*
     * Limit the search to the visible portion of the projected ray. A ray
     * parallel to a boundary never intersects that boundary.
     */
    let deltaUV = rate * surface.scale;
    let edge = select(surface.center, vec2f(1) - surface.center, deltaUV > vec2f(0));
    let travel = edge / max(abs(deltaUV), vec2f(1e-20));
    let reach = select(vec2f(surface.radius), travel, abs(deltaUV) > vec2f(1e-20));
    let limit = min(surface.radius, min(reach.x, reach.y)) * density - 1.0;
    var horizon = select(-1.0, 1.0, surface.inverted);
    if limit <= 2.0 {
        return horizon;
    }

    /*
     * Relative view-space offsets retain depth precision near the hit. The
     * search advances by at least one pixel along the dominant screen axis.
     */
    let stepPlane = rate / density;
    let slope = select(camera.xy / factor, vec2f(0), surface.orthographic);
    let eye = normalize(vec3f(-slope, 1));
    var distanceInPixels = 0.0;
    for (var i = 0u; i < surface.samples && distanceInPixels < limit; i++) {
        if surface.inverted {
            /*
             * Fixed equal-area strata reduce edge noise without relying on
             * temporal accumulation. Keep taps outside the receiver texel.
             */
            let annulus = (f32(i) + 0.5) / f32(surface.samples);
            distanceInPixels = max(1.0, sqrt(annulus) * limit);
        } else {
            let fraction = (f32(i) + surface.jitter) / f32(surface.samples);
            distanceInPixels = 1.0 + f32(i) + fraction * fraction * limit;
        }
        let lateral = stepPlane * distanceInPixels;
        let uv = saturate(surface.center + lateral * surface.scale);
        let texel = vec2i(uv * vec2f(surface.extent));

        /*
         * Level zero holds the little-endian bytes of one positive f32 per texel.
         * Point loads preserve those bytes for both direct and packed bindings.
         */
        let rgba = pageTexel(surface.slot, 0u, surface.origin, surface.extent, texel);
        let bits = pack4x8unorm(rgba);
        if bits == 0u {
            if surface.inverted {
                /*
                 * Approximate background coverage as three quarters of the
                 * angular integral unless a previous tap already exceeds it.
                 */
                return min(horizon, -0.8660254);
            }
            continue;
        }
        let bias = select(1.000000476837158, 0.999999523162842, surface.inverted);
        let z = bitcast<f32>(bits) * bias;
        let xy = lateral * select(z, 1.0, surface.orthographic) + slope * (z - camera.z);
        let delta = vec3f(xy, camera.z - z);
        let squared = dot(delta, delta);
        let cosine = dot(eye, delta) * inverseSqrt(max(squared, 1e-30));
        if surface.inverted {
            horizon = min(horizon, cosine);
        } else {
            let fade = saturate(squared / (surface.radius * surface.radius));
            horizon = mix(max(horizon, cosine), horizon, fade);
        }
    }
    return clamp(horizon, -1.0, 1.0);
}

/*
 * @brief Evaluate the diffuse angular integral over one view-aligned slice.
 * @param axis Screen-plane direction before projecting out the view vector.
 * @param eye World direction from the receiver to the camera.
 * @param n Shading normal selected by the graph.
 * @param g Oriented geometric triangle normal.
 * @param sides Cosines of the two opposing horizons.
 * @param inverted Use the complementary hemisphere for inside occlusion.
 * @return Contribution weighted by the length of the projected normal.
 */
fn occlusionSlice(axis: vec2f, eye: vec3f, n: vec3f, g: vec3f,
                  sides: vec2f, inverted: bool) -> f32 {
    let world = frame.right.xyz * axis.x + frame.up.xyz * axis.y;
    let lateral = world - eye * dot(world, eye);
    let tangent = lateral / max(length(lateral), 1e-20);
    let projected = vec2f(dot(n, tangent), dot(n, eye));
    let boundary = vec2f(dot(g, tangent), dot(g, eye));
    let weight = length(projected);
    let unit = projected / max(weight, 1e-20);
    let facing = saturate(unit.y);
    let shadingAngle = sign(unit.x) * acos(facing);
    let faceAngle = sign(boundary.x) * acos(saturate(boundary.y / max(length(boundary), 1e-20)));

    /*
     * The two normals bound the visible arc independently. Leave 0.05 radians
     * along the tangent to suppress false occlusion on smooth surfaces.
     */
    let orientation = vec2f(1, -1);
    let a = shadingAngle * orientation;
    let b = faceAngle * orientation;
    let cap = vec2f(1.52079632679) + select(min(a, b), max(a, b), inverted);
    let angles = acos(sides);
    let h = orientation * select(min(angles, cap), max(angles, cap), inverted);
    let arc = vec2f(facing) + 2.0 * h * unit.x - cos(2.0 * h - vec2f(shadingAngle));
    return 0.25 * weight * (arc.x + arc.y);
}

/*
 * @brief Project a hit and average the directional visibility integrals.
 * @param offset Relocated descriptor of the depth view in the closure table.
 * @param fields Geometry fields from the current fragment.
 * @param radius Positive world-space distance selected by the graph.
 * @param bits Normal, sample count minus one and inside flag packed in 24 bits.
 * @return Visibility before the interpreter applies the instruction clamp.
 */
fn closureVisibility(offset: u32, fields: SurfaceUV, radius: f32, bits: u32) -> f32 {
    let encoded = bits & 262143u;
    if encoded == 262143u || radius <= 0.0 {
        return 1.0;
    }
    var normal = fields.originalNormal;
    if encoded != 0u {
        normal = occlusionNormal(encoded - 1u);
    }
    let x = angular[offset + 1u];
    let y = angular[offset + 2u];
    let extent = vec2f(x.w, y.w);
    let orthographic = x.x < 0.0;
    let scale = vec2f(abs(x.x), y.y);
    let z = select(fields.camera.z, 1.0, orthographic);
    /*
     * A projected range of three texels or less cannot produce a valid
     * horizon in any orientation. Keep the normal-only visibility in that case.
     */
    let density = abs(scale * extent) / z;
    let fallback = 0.5 + 0.5 * dot(normal, fields.trueNormal);
    if radius * max(density.x, density.y) <= 3.0 {
        return fallback;
    }
    let center = vec2f(x.z, y.z) + scale * fields.camera.xy / z;
    let seed = dot(floor(center * extent), vec2f(0.06711056, 0.00583715));
    let jitter = fract(52.9829189 * fract(seed));
    let rotation = fract(jitter + 0.37) * 1.57079632679;
    let inverted = (bits & 8388608u) != 0u;
    /*
     * Use eight directions for inside occlusion when two or more radial
     * samples are available. Split the budget across the additional slices.
     */
    let budget = 1u + ((bits >> 18u) & 31u);
    let wide = inverted && budget >= 2u;
    let count = select(budget, (budget + 1u) / 2u, wide);
    let slices = select(2u, 4u, wide);
    let surface = OcclusionView(u32(angular[offset].x), vec2i(angular[offset + 3u].xy),
                                vec2i(extent), center, scale, fields.camera, orthographic,
                                radius, count, inverted, jitter);
    var axis = vec2f(cos(rotation), sin(rotation));
    var visibility = 0.0;
    var unobstructed = true;
    let frontal = all(normal == fields.incoming) && all(fields.trueNormal == fields.incoming);
    for (var slice = 0u; slice < slices; slice++) {
        let sides = vec2f(occlusionHorizon(surface, axis), occlusionHorizon(surface, -axis));
        unobstructed = unobstructed && all(sides == vec2f(select(-1.0, 1.0, inverted)));
        if frontal {
            /*
             * For a face normal equal to the view direction, the two angular
             * caps coincide. Evaluate cos(2a) directly in horizon cosines.
             */
            let cap = vec2f(0.04997916927);
            let bounded = select(max(sides, cap), min(sides, cap), inverted);
            visibility += 1.0 - 0.5 * dot(bounded, bounded);
        } else {
            visibility += occlusionSlice(axis, fields.incoming, normal, fields.trueNormal, sides, inverted);
        }
        let perpendicular = vec2f(-axis.y, axis.x);
        axis = select(perpendicular, (axis + perpendicular) * 0.70710678118, wide);
    }
    return select(visibility / f32(slices), fallback, unobstructed);
}

/*
 * @brief Intersect a ray parameter interval with one homogeneous clip boundary.
 * @param bounds Positive start and end parameters accumulated so far.
 * @param offset Signed plane coordinate at the ray origin.
 * @param rate Change in the plane coordinate per world unit.
 * @return The clipped interval, empty when the start reaches or exceeds the end.
 */
fn clipMaterialRay(bounds: vec2f, offset: f32, rate: f32) -> vec2f {
    if rate > 0.0 {
        return vec2f(max(bounds.x, -offset / rate), bounds.y);
    }
    if rate < 0.0 {
        return vec2f(bounds.x, min(bounds.y, -offset / rate));
    }
    return select(bounds, vec2f(0), offset < 0.0);
}

/*
 * @brief Recover one linear depth from the closure's texture or packed atlas page.
 * @param slot Bound image page.
 * @param origin Top-left corner of the logical image.
 * @param size Logical image extent, independent of the page dimensions.
 * @param p Signed texel coordinate clamped inside this image.
 * @return Positive camera depth or zero for the background.
 */
fn materialRayDepth(slot: u32, origin: vec2i, size: vec2i, p: vec2i) -> f32 {
    let rgba = pageTexel(slot, 0u, origin, size, p);
    return bitcast<f32>(pack4x8unorm(rgba));
}

/*
 * @brief Unfold the two octahedral coordinates from the third camera plane.
 * @param rgba Little-endian bytes of the two unorm16 components.
 * @return Interpolated camera-facing unit normal in world space.
 */
fn materialRayNormal(rgba: vec4f) -> vec3f {
    let xy = unpack2x16unorm(pack4x8unorm(rgba)) * 2.0 - vec2f(1);
    let height = 1.0 - abs(xy.x) - abs(xy.y);
    let unfolded = select(xy, occlusionFold(xy), height < 0.0);
    return normalize(vec3f(unfolded, height));
}

/*
 * @brief Find a screen-space crossing of the visible depth layer.
 * @param offset Relocated camera image descriptor.
 * @param fields Surface position, camera coordinates and oriented normals.
 * @param origin Authored world-space origin.
 * @param direction Unit direction emitted by the forward material compiler.
 * @param limit Maximum travel in world units.
 * @param options Scalar output in the low three bits and the local flag in bit three.
 * @return Selected component, preserving only the requested length on a miss.
 */
fn closureRaycast(offset: u32, fields: SurfaceUV, origin: vec3f, direction: vec3f,
                  limit: f32, options: u32) -> f32 {
    let socket = options & 7u;
    let miss = select(0.0, limit, socket == 2u);
    if !(limit > 0.0) || all(direction == vec3f(0)) {
        return miss;
    }

    /*
     * Clamp reads inside the individual plane before applying its atlas
     * offset. The receiver stays fixed when the graph moves the ray origin.
     */
    let slot = u32(angular[offset].x);
    let x = angular[offset + 1u];
    let y = angular[offset + 2u];
    let size = vec2i(i32(x.w), i32(y.w) / 3);
    let extent = vec2f(size);
    let page = vec2i(angular[offset + 3u].xy);
    let instances = page + vec2i(0, size.y);
    let normals = instances + vec2i(0, size.y);
    let orthographic = x.x < 0.0;
    let scale = vec2f(abs(x.x), y.y);
    let center = vec2f(x.z, y.z);
    let divisor = select(fields.camera.z, 1.0, orthographic);
    let receiver = center + scale * fields.camera.xy / divisor;
    let source = min(vec2i(saturate(receiver) * extent), size - vec2i(1));
    let onSurface = all(origin == fields.position);
    let bias = max(abs(fields.camera.z), 1.0) * 0x1p-22f;

    /*
     * A ray entering its receiver immediately crosses the visible surface.
     * Only a normal socket needs texture data in this case.
     */
    if onSurface && dot(direction, fields.trueNormal) < 0.0 {
        if socket < 3u {
            return select(1.0, min(limit, bias), socket == 2u);
        }
        if pack4x8unorm(pageTexel(slot, 0u, instances, size, source)) == 0u {
            return fields.originalNormal[socket - 3u];
        }
        let rgba = pageTexel(slot, 0u, normals, size, source);
        return materialRayNormal(rgba)[socket - 3u];
    }

    /*
     * Clip before division. In perspective the same world-space increment
     * projects to progressively shorter screen-space intervals as depth grows.
     */
    let basis = mat3x3f(frame.right.xyz, frame.up.xyz, frame.forward.xyz);
    let local = fields.camera + transpose(basis) * (origin - fields.position);
    let ray = transpose(basis) * direction;
    let w = select(local.z, 1.0, orthographic);
    let dw = select(ray.z, 0.0, orthographic);
    let q = scale * local.xy + center * w;
    let speed = scale * ray.xy + center * dw;
    var bounds = clipMaterialRay(vec2f(0, limit), local.z - 1e-6, ray.z);
    for (var axis = 0u; axis < 2u; axis++) {
        bounds = clipMaterialRay(bounds, q[axis], speed[axis]);
        bounds = clipMaterialRay(bounds, w - q[axis], dw - speed[axis]);
    }
    if bounds.x >= bounds.y {
        return miss;
    }
    bounds.x = min(bounds.x + bias, bounds.y);
    let start = (q + bounds.x * speed) / max(w + bounds.x * dw, 1e-6);
    let finish = (q + bounds.y * speed) / max(w + bounds.y * dw, 1e-6);
    let span = abs(finish - start) * extent;
    let steps = min(64u, 1u + u32(max(span.x, span.y)));
    let endPixel = min(vec2i(saturate(finish) * extent), size - vec2i(1));
    if onSurface && ray.z <= 0.0 && all(source == endPixel) {
        return miss;
    }

    /*
     * Read instance words directly as integers, including the higher bytes.
     * A global query needs the ID comparison only for its self-hit output.
     */
    let onlyLocal = (options & 8u) != 0u;
    var owner = 0u;
    if onlyLocal || socket == 1u {
        owner = pack4x8unorm(pageTexel(slot, 0u, instances, size, source));
        if owner == 0u {
            return miss;
        }
    }

    /*
     * Test the interval swept between successive projected steps. A
     * depth-only ray still visits one point even when both UVs coincide.
     */
    let seed = dot(floor(start * extent), vec2f(0.06711056, 0.00583715));
    let jitter = fract(52.9829189 * fract(seed));
    let thickness = 0.1 + jitter * 0.1;
    let ends = vec2f(local.z) + ray.z * bounds;
    let depths = max(ends - vec2f(thickness), vec2f(1e-6));
    let beginSlab = vec2f(ends.x, depths.x);
    let endSlab = vec2f(ends.y, depths.y);
    let last = max(1u, steps - 1u);
    var previous = ends.x;
    for (var i = 1u; i <= last; i++) {
        let fraction = min(f32(i) + jitter, f32(last)) / f32(steps);
        let uv = saturate(mix(start, finish, fraction));
        var slab = mix(beginSlab, endSlab, fraction);
        if !orthographic {
            slab = vec2f(1) / mix(vec2f(1) / beginSlab, vec2f(1) / endSlab, fraction);
        }
        let lower = select(slab.y, min(slab.y, previous), ray.z > 0.0);
        let upper = select(max(slab.x, previous), slab.x, ray.z > 0.0);
        previous = select(slab.x, slab.y, ray.z > 0.0);
        let texel = uv * extent;
        let depth = materialRayDepth(slot, page, size, vec2i(texel));
        if !(depth > 0.0 && depth >= lower && depth <= upper) {
            continue;
        }
        let plane = (uv - center) / scale;
        let factor = select(depth, 1.0, orthographic);
        let point = vec3f(plane * factor, depth);
        let travel = dot(point - local, ray);
        if travel < bounds.x || travel > bounds.y + bias {
            continue;
        }

        /*
         * An instance may contain multiple visible faces. Ownership filters
         * only local queries and never rejects another face of the receiver.
         */
        let same = owner != 0u &&
                   pack4x8unorm(pageTexel(slot, 0u, instances, size, vec2i(texel))) == owner;
        if onlyLocal && !same {
            previous = slab.x;
            continue;
        }

        /*
         * After a point hit, require a bilinear depth inside the same interval
         * to reject false crossings along oblique, undersampled silhouettes.
         */
        let corner = vec2i(floor(texel - vec2f(0.5)));
        let f = fract(texel - vec2f(0.5));
        let taps = vec4f(materialRayDepth(slot, page, size, corner),
                         materialRayDepth(slot, page, size, corner + vec2i(1, 0)),
                         materialRayDepth(slot, page, size, corner + vec2i(0, 1)),
                         materialRayDepth(slot, page, size, corner + vec2i(1)));
        let z = select(taps, vec4f(depth), taps == vec4f(0));
        let ndc = select(vec4f(1) / z, z, orthographic);
        let rows = mix(ndc.xz, ndc.yw, f.x);
        let blended = mix(rows.x, rows.y, f.y);
        let filtered = select(1.0 / blended, blended, orthographic);
        if filtered < lower || filtered > upper {
            continue;
        }
        if socket == 0u {
            return 1.0;
        }
        if socket == 1u {
            return select(0.0, 1.0, same);
        }
        if socket == 2u {
            return min(travel, limit);
        }
        let rgba = pageTexel(slot, 0u, normals, size, vec2i(texel));
        return materialRayNormal(rgba)[socket - 3u];
    }
    return miss;
}

// A fragment retains the shared results or recycles these lanes one program at a time.
alias SignalLanes = array<f32, 16>;

/*
 * @brief Evaluate the linked scalar program from the forward storage buffer.
 * @param first Row of the first instruction.
 * @param count Number of validated instructions.
 * @param c Magnitude of the view cosine.
 * @param front Exterior boundary selector.
 * @param travel World distance from the fragment to the eye.
 * @param fields Interpolated UV channels and gradients for spatial weight masks.
 * @param lanes Fragment-local registers, including the outputs of a shared graph.
 * @return Terminal value for an independent program. Shared graphs read their lanes directly.
 */
fn evaluateSignal(first: u32, count: u32, c: f32, front: bool, travel: f32, fields: SurfaceUV,
                  lanes: ptr<function,SignalLanes>) -> vec3f {
    var result = 0.0;
    var castOrigin: vec3f;
    var castDirection: vec3f;
    for (var i = 0u; i < count; i++) {
        let row = angular[first + i];
        let flags = u32(row.x);
        var a = row.y;
        var b = row.z;
        if (flags & 64u) != 0u { a = (*lanes)[u32(a)]; }
        if (flags & 128u) != 0u { b = (*lanes)[u32(b)]; }
        var third = row.w;
        if (flags & 256u) != 0u { third = (*lanes)[u32(third)]; }
        let op = flags & 63u;
        switch op {
            case 0u: {
                result = occlusionNormalCode(vec3f(a, b, third));
            }
            case 52u: {
                if (flags & 512u) != 0u {
                    if (flags >> 10u) == 0u {
                        castOrigin = vec3f(a, b, third);
                    } else {
                        castDirection = vec3f(a, b, third);
                    }
                    continue;
                }
                result = closureRaycast(u32(a), fields, castOrigin, castDirection, b, u32(third));
            }
            case 63u: {
                result = closureVisibility(u32(a), fields, b, u32(third));
            }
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
            case 43u: { result = tanh(clamp(a, -10.0, 10.0)); }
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
            case 48u, 58u, 59u, 60u, 61u, 62u: {
                if op == 58u && (flags & 512u) != 0u {
                    result = iesIntensity(u32(a), b, third);
                    break;
                }
                let computed = op != 48u;
                /*
                 * Normalize only the curve lookup. The second row holds
                 * signed tail coefficients and bypasses output clamping.
                 */
                let curve = op == 59u && (flags & 512u) != 0u;
                var uv = vec2f(b, third);
                if curve {
                    let inside = b >= 0.0 && b <= 1.0;
                    let tail = 2.0 * third + select(0.5, 1.5, b > 1.0);
                    uv = vec2f(select(tail, b * 256.0 + 0.5, inside) / 257.0, select(0.75, 0.25, inside));
                }
                let texel = readMapAt(u32(a), fields, computed, uv).value;
                if curve {
                    let offset = b - saturate(b);
                    if offset == 0.0 {
                        result = texel[u32(third)];
                    } else {
                        let slope = (texel.y + texel.z / 2048.0) * exp2(texel.w);
                        result = texel.x + offset * slope;
                    }
                    (*lanes)[flags >> 10u] = result;
                    continue;
                }
                if op == 62u {
                    // Capture the entire texel before overwriting any lanes used by its UV.
                    let dst = flags >> 10u;
                    (*lanes)[dst] = texel.x;
                    (*lanes)[dst + 1u] = texel.y;
                    (*lanes)[dst + 2u] = texel.z;
                    (*lanes)[dst + 3u] = texel.w;
                    continue;
                }
                let channel = select(u32(b), op - 58u, computed);
                result = texel[channel];
            }
            case 53u: {
                /*
                 * Branch before pow so signed or zero inputs never enter
                 * its undefined domain. Zero exponent always maps to white.
                 */
                if b == 0.0 {
                    result = 1.0;
                } else if a > 0.0 {
                    result = pow(a, b);
                } else {
                    result = a;
                }
            }
            case 54u: {
                /*
                 * Resolve ties in RGB order. Rotation and wrapping of the
                 * six hue sectors happen in later instructions.
                 */
                let peak = max(a, max(b, third));
                let span = peak - min(a, min(b, third));
                if span == 0.0 {
                    result = 0.0;
                } else if peak == a {
                    result = (b - third) / span;
                } else if peak == b {
                    result = 2.0 + (third - a) / span;
                } else {
                    result = 4.0 + (a - b) / span;
                }
            }
            case 55u: { result = saturate(abs(a - 3.0) - 1.0) * b + third; }
            case 56u: { result = saturate(2.0 - abs(a - 2.0)) * b + third; }
            case 57u: { result = saturate(2.0 - abs(a - 4.0)) * b + third; }
            default: { return vec3f(0); }
        }
        if (flags & 512u) != 0u { result = saturate(result); }
        (*lanes)[flags >> 10u] = result;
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
 * @param lanes Shared results or the scratch registers of an independent channel.
 * @return Linear angular gain or one for an unconnected channel.
 */
fn angularGain(offset: u32, normal: vec3f, eye: vec3f, front: bool, travel: f32, fields: SurfaceUV,
               lanes: ptr<function,SignalLanes>) -> vec3f {
    let control = angular[offset];
    if control.w == 0 { return vec3f(1); }
    let a = angular[offset + 1u];
    let b = angular[offset + 2u].xyz;
    if control.w == -0.375 || control.w == -0.25 {
        var value: vec3f;
        if control.w == -0.375 {
            let slots = vec3u(control.xyz);
            value = vec3f((*lanes)[slots.x], (*lanes)[slots.y], (*lanes)[slots.z]);
        } else {
            value = evaluateSignal(offset + u32(control.x), u32(control.y), abs(dot(normal, eye)),
                                   front, travel, fields, lanes);
        }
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

fn matrixBilinear(p: vec2f) -> vec4f {
    let ij = min(vec2u(p), vec2u(62));
    let i = ij.x + 64 * ij.y;
    let t = p - vec2f(ij);
    return mix(mix(matrixAt(i), matrixAt(i+1), t.x),
               mix(matrixAt(i+64), matrixAt(i+65), t.x), t.y);
}

/*
 * Reflection and transmission read the same filtered LTC matrix. Match
 * the eight fractional bits of the texture coordinates and round the
 * coefficients to binary16 only after interpolation along both axes.
 */
fn graphMatrix(width: f32, cosine: f32) -> vec4f {
    let p = round(vec2f(width, sqrt(saturate(1 - cosine))) * (63 * 256)) / 256;
    return quantizeToF16(matrixBilinear(p));
}

/*
 * Direct lighting sees the two UNORM16 components of the octahedral
 * G-buffer normal. Material graphs and environment lookups still use
 * the shading normal before this storage boundary.
 */
fn deferredNormal(n: vec3f) -> vec3f {
    let unit = n / max(dot(abs(n), vec3f(1)), 1e-20);
    let folded = (1 - abs(unit.yx)) * select(vec2f(-1), vec2f(1), unit.xy >= vec2f(0));
    let packed = select(folded, unit.xy, unit.z >= 0);
    let xy = round((1 + packed) * 32767.5) * (2.0 / 65535.0) - 1;
    let nz = 1 - dot(abs(xy), vec2f(1));
    let decoded = normalize(vec3f(xy - sign(xy) * max(-nz, 0), nz));
    return select(decoded, n, abs(n.z) == 1);
}

/*
 * The transmission integral controls the probability of selecting a lobe.
 * Both glass and Principled must use the full 64 by 64 angular grid so a
 * coarse interpolation cannot change the selected lobe near a rank boundary.
 * Hardware filters the two adjacent slices after the reserved rank page.
 */
fn interfaceGrid(coord: vec2f, r: f32) -> vec4f {
    let slice = min(16 * r, 15.0);
    let layer = min(14.0, floor(slice));
    let size = vec2f(textureDimensions(closureLookup));
    let uv = (63 * saturate(coord) + 0.5 + vec2f(0, 64 * (1 + layer))) / size;
    let first = textureSampleLevel(closureLookup, linearSampler, uv, 0);
    let next = textureSampleLevel(closureLookup, linearSampler, uv + vec2f(0, 64 / size.y), 0);
    return mix(first, next, slice - layer);
}

struct Boundary {
    reflection: vec3f,
    transmission: vec3f,
}

fn dielectric(basis: vec2f, btdf: f32, power: f32, tint: vec3f,
              through: vec3f, multi: bool) -> Boundary {
    if power <= 0 { return Boundary(vec3f(0), through); }
    let grazing = min(1.0, (2.33 / 0.33) * sqrt(power));
    let f0 = saturate(tint * power);
    var gain = vec3f(1);
    if multi {
        let loss = 1 - (power * basis.x + basis.y + (1-power) * btdf);
        let average = select(f0 + (vec3f(grazing)-f0) / 21, through, dot(through, through) > 0);
        gain /= max(1 - loss * average, vec3f(1e-6));
    }
    return Boundary((f0*basis.x + vec3f(grazing*basis.y)) * gain,
                    (1-f0) * btdf * through * gain);
}

/*
 * Remap incidence about the critical angle for an exit interface. The first
 * tile remains addressable at its integer coordinates for rank selection.
 */
fn glassWeights(ior: f32, r: f32, nv: f32, multi: bool) -> vec2f {
    if ior == 1 { return vec2f(0, 1); }
    let outside = ior > 1;
    let amplitude = abs(ior - 1) / (ior + 1);
    let horizon = sqrt(1 - nv);
    var coord = vec2f(sqrt(amplitude), horizon);
    if !outside {
        let critical = sqrt(1 - ior * ior);
        let d = nv - critical;
        coord = vec2f(ior * ior, 0.5 + 0.5 * d / max(1e-8, select(critical, 1 - critical, d > 0)));
    }
    let coefficients = interfaceGrid(coord, r);
    let size = vec2f(textureDimensions(closureLookup));
    var basis = coefficients.xy;
    var transmission = coefficients.z;
    var f90 = 1.0;
    if outside {
        let grid = (vec2f(r, horizon) * 63 + 0.5) / size;
        basis = textureSampleLevel(closureLookup, linearSampler, grid, 0).xy;
        transmission = coefficients.a;
        f90 = saturate(amplitude * (2.33 / 0.33));
    }
    let f0 = amplitude * amplitude;
    let energy = vec2f(basis.x * f0 + basis.y * f90, transmission * (1 - f0));
    let retained = f0 * basis.x + basis.y + energy.y;
    return energy / select(1.0, max(1e-6, retained), multi);
}

struct GraphLight {
    reflection: vec3f,
    transmission: vec3f,
    diffuse: vec3f,
    matrix: vec4f,
}

fn evaluateGraph(color: vec3f, metal: f32, r: f32, nv: f32, directNv: f32, spec: vec4f,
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
    result.matrix = graphMatrix(round(r * 1023.0) / 1023.0, directNv);
    if code == 3u || code == 7u {
        let optical = glassWeights(controls.x, r, nv, code == 3u);
        result.reflection = max(color,vec3f(0)) * optical.x;
        result.transmission = max(color,vec3f(0)) * optical.y;
        result.diffuse = vec3f(0);
        return result;
    }
    let horizon = sqrt(1-nv);
    /*
     * Interpolate the half-float split-sum grid at texel centers. Leave the
     * independent rank channel unfiltered when selecting a closure below.
     */
    let uv = (vec2f(r, horizon) * 63.0 + 0.5) / vec2f(textureDimensions(closureLookup));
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
    } else {
        if metal > 0 {
            var conductor = rho * basis.x + vec3f(basis.y);
            if multi { conductor /= max(1 - loss * (rho + (1 - rho) / 21), vec3f(1e-6)); }
            let atPeak = rho + (1 - rho) * 0.462664366;
            conductor -= (1 - spec.rgb) * atPeak * (17.6513846 * edge);
            result.reflection = metal * max(conductor, vec3f(0));
        }
        /*
         * The dielectric and glass fractions share one sample pair at the
         * default specular level. A level edit changes only the dielectric IOR.
         */
        let paintPower = saturate(power * controls.z);
        var transmission = 0.0;
        if metal < 1 && (controls.y > 0 || paintPower == power) && power > 0 {
            transmission = interfaceGrid(vec2f(sqrt(sqrt(power)), horizon), r).a;
        }
        if metal < 1 && controls.y < 1 {
            var integral = transmission;
            if paintPower != power && paintPower > 0 {
                integral = interfaceGrid(vec2f(sqrt(sqrt(paintPower)), horizon), r).a;
            }
            let paint = dielectric(basis, integral, paintPower, spec.rgb, vec3f(0), multi);
            let weight = (1-metal) * (1-controls.y);
            result.reflection += weight * paint.reflection;
            let a = paint.reflection;
            result.diffuse = color * weight * max(0.0, 1-max(a.x, max(a.y, a.z)));
        }
        if metal < 1 && controls.y > 0 {
            let solid = dielectric(basis, transmission, power, spec.rgb, sqrt(rho), multi);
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

/*
 * Reconstruct the first row of the horizon integral for a one-milliradian
 * disk. Its 64 half-float texels straddle zero, so a grazing reflection
 * can still receive light just below the transformed horizon. Keep the
 * exit surface's visibility fade separate from this shared integral.
 */
fn diskResponse(m: vec4f, x: f32, z: f32) -> f32 {
    let v = m.xy * x + m.zw * z;
    let norm2 = dot(v, v) + max(0.0, 1 - x*x - z*z);
    let invNorm = inverseSqrt(max(norm2, 1e-20));
    let det = abs(m.x*m.w - m.y*m.z);
    let density = det * invNorm * invNorm * invNorm;
    let u = round(saturate(0.5 + 0.5 * v.y * invNorm) * (63 * 256)) / 256;
    let edge = vec2f(floor(u)) + vec2f(0, 1);
    let taps = quantizeToF16(max(edge * (2.0/63.0) - 1, vec2f(0)));
    let horizon = quantizeToF16(mix(taps.x, taps.y, fract(u)));
    return 0.318309886 * horizon * density / (1 + 1e-6 * density);
}

/*
 * The base slot samples either diffuse reflection or refraction. Spherical
 * translucency has its own slot. Each selection keeps the illumination
 * evaluated with that lobe's normal and roughness.
 */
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
    holdout: f32,

    /*
     * Weighted scalar transmission through all visible portal leaves.
     */
    portal: f32,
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

// The high-quality preset adds the variance of a one-pixel box to the squared GGX slope.
fn filteredRoughness(value: f32, footprint: f32) -> f32 {
    let authored = max(value, 0.045);
    if (u32(frame.right.w) & 2u) == 0u { return min(authored + footprint, 1.0); }
    let slope = authored * authored;
    return sqrt(sqrt(min(1.0, slope * slope + footprint * footprint / 12.0)));
}

// Each leaf can perturb the surface independently before light selection.
fn shadeLeaf(v: Projected, fields: SurfaceUV, front: bool, view: vec3f, travel: f32, color: vec4f, lightColor: vec3f,
             parameters: vec4f, bumpMap: MapSample, dx: vec3f, dy: vec3f, footprint: f32,
             weight: f32, layered: bool, layers: ptr<function,LayerLighting>, lanes: ptr<function,SignalLanes>) -> vec3f {
    var secondary = parameters.b;
    var base = color;
    var glow = lightColor;
    let encoded = bumpMap.value;
    let du = bumpMap.dx;
    let dv = bumpMap.dy;
    var n = fields.originalNormal;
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
    var opticalFilter = select(vec3f(1), v.emission.rgb, layered);
    if graph {
        spec = angular[index];
        controls = angular[index + 1];
        index += 2;
        if controls.w >= 2 {
            opticalFilter = angular[index].rgb;
            controls.w -= 2;
            index += 1;
        }
    }
    let hasResponse = slot > 0u && (!graph || controls.w > 0);
    if hasResponse {
        base *= vec4f(angularGain(index, n, view, front, travel, fields, lanes), 1);
    }
    if graph && spec.w == 17 {
        /*
         * A raster portal reveals the existing background without bending
         * the camera ray. Ignore the position and direction programs here.
         */
        let transmission = dot(max(base.rgb, vec3f(0)), vec3f(1.0 / 3.0));
        (*layers).portal += weight * transmission;
        return vec3f(0);
    }
    if hasResponse {
        glow *= angularGain(index + 3u, n, view, front, travel, fields, lanes);
        roughnessGain = angularGain(index + 6u, n, view, front, travel, fields, lanes).x;
        secondary *= angularGain(index + 9u, n, view, front, travel, fields, lanes).x;
        /*
         * The normal program immediately follows all four headers. Evaluate
         * it on the incoming frame before changing the lighting normal.
         */
        let normalRows = angular[index + 2u].w;
        if normalRows > 0.0 {
            let c = abs(dot(fields.originalNormal, view));
            let direction = evaluateSignal(index + 12u, u32(normalRows), c, front, travel, fields, lanes);
            let squared = dot(direction, direction);
            if squared > 0.0 && bitcast<u32>(squared) < 0x7f800000u &&
                dot(direction, fields.trueNormal) > 0.0 && dot(direction, view) > 0.0 {
                n = direction * inverseSqrt(squared);
            }
        }
    }
    /*
     * Glass and pure transmission use the second scalar channel for IOR. Keep the
     * unclamped index until the deferred ten-bit encoding below.
     */
    let metalness = v.normal.w * secondary;
    if graph && spec.w == 13 {
        (*layers).holdout += weight;
        return vec3f(0);
    }
    let spherical = graph && spec.w == 8;
    if spherical { spec.w = 4; }
    let nv = clamp(dot(n, view), 0.0001, 1.0);
    let glass = spec.w == 3 || spec.w == 7;
    /*
     * A transmitting Principled lobe exits the same thickness sphere as
     * Glass. Its second signal still modulates metalness, never the IOR.
     */
    let principledTransmission = (spec.w == 2 || spec.w == 6) && controls.y > 0;
    let boundary = glass || spec.w == 9 || principledTransmission;
    let authored = v.position.w * parameters.g * roughnessGain;
    let roughness = select(filteredRoughness(authored, footprint), saturate(authored), glass || spec.w == 9);
    let slope = roughness * roughness;
    let alpha2 = slope * slope;
    let f0 = mix(vec3f(v.emission.w), base.rgb, metalness);
    var diffuse = base.rgb * (1 - metalness);
    var reflection = f0;
    var weights: GraphLight;
    var ior = controls.x;
    var spread = roughness;
    if boundary {
        if !principledTransmission {
            ior = max(1e-5, ior * secondary);
            controls.x = ior;
        }
        let index = select(ior, 2 - 1/ior, ior > 1);
        let storedIndex = round(index * 511.5) / 1023;
        ior = select(storedIndex * 2, 0.5 / max(1 - storedIndex, 1e-6), storedIndex > 0.5);
        spread = round(roughness * 1023) / 1023;
    }
    let eta = 1 / max(ior, 1e-5);
    let projected = select(1-eta, 0.64*(1-ior), eta>1);
    let fitted = bitcast<f32>(0x1fbd1df5u + (bitcast<u32>(projected) >> 1u));
    let blur = spread * select(sqrt(projected), fitted, boundary);
    var lightNormal = n;
    var lightNv = nv;
    if graph {
        if frame.ambient.w > 0 {
            lightNormal = deferredNormal(n);
            lightNv = clamp(dot(lightNormal, view), 0.0001, 1.0);
        }
        weights = evaluateGraph(base.rgb, saturate(metalness), roughness, nv, lightNv, spec, controls);
        if controls.y > 0 {
            weights.transmission *= select(opticalFilter, sqrt(opticalFilter), boundary);
        }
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
        let irradiance = lookup(radiance, n, frame.environmentRotation, 1, frame.gain.x);
        var reflected = irradiance;
        // Only the environment lobe bends toward the normal. Direct lights retain their directions.
        if roughness < 1 && textureDimensions(radiance).x > 1u && any(reflection != vec3f(0)) {
            let ray = normalize(mix(reflect(-view, n), n, alpha2));
            reflected = lookup(radiance, ray, frame.environmentRotation, roughness * (2 - roughness), frame.gain.x);
        }
        outgoing += tint * irradiance + reflection * reflected;
        if controls.y > 0 {
            let filterColor = select(weights.transmission, weights.transmission * weights.transmission, boundary);
            let transmitted = refract(-view, n, eta);
            if any(transmitted != vec3f(0)) {
                outgoing += filterColor * lookup(radiance, transmitted,
                    frame.environmentRotation, blur * (2-blur), frame.gain.x);
            }
        }
    }
    /*
     * Follow the rough transmitted direction through the tangent sphere.
     * Its far normal and the inverse Snell ratio determine the second
     * interface. The light basis uses the original camera direction.
     */
    var exitNormal = -n;
    var exitAxis = vec3f(0);
    var exitFit = vec4f(0);
    if boundary && frame.ambient.w > 0 {
        let entry = lightNormal;
        let t = saturate(1 - blur * blur);
        let weightRay = t * (sqrt(t) + 1 - t);
        let ray = mix(-entry, refract(-view, entry, eta), weightRay);
        let dir = select(-entry, ray * inverseSqrt(max(dot(ray, ray), 1e-20)), dot(ray, ray) > 1e-20);
        exitNormal = normalize(reflect(entry, dir));
        let axis = view - exitNormal * dot(view, exitNormal);
        exitAxis = axis * inverseSqrt(max(dot(axis, axis), 1e-12));
        let cosine = saturate(dot(-entry, dir));
        let outside = sqrt(max(0.0, 1 - ior * ior * (1 - cosine * cosine)));
        exitFit = graphMatrix(blur, outside);
    } else if controls.y > 0 && frame.ambient.w > 0 {
        /*
         * The internal angle of a single interface depends only on the
         * view. Reuse its filtered matrix across all backlights.
         */
        let inside = sqrt(max(0.0, 1 - eta * eta * (1 - lightNv * lightNv)));
        exitFit = graphMatrix(blur, inside);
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
        let nl = dot(lightNormal, l);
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
            let x = (dot(view, l) - nl * lightNv) * inverseSqrt(max(1e-6, 1 - lightNv * lightNv));
            /*
             * The LTC transform can lift a backlight above its local
             * horizon. Fade against the entry surface before integrating
             * reflection, independently of the exit surface below.
             */
            if spec.w != 4 && spec.w != 9 {
                let fade = saturate(1 + (nl + 0.001) * 10);
                glossyLight += energy * (fade * diskResponse(weights.matrix, x, nl));
            }
            // A spherical transmitter uses the light direction as its incident normal.
            let cosine = select(max(nl, 0.0), 0.318309886, spherical);
            matteLight += energy * (cosine / 3.14159265);
            if boundary {
                let z = dot(exitNormal, l);
                let fade = saturate(1 + (z + 0.001) * 10);
                throughLight += energy * (fade * diskResponse(exitFit, dot(exitAxis, l), z));
            } else if controls.y > 0 && nl < 0 {
                throughLight += energy * diskResponse(exitFit, x, -nl);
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
    if graph && frame.ambient.w > 0 {
        /*
         * Even one Principled node can emit two candidates for the same
         * deferred slot. Insert refraction first, then diffuse. The rank
         * selects a lobe in that order, including when its light is black.
         */
        let mixed = principledTransmission && controls.y < 1;
        if layered || mixed {
            if !layered {
                (*layers).base.xi = layerSeed(v.clip.xy);
            }
            if controls.y > 0 {
                accumulate(&(*layers).base, weights.transmission, throughLight, weight, boundary);
            }
            if spherical {
                accumulate(&(*layers).transmitted, diffuse, matteLight, weight, false);
            } else if (u32(spec.w) & 1u) == 0u {
                accumulate(&(*layers).base, diffuse, matteLight, weight, false);
            }
            if !layered {
                outgoing += directSlot((*layers).base);
            }
        } else {
            if (u32(spec.w) & 1u) == 0u { outgoing += packedLight(diffuse, matteLight, spherical); }
            if controls.y > 0 { outgoing += packedLight(weights.transmission, throughLight, boundary); }
        }
        if spec.w != 4 && spec.w != 9 {
            if layered {
                if (*layers).alternate {
                    accumulate(&(*layers).second, reflection, glossyLight, weight, false);
                } else {
                    accumulate(&(*layers).first, reflection, glossyLight, weight, false);
                }
                (*layers).alternate = !(*layers).alternate;
            } else {
                outgoing += resolveDirect(reflection, glossyLight);
            }
        }
    }
    /*
     * The combined direct light reaches a half-precision film before the
     * sRGB transfer. Layered closures resolve after all candidates arrive.
     */
    if graph && !layered {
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
fn shadeSurface(v: Projected, winding: bool, matte: bool) -> vec4f {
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
    // Compute the unperturbed view-space footprint once, before discards and divergent leaf masks.
    let length2 = dot(v.normal.xyz, v.normal.xyz);
    let unit = v.normal.xyz * inverseSqrt(max(length2, 1e-20));
    let viewNormal = vec3f(dot(unit, frame.right.xyz), dot(unit, frame.up.xyz), dot(unit, frame.forward.xyz));
    let derivative = max(abs(dpdx(viewNormal)), abs(dpdy(viewNormal)));
    let footprint = max(max(derivative.x, derivative.y), derivative.z);
    if v.position.w < 0 {
        return display(lookup(sky, unit, frame.skyRotation, frame.gain.z, frame.gain.y), 1);
    }
    if v.tint.a <= 0 { discard; }
    var view = vec3f(frame.gradient[0].w, frame.gradient[1].w, frame.gradient[2].w);
    if dot(view, view) == 0 { view = normalize(frame.eye.xyz - v.position.xyz); }
    let plane = cross(dx,dy);
    let oriented = select(plane, -plane, dot(plane, view) < 0);
    fields.trueNormal = oriented / max(length(plane), 1e-30);
    fields.originalNormal = fields.trueNormal;
    if length2 > 1e-20 {
        fields.originalNormal = unit * select(-1.0, 1.0, front);
    }
    fields.incoming = view;
    let travel = distance(frame.eye.xyz, v.position.xyz);
    let layered = v.root > 0u;
    var count = 1u;
    var layers: LayerLighting;
    var lanes: SignalLanes;
    if layered {
        let directory = angular[v.root - 1u];
        count = u32(directory.x);
        if directory.z > 0 {
            // Only this shared program writes the lanes during a fused draw.
            evaluateSignal(u32(directory.y), u32(directory.z), abs(dot(fields.originalNormal, view)),
                           front, travel, fields, &lanes);
        }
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
            if entry.z == -1 {
                weight = lanes[u32(entry.y)];
            } else if entry.z > 0 {
                weight = evaluateSignal(u32(entry.y), u32(entry.z), abs(dot(fields.originalNormal, view)),
                                        front, travel, fields, &lanes).x;
            }
            let index = u32(entry.w);
            let info = angular[index + 2u];
            if !(weight > 0) {
                // Glossy slots are assigned in graph order, even on pixels where a
                // mask suppresses the lobe. Skip the maps, but keep the assignment.
                if info.w < 0 && frame.ambient.w > 0 {
                    let code = angular[u32(round(-info.w)) - 1u].w;
                    if code != 4 && code != 8 && code != 9 && code != 13 && code != 17 {
                        layers.alternate = !layers.alternate;
                    }
                }
                continue;
            }
            let tint = angular[index];
            let emission = angular[index + 1u];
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
            if v.emission.w == -2.0 {
                /*
                 * The destination already includes camera exposure. Only the
                 * front boundary of a closed volume contributes its filter.
                 */
                if !front { discard; }
                return transfer(mix(vec3f(1), base.rgb, base.a), 1);
            }
            if v.emission.w < 0 {
                let value = saturate(display(base.rgb, base.a));
                return vec4f(value.rgb * value.a, value.a);
            }
            alpha = base.a;
            glow = v.emission.rgb * textureSampleGrad(glowMap, glowSampler, v.uv.zw, fields.dx01.zw, fields.dy01.zw).rgb;
            bump.dx = fields.dx23.xy;
            bump.dy = fields.dy23.xy;
            bump.value = textureSampleGrad(normalMap, normalSampler, v.bump.xy, bump.dx, bump.dy);
            parameters = textureSampleGrad(parametersMap, parametersSampler, v.detail.xy, dxParams, dyParams);
        }
        sum += weight * shadeLeaf(leaf, fields, front, view, travel, base, glow, parameters, bump, dx, dy, footprint,
                                  weight, layered, &layers, &lanes);
    }
    let retained = saturate(1.0 - layers.holdout);
    if layered {
        let scatter = layers.transmitted;
        if scatter.total > 0 {
            sum += packedLight(scatter.total * scatter.tint, scatter.illumination, true);
        }
        sum += directSlot(layers.base) + directSlot(layers.first) + directSlot(layers.second);
        sum += bitcast<vec3f>(bitcast<vec3u>(layers.emission * retained) & vec3u(0xffffe000u));
        sum = bitcast<vec3f>(bitcast<vec3u>(sum) & vec3u(0xffffe000u));
    }

    /*
     * The replaced framebuffer stores premultiplied color. A directly
     * lit additive branch can contribute even at zero film alpha.
     */
    if matte {
        let scale = select(1.0, retained, retained > 0);
        let value = display(sum / scale, alpha * saturate(retained - layers.portal));
        return vec4f(value.rgb * (alpha * scale), value.a);
    }

    /*
     * Preserve source-alpha blending for ordinary RGBA8 surfaces by
     * premultiplying after transfer and clamping. Portal transmission only
     * affects the covered fraction of a pixel. An outer transparent Mix
     * or object opacity leaves the uncovered fraction unchanged. The other
     * leaves already include their graph weights, even for additive emission
     * at zero film alpha.
     */
    let value = saturate(display(sum, alpha));
    return vec4f(value.rgb * value.a, value.a * saturate(1.0 - layers.portal));
}

@fragment fn shade(v: Projected, @builtin(front_facing) winding: bool) -> @location(0) vec4f {
    return shadeSurface(v, winding, false);
}

/*
 * Matte coverage must replace even a previously drawn sky or opaque object.
 * Premultiply after the presentation transfer, in the target's blend space.
 */
@fragment fn shadeMatte(v: Projected, @builtin(front_facing) winding: bool) -> @location(0) vec4f {
    return shadeSurface(v, winding, true);
}
