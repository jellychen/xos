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
    bool front;
    vec3 glossScale;
    vec4 emission;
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

TraceRay PathCameraRay(PathView view, uvec2 dimensions, uint pixel, uint absoluteSample, uvec2 scramble) {
    // Evaluate the second Sobol dimension by folding the base-two Pascal matrix.
    uint row = absoluteSample;
    row ^= (row >> 16u);
    row ^= (row >> 8u) & 0x00ff00ffu;
    row ^= (row >> 4u) & 0x0f0f0f0fu;
    row ^= (row >> 2u) & 0x33333333u;
    row ^= (row >> 1u) & 0x55555555u;
    uint cx = bitfieldReverse(absoluteSample * 0x9e3779b9u + scramble.x);
    uint cy = bitfieldReverse(row * 0x85ebca6bu + scramble.y);
    float x = (float(pixel % dimensions.x) + float(cx >> 8u) * 5.960464477539063e-8f) / float(dimensions.x);
    float y = (float(pixel / dimensions.x) + float(cy >> 8u) * 5.960464477539063e-8f) / float(dimensions.y);
    vec3 offset = view.rightOrtho.xyz * mix(view.bounds.x, view.bounds.y, x) +
                    view.up.xyz * mix(view.bounds.w, view.bounds.z, y);
    if (view.rightOrtho.w != 0) {
        return TraceRay(vec4(view.eyeNear.xyz + offset, view.eyeNear.w), view.forwardFar);
    }
    vec3 direction = normalize(view.forwardFar.xyz * view.eyeNear.w + offset);
    float cosine = dot(direction, view.forwardFar.xyz);
    return TraceRay(vec4(view.eyeNear.xyz, view.eyeNear.w / cosine),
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
    // GLSL leaves signed remainder with a negative operand undefined.
    // Coordinates are reduced before filtering, so the lowest tap is -1.
    int tap = index < 0 ? period - 1 : index % period;
    return tap < size ? tap : period - 1 - tap;
}

/**
 * Read a packed RGBA8 texel. Decode only RGB before filtering, keeping coverage linear.
 */
vec4 PathTexelColor(uint base, ivec2 pixel, ivec2 size, uint flags) {
    int x = PathTexel(pixel.x, size.x, flags & 3u);
    int y = PathTexel(pixel.y, size.y, (flags >> 2u) & 3u);
    uint index = uint(y * size.x + x);
    vec4 color = unpackUnorm4x8(sceneWords[sceneWords[1] + 4u * base + index]);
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
    uint base = block + 3u;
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
    inout uint rng) {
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
    vec3 mapped = PathBaseMap(image, ids, weights).xyz * 2.0f - 1.0f;
    vec3 result;
    if (frame.z != 0.0f) {
        result = PathLoadAttribute(extra + 3u).xyz * mapped.x +
                 PathLoadAttribute(extra + 4u).xyz * mapped.y +
                 PathLoadAttribute(extra + 5u).xyz * mapped.z;
        if (!front) result = -result;
    } else {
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
            tangent.w = dot(cross(normal, tangent.xyz), second) < 0.0f ? -1.0f : 1.0f;
        }
        vec3 axis = tangent.xyz - normal * dot(normal, tangent.xyz);
        if (dot(axis, axis) <= 0.0f) return normal;
        axis = normalize(axis);
        vec3 second = cross(normal, axis) * (tangent.w < 0.0f ? -1.0f : 1.0f);
        result = axis * (mapped.x * maps.z) + second * (mapped.y * maps.w) + normal * mapped.z;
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

PathSurface PathReadSurface(
    TraceRay ray,
    TraceHit hit) {
    PathFace face = PathLoadFace(hit.primitiveIndex);
    PathMaterial material = PathLoadMaterial(face.verticesAndMaterial.w);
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
    vec4 emission = vec4(0);
    uint extra = uint(material.absorption.w);
    if (kPathColorMap && extra != 0u) {
        vec4 maps = PathLoadAttribute(extra);
        if (maps.x != 0.0f) {
            normal = PathMappedNormal(extra, indices, weights, normal, front);
            if (!(dot(normal, geometric) > 0.0f && dot(normal, ray.direction.xyz) < 0.0f)) {
                normal = geometric;
            }
        }
        if (maps.y != 0.0f) {
            material.specularMetalness.xyz *= PathBaseMap(uint(maps.y), indices, weights).r;
        }
        emission = PathEmission(extra, indices, weights);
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
        material.transmissionIorThin.z != 0,
        front,
        vec3(1),
        emission
    );
}

float PathGgxEnergy(uint index) {
    return uintBitsToFloat(sceneWords[sceneWords[0] + 68u + index]);
}

vec3 PathMetalScale(PathSurface surface, float cosine) {
    float x = clamp(16 * surface.roughness - 0.5f, 0.0f, 15.0f);
    float y = clamp(16 * cosine - 0.5f, 0.0f, 15.0f);
    uint a = uint(x);
    uint b = min(a + 1u, 15u);
    uint top = uint(y) * 16u;
    uint bottom = min(top + 16u, 240u);
    float energy = mix(mix(PathGgxEnergy(top + a), PathGgxEnergy(top + b), x - float(a)),
                       mix(PathGgxEnergy(bottom + a), PathGgxEnergy(bottom + b), x - float(a)), y - floor(y));
    float average = mix(PathGgxEnergy(256u + a), PathGgxEnergy(256u + b), x - float(a));
    vec3 f0 = min(surface.color, 1.0f);
    vec3 fresnel = f0 + (1 - f0) / 21.0f;
    vec3 multiple = fresnel * average / (1 - fresnel * (1 - average));
    return vec3(1) + surface.metalness * multiple * (1.0f / energy - 1);
}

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

vec3 PathEvaluateReflection(PathSurface surface, vec3 view, vec3 light, out float pdf) {
    pdf = 0;
    float nv = dot(surface.normal, view);
    float nl = dot(surface.normal, light);
    if (nv <= 0 || nl <= 0 || dot(surface.geometric, light) <= 0) {
        return vec3(0);
    }
    float diffusePdf = nl / kPathPi;
    if (surface.model != 2) {
        pdf = diffusePdf;
        return surface.color * diffusePdf;
    }
    vec3 halfVector = normalize(view + light);
    float vh = clamp(dot(view, halfVector), 0.0f, 1.0f);
    float grazing = 1 - vh;
    float grazing2 = grazing * grazing;
    vec3 f0 = mix(surface.specular, surface.color, surface.metalness);
    vec3 fresnel = f0 + (1 - f0) * (grazing2 * grazing2 * grazing);
    vec3 terms = PathGgx(surface.roughness, nv, nl, surface.normal, halfVector);
    vec3 weights = PathLobeWeights(surface);
    pdf = weights.x * diffusePdf + weights.y * terms.z;
    float grazingView = (1 - min(nv, 1.0f)) * (1 - surface.roughness * surface.roughness);
    float grazingView2 = grazingView * grazingView;
    vec3 diffuse = (1 - surface.metalness) * (1 - surface.specular) * surface.color *
                     ((1 - grazingView2 * grazingView2 * grazingView) / kPathPi);
    vec3 response = (diffuse + surface.glossScale * fresnel * terms.x * terms.y) * nl;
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
    float alpha = surface.roughness * surface.roughness;
    vec3 stretched = normalize(
        vec3(alpha * dot(view, tangent), alpha * dot(view, bitangent), dot(view, n)));
    float radial2 = dot(stretched.xy, stretched.xy);
    vec3 first = radial2 > 0
        ? vec3(-stretched.y, stretched.x, 0) * inversesqrt(radial2)
        : vec3(1, 0, 0);
    vec3 second = cross(stretched, first);
    disk.y = mix(sqrt(max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
    vec3 projected = disk.x * first + disk.y * second +
                       sqrt(max(0.0f, 1 - dot(disk, disk))) * stretched;
    vec3 microfacet = normalize(vec3(alpha * projected.xy, max(0.0f, projected.z)));
    return tangent * microfacet.x + bitangent * microfacet.y + n * microfacet.z;
}

vec3 PathSampleReflection(PathSurface surface, vec3 view, vec3 variates) {
    float selector = variates.x;
    float azimuth = 2 * kPathPi * variates.y;
    float elevation = variates.z;
    vec2 disk = vec2(cos(azimuth), sin(azimuth)) * sqrt(elevation);
    vec3 n = surface.normal;
    vec3 axis = abs(n.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
    vec3 tangent = normalize(cross(axis, n));
    vec3 bitangent = cross(n, tangent);
    vec3 weights = PathLobeWeights(surface);
    if (selector < weights.x) {
        return tangent * disk.x + bitangent * disk.y + n * sqrt(1 - elevation);
    }
    if (weights.z > 0 && selector >= weights.x + weights.y) {
        surface.roughness = surface.absorption.y;
    }
    return reflect(-view, PathVisibleMicrofacet(surface, view, tangent, bitangent, disk));
}

float PathRelativeIor(PathSurface surface) {
    return surface.front || surface.thinWalled ? surface.ior : 1 / surface.ior;
}

bool PathRoughDielectric(PathSurface surface) {
    return surface.ior > 1 && surface.roughness > 0.015f;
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
    return surface.thinWalled ? surface.color : sqrt(surface.color);
}

vec3 PathEvaluateDielectric(
    PathSurface surface, vec3 view, vec3 outgoing, out float pdf) {
    pdf = 0;
    vec3 normal = surface.normal;
    float nv = dot(normal, view);
    float nl = dot(normal, outgoing);
    if (nv <= 0 || nl * dot(surface.geometric, outgoing) <= 0) {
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
    if (vh <= 0 || (refracted ? lh >= 0 : lh <= 0)) {
        return vec3(0);
    }
    float cosine = abs(nl);
    vec3 terms = PathGgx(surface.roughness, nv, cosine, normal, halfVector);
    float fresnel = PathFresnel(vh, eta, surface.thinWalled);
    float response = terms.x * terms.y * cosine;
    if (reflected) {
        pdf = fresnel * terms.z;
        return vec3(fresnel * response);
    }
    if (fresnel == 1) {
        return vec3(0);
    }
    float conversion = 1;
    float radianceScale = 1;
    if (refracted) {
        float denominator = lh + vh / eta;
        conversion = 4 * vh * (-lh / max(denominator * denominator, 1e-20f));
        radianceScale = 1 / (eta * eta);
    }
    pdf = (1 - fresnel) * terms.z * conversion;
    return (1 - fresnel) * PathDielectricTint(surface) * (response * conversion * radianceScale);
}

vec3 PathEvaluate(PathSurface surface, vec3 view, vec3 outgoing, out float pdf) {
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
    if (eta == 1) {
        return PathScatter(-view, PathDielectricTint(surface), true);
    }
    bool rough = PathRoughDielectric(surface);
    vec3 normal = surface.normal;
    vec3 halfVector = normal;
    if (rough) {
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
    bool reflected = selector < PathFresnel(cosine, eta, surface.thinWalled);
    vec3 outgoing = reflect(-view, halfVector);
    if (!reflected) {
        outgoing = surface.thinWalled ? reflect(outgoing, normal) : refract(-view, halfVector, 1 / eta);
    }
    float sign = reflected ? 1.0f : -1.0f;
    if (!(sign * dot(normal, outgoing) > 0 && sign * dot(surface.geometric, outgoing) > 0)) {
        return PathScatter(vec3(0), vec3(0), false);
    }
    float ratio = surface.thinWalled ? 1.0f : eta;
    vec3 weight = reflected ? vec3(1) : PathDielectricTint(surface) / (ratio * ratio);
    return PathScatter(outgoing, weight, !rough);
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

vec3 PathDirect(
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
        response = PathEvaluate(surface, view, direction, pdf);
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
    float etaScale = 1;
    float coverage = 0;
    float scatteringPdf = 0;
    float minimumPdf = view.gradient[0].w;
    bool hasEnvironment = kPathEnvironment;
    bool uniformEnvironment = hasEnvironment && sceneWords[8] == 1u && sceneWords[9] == 1u;
    uint previousLightChoices = 0u;
    uint emitterCount = kPathColorMap ? uint(view.gradient[2].w) : 0u;
    uint previousEnvironmentChoices = 0;
    for (uint bounce = 0; bounce <= maxBounces; ++bounce) {
        TraceHit hit = PathIntersect(ray, rng);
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
        PathSurface surface = PathReadSurface(ray, hit);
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
                float pdf = surface.emission.w * hit.distance * hit.distance / cosine;
                weight = PathMisWeight(scatteringPdf, pdf / float(previousLightChoices));
            }
            radiance += throughput * surface.emission.xyz * weight;
        }
        if (surface.model == 0) {
            radiance += throughput * surface.color;
            break;
        }
        if (surface.metalness > 0) {
            surface.glossScale = PathMetalScale(surface, -dot(surface.normal, ray.direction.xyz));
        }
        if (surface.model == 2u && minimumPdf < view.gradient[0].w) {
            float roughnessFloor = sqrt(0.5f * sqrt(1 - minimumPdf / view.gradient[0].w));
            surface.roughness = max(surface.roughness, roughnessFloor);
            if (surface.transmission == 0 && surface.absorption.x > 0) {
                surface.absorption.y = max(surface.absorption.y, roughnessFloor);
            }
        }
        bool sampleEnvironment = hasEnvironment && (!uniformEnvironment || bounce == maxBounces);
        uint lightChoices = lightCount + uint(sampleEnvironment) + uint(emitterCount > 0u);
        previousLightChoices = lightChoices;
        uint lightTriangle = kPathMiss;
        previousEnvironmentChoices = sampleEnvironment ? lightChoices : 0;
        vec3 viewDirection = -ray.direction.xyz;
        radiance += throughput * surface.color * PathAmbient(view, surface.normal) *
                    ((1 - surface.metalness) * (1 - surface.transmission) / kPathPi);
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
                direct = throughput * PathDirect(surface, viewDirection, PathLoadLight(light), absorption, shadow, rng) *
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
                if (u + v > 1.0f) {
                    u = 1.0f - u;
                    v = 1.0f - v;
                }
                vec3 bary = vec3(1.0f - u - v, u, v);
                vec3 delta = PathLoadAttribute(pos + ids.x).xyz * bary.x + PathLoadAttribute(pos + ids.y).xyz * bary.y +
                             PathLoadAttribute(pos + ids.z).xyz * bary.z - surface.position;
                float distanceToLight = length(delta);
                if (distanceToLight > 1e-6f && PathIsFinite(distanceToLight)) {
                    vec3 direction = delta / distanceToLight;
                    float cosine = dot(uintBitsToFloat(source.geometricBits).xyz, direction);
                    uint flags = uint(lamp.coverageFlagsModel.z);
                    uint side = flags & 3u;
                    if (abs(cosine) > 1e-8f && (side != 0u || cosine < 0.0f) &&
                        (side != 1u || cosine > 0.0f)) {
                        vec4 emitted = PathEmission(uint(lamp.absorption.w), ids, bary);
                        float alpha = lamp.coverageFlagsModel.y * PathVertexColor(
                            ids, bary, source.geometricBits.w, uint(lamp.transmissionIorThin.w)).a;
                        float opacity = alpha < lamp.coverageFlagsModel.x ? 0.0f :
                                        ((flags & 8u) != 0u ? clamp(alpha, 0.0f, 1.0f) : 1.0f);
                        float pdf = emitted.w * distanceToLight * distanceToLight / abs(cosine);
                        if (pdf > 0.0f) {
                            float bsdfPdf;
                            vec3 response = PathEvaluate(surface, viewDirection, direction, bsdfPdf);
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
                    vec3 response = PathEvaluate(surface, viewDirection, direction, brdfPdf);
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
        bool continues = bounce < maxBounces;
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
            PathScatter scatter = dielectric
                ? PathSampleDielectric(surface, viewDirection, variates)
                : PathScatter(PathSampleReflection(surface, viewDirection, variates), vec3(1), false);
            vec3 next = scatter.direction;
            continues = dot(next, next) > 0;
            scatteringPdf = 0;
            if (continues && scatter.delta) {
                throughput *= scatter.weight;
            } else if (continues) {
                float pdf;
                vec3 response = PathEvaluate(surface, viewDirection, next, pdf);
                continues = pdf > 0;
                if (continues) {
                    throughput *= response / pdf;
                    scatteringPdf = pdf;
                    minimumPdf = min(minimumPdf, pdf);
                }
            }
            if (continues && dielectric && PathCrossesVolume(surface, next)) {
                absorption = surface.front ? surface.absorption : vec3(0);
                float ior2 = surface.ior * surface.ior;
                etaScale *= surface.front ? ior2 : 1 / ior2;
            }
            if (continues) {
                float peak = max(throughput.x, max(throughput.y, throughput.z));
                continues = peak > 0 && PathIsFinite(peak);
                if (continues && bounce >= 3) {
                    float survive = clamp(peak * etaScale, 0.05f, 0.95f);
                    continues = PathRandom(rng) < survive;
                    throughput /= survive;
                }
                ray = PathSpawnRay(surface, normalize(next), kPathRayLimit);
            }
        }
        if (any(notEqual(direct, vec3(0)))) {
            uint blocker = PathIntersect(shadow, rng)
                .primitiveIndex;
            if (blocker == kPathMiss || blocker == lightTriangle) radiance += direct;
        }
        if (!continues) {
            break;
        }
    }
    return vec4(radiance, coverage);
}
