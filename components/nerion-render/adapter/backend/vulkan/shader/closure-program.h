/**
 * @file closure-program.h
 * @brief Vulkan fragment access to the immutable forward graph and its image pages.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_CLOSURE_PROGRAM_H
#define NXR_RENDER_ADAPTER_VULKAN_CLOSURE_PROGRAM_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the forward SVM instruction stream without descriptor indexing.
 */
inline constexpr auto kVulkanClosureProgram = R"shader(
/*
 * The program binding is linear RGBA8. Each texel carries one little-endian
 * float. Integer fetches preserve signed intermediate constants exactly.
 */
// Capture quad derivatives at fragment entry, before any divergent graph code.
mat2 wireJacobian;
mat2x3 wirePlane;

float WireThreshold(float units) {
    if (units == 0.0) return 0.0;
    vec3 corners = vec3(parametric, 1.0 - parametric.x - parametric.y);
    vec3 u = vec3(wireJacobian[0], -wireJacobian[0].x - wireJacobian[0].y);
    vec3 v = vec3(wireJacobian[1], -wireJacobian[1].x - wireJacobian[1].y);
    vec3 required;
    if (units == 2.0) {
        required = (3.0 * corners) / max(sqrt(u*u + v*v), vec3(1e-30));
    } else {
        float worldSpan = length(wirePlane[0]) + length(wirePlane[1]);
        float rate = worldSpan / max(length(u) + length(v), 1e-30);
        required = 2.0 * corners * (rate * (1.0 - corners));
    }
    return min(required.x, min(required.y, required.z));
}

struct VkScattering {
    vec3 chroma;
    vec3 direct;
    float mass;
    float threshold;
    bool twoInterfaces;
};

// Remap the remaining interval after each selection, reusing one blue noise
// rank without correlating successive decisions within the same slot.
void VkConsider(inout VkScattering slot, vec3 color, vec3 illumination, float weight, bool refracted) {
    float brightness = dot(abs(color), vec3(1.0 / 3.0));
    float contribution = brightness * weight;
    if (contribution < 1e-5) return;
    slot.mass += contribution;
    float ratio = contribution / slot.mass;
    if (slot.threshold < ratio) {
        slot.twoInterfaces = refracted;
        slot.chroma = color / brightness;
        slot.direct = illumination;
        slot.threshold /= ratio;
    } else {
        slot.threshold = (slot.threshold - ratio) / (1.0 - ratio);
    }
    slot.threshold = min(slot.threshold, uintBitsToFloat(0x3f7fffffu));
}

vec4 VkRecord(int row) {
    ivec2 xy = ivec2((row & 1023) * 4, row >> 10);
    uvec4 words;
    for (int i = 0; i != 4; ++i) {
        words[i] = packUnorm4x8(texelFetch(aoMap, xy + ivec2(i, 0), 0));
    }
    return uintBitsToFloat(words);
}

int VkAddress(int x, int extent, int wrap) {
    if (wrap == 0) return clamp(x, 0, extent - 1);
    int period = wrap == 1 ? extent : extent * 2;
    int position = x % period;
    if (position < 0) position += period;
    return min(position, 2 * extent - 1 - position);
}

vec4 VkPageTexel(sampler2D page, ivec2 xy, ivec2 extent, ivec2 origin, int flags) {
    ivec2 inside = ivec2(VkAddress(xy.x, extent.x, flags & 3),
                         VkAddress(xy.y, extent.y, (flags >> 2) & 3));
    return texelFetch(page, inside + origin, 0);
}

vec4 VkSampleView(sampler2D page, vec2 st, int descriptor, vec2 size, int flags, bool atlas,
                  vec2 dx, vec2 dy) {
    if (!atlas) return textureGrad(page, st, dx, dy);
    ivec2 origin = ivec2(VkRecord(descriptor + 3).xy);
    ivec2 extent = ivec2(size);
    bool minifying = max(dot(dx * size, dx * size), dot(dy * size, dy * size)) > 1.0;
    vec2 pixel = st * size;
    if ((flags & (minifying ? 16 : 32)) == 0) {
        return VkPageTexel(page, ivec2(floor(pixel)), extent, origin, flags);
    }
    ivec2 left = ivec2(floor(pixel - 0.5));
    vec2 f = fract(pixel - 0.5);
    vec4 a = VkPageTexel(page, left, extent, origin, flags);
    vec4 b = VkPageTexel(page, left + ivec2(1, 0), extent, origin, flags);
    vec4 c = VkPageTexel(page, left + ivec2(0, 1), extent, origin, flags);
    vec4 d = VkPageTexel(page, left + ivec2(1, 1), extent, origin, flags);
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

/*
 * Keep atlas taps representable when a coordinate program produces very
 * large offsets. Resolve each neighbor at the seam in VkPageTexel.
 */
float VkPageCoordinate(float t, int mode) {
    if (isnan(t) || isinf(t)) return 0.0;
    if (mode == 0) return clamp(t, 0.0, 1.0);
    float period = mode == 1 ? 1.0 : 2.0;
    return t - trunc(t / period) * period;
}

vec4 VkReadViewAt(float handle, bool computed, inout vec2 chart) {
    if (handle == 0.0) return vec4(1.0);
    int offset = int(handle);
    ivec4 info = ivec4(VkRecord(offset));
    vec4 u = VkRecord(offset + 1);
    vec4 v = VkRecord(offset + 2);
    /*
     * Only mesh coordinates require the descriptor transform. A varying
     * graph may skip neighboring fragments, so use level zero for explicit UVs.
     */
    vec2 dx = vec2(0), dy = vec2(0);
    if (!computed) {
        vec4 pair = info.y < 2 ? uv01 : uv23;
        vec3 uv = vec3((info.y & 1) == 0 ? pair.xy : pair.zw, 1.0);
        chart = vec2(dot(uv, u.xyz), dot(uv, v.xyz));
        dx = dFdx(chart);
        dy = dFdy(chart);
    }
    vec2 extent = vec2(u.w, v.w);
    bool packedPage = info.w != 0;
    if (computed && packedPage) {
        chart = vec2(VkPageCoordinate(chart.x, info.z & 3),
                     VkPageCoordinate(chart.y, (info.z >> 2) & 3));
    }
    switch (info.x) {
    case 0: return VkSampleView(baseMap, chart, offset, extent, info.z, packedPage, dx, dy);
    case 1: return VkSampleView(propertyMap, chart, offset, extent, info.z, packedPage, dx, dy);
    case 2: return VkSampleView(surfaceMap, chart, offset, extent, info.z, packedPage, dx, dy);
    default: return VkSampleView(emissiveMap, chart, offset, extent, info.z, packedPage, dx, dy);
    }
}

vec4 VkReadView(float handle, out vec2 chart) {
    chart = vec2(0.0);
    return VkReadViewAt(handle, false, chart);
}

/*
 * Reflect lower octants by treating zero components as positive.
 */
vec2 VkReflectOctant(vec2 p) {
    return (1.0 - abs(p.yx)) * mix(vec2(-1), vec2(1), greaterThanEqual(p, vec2(0)));
}

/*
 * Keep six high bits free for the search mode and sample count. The two
 * exceptional codes distinguish a disconnected normal from an explicit zero.
 */
float VkNormalCode(vec3 n) {
    float scale = max(max(abs(n.x), abs(n.y)), abs(n.z));
    if (!(scale > 0.0) || isinf(scale)) {
        return 262143.0;
    }
    n /= scale;
    vec2 xy = n.xy / dot(abs(n), vec3(1));
    vec2 oct = round((n.z < 0.0 ? VkReflectOctant(xy) : xy) * 255.0) + 255.0;
    return 1.0 + oct.x + 512.0 * oct.y;
}

/*
 * A disconnected input keeps the smooth world normal unchanged.
 */
vec3 VkDecodeNormal(int code, vec3 fallback) {
    if (code == 0) {
        return fallback;
    }
    --code;
    vec2 xy = (vec2(code & 511, code >> 9) - 255.0) / 255.0;
    float z = 1.0 - abs(xy.x) - abs(xy.y);
    return normalize(vec3(z < 0.0 ? VkReflectOctant(xy) : xy, z));
}

/*
 * Read the original little-endian depth bits. Every sample must come
 * from an individual texel, regardless of the page's filtering state.
 */
float VkDepth(int page, ivec2 p) {
    vec4 bytes;
    switch (page) {
    case 0: bytes = texelFetch(baseMap, p, 0); break;
    case 1: bytes = texelFetch(propertyMap, p, 0); break;
    case 2: bytes = texelFetch(surfaceMap, p, 0); break;
    default: bytes = texelFetch(emissiveMap, p, 0); break;
    }
    return uintBitsToFloat(packUnorm4x8(bytes));
}

/*
 * Integrate the visible arcs of one slice, clipped by both hemispheres.
 */
float VkSlice(vec2 h, vec3 axis, vec3 eye, vec3 n, vec3 g, bool inside) {
    vec3 tangent = normalize(axis - dot(eye, axis) * eye);
    vec2 shading = vec2(dot(n, tangent), dot(n, eye));
    vec2 surface = vec2(dot(g, tangent), dot(g, eye));
    float weight = length(shading);
    shading /= max(weight, 1e-20);
    float cosine = clamp(shading.y, 0.0, 1.0);
    float gamma = sign(shading.x) * acos(cosine);
    float limit = sign(surface.x) * acos(clamp(surface.y / max(length(surface), 1e-20), 0.0, 1.0));
    float lo = min(limit, gamma), hi = max(limit, gamma);
    vec2 arcs = acos(clamp(h, -1.0, 1.0));
    arcs = inside ? max(arcs, 1.52079633 + vec2(hi, -lo))
                  : min(arcs, 1.52079633 + vec2(lo, -hi));
    float linearTerm = cosine + shading.x * (arcs.x - arcs.y);
    vec2 terms = cos(2.0 * arcs + vec2(-gamma, gamma));
    return weight * (0.5 * linearTerm - 0.25 * (terms.x + terms.y));
}

/*
 * Retrieve the camera chart once for all slices. Work in view space,
 * using the signed image transform to distinguish parallel rays.
 */
float VkOcclusion(int row, float radius, int bits, mat2x3 normals) {
    int code = bits & 262143;
    if (row == 0 || code == 262143 || !(radius > 0.0)) {
        return 1.0;
    }
    int page = int(VkRecord(row).x);
    vec4 u = VkRecord(row + 1), v = VkRecord(row + 2);
    ivec2 origin = ivec2(VkRecord(row + 3).xy);
    vec2 size = vec2(u.w, v.w);
    bool ortho = u.x < 0.0, inside = (bits & 8388608) != 0;
    int count = ((bits >> 18) & 31) + 1;
    int slices = inside && count > 1 ? 4 : 2;
    if (slices == 4) {
        count = (count + 1) / 2;
    }
    mat3 rotation = mat3(lighting.worldToView);
    vec3 n = rotation * VkDecodeNormal(code, normals[0]);
    vec3 g = rotation * normals[1];
    vec3 p = (lighting.worldToView * vec4(worldPosition, 1.0)).xyz;
    float depth = -p.z;
    float clear = 0.5 + 0.5 * dot(n, g);
    if (!(depth > 0.0)) {
        return clear;
    }
    vec3 eye = ortho ? vec3(0, 0, 1) : normalize(-p);
    bool frontal = min(dot(eye, n), dot(eye, g)) > 0.999999;
    vec2 scale = vec2(abs(u.x), v.y) / (ortho ? 1.0 : depth);
    vec2 center = vec2(u.z, v.z) + scale * p.xy;
    float seed = dot(floor(center * size), vec2(0.06711056, 0.00583715));
    float jitter = fract(52.9829189 * fract(seed));
    float angle = fract(jitter + 0.37) * 1.57079633;
    vec2 axis = vec2(cos(angle), sin(angle));
    float empty = inside ? 1.0 : -1.0;
    float visibility = 0.0;
    bool observed = false;
    for (int slice = 0; slice < slices; ++slice) {
        vec2 h = vec2(empty);
        vec2 pixels = abs(axis * scale * size);
        float rate = max(pixels.x, pixels.y);
        for (int side = 0; side < 2; ++side) {
            vec2 span = (side == 0 ? axis : -axis) / rate;
            vec2 stepUv = span * scale;
            vec2 border = mix(center, 1.0 - center, step(vec2(0), stepUv));
            vec2 edge = border / max(abs(stepUv), vec2(1e-20));
            float last = min(radius * rate, min(edge.x, edge.y)) - 1.0;
            if (last <= 2.0) {
                continue;
            }

            /*
             * Distribute inside samples uniformly over the disk. Outside
             * searches favor near contacts and cross at least one new texel.
             */
            float t = 0.0;
            for (int i = 0; i < count && t < last; ++i) {
                if (inside) {
                    t = max(1.0, last * sqrt((float(i) + 0.5) / float(count)));
                } else {
                    float fraction = (float(i) + jitter) / float(count);
                    t = 1.0 + float(i) + last * fraction * fraction;
                }
                ivec2 cell = ivec2((center + stepUv * t) * size);
                float z = VkDepth(page, origin + clamp(cell, ivec2(0), ivec2(size) - 1));
                if (z == 0.0) {
                    if (!inside) {
                        continue;
                    }

                    /*
                     * Approximate partial sky coverage by 75% occlusion in
                     * the absence of temporal accumulation on silhouette edges.
                     */
                    h[side] = min(h[side], -0.8660254);
                    break;
                }
                z *= inside ? 0.99999952 : 1.00000048;

                /*
                 * Subtract depths before projection to retain small separations.
                 */
                vec2 offset = span * t;
                if (!ortho) {
                    offset = (offset * z + p.xy * (z - depth)) / depth;
                }
                vec3 delta = vec3(offset, depth - z);
                float squared = dot(delta, delta);
                float candidate = dot(delta, eye) * inversesqrt(max(squared, 1e-30));
                float fade = min(squared / (radius * radius), 1.0);
                h[side] = inside ? min(h[side], candidate)
                                 : mix(max(h[side], candidate), h[side], fade);
            }
        }
        observed = observed || any(notEqual(h, vec2(empty)));

        /*
         * Aligned normals reduce the arc integral to a pair of squared
         * cosines. Clamp at sin(0.05) for the same hemisphere bias.
         */
        if (frontal) {
            vec2 clipped = inside ? min(h, 0.04997917) : max(h, 0.04997917);
            visibility += 1.0 - 0.5 * dot(clipped, clipped);
        } else {
            visibility += VkSlice(h, vec3(axis, 0), eye, n, g, inside);
        }
        vec2 quarter = vec2(-axis.y, axis.x);
        axis = slices == 4 ? (axis + quarter) * 0.70710678 : quarter;
    }
    return observed ? visibility / float(slices) : clear;
}

float VkScalar(int op, float x, float y, float z, vec3 n, vec3 v, mat2x3 normals, bool curve) {
    switch (op) {
    case 0: return VkNormalCode(vec3(x, y, z));
    case 63: return VkOcclusion(int(x), y, int(z), normals);
    case 4: return x + y;
    case 5: return x - y;
    case 6: return x * y;
    case 7: return y == 0.0 ? 0.0 : x / y;
    case 8: return min(x, y);
    case 9: return max(x, y);
    case 10: return abs(x);
    case 11: return sqrt(max(x, 0.0));
    case 12: return float(x < y);
    case 13: return float(x > y);
    case 14: return NxrAngleMix(x, vec3(0.0), vec3(1.0), abs(dot(n,v))).x;
    case 51: return NxrAngleMix(x, vec3(0.0), vec3(1.0), y).x;
    case 15: return x * y + z;
    case 16:
        if (y == 0.0) return 1.0;
        if (x == 0.0 || (x < 0.0 && trunc(y) != y)) return 0.0;
        return pow(abs(x), y) * (x < 0.0 && mod(y, 2.0) != 0.0 ? -1.0 : 1.0);
    case 17: return x > 0.0 && y > 0.0 && y != 1.0 ? log(x) / log(y) : 0.0;
    case 18: return x > 0.0 ? inversesqrt(x) : 0.0;
    case 19: return exp(x);
    case 20: return sign(x);
    case 21: return float(x == y || abs(x - y) <= max(z, 1.19209290e-7));
    case 22:
    case 23: {
        float delta = max(z - abs(x - y), 0.0);
        float t = z > 0.0 ? delta / z : 0.0;
        float blend = delta * t * t / 6.0;
        return op == 22 ? min(x, y) - blend : max(x, y) + blend;
    }
    case 24: return floor(x + 0.5);
    case 25: return floor(x);
    case 26: return ceil(x);
    case 27: return trunc(x);
    case 28: return fract(x);
    case 29: return y == 0.0 ? 0.0 : x - y * trunc(x / y);
    case 30: return y == 0.0 ? 0.0 : mod(x, y);
    case 31: return y == z ? z : x - (y - z) * floor((x - z) / (y - z));
    case 32: return y == 0.0 ? 0.0 : floor(x / y) * y;
    case 33: return y == 0.0 ? 0.0 : abs(fract((x - y) / (2.0 * y)) * (2.0 * y) - y);
    case 34: return sin(x);
    case 35: return cos(x);
    case 36: return tan(x);
    case 37: return asin(clamp(x, -1.0, 1.0));
    case 38: return acos(clamp(x, -1.0, 1.0));
    case 39: return atan(x);
    case 40: return x == 0.0 && y == 0.0 ? 0.0 : atan(x, y);
    case 41: return sinh(x);
    case 42: return cosh(x);
    case 43: return tanh(clamp(x, -10.0, 10.0));
    case 44: return radians(x);
    case 45: return degrees(x);
    case 47: return x == 8.0 ? distance(lighting.camera.xyz, worldPosition) : float(x == 0.0);
    case 50: {
        uint field = uint(x);
        uint component = field % 3u;
        if (field < 3u) return worldPosition[component];
        if (field < 6u) return normals[0][component];
        if (field < 9u) return normals[1][component];
        if (field < 12u) return v[component];
        if (field == 12u) return gl_FrontFacing ? 0.0 : 1.0;
        if (field == 13u) return parametric.x;
        if (field == 14u) return parametric.y;
        if (field == 15u) return WireThreshold(y);
        if (field < 19u) {
            vec3 tangent = cross(normals[0],NxrUnit(cross(generator,normals[0])));
            return tangent[field - 16u];
        }
        if (field < 21u) return field == 19u ? 0.5 : 0.0;
        if (field == 31u) return hashPosition[uint(y)];
        if (field == 30u) return worldTangent.w;
        if (field >= 27u) return graphTangent[field - 27u];
        if (field >= 25u) return uv01[field - 25u];
        uint bound = uint(material[22].w);
        if (bound < 2u || (y != 0.0 && uint(y) + 2u != bound)) return float(field == 24u);
        return layerColor[field - 21u];
    }
    case 49: {
        vec3 axis = (lighting.worldToView * vec4(worldPosition, 1.0)).xyz * vec3(1,1,-1);
        if (x == 3.0) return abs(axis.z);
        float radius = length(axis);
        return x == 4.0 ? radius : axis[min(uint(x), 2u)] / max(radius, 1e-30);
    }
    case 48: case 58: case 59: case 60: case 61: {
        vec2 chart = vec2(y, z);
        /*
         * Select an endpoint record before resolving the logical view.
         * The atlas path still sees ordinary normalized coordinates.
         */
        float overrun = y - clamp(y, 0.0, 1.0);
        if (curve) {
            float tail = 2.0 * z + (y > 1.0 ? 1.5 : 0.5);
            chart = overrun == 0.0 ? vec2((y * 256.0 + 0.5) / 257.0, 0.25)
                                   : vec2(tail / 257.0, 0.75);
        }
        vec4 pixel = VkReadViewAt(x, op != 48, chart);
        if (curve) {
            if (overrun == 0.0) return pixel[int(z)];
            float slope = (pixel.g + pixel.b / 2048.0) * exp2(pixel.a);
            return pixel.r + overrun * slope;
        }
        return pixel[op == 48 ? int(y) : op - 58];
    }
    case 53: return y == 0.0 ? 1.0 : (x > 0.0 ? pow(x, y) : x);
    case 54: {
        /*
         * Resolve dominant-channel ties in RGB order. Rotation and wrapping
         * follow this instruction, so red may produce a negative sector.
         */
        float peak = max(x, max(y, z));
        float span = peak - min(x, min(y, z));
        if (span == 0.0) {
            return 0.0;
        }
        if (peak == x) {
            return (y - z) / span;
        }
        return peak == y ? 2.0 + (z - x) / span : 4.0 + (x - y) / span;
    }
    case 55: return clamp(abs(x - 3.0) - 1.0, 0.0, 1.0) * y + z;
    case 56: return clamp(2.0 - abs(x - 2.0), 0.0, 1.0) * y + z;
    case 57: return clamp(2.0 - abs(x - 4.0), 0.0, 1.0) * y + z;
    default: return x;
    }
}

/*
 * Private storage survives calls within this invocation. Shared programs
 * retain every terminal lane until all branches have consumed their gains.
 * Independent programs use the same storage as scratch instead.
 */
float vkSignalSlots[16];

/*
 * The original view defines the grid. Direct integer addressing is the
 * nearest sample at (pixel + 0.5) / extent, including inside an atlas.
 */
vec4 VkPhotometricRead(int page, ivec2 texel) {
    switch (page) {
    case 0: return texelFetch(baseMap, texel, 0);
    case 1: return texelFetch(propertyMap, texel, 0);
    case 2: return texelFetch(surfaceMap, texel, 0);
    default: return texelFetch(emissiveMap, texel, 0);
    }
}

float VkPhotometricValue(int descriptor, vec2 direction) {
    ivec4 view = ivec4(VkRecord(descriptor));
    ivec2 base = view.w == 0 ? ivec2(0) : ivec2(VkRecord(descriptor + 3).xy);
    ivec2 size = ivec2(VkRecord(descriptor + 1).w, VkRecord(descriptor + 2).w);
    ivec2 intervals = ivec2(max(0, size.x - 4), size.y / 2);
    ivec2 column = base + ivec2(1);
    vec2 fraction = vec2(0.0);
    /*
     * Locate the first interval whose upper endpoint includes the angle.
     * A zero azimuth count leaves the first column selected. Polar
     * coefficients occupy two consecutive rows per interval.
     */
    for (int axis = 1; axis >= 0; --axis) {
        int low = 0, high = intervals[axis] - 1;
        ivec2 stepAxis = axis == 1 ? ivec2(0, 1) : ivec2(1, 0);
        while (low <= high) {
            int i = (low + high) / 2;
            vec4 knot = VkPhotometricRead(view.x, base + stepAxis * (i + 1));
            vec2 ends = knot.xz + knot.yw / 4096.0;
            if (direction[axis] > ends.y && i < high) {
                low = i + 1;
            } else if (i > low && direction[axis] <= ends.x) {
                high = i - 1;
            } else {
                column[axis] += i * (axis + 1);
                fraction[axis] = ends.y > ends.x
                    ? clamp((direction[axis] - ends.x) / (ends.y - ends.x), 0.0, 1.0) : 0.0;
                break;
            }
        }
    }
    /*
     * Evaluate each vertical polynomial before interpolating the four
     * signed results. The outer signal restores the original intensity.
     */
    vec4 values = vec4(0.0);
    int width = intervals.x > 0 ? 4 : 1;
    for (int tap = 0; tap < width; ++tap) {
        vec4 coefficients = VkPhotometricRead(view.x, column);
        coefficients += VkPhotometricRead(view.x, column + ivec2(0, 1)) / 4096.0;
        float v = fraction.y;
        values[tap] = ((coefficients.w * v + coefficients.z) * v + coefficients.y) * v + coefficients.x;
        ++column.x;
    }
    float intensity = values.x;
    if (intervals.x > 0) {
        float tangent = (values.z - values.x) * 0.5;
        float rise = values.z - values.y;
        float curvature = ((values.w - values.y) * 0.5 + tangent) - 2.0 * rise;
        float u = fraction.x;
        float term = (u - 1.0) * curvature + (rise - tangent);
        intensity = u * (u * term + tangent) + values.y;
    }
    return max(0.0, intensity) / 2048.0;
}

vec3 VkSignal(int start, int count, vec3 n, vec3 v, mat2x3 normals) {
    float result = 0.0;
    vec3 rayStart = vec3(0), rayVector = vec3(0);
    vec2 rayKey = vec2(0);
    vec4 crossing = vec4(0, 0, 0, -1);
    bool selfHit = false;
    for (int i = 0; i < count; ++i) {
        vec4 inst = VkRecord(start + i);
        int bits = int(inst.x);
        float x = (bits & 64) != 0 ? vkSignalSlots[int(inst.y)] : inst.y;
        float y = (bits & 128) != 0 ? vkSignalSlots[int(inst.z)] : inst.z;
        float z = (bits & 256) != 0 ? vkSignalSlots[int(inst.w)] : inst.w;
        int op = bits & 63;
        if (op == 46) return vec3(x, y, z);
        if (op == 62) {
            /*
             * The allocator may reuse a coordinate lane for this result.
             * Fetch the complete texel before replacing any of the inputs.
             */
            vec2 uv = vec2(y, z);
            vec4 rgba = VkReadViewAt(x, true, uv);
            int dst = bits >> 10;
            vkSignalSlots[dst] = rgba.r;
            vkSignalSlots[dst + 1] = rgba.g;
            vkSignalSlots[dst + 2] = rgba.b;
            vkSignalSlots[dst + 3] = rgba.a;
            continue;
        }
        if (op == 52) {
            /*
             * Two vector rows stage the query independently of the scalar
             * register bank. The final row selects one cached hit component.
             */
            if ((bits & 512) != 0) {
                bool origin = (bits >> 10) == 0;
                vec3 xyz = vec3(x, y, z);
                if (any(notEqual(xyz, origin ? rayStart : rayVector))) {
                    rayKey = vec2(0);
                }
                if (origin) {
                    rayStart = xyz;
                } else {
                    rayVector = xyz;
                }
                continue;
            }
            bool localOnly = (int(z) & 8) != 0;
            vec2 key = vec2(localOnly ? -x : x, y);
            if (any(notEqual(key, rayKey))) {
                crossing = VkCast(int(x), rayStart, rayVector, y, localOnly, normals, selfHit);
                rayKey = key;
            }
            int channel = int(z) & 7;
            if (channel == 0) {
                result = float(crossing.w >= 0.0);
            } else if (channel == 1) {
                result = float(selfHit);
            } else if (channel == 2) {
                result = crossing.w < 0.0 ? y : crossing.w;
            } else {
                result = crossing[min(channel - 3, 2)];
            }
        } else if (op == 58 && (bits & 512) != 0) {
            /*
             * Only the flagged scalar red read carries photometric angles.
             */
            result = VkPhotometricValue(int(x), vec2(y, z));
        } else {
            result = VkScalar(op, x, y, z, n, v, normals, op == 59 && (bits & 512) != 0);
        }
        if ((bits & 512) != 0 && op != 59) result = clamp(result, 0.0, 1.0);
        vkSignalSlots[bits >> 10] = result;
    }
    return vec3(result);
}

vec3 VkResponse(int start, int channel, vec3 n, vec3 v, mat2x3 normals) {
    int at = start + 3 * channel;
    vec4 h = VkRecord(at);
    if (h.w == 0.0) return vec3(1.0);
    vec4 low = VkRecord(at + 1);
    vec3 value;
    if (h.w == -0.375) {
        ivec3 ids = ivec3(h.xyz);
        value = vec3(vkSignalSlots[ids.x], vkSignalSlots[ids.y], vkSignalSlots[ids.z]);
    } else if (h.w == -0.25) {
        value = VkSignal(at + int(h.x), int(h.y), n, v, normals);
    } else {
        return NxrSurfaceAngle(h, low, VkRecord(at + 2).rgb, n, v);
    }
    if (low.w == 0.0) return value;
    return mix(low.xyz, VkRecord(at + 2).rgb, low.w > 0.0 ? clamp(value, 0.0, 1.0) : value);
}

/*
 * Read just the fourth word of the base endpoint. Zero means that this
 * closure has no signed normal program after its twelve response rows.
 * The interpreter must see the mesh frame even on a back-facing triangle.
 */
vec3 VkLinkedNormal(int response, vec3 fallback, vec3 view, mat2x3 normals) {
    int row = response + 2;
    ivec2 word = ivec2(((row & 1023) << 2) + 3, row >> 10);
    int count = int(uintBitsToFloat(packUnorm4x8(texelFetch(aoMap, word, 0))));
    if (count <= 0) return fallback;
    vec3 candidate = VkSignal(response + 12, count, normals[0], view, normals);
    float squared = dot(candidate, candidate);
    if (squared > 0.0 && !isinf(squared) &&
        dot(candidate, normals[1]) > 0.0 && dot(candidate, view) > 0.0) {
        return candidate * inversesqrt(squared);
    }
    return fallback;
}

)shader";

}  // namespace XOS::Nerion::Detail
#endif
