// Path sampling, BSDF evaluation and light transport shared by both Vulkan traversal modes.
const float kPathPi = 3.14159265358979323846f;
/*
 * Keep unbounded traversal finite. Some Vulkan compilers lose the
 * occlusion test when an infinite endpoint passes through the ray bias.
 * Use the same sentinel for transmittance through absorbing media.
 */
const float kPathRayLimit = 3.402823466e38f;
const uint kPathMiss = 0xffffffffu;

struct PathFace {
    uvec4 verticesAndMaterial;
    uvec4 geometricBits;
};

struct PathMaterial {
    vec4 colorRoughness;
    vec4 specularMetalness;
    vec4 coverageFlagsModel;
    vec4 transmissionIorThin;
    vec4 absorption;
};

struct PathLight {
    vec4 position;
    vec4 energy;
    vec4 cone;
    vec4 decay;
};

struct PathView {
    vec4 eyeNear;
    vec4 forwardFar;
    vec4 rightOrtho;
    vec4 up;
    vec4 bounds;
    vec4 background;
    vec4 ambient;
    vec4 gradient[3];
    vec4 curvature[5];
    vec4 environment;
    vec4 sky;
};

struct PathSurface {
    vec3 position;
    vec3 normal;
    vec3 geometric;
    vec3 color;
    vec3 specular;
    float roughness;
    float metalness;
    uint model;
    vec3 absorption;
    float transmission;
    float ior;
    bool thinWalled;
    bool tintInterface;
    bool front;
    vec3 glossScale;
    vec4 emission;
    uint scattering;
    vec4 dielectric;
    vec4 edge;
    vec4 grain; // Frame in XYZ and signed slope control in W.
    vec4 relief; // Unperturbed normal, then masking variance or -1.
};

struct PathScatter {
    vec3 direction;
    vec3 weight;
    bool delta;
};

uvec4 PathReadWords(uint index) {
    return uvec4(sceneWords[index], sceneWords[index + 1u],
                 sceneWords[index + 2u], sceneWords[index + 3u]);
}

vec4 PathReadVector(uint index) {
    return uintBitsToFloat(PathReadWords(index));
}

PathView PathLoadView() {
    uint start = sceneWords[0];
    PathView view;
    view.eyeNear = PathReadVector(start);
    view.forwardFar = PathReadVector(start + 4u);
    view.rightOrtho = PathReadVector(start + 8u);
    view.up = PathReadVector(start + 12u);
    view.bounds = PathReadVector(start + 16u);
    view.background = PathReadVector(start + 20u);
    view.ambient = PathReadVector(start + 24u);
    for (uint i = 0u; i < 3u; ++i) {
        view.gradient[i] = PathReadVector(start + 28u + 4u * i);
    }
    for (uint i = 0u; i < 5u; ++i) {
        view.curvature[i] = PathReadVector(start + 40u + 4u * i);
    }
    view.environment = PathReadVector(start + 60u);
    view.sky = PathReadVector(start + 64u);
    return view;
}

vec4 PathLoadAttribute(uint index) {
    return PathReadVector(sceneWords[1] + 4u * index);
}

PathFace PathLoadFace(uint index) {
    uint start = sceneWords[2] + 8u * index;
    return PathFace(PathReadWords(start), PathReadWords(start + 4u));
}

PathMaterial PathLoadMaterial(uint index) {
    uint start = sceneWords[3] + 20u * index;
    return PathMaterial(PathReadVector(start), PathReadVector(start + 4u),
                        PathReadVector(start + 8u), PathReadVector(start + 12u),
                        PathReadVector(start + 16u));
}

PathLight PathLoadLight(uint index) {
    uint start = sceneWords[4] + 16u * index;
    return PathLight(PathReadVector(start), PathReadVector(start + 4u),
                     PathReadVector(start + 8u), PathReadVector(start + 12u));
}

float PathLoadCdf(uint index) {
    return uintBitsToFloat(sceneWords[sceneWords[5] + index]);
}

bool PathIsFinite(float value) {
    return (floatBitsToUint(value) & 0x7fffffffu) < 0x7f800000u;
}

uint PathPermute(uint value) {
    uint mixed = ((value >> ((value >> 28u) + 4u)) ^ value) * 277803737u;
    return (mixed >> 22u) ^ mixed;
}

float PathRandom(inout uint state) {
    state = state * 747796405u + 2891336453u;
    return float(PathPermute(state) >> 8u) * 5.960464477539063e-8f;
}

/*
 * The table starts after the twelve section words. The leading pair stores
 * the pattern length, and the points start at the next 16-byte boundary.
 */
uvec2 PathFilmSequence(uint key, uint dim, uint span) {
    uint p = (((dim ^ key) * 61u) ^ (key >> 16u)) & 255u;
    p = (((p ^ (p >> 4u) ^ (key >> 8u)) * 63u) ^ (key >> 23u)) & 255u;
    p = ((p ^ (p >> 1u)) * ((key >> 27u) | 1u) * 59u) & 255u;
    p = ((p ^ (p >> 2u)) * 195u) & 255u;
    p = ((p ^ (p >> 2u)) * 223u) & 255u;
    uint seed = (dim ^ 61u ^ key) * 9u;
    return uvec2((p ^ (p >> 5u)) * span, (seed ^ (seed >> 4u)) * 0x27d4eb2du);
}

vec2 PathFilmPoint(uvec2 sequence, uint index, uint span, uint plane) {
    uint bits = bitfieldReverse(index);
    bits ^= bits * 0x3d20adeau;
    bits = (bits + sequence.y) * ((sequence.y >> 16u) | 1u);
    bits ^= bits * 0x05526c56u;
    bits ^= bits * 0x53a22864u;
    uint low = span - 1u;
    uint shuffled = (index & ~low) | (bitfieldReverse(bits) & low);
    uint pairIndex = (sequence.x + shuffled) & (span * 256u - 1u);
    uint offset = 16u + 2u * (plane * span * 256u + pairIndex);
    return uintBitsToFloat(uvec2(sceneWords[offset], sceneWords[offset + 1u]));
}

TraceRay PathCameraRay(PathView view, uvec2 dimensions, uint pixel, uint absoluteSample,
                       uint span, uvec2 filterKey, uvec2 lensKey) {
    /*
     * Keep the rounded jitter strictly inside the pixel before projection.
     */
    vec2 pixelIndex = vec2(pixel % dimensions.x, pixel / dimensions.x);
    vec2 first = uintBitsToFloat(floatBitsToUint(pixelIndex) + 1u);
    vec2 last = uintBitsToFloat(floatBitsToUint(pixelIndex + 1.0) - 1u);
    vec2 jitter;
    uvec2 bits = uvec2(0u);
    if (span == 0u) {
        uint row = absoluteSample;
        row ^= row >> 16u;
        row ^= (row >> 8u) & 0x00ff00ffu;
        row ^= (row >> 4u) & 0x0f0f0f0fu;
        row ^= (row >> 2u) & 0x33333333u;
        row ^= (row >> 1u) & 0x55555555u;
        bits = bitfieldReverse(uvec2(absoluteSample * 0x9e3779b9u, row * 0x85ebca6bu) + filterKey);
        jitter = vec2(bits >> 8u) * 5.960464477539063e-8;
    } else {
        jitter = absoluteSample == 0u ? vec2(511.5 / 1022.0)
                                     : PathFilmPoint(filterKey, absoluteSample, span, 0u);
        jitter.y = 1.0 - jitter.y;
    }
    vec2 film = clamp(pixelIndex + jitter, first, last) / vec2(dimensions);
    float x = film.x;
    float y = film.y;
    vec3 offset = view.rightOrtho.xyz * mix(view.bounds.x, view.bounds.y, x) +
                    view.up.xyz * mix(view.bounds.w, view.bounds.z, y);
    if (view.rightOrtho.w > 0) {
        return TraceRay(vec4(view.eyeNear.xyz + offset, view.eyeNear.w), view.forwardFar);
    }
    vec3 origin = view.eyeNear.xyz;
    vec3 nearTarget = view.forwardFar.xyz * view.eyeNear.w + offset;
    if (view.rightOrtho.w < 0) {
        vec2 square;
        if (span == 0u) {
            square = vec2(PathPermute(bits.x ^ 0xb5297a4du) >> 8u,
                          PathPermute(bits.y ^ 0x1b56c4e9u) >> 8u) / 8388608.0 - 1.0;
        } else {
            square = PathFilmPoint(lensKey, absoluteSample, span, 1u) * 2.0 - 1.0;
        }
        bool vertical = abs(square.y) > abs(square.x);
        vec2 axes = vertical ? square.yx : square;
        float ratio = axes.x == 0.0 ? 0.0 : axes.y / axes.x;
        float phi = (vertical ? 2.0 - ratio : ratio) * 0.7853981634;
        float radius = -view.rightOrtho.w * axes.x;
        vec3 lens = radius * (view.rightOrtho.xyz * cos(phi) + view.up.xyz * sin(phi));
        origin += lens;
        nearTarget -= lens * (view.eyeNear.w / view.curvature[4].w);
    }
    vec3 direction = normalize(nearTarget);
    float cosine = dot(direction, view.forwardFar.xyz);
    return TraceRay(vec4(origin, view.eyeNear.w / cosine),
            vec4(direction, view.forwardFar.w / cosine));
}

TraceRay PathSpawnRay(PathSurface surface, vec3 direction, float limit) {
    vec3 magnitudes = abs(surface.position);
    float bias = max(1e-6f, max(magnitudes.x, max(magnitudes.y, magnitudes.z)) * (6 * 1.1920928955078125e-7f));
    float sign = dot(surface.geometric, direction) < 0 ? -1.0f : 1.0f;
    return TraceRay(vec4(surface.position + sign * bias * surface.geometric, 0),
            vec4(direction, limit - bias));
}

vec3 PathBarycentric(TraceHit hit) {
    return vec3(1 - hit.u - hit.v, hit.u, hit.v);
}

/**
 * Resolve both taps independently at a wrap seam, including negative UVs.
 */
int PathTexel(int index, int size, uint wrap) {
    if (wrap == 0u) return clamp(index, 0, size - 1);
    int period = wrap == 1u ? size : 2 * size;
    int tap = index % period;
    if (tap < 0) tap += period;
    return tap < size ? tap : period - 1 - tap;
}

/**
 * Read RGBA8 or half-float image data. Decode only RGB before filtering, keeping coverage linear.
 */
vec4 PathTexelColor(uint base, ivec2 pixel, ivec2 size, uint flags) {
    int x = PathTexel(pixel.x, size.x, flags & 3u);
    int y = PathTexel(pixel.y, size.y, (flags >> 2u) & 3u);
    uint index = uint(y * size.x + x);
#if NXR_TRACE_IMAGE_ADDRESSES
    PathPixels image = PathPixels(uvec2(sceneWords[base], sceneWords[base + 1u]));
    if ((flags & 64u) != 0u) {
        return vec4(unpackHalf2x16(image.words[2u * index]),
                    unpackHalf2x16(image.words[2u * index + 1u]));
    }
    vec4 color = unpackUnorm4x8(image.words[index]);
#else
    if ((flags & 64u) != 0u) {
        uint offset = sceneWords[1] + 4u * base + 2u * index;
        return vec4(unpackHalf2x16(sceneWords[offset]), unpackHalf2x16(sceneWords[offset + 1u]));
    }
    vec4 color = unpackUnorm4x8(sceneWords[sceneWords[1] + 4u * base + index]);
#endif
    if ((flags & 32u) != 0u) {
        vec3 high = pow((color.rgb + 0.055f) / 1.055f, vec3(2.4f));
        color.rgb = mix(high, color.rgb / 12.92f, lessThanEqual(color.rgb, vec3(0.04045f)));
    }
    return color;
}

/**
 * Reduce unbounded coordinates before integer conversion, matching the host sampler.
 */
float PathCoordinate(float value, uint wrap) {
    if (isnan(value) || isinf(value)) return 0.0f;
    if (wrap == 0u) return clamp(value, 0.0f, 1.0f);
    float period = wrap == 1u ? 1.0f : 2.0f;
    return mod(value, period);
}

/**
 * Interpolate the draw's selected UV set and sample at texel centers.
 */
vec4 PathBaseMap(uint block, uvec3 indices, vec3 weights) {
    vec4 header = PathLoadAttribute(block);
    ivec2 size = ivec2(header.xy);
    uint uvBase = uint(header.z);
    uint flags = uint(header.w);
    vec2 uv = PathLoadAttribute(uvBase + indices.x).xy * weights.x +
              PathLoadAttribute(uvBase + indices.y).xy * weights.y +
              PathLoadAttribute(uvBase + indices.z).xy * weights.z;
    float u = dot(PathLoadAttribute(block + 1u).xyz, vec3(uv, 1));
    float v = dot(PathLoadAttribute(block + 2u).xyz, vec3(uv, 1));
    vec2 st = vec2(PathCoordinate(u, flags & 3u), PathCoordinate(v, (flags >> 2u) & 3u));
    vec2 point = st * vec2(size) - 0.5f;
#if NXR_TRACE_IMAGE_ADDRESSES
    // The low bit of sampling.w remains the accumulation reset flag.
    uint slot = uint(PathLoadAttribute(block + 1u).w);
    uint base = (dispatch.sampling.w >> 1u) + 2u * slot;
#else
    uint base = block + 3u;
#endif
    if ((flags & 16u) == 0u) {
        return PathTexelColor(base, ivec2(floor(point + 0.5f)), size, flags);
    }
    ivec2 lo = ivec2(floor(point));
    vec2 t = fract(point);
    vec4 a = PathTexelColor(base, lo, size, flags);
    vec4 b = PathTexelColor(base, lo + ivec2(1, 0), size, flags);
    vec4 c = PathTexelColor(base, lo + ivec2(0, 1), size, flags);
    vec4 d = PathTexelColor(base, lo + ivec2(1, 1), size, flags);
    return mix(mix(a, b, t.x), mix(c, d, t.x), t.y);
}

/**
 * Unmapped draws retain their normal vertex tint even in a mixed scene.
 */
vec4 PathVertexColor(uvec3 indices, vec3 weights, uint colorBase, uint block) {
    vec4 tint = vec4(1);
    if (colorBase != 0u) {
        tint = PathLoadAttribute(colorBase + indices.x) * weights.x +
               PathLoadAttribute(colorBase + indices.y) * weights.y +
               PathLoadAttribute(colorBase + indices.z) * weights.z;
    }
    if (kPathColorMap && block != 0u) {
        tint *= PathBaseMap(block, indices, weights);
    }
    return tint;
}

TraceHit PathIntersect(
    TraceRay ray,
    inout uint rng,
    inout uint rayFlags) {
    while (ray.origin.w < ray.direction.w) {
        TraceHit hit = PATH_QUERY(ray);
        if (hit.primitiveIndex == kPathMiss) {
            return hit;
        }
        PathFace face = PathLoadFace(hit.primitiveIndex);
        PathMaterial material = PathLoadMaterial(face.verticesAndMaterial.w);
        uint flags = uint(material.coverageFlagsModel.z);
        uint side = flags & 3u;
        bool front = dot(ray.direction.xyz, uintBitsToFloat(face.geometricBits).xyz) < 0;
        if ((side != 0 || front) && (side != 1 || !front)) {
            float cutoff = material.coverageFlagsModel.x;
            bool blend = (flags & 8u) != 0;
            if (!blend && cutoff <= 0) {
                return hit;
            }
            float alpha = material.coverageFlagsModel.y *
                          PathVertexColor(face.verticesAndMaterial.xyz, PathBarycentric(hit), face.geometricBits.w,
                                          uint(material.transmissionIorThin.w)).a;
            if (alpha >= cutoff &&
                (!blend || alpha >= 1 || (alpha > 0 && PathRandom(rng) < alpha))) {
                return hit;
            }
            rayFlags += 512u;
        }
        // Move past either sign of zero even on GPUs that flush subnormal distances to zero.
        uint nearBits = floatBitsToUint(max(ray.origin.w, hit.distance)) & 0x7fffffffu;
        ray.origin.w = uintBitsToFloat(max(nearBits + 1u, 0x00800000u));
    }
    return TraceHit(ray.direction.w, 0, 0, kPathMiss);
}

/**
 * Tangents are interpolated after deformation. When absent, derive the frame from
 * the selected UV plane and world edges. Degenerate UVs retain the smooth normal.
 */
vec3 PathMappedNormal(uint extra, uvec3 ids, vec3 weights, vec3 normal, bool front) {
    vec4 maps = PathLoadAttribute(extra);
    uint image = uint(maps.x);
    vec4 frame = PathLoadAttribute(extra + 1u);
    vec4 encoded = PathBaseMap(image, ids, weights);
    if (frame.z == 3.0) {
        // Physical height gradients require the lengths of both triangle edges.
        uint start = uint(frame.y);
        vec3 origin = PathLoadAttribute(start + ids.x).xyz;
        vec3 du = PathLoadAttribute(start + ids.y).xyz - origin;
        vec3 dv = PathLoadAttribute(start + ids.z).xyz - origin;
        vec3 dualU = cross(dv, normal);
        vec3 dualV = cross(normal, du);
        float det = dot(du, dualU);
        if (abs(det) <= 1e-20) return normal;
        uint uv = uint(PathLoadAttribute(image).z);
        vec2 base = PathLoadAttribute(uv + ids.x).xy;
        vec2 dh = (encoded.xy * 65280.0 + encoded.zw * 255.0 - 32768.0) * maps.w;
        vec3 gradient = dot(dh, PathLoadAttribute(uv + ids.y).xy - base) * dualU
                      + dot(dh, PathLoadAttribute(uv + ids.z).xy - base) * dualV;
        vec3 displaced = normalize(normal - gradient * ((front ? 1.0 : -1.0) / det));
        return normalize(mix(normal, displaced, maps.z));
    }
    vec3 mapped = encoded.xyz * 2.0 - 1.0;
    if (frame.z == 2.0) mapped.z = mix(1.0, mapped.z, clamp(maps.z, 0.0, 1.0));
    vec3 result;
    if (frame.z == 1.0f) {
        result = PathLoadAttribute(extra + 3u).xyz * mapped.x +
                 PathLoadAttribute(extra + 4u).xyz * mapped.y +
                 PathLoadAttribute(extra + 5u).xyz * mapped.z;
        if (!front) result = -result;
    } else {
        float side = frame.z == 2.0 && !front ? -1.0 : 1.0;
        vec3 basisNormal = normal * side;
        uint base = uint(frame.x);
        vec4 tangent = vec4(0);
        if (base != 0u) {
            tangent = PathLoadAttribute(base + ids.x) * weights.x + PathLoadAttribute(base + ids.y) * weights.y +
                      PathLoadAttribute(base + ids.z) * weights.z;
        }
        if (dot(tangent.xyz, tangent.xyz) < 1e-12f || tangent.w == 0.0f) {
            uint uv = uint(PathLoadAttribute(image).z);
            vec2 a = PathLoadAttribute(uv + ids.x).xy;
            vec2 b = PathLoadAttribute(uv + ids.y).xy - a;
            vec2 c = PathLoadAttribute(uv + ids.z).xy - a;
            float det = b.x * c.y - c.x * b.y;
            if (abs(det) <= 1e-12f) return normal;
            uint start = uint(frame.y);
            vec3 p = PathLoadAttribute(start + ids.x).xyz;
            vec3 e1 = PathLoadAttribute(start + ids.y).xyz - p;
            vec3 e2 = PathLoadAttribute(start + ids.z).xyz - p;
            tangent.xyz = (c.y * e1 - b.y * e2) / det;
            vec3 second = (b.x * e2 - c.x * e1) / det;
            tangent.w = dot(cross(basisNormal, tangent.xyz), second) < 0.0f ? -1.0f : 1.0f;
        }
        vec3 axis = tangent.xyz - normal * dot(normal, tangent.xyz);
        if (dot(axis, axis) <= 0.0f) return normal;
        axis = normalize(axis);
        vec3 second = cross(basisNormal, axis) * (tangent.w < 0.0f ? -1.0f : 1.0f);
        result = side * (axis * (mapped.x * maps.z) + second * (mapped.y * maps.w)) + normal * mapped.z;
    }
    float norm2 = dot(result, result);
    return norm2 > 0.0f && PathIsFinite(norm2) ? result * inversesqrt(norm2) : normal;
}

/**
 * RGB is emitted radiance. Alpha carries the area density for the reverse MIS weight.
 */
vec4 PathEmission(uint extra, uvec3 ids, vec3 weights) {
    vec4 light = PathLoadAttribute(extra + 2u);
    if (light.w > 0.0f) {
        light.xyz *= PathBaseMap(uint(light.w), ids, weights).xyz;
    }
    return vec4(light.xyz, PathLoadAttribute(extra + 1u).w);
}

/**
 * @brief Convert an oriented hit to a scalar reflection or facing weight.
 */
float PathInterfaceWeight(float coefficient, float c, bool front) {
    if (coefficient < 0.0) {
        float e = -(coefficient + 1.0);
        return e == 0.0 ? 0.0 : 1.0 - pow(c, e);
    }
    float eta = front ? coefficient : 1.0 / coefficient;
    float d = eta * eta - 1.0 + c * c;
    if (d <= 0.0) {
        return 1.0;
    }
    float t = sqrt(d);
    float parallel = eta * eta * c;
    float rp = (parallel - t) / (parallel + t);
    float rs = (c - t) / (c + t);
    return (rp * rp + rs * rs) * 0.5;
}

/**
 * @brief Interpret scalar material rows from the same storage allocation as the hit.
 * @param base Address of the first instruction.
 * @param count Validated row count.
 * @param segment Distance from the previous vertex.
 * @param incidence Absolute shading cosine.
 * @param entering Whether the ray enters the object.
 * @param state Ray mask, transparency count and scattering counters.
 * @param indices Triangle vertices for closure masks.
 * @param weights Barycentric weights at this intersection.
 * @return Color or scalar gain broadcast across RGB.
 */
vec3 PathProgram(uint base, uint count, float segment, float incidence, bool entering, uvec4 state, vec4 camera, mat4x3 hitVectors,
                 uvec3 indices, vec3 weights) {
    float registers[16];
    float value = 0.0;
    for (uint pc = 0u; pc < min(count, 512u); ++pc) {
        vec4 instruction = PathLoadAttribute(base + pc);
        uint mode = uint(instruction.x);
        uint op = mode & 63u;
        float a = (mode & 64u) != 0u ? registers[uint(instruction.y)] : instruction.y;
        float b = (mode & 128u) != 0u ? registers[uint(instruction.z)] : instruction.z;
        float c = (mode & 256u) != 0u ? registers[uint(instruction.w)] : instruction.w;
        switch (op) {
        case 1u:
        case 2u:
        case 3u:
            value = a;
            if (segment < kPathRayLimit) {
                float d2 = segment * segment;
                if (op > 1u) value *= op == 2u ? segment : d2;
                if (b > 0.0) value *= d2 / (d2 + b);
            }
            break;
        case 4u: value = a + b; break;
        case 5u: value = a - b; break;
        case 6u: value = a * b; break;
        case 7u: value = b == 0.0 ? 0.0 : a / b; break;
        case 8u: value = min(a,b); break;
        case 9u: value = max(a,b); break;
        case 10u: value = abs(a); break;
        case 11u: value = sqrt(max(a,0.0)); break;
        case 12u: value = float(a < b); break;
        case 13u: value = float(a > b); break;
        case 51u: value = PathInterfaceWeight(a, b, entering); break;
        case 14u: value = PathInterfaceWeight(a, incidence, entering); break;
        case 15u: value = a * b + c; break;
        case 16u: {
            value = 0.0;
            if (b == 0.0) value = 1.0;
            else if (a > 0.0) value = pow(a, b);
            else if (a < 0.0 && b == trunc(b)) {
                value = mod(b, 2.0) == 0.0 ? pow(-a, b) : -pow(-a, b);
            }
            break;
        }
        case 17u: value = a > 0.0 && b > 0.0 && b != 1.0 ? log(a) / log(b) : 0.0; break;
        case 18u: value = a > 0.0 ? inversesqrt(a) : 0.0; break;
        case 19u: value = exp(a); break;
        case 20u: value = sign(a); break;
        case 21u: value = float(a == b || abs(a - b) <= max(c, 1.192092896e-7)); break;
        case 22u:
        case 23u: {
            float h = c > 0.0 ? max(c - abs(a - b), 0.0) / c : 0.0;
            float correction = h * h * h * c / 6.0;
            value = op == 22u ? min(a, b) - correction : max(a, b) + correction;
            break;
        }
        case 24u: value = floor(a + 0.5); break;
        case 25u: value = floor(a); break;
        case 26u: value = ceil(a); break;
        case 27u: value = trunc(a); break;
        case 28u: value = fract(a); break;
        case 29u: value = b != 0.0 ? sign(a) * mod(abs(a), abs(b)) : 0.0; break;
        case 30u: value = b != 0.0 ? mod(a, b) : 0.0; break;
        case 31u: value = b == c ? c : a - (b - c) * floor((a - c) / (b - c)); break;
        case 32u: value = b != 0.0 ? floor(a / b) * b : 0.0; break;
        case 33u: {
            float period = 2.0 * b;
            value = b != 0.0 ? abs(fract((a - b) / period) * period - b) : 0.0;
            break;
        }
        case 34u: value = sin(a); break;
        case 35u: value = cos(a); break;
        case 36u: value = tan(a); break;
        case 37u: value = asin(clamp(a, -1.0, 1.0)); break;
        case 38u: value = acos(clamp(a, -1.0, 1.0)); break;
        case 39u: value = atan(a); break;
        case 40u: value = a == 0.0 && b == 0.0 ? 0.0 : atan(a, b); break;
        case 41u: value = sinh(a); break;
        case 42u: value = cosh(a); break;
        case 43u: value = tanh(a); break;
        case 44u: value = radians(a); break;
        case 45u: value = degrees(a); break;
        case 46u: return vec3(a,b,c);
        case 50u: {
            int component = int(a);
            if (component < 12) value = hitVectors[component / 3][component % 3];
            else if (component == 12) value = float(!entering);
            else if (component < 15) value = weights[component - 13];
            else if (component == 15) {
                value = 0.0;
                if (b == 0.0) break;
                uvec3 vertex = indices + uint(c);
                vec3 first = PathLoadAttribute(vertex.x).xyz;
                vec3 u = PathLoadAttribute(vertex.y).xyz - first;
                vec3 v = PathLoadAttribute(vertex.z).xyz - first;
                vec3 area = cross(u,v);
                vec3 lengths = vec3(dot(v-u,v-u),dot(v,v),dot(u,u));
                vec3 factors = weights * weights / max(lengths, vec3(1e-30));
                value = 2.0 * sqrt(dot(area,area) * min(min(factors.x,factors.y),factors.z));
                if (b == 2.0) {
                    vec3 n = hitVectors[2];
                    vec3 axis = all(equal(n.xxx,n)) ? vec3(-1,1,1) : vec3(1);
                    vec3 du = normalize(cross(axis,n));
                    vec2 slope = vec2(dot(du,hitVectors[3]),dot(cross(n,du),hitVectors[3]));
                    vec2 extent = sqrt(max(vec2(0),1.0-slope*slope));
                    value /= max(camera.w * 0.5 * (extent.x+extent.y), 1e-30);
                }
            }
            else if (component == 20) value = PathLoadAttribute(uint(b) + indices.x).w;
            else {
                uvec3 slots = indices + uint(b);
                vec4 vertex = PathLoadAttribute(slots.x) * weights.x +
                              PathLoadAttribute(slots.y) * weights.y +
                              PathLoadAttribute(slots.z) * weights.z;
                value = component >= 21 ? vertex[component - 21] : vertex.w;
                if (component < 19) {
                    vec3 ortho = cross(vertex.xyz, hitVectors[1]);
                    value = dot(ortho,ortho) > 0.0 ?
                        cross(hitVectors[1],normalize(ortho))[component - 16] : 0.0;
                }
            }
            break;
        }
        case 49u: {
            float d = length(camera.xyz);
            value = a == 3.0 ? camera.z : d;
            if (a < 3.0) value = camera[int(a)] / max(1e-30, d);
            break;
        }
        case 48u: value = kPathLayers ? PathBaseMap(uint(a), indices, weights).r : 0.0; break;
        case 47u: {
            uint socket = uint(a);
            switch (socket) {
            case 8u: value = segment; break;
            case 9u: value = float(state.y + state.z + state.w + uint((state.x & 258u) != 0u)); break;
            case 10u: value = float(state.y); break;
            case 11u: value = float(state.z); break;
            case 12u: value = float(state.x >> 9u); break;
            case 13u: value = float(state.w); break;
            case 14u: value = 0.0; break;
            default: value = float((state.x >> socket) & 1u); break;
            }
            break;
        }
        default: return vec3(0.0);
        }
        if ((mode & 512u) != 0u) value = clamp(value, 0.0, 1.0);
        registers[mode >> 10u] = value;
    }
    return vec3(value);
}

/**
 * @brief Read a view-conditioned term from the optional material extension.
 * @param start First row of the material channel.
 * @param n Normal oriented to face the ray origin.
 * @param v Direction toward the preceding path vertex.
 * @param front Whether the ray enters the geometric front face.
 * @param segment Distance along the incident ray in world units.
 * @param state Transport state of the incident ray.
 * @return Linear channel gain or a unit gain if disconnected.
 */
vec3 PathChannelGain(uint start, vec3 n, vec3 v, bool front, float segment, uvec4 state, vec4 camera, mat4x3 inputs, uvec3 ids, vec3 bary) {
    vec4 header = PathLoadAttribute(start);
    if (header.w == 0.0) {
        return vec3(1);
    }
    vec4 a = PathLoadAttribute(start + 1u);
    if (header.w == -0.5 || header.w == -0.25) {
        float gain = header.z;
        if (header.w == -0.25) {
            vec3 tint = PathProgram(start + uint(header.x), uint(header.y), segment, abs(dot(n, v)), front, state, camera, inputs, ids, bary);
            if (a.w == 0.0) return tint;
            gain = tint.x;
        } else if (segment < kPathRayLimit) {
            float squared = segment * segment;
            if (header.x > 0.0) {
                gain *= header.x < 2.0 ? segment : squared;
            }
            if (header.y > 0.0) {
                gain *= squared / (squared + header.y);
            }
        }
        if (a.w == 0.0) {
            return vec3(gain);
        }
        float factor = a.w < 0.0 ? gain : clamp(gain, 0.0, 1.0);
        return mix(a.rgb, PathLoadAttribute(start + 2u).rgb, factor);
    }
    vec3 b = PathLoadAttribute(start + 2u).xyz;
    float c = abs(dot(a.w > 0.0 ? header.xyz : n, v));
    return mix(a.rgb, b, PathInterfaceWeight(header.w, c, front));
}

// Project only after interpolation. The generated field has a pole on local Z.
vec4 PathGrain(uint extension, uvec3 vertex, vec3 bary, vec3 n) {
    uint index = uint(PathLoadAttribute(extension + 3u).w);
    if (index == 0u) return vec4(0.0);
    vec4 info = PathLoadAttribute(index);
    uvec3 ref = vertex + uint(info.x);
    vec3 axis = mat3(PathLoadAttribute(ref.x).xyz, PathLoadAttribute(ref.y).xyz,
                     PathLoadAttribute(ref.z).xyz) * bary;
    vec3 projected = axis - n * dot(axis,n);
    if (dot(projected,projected) < 1e-20) {
        projected = cross(abs(n.z)<0.99 ? vec3(0,0,1) : vec3(1,0,0),n);
    }
    float angle = info.z;
    if (info.w != 0.0) {
        vec3 texel = PathBaseMap(uint(info.w), vertex, bary).rgb;
        vec2 orientation = texel.rg * 2.0 - 1.0;
        if (dot(orientation,orientation)>0.0) angle += atan(orientation.y,orientation.x);
        info.y *= clamp(texel.b,0.0,1.0);
    }
    vec3 t = normalize(projected);
    return vec4(t*cos(angle) + cross(n,t)*sin(angle), info.y);
}

PathSurface PathReadLeaf(TraceRay ray, TraceHit hit, uvec4 state, vec4 camera,
                         PathFace face, PathMaterial material) {
    uvec3 indices = face.verticesAndMaterial.xyz;
    vec3 weights = PathBarycentric(hit);
    vec3 geometric = uintBitsToFloat(face.geometricBits).xyz;
    bool front = dot(ray.direction.xyz, geometric) < 0;
    geometric = front ? geometric : -geometric;
    vec3 normal = geometric;
    if ((uint(material.coverageFlagsModel.z) & 4u) == 0) {
        vec3 interpolated = PathLoadAttribute(indices.x).xyz * weights.x +
                              PathLoadAttribute(indices.y).xyz * weights.y +
                              PathLoadAttribute(indices.z).xyz * weights.z;
        float norm2 = dot(interpolated, interpolated);
        if (norm2 > 0 && PathIsFinite(norm2)) {
            vec3 candidate = (front ? interpolated : -interpolated) * inversesqrt(norm2);
            if (dot(candidate, geometric) > 0 && dot(candidate, ray.direction.xyz) < 0) {
                normal = candidate;
            }
        }
    }
    mat4x3 inputs = mat4x3(ray.origin.xyz + hit.distance * ray.direction.xyz, normal, geometric, -ray.direction.xyz);
    vec4 relief = vec4(0, 0, 0, -1);
    vec4 emission = vec4(0);
    vec4 grain = vec4(0);
    vec2 gains = vec2(1.0);
    uint extra = uint(material.absorption.w);
    if (kPathColorMap && extra != 0u) {
        vec4 maps = PathLoadAttribute(extra);
        if (maps.x != 0.0f) {
            vec3 original = normal;
            normal = PathMappedNormal(extra, indices, weights, normal, front);
            if (!(dot(normal, geometric) > 0.0f && dot(normal, ray.direction.xyz) < 0.0f)) {
                normal = geometric;
            }
            float cosine = dot(original, normal);
            if (PathLoadAttribute(extra + 1u).z >= 2.0 && cosine < 1.0) {
                float variance = (1.0 / max(cosine * cosine, 1e-20) - 1.0) * 0.125;
                relief = vec4(original, clamp(variance, 0.0, 1.0));
            }
        }
        if (maps.y < 0.0f) {
            gains = PathBaseMap(uint(-maps.y), indices, weights).gb;
        } else if (maps.y > 0.0f) {
            material.specularMetalness.xyz *= PathBaseMap(uint(maps.y), indices, weights).r;
        }
        grain = PathGrain(extra,indices,weights,normal);
        emission = PathEmission(extra, indices, weights);
        if ((uint(material.coverageFlagsModel.z) & 16u) != 0u) {
            vec3 v = -ray.direction.xyz;
            float radius = max(hit.distance - ray.origin.w, 0.0);
            material.colorRoughness.xyz *= PathChannelGain(extra + 6u, normal, v, front, radius, state, camera, inputs, indices, weights);
            emission.xyz *= PathChannelGain(extra + 9u, normal, v, front, radius, state, camera, inputs, indices, weights);
            gains.x *= PathChannelGain(extra + 12u, normal, v, front, radius, state, camera, inputs, indices, weights).x;
            gains.y *= PathChannelGain(extra + 15u, normal, v, front, radius, state, camera, inputs, indices, weights).x;
        }
        float model = material.coverageFlagsModel.w;
        material.colorRoughness.w = clamp(material.colorRoughness.w * gains.x, model >= 6.0 ? 0.0 : 0.015, 1.0);
        if (model == 6.0 || model == 7.0) {
            material.transmissionIorThin.y = max(1e-5, material.transmissionIorThin.y * gains.y);
        } else {
            material.specularMetalness.w = clamp(material.specularMetalness.w * gains.y, 0.0, 1.0);
        }
    }
    /*
     * Resolve the cone after texture and SVM modulation. The Fresnel lanes
     * hold core, falloff and cap height. Avoid cancellation near zero.
     */
    if (material.coverageFlagsModel.w == 8.0f || material.coverageFlagsModel.w == 9.0f) {
        float core = 1.570796327f * clamp(material.colorRoughness.w, 1e-5f, 1.0f);
        float fade = 1.570796327f * clamp(material.specularMetalness.w, 0.0f, 1.0f);
        float sine = sin(0.5f * min(core + fade, 1.570796327f));
        material.specularMetalness = vec4(core, fade, 2.0f * sine * sine, 0.0f);
    }
    return PathSurface(
        ray.origin.xyz + hit.distance * ray.direction.xyz,
        normal,
        geometric,
        max(material.colorRoughness.xyz * PathVertexColor(indices, weights, face.geometricBits.w,
                                                           uint(material.transmissionIorThin.w)).xyz, 0.0f),
        material.specularMetalness.xyz,
        material.colorRoughness.w,
        material.specularMetalness.w,
        uint(material.coverageFlagsModel.w),
        material.absorption.xyz,
        material.transmissionIorThin.x,
        material.transmissionIorThin.y,
        material.transmissionIorThin.z > 0,
        material.transmissionIorThin.z < 0,
        front,
        vec3(1),
        emission, uint(material.coverageFlagsModel.z) >> 5u, vec4(1), vec4(0,0,0,1), grain, relief
    );
}

float PathGgxEnergy(uint index) {
    return uintBitsToFloat(sceneWords[sceneWords[0] + 72u + index]);
}

// Coordinates address grid vertices, including the right endpoint of each row.
float PathRow(uint start, uint size, float t) {
    float x = clamp(t, 0.0, 1.0) * float(size - 1u);
    uint i = min(uint(x), size - 2u);
    return mix(PathGgxEnergy(start+i), PathGgxEnergy(start+i+1u), x - float(i));
}

float PathSlice(uint start, uint size, float r, float y) {
    float p = clamp(y, 0.0, 1.0) * float(size - 1u);
    uint j = min(uint(p), size - 2u);
    uint row = start + j * size;
    return mix(PathRow(row, size, r), PathRow(row+size, size, r), p - float(j));
}

float PathBlock(uint start, float r, float mu, float z) {
    float p = clamp(z, 0.0, 1.0) * 15.0;
    uint k = min(uint(p), 14u);
    uint plane = start + 256u*k;
    return mix(PathSlice(plane,16u,r,mu), PathSlice(plane+256u,16u,r,mu), p - float(k));
}

vec3 PathReturn(vec3 mean, float e, float avg) {
    vec3 f = clamp(mean, 0.0, 1.0);
    vec3 returned = f * avg / (1.0 - f * (1.0 - avg));
    return 1.0 + (1.0 / max(e, 1e-6) - 1.0) * returned;
}

/**
 * @brief Evaluate the two polarization powers at an opaque interface.
 * @param eta Real optical indices.
 * @param k Imaginary optical indices.
 * @param cosine Angle cosine at the reflecting facet.
 * @return Component-wise unpolarized reflectance.
 */
vec3 PathMetalPower(vec3 eta, vec3 k, float cosine) {
    float c2 = cosine*cosine;
    float t = 1.0 - c2;
    vec3 eta2 = eta*eta;
    vec3 k2 = k*k;
    vec3 x = eta2-k2-t;
    vec3 h = sqrt(x*x + 4.0*eta2*k2);
    vec3 q = 2.0*cosine*sqrt(max(0.5*(h+x), vec3(0.0)));
    vec3 rs = (h+c2-q) / max(h+c2+q, vec3(1e-30));
    vec3 z = h*c2 + t*t;
    return rs * (z / max(z+t*q, vec3(1e-30)));
}

vec2 PathRadii(PathSurface s) {
    float a = s.roughness*s.roughness;
    float m = s.grain.w;
    if (m < 0.0) return vec2(mix(a,1.0,m*m),a);
    if (m > 0.0) return min(vec2(1.0), a*vec2(m,1.0/m));
    return vec2(a);
}

void PathPrepareGgx(inout PathSurface s, float mu) {
    uint model = s.scattering & 3u;
    bool multi = (s.scattering & 4u) == 0u;
    if (model == 0u && s.metalness <= 0.0) return;
    float r = s.roughness;
    if (s.grain.w > 0.0) {
        vec2 axes = PathRadii(s);
        r = sqrt(sqrt(axes.x * axes.y));
    }
    float a = (s.ior-1.0)/(s.ior+1.0);
    if (model == 3u) {
        if (multi) {
            float z = sqrt(abs(a));
            float energy = PathBlock(s.front ? 1056u : 9504u, r, mu, z);
            float mean = PathSlice(s.front ? 5152u : 13600u, 16u, r, z);
            s.glossScale = PathReturn(s.color, energy, mean);
        }
        return;
    }
    float e = multi ? PathSlice(0u, 32u, r, mu) : 1.0;
    float avg = multi ? PathRow(1024u, 32u, r) : 1.0;
    if (model == 1u) {
        s.glossScale = PathReturn(s.color, e, avg);
        return;
    }
    if ((s.scattering >> 3u) == 0xffffu) {
        s.edge.rgb = s.absorption;
        s.absorption = vec3(0.0);
        if (multi) {
            const float u = 6.0/7.0;
            const float fifth = u*u*u*u*u;
            vec3 fitted = mix(s.color, vec3(1.0), fifth);
            vec3 measured = PathMetalPower(s.specular, s.edge.rgb, 1.0/7.0);
            vec3 mean = mix(s.color, vec3(1.0), 1.0/21.0)
                        + (measured - fitted) / (18.0 * fifth * u);
            s.glossScale = PathReturn(clamp(mean, 0.0, 1.0), e, avg);
        }
        return;
    }
    if (s.metalness > 0.0) {
        vec3 base = clamp(s.color, 0.0, 1.0);
        if (model == 2u) {
            const float u = 6.0 / 7.0;
            const float g = u*u*u*u*u;
            s.edge.rgb = mix(base, vec3(1), g) * (7.0 / (u*g)) * (1.0-clamp(s.specular, 0.0, 1.0));
        }
        vec3 gain = PathReturn(base + (1.0-base)/21.0 - s.edge.rgb/126.0, e, avg);
        s.glossScale = model == 0u ? mix(vec3(1), gain, s.metalness) : gain;
    }
    if (model != 2u) return;
    float power = a*a * (float(s.scattering >> 3u) / 32767.0);
    s.specular = clamp(s.specular * power, 0.0, 1.0);
    if (s.metalness >= 1.0 || power <= 0.0) return;
    float f0 = min(power, 0.99);
    float root = sqrt(f0);
    float eta = (1.0+root)/(1.0-root);
    float projected = (eta-1.0)/(4.08567 + 1.00071*eta);
    float t = clamp((projected-f0)/(1.0-f0), 0.0, 1.0);
    s.edge.w = eta;
    s.dielectric.rgb = PathReturn(mix(s.specular, vec3(1), t), e, avg);
    float factor = PathBlock(5408u, r, mu, sqrt(root));
    vec3 rho = mix(s.specular, vec3(1), factor) * e * s.dielectric.rgb;
    s.dielectric.w = max(0.0, 1.0 - max(rho.x, max(rho.y,rho.z)));
}

float PathFresnel(float cosine, float eta, bool thinWalled);

/*
 * The opaque material slot encodes the clearcoat instead of volume absorption.
 * Return diffuse, base GGX and coating probabilities for both sampling and MIS.
 */
vec3 PathLobeWeights(PathSurface surface) {
    if (surface.model != 2) {
        return vec3(1, 0, 0);
    }
    vec3 luminance = vec3(0.2126f, 0.7152f, 0.0722f);
    float diffuse = dot((1 - surface.metalness) * surface.color, luminance);
    float gloss = 2 * dot(mix(surface.specular, surface.color, surface.metalness), luminance);
    float coating = surface.transmission == 0 ? surface.absorption.x * 0.15 : 0.0;
    float sum = diffuse + gloss + coating;
    return sum > 0 ? vec3(diffuse, gloss, coating) / sum : vec3(1, 0, 0);
}

vec3 PathGgx(float roughness, float nv, float nl, vec3 normal, vec3 halfVector) {
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    // The squared sine retains subpixel highlights when the cosine rounds to one.
    vec3 tangent = cross(normal, halfVector);
    float denominator = alpha2 + (1 - alpha2) * dot(tangent, tangent);
    float distribution = alpha2 / (kPathPi * denominator * denominator);
    float viewMask = sqrt(nv * nv * (1 - alpha2) + alpha2);
    float lightMask = sqrt(nl * nl * (1 - alpha2) + alpha2);
    float visibility = 0.5f / (nl * viewMask + nv * lightMask);
    return vec3(distribution, visibility, distribution / (2 * (nv + viewMask)));
}

// Integral of the projected Fujii tangent term. Factoring 1 - sin^3(theta)
// eliminates division by the grazing cosine, including at the horizon.
float PathDiffuseIntegral(float cosine) {
    float c = clamp(cosine, 0.0, 1.0);
    float s = sqrt((1.0 - c) * (1.0 + c));
    float ratio = c * (1.0 + s + s * s) / (1.0 + s);
    return s * (acos(c) - s * c + (2.0 / 3.0) * (ratio - 1.0));
}

// Return diffuse reflectance times pi. Only opaque materials reserve absorption.z
// for this lobe. The cosine-weighted sampling PDF is independent of its width.
vec3 PathRoughDiffuse(vec3 color, float width, float nv, float nl, float alignment) {
    const float projected = 0.5 - 2.0 / (3.0 * kPathPi);
    const float mean = 2.0 / 3.0 - 28.0 / (15.0 * kPathPi);
    float scale = 1.0 / (1.0 + width * projected);
    float slope = width * scale;
    float tangent = alignment - nv * nl;
    if (tangent > 0.0) {
        tangent /= max(nl, nv);
    }
    // Factor out the common slope from both lost energies and their mean.
    float missing = slope * (projected - mean);
    float viewLoss = max(0.0, projected - PathDiffuseIntegral(nv) / kPathPi);
    float lightLoss = max(0.0, projected - PathDiffuseIntegral(nl) / kPathPi);
    float recovered = slope * viewLoss * lightLoss * (1.0 - missing) / (projected - mean);
    vec3 a = clamp(color, 0.0, 1.0);
    return color * (scale + slope * tangent + a * a * recovered / (1.0 - a * missing));
}

// Evaluate D, correlated visibility and the visible-normal reflection PDF
// in the same principal axes as the stretched-view sampler.
vec3 PathDirectionalGgx(PathSurface s, vec3 eye, vec3 light, vec3 h, float nv, float nl) {
    if (s.grain.w == 0.0) return PathGgx(s.roughness,nv,nl,s.normal,h);
    vec2 r = PathRadii(s);
    mat3 basis = mat3(s.grain.xyz,cross(s.normal,s.grain.xyz),s.normal);
    vec3 slope = (h*basis)/vec3(r,1);
    float q = dot(slope,slope);
    float D = 1.0/(kPathPi*r.x*r.y*q*q);
    vec3 scale = vec3(r,1);
    float a = length((eye*basis)*scale);
    float b = length((light*basis)*scale);
    return vec3(D,0.5/(nl*a+nv*b),D/(2.0*(nv+a)));
}

vec3 PathEvaluateReflection(PathSurface surface, vec3 view, vec3 light, out float pdf) {
    pdf = 0;
    float nv = dot(surface.normal, view);
    float nl = dot(surface.normal, light);
    if (nv <= 0 || nl <= 0 || dot(surface.geometric, light) <= 0) {
        return vec3(0);
    }
    float visibility = 1.0;
    if (surface.relief.w >= 0.0) {
        float c = dot(surface.relief.xyz, light);
        float g = sqrt(mix(c*c, 1.0, surface.relief.w));
        visibility = c > 1e-6 ? (2.0 * c) / (c + g) : 0.0;
    }
    float diffusePdf = nl / kPathPi;
    vec3 albedo = surface.color;
    if (surface.transmission == 0.0 && surface.absorption.z > 0.0) {
        albedo = PathRoughDiffuse(albedo, surface.absorption.z, nv, nl, dot(view, light));
    }
    if (surface.model != 2) {
        pdf = diffusePdf;
        return albedo * (diffusePdf * visibility);
    }
    vec3 halfVector = normalize(view + light);
    float vh = clamp(dot(view, halfVector), 0.0f, 1.0f);
    float grazing = 1 - vh;
    float grazing2 = grazing * grazing;
    vec3 f0 = mix(surface.specular, surface.color, surface.metalness);
    vec3 fresnel = f0 + (1 - f0) * (grazing2 * grazing2 * grazing);
    vec3 terms = PathDirectionalGgx(surface, view, light, halfVector, nv, nl);
    vec3 weights = PathLobeWeights(surface);
    pdf = weights.x * diffusePdf + weights.y * terms.z;
    float grazingView = (1 - min(nv, 1.0f)) * (1 - surface.roughness * surface.roughness);
    float grazingView2 = grazingView * grazingView;
    vec3 layer = (1.0 - surface.specular) * (1.0 - grazingView2 * grazingView2 * grazingView);
    vec3 gloss = surface.glossScale * fresnel;
    uint model = surface.scattering & 3u;
    if (model == 1u) {
        gloss = surface.glossScale * surface.color;
    } else if ((surface.scattering >> 3u) == 0xffffu) {
        gloss = PathMetalPower(surface.specular, surface.edge.xyz, vh) * surface.glossScale;
    } else if (model == 2u) {
        float w = grazing2 * grazing2 * grazing;
        vec3 metal = mix(surface.color, vec3(1), w) - surface.edge.rgb * (vh * w * grazing);
        float eta = surface.edge.w;
        vec3 dielectric = vec3(0);
        if (eta > 1.0) {
            float a = (eta-1.0)/(eta+1.0);
            float blend = clamp((PathFresnel(vh,eta,false)-a*a)/(1.0-a*a), 0.0, 1.0);
            dielectric = mix(surface.specular,vec3(1),blend) * surface.dielectric.rgb;
        }
        gloss = mix(dielectric, metal * surface.glossScale, surface.metalness);
        layer = vec3(surface.dielectric.w);
    }
    vec3 diffuse = visibility * (1.0 - surface.metalness) * layer * albedo / kPathPi;
    vec3 response = (diffuse + gloss * terms.x * terms.y) * nl;
    if (weights.z > 0) {
        /*
         * Include the probability of sampling the same direction through the top layer.
         */
        vec3 coat = PathGgx(surface.absorption.y, nv, nl, surface.normal, halfVector);
        float strength = surface.absorption.x * (0.04 + 0.96 * grazing2 * grazing2 * grazing);
        pdf += weights.z * coat.z;
        response = response * (1 - strength) + vec3(strength * coat.x * coat.y * nl);
    }
    return response;
}

vec3 PathVisibleMicrofacet(
    PathSurface surface, vec3 view, vec3 tangent, vec3 bitangent, vec2 disk) {
    vec3 n = surface.normal;
    vec2 r = PathRadii(surface);
    if (surface.grain.w != 0.0) {
        tangent = surface.grain.xyz;
        bitangent = cross(n,tangent);
    }
    vec3 stretched = normalize((view * mat3(tangent,bitangent,n)) * vec3(r,1.0));
    float radial2 = dot(stretched.xy, stretched.xy);
    vec3 first = radial2 > 0
        ? vec3(-stretched.y, stretched.x, 0) * inversesqrt(radial2)
        : vec3(1, 0, 0);
    vec3 second = cross(stretched, first);
    disk.y = mix(sqrt(max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
    vec3 projected = disk.x * first + disk.y * second +
                       sqrt(max(0.0f, 1 - dot(disk, disk))) * stretched;
    vec3 microfacet = normalize(vec3(r * projected.xy, max(0.0f, projected.z)));
    return tangent * microfacet.x + bitangent * microfacet.y + n * microfacet.z;
}

vec3 PathSampleReflection(PathSurface surface, vec3 view, vec3 variates, out bool choseDiffuse) {
    float selector = variates.x;
    float azimuth = 2 * kPathPi * variates.y;
    float elevation = variates.z;
    vec2 disk = vec2(cos(azimuth), sin(azimuth)) * sqrt(elevation);
    if (surface.model == 8u || surface.model == 9u) {
        choseDiffuse = surface.model == 8u;
        vec3 center = choseDiffuse ? surface.normal : reflect(-view, surface.normal);
        vec3 seed = abs(center.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
        vec3 x = normalize(cross(seed, center));
        float height = elevation * surface.specular.z;
        float radius = sqrt(height * (2.0f - height));
        vec3 ray = center * (1.0f - height) +
                  (x * cos(azimuth) + cross(center, x) * sin(azimuth)) * radius;
        return dot(ray, surface.normal) > 0 && dot(ray, surface.geometric) > 0 ? ray : vec3(0.0f);
    }
    vec3 n = surface.normal;
    if (surface.model == 5u) {
        n = -n;
    }
    vec3 axis = abs(n.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
    vec3 tangent = normalize(cross(axis, n));
    vec3 bitangent = cross(n, tangent);
    vec3 weights = PathLobeWeights(surface);
    choseDiffuse = selector < weights.x;
    if (choseDiffuse) {
        vec3 result = tangent * disk.x + bitangent * disk.y + n * sqrt(1 - elevation);
        if (surface.model == 5u && dot(result, surface.geometric) >= 0.0) return vec3(0);
        return result;
    }
    if (weights.z > 0 && selector >= weights.x + weights.y) {
        surface.roughness = surface.absorption.y;
        surface.grain.w = 0.0;
    }
    return reflect(-view, PathVisibleMicrofacet(surface, view, tangent, bitangent, disk));
}

float PathRelativeIor(PathSurface surface) {
    return surface.front || surface.thinWalled ? surface.ior : 1 / surface.ior;
}

/*
 * Importance sample the positive projected slope density. Its two proposal
 * masses integrate the constant and positive linear parts respectively.
 */
vec3 PathVisibleSlopes(vec3 v, vec3 n, float a, vec3 random) {
    float c = clamp(dot(n,v), 0.0, 1.0);
    vec3 projection = v-c*n;
    float radial = length(projection);
    vec3 pole = abs(n.z)<0.99 ? vec3(0,0,1) : vec3(1,0,0);
    vec3 axis = radial>1e-6 ? projection/radial : normalize(cross(pole,n));
    float s = radial*a;
    float total = c + 0.28209479177*s;
    uint state = uint(16777216.0*random.y) ^ (uint(16777216.0*random.z)<<8u);
    for (int i=0; i<16; ++i) {
        float m = total*random.x;
        float angle = 2.0*kPathPi*random.y;
        vec2 slope = vec2(cos(angle),sin(angle))*sqrt(-log(max(1.0-random.z,1e-8)));
        if (m>=c && total>c) {
            slope.x = sqrt(-log(max((m-c)/(total-c),1e-8)));
        } else if (m>c+s*slope.x) {
            random.x = PathRandom(state);
            random.y = PathRandom(state);
            random.z = PathRandom(state);
            continue;
        }
        return normalize(n + a*(axis*slope.x + cross(n,axis)*slope.y));
    }
    return vec3(0);
}

float PathBeckmannShadow(float cosine, float a2) {
    float q = max(0.0,1.0/(cosine*cosine)-1.0)*a2;
    if (q<0.39) return 0.0;
    float x = inversesqrt(q);
    return (1.0+x*(0.396*x-1.259))/(x*(3.535+2.181*x));
}

bool PathRoughDielectric(PathSurface surface) {
    if (surface.model >= 6u) {
        float a = surface.roughness * surface.roughness;
        return abs(PathRelativeIor(surface)-1.0)>=1e-4 && a*a>2e-10;
    }
    return surface.ior > 1 && (surface.roughness > 0.015f || surface.grain.w != 0.0);
}

float PathFresnel(float cosine, float eta, bool thinWalled) {
    cosine = clamp(cosine, 0.0f, 1.0f);
    float sin2 = (1 - cosine * cosine) / (eta * eta);
    if (sin2 >= 1) {
        return 1;
    }
    float transmitted = sqrt(1 - sin2);
    float s = (cosine - eta * transmitted) / (cosine + eta * transmitted);
    float p = (eta * cosine - transmitted) / (eta * cosine + transmitted);
    float value = 0.5f * (s * s + p * p);
    return thinWalled ? 2 * value / (1 + value) : value;
}

vec3 PathDielectricTint(PathSurface surface) {
    return (surface.thinWalled || surface.tintInterface) ? surface.color : sqrt(surface.color);
}

vec3 PathEvaluateDielectric(
    PathSurface surface, vec3 view, vec3 outgoing, out float pdf) {
    pdf = 0;
    vec3 normal = surface.normal;
    float nv = dot(normal, view);
    float nl = dot(normal, outgoing);
    if (nv <= 0 || (surface.model >= 6u ? nl >= 0 : nl * dot(surface.geometric, outgoing) <= 0)) {
        return vec3(0);
    }
    float eta = PathRelativeIor(surface);
    bool reflected = nl > 0;
    vec3 visible = reflected ? outgoing : reflect(outgoing, normal);
    bool refracted = !reflected && !surface.thinWalled;
    vec3 sum = refracted ? view + eta * outgoing : view + visible;
    float norm2 = dot(sum, sum);
    if (!(norm2 > 0)) {
        return vec3(0);
    }
    vec3 halfVector = (dot(sum, normal) < 0 ? -sum : sum) / sqrt(norm2);
    float vh = dot(view, halfVector);
    float lh = dot(refracted ? outgoing : visible, halfVector);
    if (surface.model < 6u && (vh <= 0 || (refracted ? lh >= 0 : lh <= 0))) {
        return vec3(0);
    }
    float cosine = abs(nl);
    if (surface.model >= 6u) {
        if (reflected || 1.0-vh*vh >= eta*eta) return vec3(0);
        /*
         * Project direct samples over the full transmission hemisphere.
         */
        float jacobian = abs(vh * lh) * eta * eta / norm2;
        if (surface.model == 6u) {
            vec3 terms = PathDirectionalGgx(surface,view,visible,halfVector,nv,cosine);
            pdf = (4.0*jacobian)*terms.z;
            return surface.color * (4.0*jacobian*terms.x*terms.y*cosine);
        }
        float a = surface.roughness*surface.roughness;
        vec3 plane = cross(normal,halfVector);
        float side = dot(plane,plane);
        float z2 = max(1e-12,1.0-side);
        float D = exp(-side/(a*a*z2))/(kPathPi*a*a*z2*z2);
        float incident = 1.0+PathBeckmannShadow(nv,a*a);
        float transmitted = D*jacobian/nv;
        pdf = transmitted/incident;
        return surface.color*(transmitted/(incident+PathBeckmannShadow(cosine,a*a)));
    }
    vec3 terms = PathDirectionalGgx(surface, view, visible, halfVector, nv, cosine);
    float fresnel = PathFresnel(vh, eta, surface.thinWalled);
    bool glass = (surface.scattering & 3u) == 3u;
    vec3 response = (glass ? surface.glossScale : vec3(1)) * (terms.x * terms.y * cosine);
    if (reflected) {
        pdf = fresnel * terms.z;
        return (surface.tintInterface ? surface.color : vec3(1)) * (fresnel * response);
    }
    if (fresnel == 1) {
        return vec3(0);
    }
    float conversion = 1;
    float radianceScale = 1;
    if (refracted) {
        float denominator = lh + vh / eta;
        conversion = 4 * vh * (-lh / max(denominator * denominator, 1e-20f));
        radianceScale = glass ? 1.0 : 1 / (eta * eta);
    }
    pdf = (1 - fresnel) * terms.z * conversion;
    return (1 - fresnel) * PathDielectricTint(surface) * (response * conversion * radianceScale);
}

vec3 PathEvaluate(PathSurface surface, vec3 view, vec3 outgoing, out float pdf) {
    if (surface.model == 8u || surface.model == 9u) {
        pdf = 0.0f;
        if (dot(surface.normal, view) <= 0 || dot(surface.normal, outgoing) <= 0 ||
            dot(surface.geometric, outgoing) <= 0) return vec3(0.0f);
        vec3 cone = surface.specular;
        vec3 center = surface.model == 8u ? surface.normal : reflect(-view, surface.normal);
        float angle = acos(clamp(dot(outgoing, center), 0.0f, 1.0f));
        if (angle >= min(cone.x + cone.y, 1.570796327f)) return vec3(0.0f);
        float gain = angle < cone.x ? 1.0f : 1.0f - (angle - cone.x) / cone.y;
        pdf = 1.0f / (6.283185307f * cone.z);
        return surface.color * (gain * pdf);
    }
    if (surface.model == 5u) {
        float facing = dot(surface.geometric, outgoing);
        pdf = facing >= 0.0 ? 0.0 : max(0.0, dot(-surface.normal, outgoing)) / kPathPi;
        return surface.color * pdf;
    }
    if (!kPathTransmission || surface.transmission == 0) {
        return PathEvaluateReflection(surface, view, outgoing, pdf);
    }
    pdf = 0;
    vec3 response = vec3(0);
    if (surface.transmission < 1) {
        response = PathEvaluateReflection(surface, view, outgoing, pdf) * (1 - surface.transmission);
        pdf *= 1 - surface.transmission;
    }
    if (PathRoughDielectric(surface)) {
        float dielectricPdf;
        response += PathEvaluateDielectric(surface, view, outgoing, dielectricPdf) * surface.transmission;
        pdf += dielectricPdf * surface.transmission;
    }
    return response;
}

PathScatter PathSampleDielectric(PathSurface surface, vec3 view, vec3 variates) {
    float selector = variates.x;
    float azimuth = 2 * kPathPi * variates.y;
    float elevation = variates.z;
    float eta = PathRelativeIor(surface);
    if (eta == 1 || (surface.model >= 6u && abs(eta-1.0)<1e-4)) {
        return PathScatter(-view, PathDielectricTint(surface), true);
    }
    bool rough = PathRoughDielectric(surface);
    vec3 normal = surface.normal;
    vec3 halfVector = normal;
    if (rough && surface.model == 7u) {
        halfVector = PathVisibleSlopes(view,normal,surface.roughness*surface.roughness,variates);
    } else if (rough) {
        vec3 axis = abs(normal.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
        vec3 tangent = normalize(cross(axis, normal));
        halfVector = PathVisibleMicrofacet(
            surface, view, tangent, cross(normal, tangent),
            vec2(cos(azimuth), sin(azimuth)) * sqrt(elevation));
    }
    float cosine = dot(view, halfVector);
    if (!(cosine > 0)) {
        return PathScatter(vec3(0), vec3(0), false);
    }
    if (surface.model >= 6u) {
        vec3 ray = refract(-view,halfVector,1.0/eta);
        if (dot(ray,surface.geometric)>=0.0 || dot(ray,normal)>=0.0) {
            return PathScatter(vec3(0),vec3(0),false);
        }
        return PathScatter(ray,surface.color,!rough);
    }
    bool reflected = selector < PathFresnel(cosine, eta, surface.thinWalled);
    vec3 outgoing = reflect(-view, halfVector);
    if (!reflected) {
        outgoing = surface.thinWalled ? reflect(outgoing, normal) : refract(-view, halfVector, 1 / eta);
    }
    float sign = reflected ? 1.0f : -1.0f;
    if (!(sign * dot(normal, outgoing) > 0 && sign * dot(surface.geometric, outgoing) > 0)) {
        return PathScatter(vec3(0), vec3(0), false);
    }
    bool glass = (surface.scattering & 3u) == 3u;
    float ratio = surface.thinWalled || glass ? 1.0f : eta;
    vec3 weight = reflected ? (surface.tintInterface ? surface.color : vec3(1)) : PathDielectricTint(surface) / (ratio * ratio);
    return PathScatter(outgoing, glass ? weight * surface.glossScale : weight, !rough);
}

vec3 PathTransmittance(vec3 absorption, float distance) {
    if (!any(greaterThan(absorption, vec3(0)))) {
        return vec3(1);
    }
    return distance < kPathRayLimit
        ? exp(-absorption * distance) : mix(vec3(0), vec3(1), equal(absorption, vec3(0)));
}

bool PathCrossesVolume(PathSurface surface, vec3 direction) {
    return kPathTransmission && surface.transmission > 0 && !surface.thinWalled &&
           dot(surface.geometric, direction) < 0;
}

vec3 PathAmbient(PathView view, vec3 normal) {
    vec3 light = view.ambient.xyz;
    if (view.ambient.w >= 1) {
        for (uint index = 0; index < 3; ++index) {
            light += view.gradient[index].xyz * normal[index];
        }
    }
    if (view.ambient.w >= 2) {
        float x = normal.x, y = normal.y, z = normal.z;
        light += view.curvature[0].xyz * (x * y) + view.curvature[1].xyz * (y * z) +
                 view.curvature[2].xyz * (z * z) + view.curvature[3].xyz * (x * z) +
                 view.curvature[4].xyz * (x * x - y * y);
    }
    return max(light, 0.0f);
}

/*
 * A triangle keeps its root material index. Extra rows address a contiguous
 * range of independent leaf records, with no fixed per-pixel array.
 */
struct PathLayers {
    vec4 camera;
    TraceRay ray;
    TraceHit hit;
    PathFace face;
    uvec4 state;
    uint header;
    uint first;
    uint count;
    float minRoughness;
    float importance;
    vec3 indirect;
    float cosine;
    bool front;
    mat4x3 vectors;
};

float PathLayerWeight(PathLayers layers, uint index) {
    vec4 link = PathLoadAttribute(layers.header + 6u + index);
    if (link.z == 0.0) return link.x;
    return PathProgram(layers.header + uint(link.y), uint(link.z),
                       max(layers.hit.distance - layers.ray.origin.w, 0.0),
                       layers.cosine, layers.front, layers.state, layers.camera, layers.vectors,
                       layers.face.verticesAndMaterial.xyz, PathBarycentric(layers.hit)).x;
}

PathSurface PathLayerSurface(PathLayers layers, uint index) {
    return PathReadLeaf(layers.ray, layers.hit, layers.state, layers.camera, layers.face,
                        PathLoadMaterial(layers.first + index));
}

float PathLayerMass(PathSurface leaf) {
    float level = dot(leaf.color, vec3(1.0 / 3.0));
    return (leaf.scattering & 3u) == 2u ? max(0.05, level) : level;
}

void PathPrepareLayer(inout PathSurface leaf, PathLayers layers) {
    if (leaf.model != 2u) return;
    PathPrepareGgx(leaf, -dot(leaf.normal, layers.ray.direction.xyz));
    leaf.roughness = max(leaf.roughness, layers.minRoughness);
    if (leaf.transmission == 0 && leaf.absorption.x > 0) {
        leaf.absorption.y = max(leaf.absorption.y, layers.minRoughness);
    }
}

vec3 PathLayerAmbient(PathView view, PathSurface leaf) {
    vec3 axis = leaf.model == 5u ? -leaf.normal : leaf.normal;
    return leaf.color * PathAmbient(view, axis) *
           ((1 - leaf.metalness) * (1 - leaf.transmission) / kPathPi);
}

/*
 * Keep emitter selection density on the root. Only radiance is additive.
 * The direct-light endpoint does not need ambient or a continuation PDF.
 */
PathSurface PathGather(TraceRay ray, TraceHit hit, uvec4 state, PathView view,
                       float minPdf, bool endpoint, float footprint, out PathLayers layers) {
    vec3 toHit = ray.origin.xyz - view.eyeNear.xyz + hit.distance * ray.direction.xyz;
    layers.camera = vec4(toHit * mat3(view.rightOrtho.xyz, view.up.xyz, view.forwardFar.xyz), footprint);
    layers.ray = ray;
    layers.hit = hit;
    layers.state = state;
    layers.face = PathLoadFace(hit.primitiveIndex);
    layers.count = 0u;
    layers.indirect = vec3(0);
    layers.importance = 0.0;
    layers.minRoughness = minPdf < view.gradient[0].w ?
        sqrt(0.5 * sqrt(1 - minPdf / view.gradient[0].w)) : 0.0;
    PathMaterial material = PathLoadMaterial(layers.face.verticesAndMaterial.w);
    PathSurface root = PathReadLeaf(ray, hit, state, layers.camera, layers.face, material);
    if (!kPathLayers || root.model != 4u) {
        if (!endpoint) {
            PathPrepareLayer(root, layers);
            layers.indirect = PathLayerAmbient(view, root);
        }
        return root;
    }
    layers.header = uint(material.absorption.w);
    uvec2 range = uvec2(PathLoadAttribute(layers.header + 3u).xy);
    layers.first = range.x;
    layers.count = range.y;
    layers.front = root.front;
    layers.vectors = mat4x3(root.position, root.normal, root.geometric, -ray.direction.xyz);
    layers.cosine = abs(dot(root.normal, ray.direction.xyz));
    root.color = vec3(0);
    root.emission.xyz = vec3(0);
    for (uint i = 0u; i < layers.count; ++i) {
        float weight = PathLayerWeight(layers, i);
        if (!(weight > 0.0)) continue;
        PathSurface leaf = PathLayerSurface(layers, i);
        root.emission.xyz += weight * leaf.emission.xyz;
        if (!endpoint) {
            root.color += weight * leaf.color;
            layers.indirect += weight * PathLayerAmbient(view, leaf);
            layers.importance += weight * PathLayerMass(leaf);
        }
    }
    return root;
}

/*
 * Spectra use graph weights. Proposal densities use normalized sampling masses.
 */
vec3 PathEvaluateLayers(PathLayers layers, PathSurface surface, vec3 view, vec3 direction, out float pdf) {
    if (!kPathLayers || layers.count == 0u) return PathEvaluate(surface, view, direction, pdf);
    vec3 result = vec3(0);
    pdf = 0.0;
    if (!(layers.importance > 0.0)) return result;
    for (uint i = 0u; i < layers.count; ++i) {
        float weight = PathLayerWeight(layers, i);
        if (!(weight > 0.0)) continue;
        PathSurface leaf = PathLayerSurface(layers, i);
        float probability = weight * PathLayerMass(leaf) / layers.importance;
        PathPrepareLayer(leaf, layers);
        float density;
        result += weight * PathEvaluate(leaf, view, direction, density);
        pdf += probability * density;
    }
    return result;
}

/*
 * Reuse the residual interval for the selected lobe's own sampler.
 * A discrete event receives the graph weight divided by its selection PDF.
 */
float PathSelectLayer(PathLayers layers, inout float selector, inout PathSurface surface) {
    if (!kPathLayers || layers.count == 0u) return 1.0;
    float offset = selector * layers.importance;
    float gain = 0.0;
    for (uint i = 0u; i < layers.count; ++i) {
        float weight = PathLayerWeight(layers, i);
        if (!(weight > 0.0)) continue;
        PathSurface leaf = PathLayerSurface(layers, i);
        float mass = weight * PathLayerMass(leaf);
        if (!(mass > 0.0)) continue;
        surface = leaf;
        gain = weight * layers.importance / mass;
        selector = min(offset / mass, 0.99999994);
        if (offset < mass) break;
        offset -= mass;
    }
    if (gain > 0.0) PathPrepareLayer(surface, layers);
    return gain;
}

vec3 PathDirect(
    PathLayers layers,
    PathSurface surface,
    vec3 view,
    PathLight light,
    vec3 absorption,
    out TraceRay shadow, inout uint rng) {
    shadow = TraceRay(vec4(0), vec4(0));
    bool rectangle = kPathRectLight && light.decay.y != 0;
    vec3 direction = light.position.xyz;
    float distance = kPathRayLimit;
    vec3 energy = light.energy.xyz;
    if (rectangle || light.position.w >= 0) {
        vec3 point = direction;
        vec3 halfWidth = vec3(0), halfHeight = vec3(0);
        if (rectangle) {
            halfWidth = vec3(light.position.w, light.energy.w, light.cone.w);
            halfHeight = light.cone.xyz;
            float u = PathRandom(rng) * 2 - 1;
            float v = PathRandom(rng) * 2 - 1;
            point += u * halfWidth + v * halfHeight;
        }
        vec3 offset = point - surface.position;
        distance = length(offset);
        if (!(distance > 1e-6f && PathIsFinite(distance))) {
            return vec3(0);
        }
        direction = offset / distance;
        if (rectangle) {
            float projected = dot(direction, cross(halfWidth, halfHeight));
            if (!(projected > 0)) {
                return vec3(0);
            }
            energy *= 4 * projected / (distance * distance);
        } else {
            if (light.position.w > 0) {
                if (distance >= light.position.w) {
                    return vec3(0);
                }
                float radius = distance / light.position.w;
                float squared = radius * radius;
                float edge = 1 - squared * squared;
                energy *= edge * edge;
            }
            if (light.cone.w > 0) {
                float angle = dot(-direction, light.cone.xyz);
                if (!(angle >= light.cone.w)) {
                    return vec3(0);
                }
                if (light.energy.w > light.cone.w) {
                    energy *= smoothstep(light.cone.w, light.energy.w, angle);
                }
            }
            float decay = max(0.0f, light.decay.x);
            float falloff = decay == 2 ? distance * distance : pow(distance, decay);
            energy /= max(0.01f, falloff);
        }
    }
    float pdf;
    vec3 response;
    if (surface.model == 3 && !rectangle) {
        float coordinate = clamp(0.5f + 0.5f * dot(surface.normal, direction), 0.0f, 1.0f);
        response = surface.color * ((0.7f + 0.3f * smoothstep(
            0.7f - 1e-6f, 0.7f + 1e-6f, coordinate)) / kPathPi);
    } else {
        response = PathEvaluateLayers(layers, surface, view, direction, pdf);
    }
    vec3 medium = PathCrossesVolume(surface, direction)
        ? (surface.front ? surface.absorption : vec3(0)) : absorption;
    vec3 value = response * energy * PathTransmittance(medium, distance);
    if (any(notEqual(value, vec3(0)))) {
        shadow = PathSpawnRay(surface, direction, distance);
    }
    return value;
}

vec3 PathAtlasTexel(uint atlas, ivec2 coordinate, bool rgbm) {
    ivec2 extent = ivec2(sceneWords[8u + atlas * 2u], sceneWords[9u + atlas * 2u]);
    uvec2 point = uvec2(clamp(coordinate, ivec2(0), extent - 1));
    uint pixel = point.y * uint(extent.x) + point.x;
    uint start = sceneWords[6u + atlas];
    vec4 value = rgbm ? unpackUnorm4x8(sceneWords[start + pixel])
                      : vec4(unpackHalf2x16(sceneWords[start + 2u * pixel]),
                             unpackHalf2x16(sceneWords[start + 2u * pixel + 1u]));
    return rgbm ? value.rgb * (16.0f * value.a) : value.rgb;
}

vec3 PathAtlasBand(
    uint atlas, uint face, vec2 uv, int base, int level, bool rgbm) {
    int extent = max(base >> level, 1);
    int stride = extent + 2;
    int left = level < 2 ? 0 : 3 * (base / 2 + 2);
    int top = level == 0 ? 0 : 2 * (base + 2);
    if (level > 1) {
        top += 2 * (base / 2 - 2 * extent + 2 * (level - 2));
    }
    vec2 point = vec2(left + int(face % 3u) * stride, top + int(face / 3u) * stride) +
                   0.5f + uv * float(extent);
    ivec2 lower = ivec2(floor(point));
    vec2 fraction = point - vec2(lower);
    return mix(
        mix(PathAtlasTexel(atlas, lower, rgbm), PathAtlasTexel(atlas, lower + ivec2(1, 0), rgbm), fraction.x),
        mix(PathAtlasTexel(atlas, lower + ivec2(0, 1), rgbm),
            PathAtlasTexel(atlas, lower + ivec2(1, 1), rgbm), fraction.x),
        fraction.y);
}

vec3 PathRadiance(
    uint atlas, vec4 metadata, vec2 tilt, vec3 direction, float blur) {
    /*
     * Constant world lighting is already scaled in the view record.
     */
    if (metadata.w == 3.0f) {
        return metadata.xyz;
    }
    bool rgbm = metadata.w == 2;
    int base = int(sceneWords[8u + atlas * 2u]) / 3 - 2;
    if (base <= 0) {
        return PathAtlasTexel(atlas, ivec2(0), rgbm) * metadata.z;
    }
    /*
     * Use the inverse orientation for both camera misses and lighting samples.
     * The extra components travel in unused probe lanes, without a second atlas.
     */
    vec3 axis = vec3(tilt.x, metadata.y, tilt.y);
    vec3 turn = 2.0f * cross(axis, direction);
    vec3 ray = direction + metadata.x * turn + cross(axis, turn);
    vec3 absolute = abs(ray);
    vec2 uv;
    uint face;
    if (absolute.x >= absolute.y && absolute.x >= absolute.z) {
        face = ray.x >= 0 ? 0u : 1u;
        uv = vec2(ray.x >= 0 ? -ray.z : ray.z, -ray.y) * (0.5f / absolute.x) + 0.5f;
    } else if (absolute.y >= absolute.z) {
        face = ray.y >= 0 ? 2u : 3u;
        uv = vec2(ray.x, ray.y >= 0 ? ray.z : -ray.z) * (0.5f / absolute.y) + 0.5f;
    } else {
        face = ray.z >= 0 ? 4u : 5u;
        uv = vec2(ray.z >= 0 ? ray.x : -ray.x, -ray.y) * (0.5f / absolute.z) + 0.5f;
    }
    int last = int(sceneWords[9u + atlas * 2u]) == 2 * (base + 2) ? 0 : max(0, findMSB(base) - 3);
    float lod = clamp(blur, 0.0f, 1.0f) * float(last);
    int level = int(lod);
    vec3 low = PathAtlasBand(atlas, face, uv, base, level, rgbm);
    float fraction = lod - float(level);
    return (fraction > 0 ? mix(low, PathAtlasBand(atlas, face, uv, base, level + 1, rgbm), fraction)
                         : low) * metadata.z;
}

float PathEnvironmentPdf(vec3 direction, bool uniformEnvironment) {
    if (uniformEnvironment) {
        return 1 / (4 * kPathPi);
    }
    float azimuth = atan(direction.z, direction.x);
    float phi = azimuth < 0 ? azimuth + 2 * kPathPi : azimuth;
    uint column = uint(clamp(int(phi * (256 / (2 * kPathPi))), 0, 255));
    uint row = uint(clamp(int((direction.y + 1) * 64), 0, 127));
    uint index = 256u * row + column;
    float previous = index == 0 ? 0.0f : PathLoadCdf(index - 1);
    return ((PathLoadCdf(index) - previous) / PathLoadCdf(32767)) * (32768 / (4 * kPathPi));
}

vec3 PathSampleEnvironment(inout uint rng, bool uniformEnvironment) {
    if (uniformEnvironment) {
        PathRandom(rng);
        float phi = 2 * kPathPi * PathRandom(rng);
        float y = 2 * PathRandom(rng) - 1;
        float radius = sqrt(max(0.0f, 1 - y * y));
        return vec3(radius * cos(phi), y, radius * sin(phi));
    }
    float total = PathLoadCdf(32767);
    float selector = min(PathRandom(rng) * total, uintBitsToFloat(floatBitsToUint(total) - 1u));
    uint first = 0u, last = 32768u;
    while (first < last) {
        uint mid = first + (last - first) / 2;
        if (PathLoadCdf(mid) <= selector) {
            first = mid + 1;
        } else {
            last = mid;
        }
    }
    float phi = (float(first % 256u) + PathRandom(rng)) * (2 * kPathPi / 256);
    float y = 2 * (float(first / 256u) + PathRandom(rng)) / 128 - 1;
    float radius = sqrt(max(0.0f, 1 - y * y));
    return vec3(radius * cos(phi), y, radius * sin(phi));
}

float PathMisWeight(float sampled, float alternative) {
    if (!(alternative > 0)) {
        return 1;
    }
    float ratio = alternative / sampled;
    return 1 / (1 + ratio * ratio);
}

/*
 * The W channel is the ratio of planar area to subtended steradians.
 * Use the same projection test on the forward and reverse MIS paths.
 */
vec4 PathLightProjection(vec3 a, vec3 b, vec3 c, vec2 xi, bool samplePoint) {
    vec3 ab = b-a, ac = c-a, bc = c-b;
    vec3 plane = cross(ab,ac);
    float bound = max(dot(ab,ab),max(dot(ac,ac),dot(bc,bc))) * dot(plane,plane);
    float h = dot(a,plane);
    vec2 uv = xi - 0.5 * min(xi.x,xi.y);
    vec4 uniformArea = vec4(1.0-uv.x-uv.y,uv,0.0);
    if (!(h*h < bound && h*h > 1e-14*bound)) return uniformArea;

    vec3 x = normalize(a), y = normalize(b), z = normalize(c);
    float triple = abs(dot(x,cross(y,z)));
    if (triple <= 1e-7) return uniformArea;
    float angle = 2.0 * atan(triple,1.0+dot(x,y)+dot(y,z)+dot(x,z));
    if (angle <= 1e-5) return uniformArea;
    float scale = 0.5 * length(plane) / angle;
    if (!samplePoint) return vec4(0.0,0.0,0.0,scale);

    /*
     * A half-angle parameterization selects the first edge. A uniform
     * cosine then gives a direction within the new spherical triangle.
     */
    vec3 axis = z-x*dot(x,z);
    float phi = 0.5*angle*xi.x;
    float u = sin(phi)*(1.0+dot(x,y));
    float v = cos(phi)*triple - sin(phi)*dot(y,axis);
    float n = u*u*dot(axis,axis);
    vec3 q = ((v*v-n)*x + 2.0*u*v*axis) / max(1e-30,v*v+n);
    float d = clamp(dot(q,y),-1.0,1.0);
    vec3 edge = q - y*d;
    float t = mix(1.0,d,xi.y);
    vec3 ray = y*t + edge*sqrt(max(0.0,1.0-t*t)/max(1e-30,dot(edge,edge)));
    vec3 bary = abs(vec3(dot(ray,cross(b,c)),dot(ray,cross(c,a)),dot(ray,cross(a,b))));
    return vec4(bary/max(1e-30,bary.x+bary.y+bary.z),scale);
}

vec4 IntegrateVulkanPath(
    TraceRay ray,
    uint maxBounces,
    uint lightCount,
    PathView view,
    uint pixelSeed,
    uint absoluteSample,
    vec3 primaryScatter,
    inout uint rng,
    inout vec3 albedo,
    inout vec3 normalSum) {
    vec3 radiance = vec3(0);
    vec3 throughput = vec3(1);
    vec3 absorption = vec3(0);
    float coverage = 0;
    float scatteringPdf = 0;
    float minimumPdf = view.gradient[0].w;
    bool hasEnvironment = kPathEnvironment;
    bool uniformEnvironment = hasEnvironment && sceneWords[8] == 1u && sceneWords[9] == 1u;
    uint previousLightChoices = 0u;
    uint emitterCount = kPathColorMap ? uint(view.gradient[2].w) : 0u;
    uint previousEnvironmentChoices = 0;
    /*
     * X holds the low nine ray bits and the transparent count. YZW
     * accumulate accepted diffuse, glossy and transmission events.
     */
    vec2 filmStep = PathReadVector(sceneWords[0] + 68u).xy;
    float spread = 0.0;
    float footprint = abs(filmStep.x);
    if (filmStep.x != 0.0 && view.rightOrtho.w <= 0.0) {
        footprint = 0.0;
        vec3 d = ray.direction.xyz;
        vec3 p = d * (view.eyeNear.w / dot(d, view.forwardFar.xyz));
        if (view.rightOrtho.w < 0.0) {
            p += (ray.origin.xyz - view.eyeNear.xyz) * (view.eyeNear.w / view.curvature[4].w);
            d = normalize(p);
        }
        spread = 0.5 * (distance(d, normalize(p + view.rightOrtho.xyz * filmStep.x)) +
                        distance(d, normalize(p + view.up.xyz * filmStep.y)));
    }
    uvec4 state = uvec4(1u, 0u, 0u, 0u);
    for (uint bounce = 0; bounce <= maxBounces; ++bounce) {
        TraceHit hit = PathIntersect(ray, rng, state.x);
        if (hit.primitiveIndex == kPathMiss) {
            if (bounce == 0) {
                if (kPathSky) {
                    return vec4(PathRadiance(1u, view.sky, vec2(view.curvature[2].w, view.curvature[3].w), ray.direction.xyz, view.up.w), 1);
                }
                return vec4(view.background.xyz * view.background.w, view.background.w);
            }
            if (hasEnvironment) {
                float weight = scatteringPdf > 0 && previousEnvironmentChoices > 0
                    ? PathMisWeight(scatteringPdf, PathEnvironmentPdf(ray.direction.xyz, uniformEnvironment) / float(previousEnvironmentChoices))
                    : 1.0f;
                radiance += throughput * PathTransmittance(absorption, ray.direction.w) *
                            PathRadiance(0u, view.environment, vec2(view.curvature[0].w, view.curvature[1].w), ray.direction.xyz, 0.0f) * weight;
            }
            break;
        }
        coverage = 1;
        throughput *= PathTransmittance(absorption, hit.distance);
        PathLayers layers;
        footprint += spread * hit.distance;
        PathSurface surface = PathGather(ray, hit, state, view, minimumPdf, false, footprint, layers);
        /*
         * Reuse the resolved primary hit after texture and opacity tests.
         * Later bounces contribute energy only, never guide attributes.
         */
        if (bounce == 0u && (dispatch.sampling.z & 0x80000000u) != 0u) {
            albedo += clamp(surface.color, 0.0, 1.0);
            normalSum += surface.normal;
        }
        /**
         * Weight an emitter reached through BSDF sampling against direct light sampling.
         */
        if (emitterCount > 0u && surface.emission.w > 0.0f) {
            float weight = 1.0f;
            float cosine = abs(dot(surface.geometric, ray.direction.xyz));
            if (scatteringPdf > 0.0f && previousLightChoices > 0u && cosine > 1e-8f) {
                uvec3 ids = PathLoadFace(hit.primitiveIndex).verticesAndMaterial.xyz;
                uint positions = uint(PathLoadAttribute(uint(view.gradient[1].w)).z);
                float density = PathLightProjection(
                    PathLoadAttribute(positions + ids.x).xyz - ray.origin.xyz,
                    PathLoadAttribute(positions + ids.y).xyz - ray.origin.xyz,
                    PathLoadAttribute(positions + ids.z).xyz - ray.origin.xyz, vec2(0.0), false).w;
                float pdf = surface.emission.w * (density > 0.0 ? density : hit.distance * hit.distance / cosine);
                weight = PathMisWeight(scatteringPdf, pdf / float(previousLightChoices));
            }
            radiance += throughput * surface.emission.xyz * weight;
        }
        if (surface.model == 0) {
            radiance += throughput * surface.color;
            break;
        }
        bool sampleEnvironment = hasEnvironment && (!uniformEnvironment || bounce == maxBounces);
        uint lightChoices = lightCount + uint(sampleEnvironment) + uint(emitterCount > 0u);
        previousLightChoices = lightChoices;
        uint lightTriangle = kPathMiss;
        previousEnvironmentChoices = sampleEnvironment ? lightChoices : 0;
        vec3 viewDirection = -ray.direction.xyz;
        radiance += throughput * layers.indirect;
        TraceRay shadow;
        vec3 direct = vec3(0);
        if (lightChoices > 0) {
            uint light = 0;
            if (lightChoices > 1) {
                uint shift = PathPermute(pixelSeed ^ ((bounce + 1u) * 0xa511e9b3u) ^ ((absoluteSample >> 4u) * 0x68bc21ebu));
                uint lightSequence = bitfieldReverse(absoluteSample ^ (absoluteSample >> 1u) ^ (absoluteSample >> 2u));
                float selector = float((shift ^ lightSequence) >> 8u) * 5.960464477539063e-8f;
                light = min(uint(selector * float(lightChoices)), lightChoices - 1u);
            }
            if (light < lightCount) {
                direct = throughput * PathDirect(layers, surface, viewDirection, PathLoadLight(light), absorption, shadow, rng) *
                         float(lightChoices);
            } else if (emitterCount > 0u && light + 1u == lightChoices) {
                /**
                 * Select a triangle by emitted power and sample its area uniformly.
                 * Keep the endpoint ID to avoid treating the sampled emitter as an occluder.
                 */
                uint start = uint(view.gradient[1].w);
                uint lo = 0u;
                uint hi = emitterCount - 1u;
                float selector = PathRandom(rng);
                while (lo < hi) {
                    uint mid = (lo + hi) / 2u;
                    if (PathLoadAttribute(start + mid).x > selector) hi = mid;
                    else lo = mid + 1u;
                }
                vec4 entry = PathLoadAttribute(start + lo);
                lightTriangle = uint(entry.y);
                uint pos = uint(entry.z);
                PathFace source = PathLoadFace(lightTriangle);
                PathMaterial lamp = PathLoadMaterial(source.verticesAndMaterial.w);
                uvec3 ids = source.verticesAndMaterial.xyz;
                float u = PathRandom(rng);
                float v = PathRandom(rng);
                vec3 a = PathLoadAttribute(pos + ids.x).xyz - surface.position;
                vec3 b = PathLoadAttribute(pos + ids.y).xyz - surface.position;
                vec3 c = PathLoadAttribute(pos + ids.z).xyz - surface.position;
                vec4 projected = PathLightProjection(a,b,c,vec2(u,v),true);
                vec3 bary = projected.xyz;
                u = bary.y;
                v = bary.z;
                vec3 delta = a*bary.x + b*bary.y + c*bary.z;
                float distanceToLight = length(delta);
                if (distanceToLight > 1e-6f && PathIsFinite(distanceToLight)) {
                    vec3 direction = delta / distanceToLight;
                    float cosine = dot(uintBitsToFloat(source.geometricBits).xyz, direction);
                    uint flags = uint(lamp.coverageFlagsModel.z);
                    uint side = flags & 3u;
                    if (abs(cosine) > 1e-8f && (side != 0u || cosine < 0.0f) &&
                        (side != 1u || cosine > 0.0f)) {
                        vec4 emitted;
                        if ((flags & 16u) != 0u || (kPathLayers && lamp.coverageFlagsModel.w == 4.0)) {
                            TraceRay probe = TraceRay(vec4(surface.position, 0), vec4(direction, distanceToLight));
                            TraceHit point = TraceHit(distanceToLight, u, v, lightTriangle);
                            uvec4 endpoint = uvec4((state.x & ~511u) | 256u, state.yzw);
                            PathLayers lightLayers;
                            emitted = PathGather(probe, point, endpoint, view, minimumPdf, true, footprint, lightLayers).emission;
                        } else {
                            emitted = PathEmission(uint(lamp.absorption.w), ids, bary);
                        }
                        float alpha = lamp.coverageFlagsModel.y * PathVertexColor(
                            ids, bary, source.geometricBits.w, uint(lamp.transmissionIorThin.w)).a;
                        float opacity = alpha < lamp.coverageFlagsModel.x ? 0.0f :
                                        ((flags & 8u) != 0u ? clamp(alpha, 0.0f, 1.0f) : 1.0f);
                        float pdf = emitted.w * (projected.w > 0.0 ? projected.w : distanceToLight * distanceToLight / abs(cosine));
                        if (pdf > 0.0f) {
                            float bsdfPdf;
                            vec3 response = PathEvaluateLayers(layers, surface, viewDirection, direction, bsdfPdf);
                            float weight = bounce < maxBounces
                                ? PathMisWeight(pdf / float(lightChoices), bsdfPdf) : 1.0f;
                            vec3 medium = PathCrossesVolume(surface, direction)
                                ? (surface.front ? surface.absorption : vec3(0)) : absorption;
                            direct = throughput * response * PathTransmittance(medium, distanceToLight) *
                                     emitted.xyz * (opacity * weight * float(lightChoices) / pdf);
                            shadow = PathSpawnRay(surface, direction, distanceToLight);
                        }
                    }
                }
            } else {
                vec3 direction = PathSampleEnvironment(rng, uniformEnvironment);
                float pdf = PathEnvironmentPdf(direction, uniformEnvironment);
                if (pdf > 0) {
                    float brdfPdf;
                    vec3 response = PathEvaluateLayers(layers, surface, viewDirection, direction, brdfPdf);
                    float weight = bounce < maxBounces
                        ? PathMisWeight(pdf / float(lightChoices), brdfPdf) : 1.0f;
                    vec3 medium = PathCrossesVolume(surface, direction)
                        ? (surface.front ? surface.absorption : vec3(0)) : absorption;
                    direct = throughput * response * PathTransmittance(medium, kPathRayLimit) *
                             PathRadiance(0u, view.environment, vec2(view.curvature[0].w, view.curvature[1].w), direction, 0.0f) *
                             (weight * float(lightChoices) / pdf);
                    shadow = PathSpawnRay(surface, direction, kPathRayLimit);
                }
            }
        }
        bool continues = bounce < maxBounces && (layers.count == 0u || layers.importance > 0.0);
        if (continues) {
            bool dielectric = kPathTransmission && surface.transmission > 0 &&
                              PathRandom(rng) < surface.transmission;
            vec3 variates = primaryScatter;
            if (bounce > 0) {
                variates.x = bounce == 1
                    ? float((PathPermute(pixelSeed ^ 0x94d049bbu) + absoluteSample * 0x6a09e667u) >> 8u) * 5.960464477539063e-8f
                    : PathRandom(rng);
                variates.y = PathRandom(rng);
                variates.z = PathRandom(rng);
            }
            float deltaGain = PathSelectLayer(layers, variates.x, surface);
            if (layers.count > 0u) {
                dielectric = kPathTransmission && surface.transmission > 0.0 && PathRandom(rng) < surface.transmission;
            }
            bool choseDiffuse = false;
            PathScatter scatter = dielectric
                ? PathSampleDielectric(surface, viewDirection, variates)
                : PathScatter(PathSampleReflection(surface, viewDirection, variates, choseDiffuse), vec3(1), false);
            vec3 next = scatter.direction;
            continues = dot(next, next) > 0;
            scatteringPdf = 0;
            if (continues && scatter.delta) {
                throughput *= scatter.weight * deltaGain;
            } else if (continues) {
                float pdf;
                vec3 response = PathEvaluateLayers(layers, surface, viewDirection, next, pdf);
                continues = pdf > 0;
                if (continues) {
                    throughput *= response / pdf;
                    scatteringPdf = pdf;
                    minimumPdf = min(minimumPdf, pdf);
                }
            }
            if (continues && dielectric && PathCrossesVolume(surface, next)) {
                absorption = surface.front ? surface.absorption : vec3(0);
            }
            if (continues) {
                float peak = max(throughput.x, max(throughput.y, throughput.z));
                continues = peak > 0 && PathIsFinite(peak);
                if (continues && bounce >= 3) {
                    float survive = sqrt(min(peak, 1.0f));
                    continues = PathRandom(rng) < survive;
                    throughput /= survive;
                }
                if (kPathColorMap) {
                    bool transmit = surface.model == 5u || (dielectric && dot(surface.geometric, next) < 0.0);
                    state.x = (state.x & ~511u) | (choseDiffuse ? 4u : 8u) |
                              (scatter.delta ? 16u : 0u) | (transmit ? 64u : 32u);
                    if (transmit) state.w++;
                    else if (choseDiffuse) state.y++;
                    else state.z++;
                }
                ray = PathSpawnRay(surface, normalize(next), kPathRayLimit);
            }
        }
        if (any(notEqual(direct, vec3(0)))) {
            uint shadowFlags = 2u;
            uint blocker = PathIntersect(shadow, rng, shadowFlags)
                .primitiveIndex;
            if (blocker == kPathMiss || blocker == lightTriangle) radiance += direct;
        }
        if (!continues) {
            break;
        }
    }
    return vec4(radiance, coverage);
}
