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

vec4 VkSampleView(sampler2D page, vec2 st, int descriptor, vec2 size, int flags, bool atlas) {
    vec2 dx = dFdx(st);
    vec2 dy = dFdy(st);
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

vec4 VkReadView(float handle, out vec2 chart) {
    chart = vec2(0.0);
    if (handle == 0.0) return vec4(1.0);
    int offset = int(handle);
    ivec4 info = ivec4(VkRecord(offset));
    vec4 u = VkRecord(offset + 1);
    vec4 v = VkRecord(offset + 2);
    vec4 pair = info.y < 2 ? uv01 : uv23;
    vec3 uv = vec3((info.y & 1) == 0 ? pair.xy : pair.zw, 1.0);
    chart = vec2(dot(uv, u.xyz), dot(uv, v.xyz));
    vec2 extent = vec2(u.w, v.w);
    bool packedPage = info.w != 0;
    switch (info.x) {
    case 0: return VkSampleView(baseMap, chart, offset, extent, info.z, packedPage);
    case 1: return VkSampleView(propertyMap, chart, offset, extent, info.z, packedPage);
    case 2: return VkSampleView(surfaceMap, chart, offset, extent, info.z, packedPage);
    default: return VkSampleView(emissiveMap, chart, offset, extent, info.z, packedPage);
    }
}

float VkScalar(int op, float x, float y, float z, vec3 n, vec3 v, mat2x3 normals) {
    switch (op) {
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
    case 43: return tanh(x);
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
    case 48: {
        vec2 chart;
        return VkReadView(x, chart).r;
    }
    default: return x;
    }
}

vec3 VkSignal(int start, int count, vec3 n, vec3 v, mat2x3 normals) {
    float slots[16];
    float result = 0.0;
    for (int i = 0; i < count; ++i) {
        vec4 inst = VkRecord(start + i);
        int bits = int(inst.x);
        float x = (bits & 64) != 0 ? slots[int(inst.y)] : inst.y;
        float y = (bits & 128) != 0 ? slots[int(inst.z)] : inst.z;
        float z = (bits & 256) != 0 ? slots[int(inst.w)] : inst.w;
        int op = bits & 63;
        if (op == 46) return vec3(x, y, z);
        result = VkScalar(op, x, y, z, n, v, normals);
        if ((bits & 512) != 0) result = clamp(result, 0.0, 1.0);
        slots[bits >> 10] = result;
    }
    return vec3(result);
}

vec3 VkResponse(int start, int channel, vec3 n, vec3 v, mat2x3 normals) {
    int at = start + 3 * channel;
    vec4 h = VkRecord(at);
    if (h.w == 0.0) return vec3(1.0);
    vec4 low = VkRecord(at + 1);
    if (h.w != -0.25) return NxrSurfaceAngle(h, low, VkRecord(at + 2).rgb, n, v);
    vec3 value = VkSignal(at + int(h.x), int(h.y), n, v, normals);
    if (low.w == 0.0) return value;
    return mix(low.xyz, VkRecord(at + 2).rgb, low.w > 0.0 ? clamp(value, 0.0, 1.0) : value);
}

)shader";

}  // namespace XOS::Nerion::Detail
#endif
