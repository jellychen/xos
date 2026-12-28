// Included after the Metal triangle intersector selected by the host.
#ifndef NXR_PATH_TRANSMISSION
#define NXR_PATH_TRANSMISSION 1
#endif
#ifndef NXR_PATH_ENVIRONMENT
#define NXR_PATH_ENVIRONMENT 1
#endif
#ifndef NXR_PATH_SKY
#define NXR_PATH_SKY 1
#endif
#ifndef NXR_PATH_RECT_LIGHT
#define NXR_PATH_RECT_LIGHT 1
#endif

#ifndef NXR_PATH_DISTANT
#define NXR_PATH_DISTANT 0
#endif
#ifndef NXR_PATH_DIFFUSE
#define NXR_PATH_DIFFUSE 0
#endif

#if NXR_TRACE_NATIVE
#define PATH_ACCELERATION primitive_acceleration_structure acceleration
#define PATH_ACCELERATION_ARGS acceleration
#define PATH_QUERY(ray) QueryHardwareClosest(ray, acceleration)
#else
#define PATH_ACCELERATION const device TraceNode* nodes, const device TracePrimitive* primitives, uint nodeCount
#define PATH_ACCELERATION_ARGS nodes, primitives, nodeCount
#define PATH_QUERY(ray) QueryClosest(ray, nodeCount, nodes, primitives)
#endif

constant float kPathPi = 3.14159265358979323846f;
constant float kPathInfinity = INFINITY;
constant uint kPathMiss = 0xffffffffu;

struct PathFace {
    uint4 verticesAndMaterial;
    uint4 geometricBits;
};

struct PathMaterial {
    float4 colorRoughness;
    float4 specularMetalness;
    float4 coverageFlagsModel;
    float4 transmissionIorThin;
    float4 absorption;
#if NXR_PATH_EXTENDED
    float4 lobes;
    float4 coatAndTangent;
#endif
};

struct PathLight {
    float4 position;
    float4 energy;
    float4 cone;
    float4 decay;
};

struct PathView {
    float4 eyeNear;
    float4 forwardFar;
    float4 rightOrtho;
    float4 up;
    float4 bounds;
    float4 background;
    float4 ambient;
    float4 gradient[3];
    float4 curvature[5];
    float4 environment;
    float4 sky;
    float ggx[272];
};

struct PathDispatch {
    uint4 frame;
    uint4 tile;
    uint4 sampling;
};

struct PathSurface {
    float3 position;
    float3 normal;
    float3 geometric;
    float3 color;
    float3 specular;
    float roughness;
    float metalness;
    uint model;
    float3 absorption;
    float transmission;
    float ior;
    bool thinWalled;
    bool front;
    float3 glossScale;
    float4 emission;
    float2 coat;
#if NXR_PATH_STANDARD_MAPS
    float ambientOcclusion;
#endif
#if NXR_PATH_LAYERED_COAT
    float3 coatNormal;
#endif
#if NXR_PATH_ROUGH_DIFFUSE
    float diffuseRoughness;
#endif
#if NXR_PATH_ANISOTROPY
    float anisotropy;
    float3 tangent;
#endif
};

struct PathScatter {
    float3 direction;
    float3 weight;
    bool delta;
};

uint PathPermute(uint value) {
    uint mixed = ((value >> ((value >> 28u) + 4u)) ^ value) * 277803737u;
    return (mixed >> 22u) ^ mixed;
}

float PathRandom(thread uint& state) {
    state = state * 747796405u + 2891336453u;
    return float(PathPermute(state) >> 8u) * 0x1p-24f;
}

TraceRay PathCameraRay(constant PathView& view, uint2 dimensions, uint2 coordinate, uint sample, uint2 scramble) {
    // Evaluate the second Sobol dimension by folding the base-two Pascal matrix.
    uint row = sample;
    row ^= (row >> 16u);
    row ^= (row >> 8u) & 0x00ff00ffu;
    row ^= (row >> 4u) & 0x0f0f0f0fu;
    row ^= (row >> 2u) & 0x33333333u;
    row ^= (row >> 1u) & 0x55555555u;
    uint cx = reverse_bits(sample * 0x9e3779b9u + scramble.x);
    uint cy = reverse_bits(row * 0x85ebca6bu + scramble.y);
    float x = (float(coordinate.x) + float(cx >> 8u) * 0x1p-24f) / float(dimensions.x);
    float y = (float(coordinate.y) + float(cy >> 8u) * 0x1p-24f) / float(dimensions.y);
    float3 offset = view.rightOrtho.xyz * mix(view.bounds.x, view.bounds.y, x) +
                    view.up.xyz * mix(view.bounds.w, view.bounds.z, y);
    if (view.rightOrtho.w != 0) {
        return {float4(view.eyeNear.xyz + offset, view.eyeNear.w), view.forwardFar};
    }
    float3 direction = normalize(view.forwardFar.xyz * view.eyeNear.w + offset);
    float cosine = dot(direction, view.forwardFar.xyz);
    return {float4(view.eyeNear.xyz, view.eyeNear.w / cosine),
            float4(direction, view.forwardFar.w / cosine)};
}

TraceRay PathSpawnRay(PathSurface surface, float3 direction, float limit) {
    float3 magnitudes = abs(surface.position);
    float bias = max(1e-6f, max(magnitudes.x, max(magnitudes.y, magnitudes.z)) * (6 * 0x1p-23f));
    float sign = dot(surface.geometric, direction) < 0 ? -1.0f : 1.0f;
    return {float4(surface.position + sign * bias * surface.geometric, 0),
            float4(direction, limit - bias)};
}

float3 PathBarycentric(TraceHit hit) {
    return float3(1 - hit.u - hit.v, hit.u, hit.v);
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
 * Read a packed RGBA8 texel. Decode only RGB before filtering, keeping coverage linear.
 */
float4 PathTexelColor(const device float4* vertices, uint base, int2 pixel, int2 size, uint flags) {
    int x = PathTexel(pixel.x, size.x, flags & 3u);
    int y = PathTexel(pixel.y, size.y, (flags >> 2u) & 3u);
    uint index = uint(y * size.x + x);
    float4 color = float4(reinterpret_cast<const device uchar4*>(vertices + base)[index]) / 255.0f;
    if ((flags & 32u) != 0u) {
        float3 high = pow((color.rgb + 0.055f) / 1.055f, float3(2.4f));
        color.rgb = select(high, color.rgb / 12.92f, color.rgb <= 0.04045f);
    }
    return color;
}

/**
 * Reduce unbounded coordinates before integer conversion, matching the host sampler.
 */
float PathCoordinate(float value, uint wrap) {
    if (!isfinite(value)) return 0.0f;
    if (wrap == 0u) return clamp(value, 0.0f, 1.0f);
    float period = wrap == 1u ? 1.0f : 2.0f;
    return fmod(value, period);
}

/*
 * Height samples share the same interpolated UV before applying their texel offsets.
 */
float2 PathMapUv(const device float4* vertices, uint block, uint3 indices, float3 weights) {
    uint uvBase = uint(vertices[block].z);
    return vertices[uvBase + indices.x].xy * weights.x +
           vertices[uvBase + indices.y].xy * weights.y +
           vertices[uvBase + indices.z].xy * weights.z;
}

/*
 * Transform the authored UV before wrapping and filtering each map at texel centers.
 */
float4 PathSampleMap(const device float4* vertices, uint block, float2 uv) {
    float4 header = vertices[block];
    int2 size = int2(header.xy);
    uint flags = uint(header.w);
    float u = dot(vertices[block + 1u].xyz, float3(uv, 1));
    float v = dot(vertices[block + 2u].xyz, float3(uv, 1));
    float2 st = float2(PathCoordinate(u, flags & 3u), PathCoordinate(v, (flags >> 2u) & 3u));
    float2 point = st * float2(size) - 0.5f;
    /*
     * Metal stores image payloads after the attribute planes. Five-vector
     * captures with inline texels leave the optional offset at zero.
     */
    uint base = as_type<uint>(vertices[block + 1u].w);
    if (base == 0u) {
        base = block + 3u;
    }
    if ((flags & 16u) == 0u) {
        return PathTexelColor(vertices, base, int2(floor(point + 0.5f)), size, flags);
    }
    int2 lo = int2(floor(point));
    float2 t = fract(point);
    float4 a = PathTexelColor(vertices, base, lo, size, flags);
    float4 b = PathTexelColor(vertices, base, lo + int2(1, 0), size, flags);
    float4 c = PathTexelColor(vertices, base, lo + int2(0, 1), size, flags);
    float4 d = PathTexelColor(vertices, base, lo + int2(1, 1), size, flags);
    return mix(mix(a, b, t.x), mix(c, d, t.x), t.y);
}

/*
 * Sample ordinary material maps directly at the triangle hit.
 */
float4 PathBaseMap(const device float4* vertices, uint block, uint3 indices, float3 weights) {
    return PathSampleMap(vertices, block, PathMapUv(vertices, block, indices, weights));
}

/**
 * Unmapped draws retain their normal vertex tint even in a mixed scene.
 */
float4 PathVertexColor(const device float4* vertices, uint3 indices, float3 weights, uint colorBase, uint block) {
    float4 tint = float4(1);
    if (colorBase != 0u) {
        tint = vertices[colorBase + indices.x] * weights.x +
               vertices[colorBase + indices.y] * weights.y +
               vertices[colorBase + indices.z] * weights.z;
    }
    if (NXR_PATH_COLOR_MAP != 0 && block != 0u) {
        tint *= PathBaseMap(vertices, block, indices, weights);
    }
    return tint;
}

TraceHit PathIntersect(
    TraceRay ray,
    const device float4* vertices,
    const device PathFace* faces,
    const device PathMaterial* materials,
    thread uint& rng,
    PATH_ACCELERATION) {
#if NXR_PATH_OPAQUE_BOTH_SIDES
    /*
     * No triangle can be rejected by orientation or alpha. Keep the interval
     * check for finite shadow rays shorter than the surface offset.
     */
    if (ray.origin.w < ray.direction.w) {
        return PATH_QUERY(ray);
    }
#else
    while (ray.origin.w < ray.direction.w) {
        TraceHit hit = PATH_QUERY(ray);
        if (hit.primitiveIndex == kPathMiss) {
            return hit;
        }
        PathFace face = faces[hit.primitiveIndex];
        PathMaterial material = materials[face.verticesAndMaterial.w];
        uint flags = uint(material.coverageFlagsModel.z);
        uint side = flags & 3u;
        bool front = dot(ray.direction.xyz, as_type<float4>(face.geometricBits).xyz) < 0;
        if ((side != 0 || front) && (side != 1 || !front)) {
            float cutoff = material.coverageFlagsModel.x;
            bool blend = (flags & 8u) != 0;
            if (NXR_PATH_DISTANT != 0 || (!blend && cutoff <= 0)) {
                return hit;
            }
            float alpha = material.coverageFlagsModel.y *
                          PathVertexColor(vertices, face.verticesAndMaterial.xyz, PathBarycentric(hit), face.geometricBits.w,
                                          uint(material.transmissionIorThin.w)).a;
            if (alpha >= cutoff &&
                (!blend || alpha >= 1 || (alpha > 0 && PathRandom(rng) < alpha))) {
                return hit;
            }
        }
        // Move past either sign of zero even on GPUs that flush subnormal distances to zero.
        uint nearBits = as_type<uint>(max(ray.origin.w, hit.distance)) & 0x7fffffffu;
        ray.origin.w = as_type<float>(max(nearBits + 1u, 0x00800000u));
    }
#endif
    return {ray.direction.w, 0, 0, kPathMiss};
}

/**
 * Tangents are interpolated after deformation. When absent, derive the frame from
 * the selected UV plane and world edges. Degenerate UVs retain the smooth normal.
 */
float3 PathMappedNormal(
    const device float4* vertices,
    uint extra,
    uint3 ids,
    float3 weights,
    float3 normal,
    bool front) {
    float4 maps = vertices[extra];
    uint image = uint(maps.x);
    float4 frame = vertices[extra + 1u];
    float3 result;
    if (frame.z > 0.0f) {
        float3 mapped = PathBaseMap(vertices, image, ids, weights).xyz * 2.0f - 1.0f;
        result = vertices[extra + 3u].xyz * mapped.x +
                 vertices[extra + 4u].xyz * mapped.y +
                 vertices[extra + 5u].xyz * mapped.z;
        if (!front) {
            result = -result;
        }
    } else {
        uint base = uint(frame.x);
        float4 tangent = float4(0);
        if (base != 0u) {
            tangent = vertices[base + ids.x] * weights.x + vertices[base + ids.y] * weights.y +
                      vertices[base + ids.z] * weights.z;
        }
        if (dot(tangent.xyz, tangent.xyz) < 1e-12f || tangent.w == 0.0f) {
            uint uv = uint(vertices[image].z);
            float2 a = vertices[uv + ids.x].xy;
            float2 b = vertices[uv + ids.y].xy - a;
            float2 c = vertices[uv + ids.z].xy - a;
            float det = b.x * c.y - c.x * b.y;
            if (abs(det) <= 1e-12f) {
                return normal;
            }
            uint start = uint(frame.y);
            float3 p = vertices[start + ids.x].xyz;
            float3 e1 = vertices[start + ids.y].xyz - p;
            float3 e2 = vertices[start + ids.z].xyz - p;
            tangent.xyz = (c.y * e1 - b.y * e2) / det;
            float3 second = (b.x * e2 - c.x * e1) / det;
            tangent.w = dot(cross(normal, tangent.xyz), second) < 0.0f ? -1.0f : 1.0f;
        }
        float3 axis = tangent.xyz - normal * dot(normal, tangent.xyz);
        if (dot(axis, axis) <= 0.0f) {
            return normal;
        }
        axis = normalize(axis);
        float3 second = cross(normal, axis) * (tangent.w < 0.0f ? -1.0f : 1.0f);

        /*
         * Sample only after resolving a usable tangent frame. Like the CPU, offset the
         * original UV by one texel before each map transform, including rotated maps.
         */
        float3 mapped;
        if (frame.z < 0.0f) {
            float2 uv = PathMapUv(vertices, image, ids, weights);
            float2 texel = 1.0f / vertices[image].xy;
            float height = PathSampleMap(vertices, image, uv).r;
            float right = PathSampleMap(vertices, image, uv + float2(texel.x, 0)).r;
            float down = PathSampleMap(vertices, image, uv + float2(0, texel.y)).r;
            mapped = float3((height - float2(right, down)) * maps.z, 1.0f);
        } else {
            mapped = PathBaseMap(vertices, image, ids, weights).xyz * 2.0f - 1.0f;
            mapped.xy *= maps.zw;
        }
        result = axis * mapped.x + second * mapped.y + normal * mapped.z;
    }
    float norm2 = dot(result, result);
    return norm2 > 0.0f && isfinite(norm2) ? result * rsqrt(norm2) : normal;
}

/**
 * RGB is emitted radiance. Alpha carries the area density for the reverse MIS weight.
 */
float4 PathEmission(const device float4* vertices, uint extra, uint3 ids, float3 weights) {
    float4 light = vertices[extra + 2u];
    if (light.w > 0.0f) {
        light.xyz *= PathBaseMap(vertices, uint(light.w), ids, weights).xyz;
    }
    return float4(light.xyz, vertices[extra + 1u].w);
}

#if NXR_PATH_STANDARD_MAPS
/*
 * Apply channel multipliers before clamping, using each texture's own UV plane.
 * Metalness modulates transmission after sampling the combined G/B mask.
 */
float PathStandardMaps(
    const device float4* vertices,
    uint extra,
    uint3 ids,
    float3 weights,
    thread PathMaterial& material) {
    uint4 base = uint4(vertices[extra + 6u]);
    uint4 layer = uint4(vertices[extra + 7u]);
    if (base.x != 0u) {
        float2 masks = PathBaseMap(vertices, base.x, ids, weights).gb;
        material.colorRoughness.w = clamp(material.colorRoughness.w * masks.x, 0.015f, 1.0f);
        material.specularMetalness.w = saturate(material.specularMetalness.w * masks.y);
    }
    float occlusion = 1;
    if (base.y != 0u) {
        float ao = PathBaseMap(vertices, base.y, ids, weights).r;
        occlusion = saturate(mix(1.0f, ao, material.coatAndTangent.w));
    }
#if NXR_PATH_ANISOTROPY
    if (base.z != 0u && material.lobes.y > 0) {
        float3 anisotropy = PathBaseMap(vertices, base.z, ids, weights).rgb;
        material.lobes.y = saturate(material.lobes.y * anisotropy.b);
        float angle = material.lobes.z + atan2(2 * anisotropy.g - 1, 2 * anisotropy.r - 1);
        material.lobes.zw = float2(cos(angle), sin(angle));
    }
#endif
#if NXR_PATH_ROUGH_DIFFUSE
    if (base.w != 0u) {
        material.lobes.x = saturate(material.lobes.x * PathBaseMap(vertices, base.w, ids, weights).r);
    }
#endif
    if (layer.x != 0u) {
        float coverage = PathBaseMap(vertices, layer.x, ids, weights).r;
        material.coatAndTangent.x = saturate(material.coatAndTangent.x * coverage);
    }
    if (layer.y != 0u) {
        float roughness = PathBaseMap(vertices, layer.y, ids, weights).g;
        material.coatAndTangent.y = clamp(material.coatAndTangent.y * roughness, 0.015f, 1.0f);
    }
#if NXR_PATH_TRANSMISSION
    if (base.x != 0u || layer.z != 0u) {
        float mask = layer.z != 0u ? PathBaseMap(vertices, layer.z, ids, weights).r : 1.0f;
        material.transmissionIorThin.x = (1 - material.specularMetalness.w) *
            saturate(material.transmissionIorThin.x * mask);
    }
    if (layer.w != 0u && material.transmissionIorThin.x > 0 &&
        !(PathBaseMap(vertices, layer.w, ids, weights).g > 0)) {
        material.transmissionIorThin.z = 1;
    }
#endif
    return occlusion;
}
#endif

PathSurface PathReadSurface(
    TraceRay ray,
    TraceHit hit,
    const device float4* vertices,
    const device PathFace* faces,
    const device PathMaterial* materials) {
    PathFace face = faces[hit.primitiveIndex];
    PathMaterial material = materials[face.verticesAndMaterial.w];
    uint3 indices = face.verticesAndMaterial.xyz;
    float3 weights = PathBarycentric(hit);
    float3 geometric = as_type<float4>(face.geometricBits).xyz;
    bool front = dot(ray.direction.xyz, geometric) < 0;
    geometric = front ? geometric : -geometric;
    float3 normal = geometric;
    if ((uint(material.coverageFlagsModel.z) & 4u) == 0) {
        float3 interpolated = vertices[indices.x].xyz * weights.x +
                              vertices[indices.y].xyz * weights.y +
                              vertices[indices.z].xyz * weights.z;
        float norm2 = dot(interpolated, interpolated);
        if (norm2 > 0 && isfinite(norm2)) {
            normal = (front ? interpolated : -interpolated) * rsqrt(norm2);
        }
    }
#if NXR_PATH_LAYERED_COAT
    /*
     * The smooth coating remains unperturbed by a normal or bump map on the substrate.
     */
    float3 coatNormal = dot(normal, geometric) > 0 && dot(normal, ray.direction.xyz) < 0
        ? normal : geometric;
#endif
    float4 emission = float4(0);
    uint extra = uint(material.absorption.w);
#if NXR_PATH_STANDARD_MAPS
    float ambientOcclusion = 1;
    if (extra != 0u) {
        ambientOcclusion = PathStandardMaps(vertices, extra, indices, weights, material);
    }
#endif
    if (NXR_PATH_COLOR_MAP != 0 && extra != 0u) {
        float4 maps = vertices[extra];
        if (maps.x != 0.0f) {
            normal = PathMappedNormal(vertices, extra, indices, weights, normal, front);
        }
        if (maps.y != 0.0f) {
            material.specularMetalness.xyz *= PathBaseMap(vertices, uint(maps.y), indices, weights).r;
        }
        if (NXR_PATH_MESH_EMITTERS != 0) {
            emission = PathEmission(vertices, extra, indices, weights);
        }
    }
    if (!(dot(normal, geometric) > 0.0f && dot(normal, ray.direction.xyz) < 0.0f)) {
        normal = geometric;
    }
#if NXR_PATH_ANISOTROPY
    /*
     * Anisotropy follows the deformed vertex tangent projected onto the final normal.
     * A zero offset denotes a mesh with no authored tangents.
     */
    float3 tangent = float3(0);
    if (material.lobes.y > 0.0f) {
        uint base = as_type<uint>(material.coatAndTangent.z);
        float3 authored = float3(0);
        if (base != 0u) {
            authored = vertices[base + indices.x].xyz * weights.x +
                       vertices[base + indices.y].xyz * weights.y +
                       vertices[base + indices.z].xyz * weights.z;
        }
        float3 projected = authored - normal * dot(authored, normal);
        float norm2 = dot(projected, projected);
        float3 axis = abs(normal.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
        float3 baseTangent = norm2 > 0 && isfinite(norm2)
            ? projected / sqrt(norm2) : normalize(cross(axis, normal));
        tangent = material.lobes.z * baseTangent + material.lobes.w * cross(normal, baseTangent);
    }
#endif
    return {
        ray.origin.xyz + hit.distance * ray.direction.xyz,
        normal,
        geometric,
        max(material.colorRoughness.xyz * PathVertexColor(vertices, indices, weights, face.geometricBits.w,
                                                           uint(material.transmissionIorThin.w)).xyz, 0.0f),
        material.specularMetalness.xyz,
        material.colorRoughness.w,
        NXR_PATH_DIFFUSE != 0 ? 0.0f : material.specularMetalness.w,
        uint(material.coverageFlagsModel.w),
        material.absorption.xyz,
        material.transmissionIorThin.x,
        material.transmissionIorThin.y,
        material.transmissionIorThin.z != 0,
        front,
        float3(1),
        emission,
#if NXR_PATH_EXTENDED
        material.coatAndTangent.xy,
#else
        material.transmissionIorThin.x == 0 ? material.absorption.xy : float2(0),
#endif
#if NXR_PATH_STANDARD_MAPS
        ambientOcclusion,
#endif
#if NXR_PATH_LAYERED_COAT
        coatNormal,
#endif
#if NXR_PATH_ROUGH_DIFFUSE
        material.lobes.x,
#endif
#if NXR_PATH_ANISOTROPY
        material.lobes.y,
        tangent,
#endif
    };
}

float3 PathMetalScale(constant PathView& view, PathSurface surface, float cosine) {
    float x = clamp(16 * surface.roughness - 0.5f, 0.0f, 15.0f);
    float y = clamp(16 * cosine - 0.5f, 0.0f, 15.0f);
    uint a = uint(x);
    uint b = min(a + 1u, 15u);
    uint top = uint(y) * 16u;
    uint bottom = min(top + 16u, 240u);
    float energy = mix(mix(view.ggx[top + a], view.ggx[top + b], x - float(a)),
                       mix(view.ggx[bottom + a], view.ggx[bottom + b], x - float(a)), y - floor(y));
    float average = mix(view.ggx[256u + a], view.ggx[256u + b], x - float(a));
    float3 f0 = min(surface.color, 1.0f);
    float3 fresnel = f0 + (1 - f0) / 21.0f;
    float3 multiple = fresnel * average / (1 - fresnel * (1 - average));
    return 1 + surface.metalness * multiple * (1 / energy - 1);
}

/*
 * Match the sampling probabilities to the diffuse, base GGX and coat mixture.
 * The coating strength stays independent of the participating medium.
 */
float3 PathLobeWeights(PathSurface surface) {
    if (NXR_PATH_DIFFUSE != 0 || surface.model != 2) {
        return float3(1, 0, 0);
    }
    float3 luminance = float3(0.2126f, 0.7152f, 0.0722f);
    float diffuse = dot((1 - surface.metalness) * surface.color, luminance);
    float gloss = 2 * dot(mix(surface.specular, surface.color, surface.metalness), luminance);
    float coat = 0.15f * surface.coat.x;
    float total = diffuse + gloss + coat;
    return total > 0 ? float3(diffuse, gloss, coat) / total : float3(1, 0, 0);
}

float3 PathGgx(float roughness, float nv, float nl, float3 normal, float3 halfVector) {
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    // The squared sine retains subpixel highlights when the cosine rounds to one.
    float3 tangent = cross(normal, halfVector);
    float denominator = alpha2 + (1 - alpha2) * dot(tangent, tangent);
    float distribution = alpha2 / (kPathPi * denominator * denominator);
    float viewMask = sqrt(nv * nv * (1 - alpha2) + alpha2);
    float lightMask = sqrt(nl * nl * (1 - alpha2) + alpha2);
    float visibility = 0.5f / (nl * viewMask + nv * lightMask);
    return float3(distribution, visibility, distribution / (2 * (nv + viewMask)));
}

#if NXR_PATH_ANISOTROPY
/*
 * Stretch the tangent axis only. The visibility and PDF use the same projected
 * lengths as the visible-normal sampler for reflection and transmission.
 */
float3 PathAnisotropicGgx(PathSurface surface, float3 view, float3 light, float3 halfVector) {
    float3 n = surface.normal;
    float3 t = surface.tangent;
    float3 b = cross(n, t);
    float alpha = surface.roughness * surface.roughness;
    float ax = mix(alpha, 1.0f, surface.anisotropy * surface.anisotropy);
    float3 h = float3(dot(halfVector, t) / ax, dot(halfVector, b) / alpha, dot(halfVector, n));
    float d = dot(h, h);
    float distribution = 1 / (kPathPi * ax * alpha * d * d);
    float nv = dot(n, view);
    float nl = dot(n, light);
    float sv = length(float3(ax * dot(t, view), alpha * dot(b, view), nv));
    float sl = length(float3(ax * dot(t, light), alpha * dot(b, light), nl));
    return float3(distribution, 0.5f / (nl * sv + nv * sl), distribution / (2 * (nv + sv)));
}
#endif

#if NXR_PATH_ROUGH_DIFFUSE
/*
 * Directional albedo and multiple scattering for the energy-preserving rough
 * diffuse lobe. Integrate the same fitted curve used by the host BSDF.
 */
float PathDiffuseAlbedo(float cosine, float normalization, float roughness) {
    float m = 1 - cosine;
    float fit = m * (0.05710853f + m * (0.49188187f + m * (-0.33218144f + m * 0.071442995f)));
    return normalization * (1 + roughness * fit);
}

float3 PathRoughDiffuse(PathSurface surface, float nv, float nl, float alignment) {
    float roughness = surface.diffuseRoughness;
    float normalization = 1 / (1 + (0.5f - 2 / (3 * kPathPi)) * roughness);
    float average = normalization * (1 + (2.0f / 3 - 28 / (15 * kPathPi)) * roughness);
    float3 color = saturate(surface.color);
    float3 trapped = color * color * average / max(float3(1e-7f), 1 - color * (1 - average));
    float tangentAlignment = alignment - nl * nv;
    if (tangentAlignment > 0) {
        tangentAlignment /= max(1e-7f, max(nl, nv));
    }
    float3 single = color * normalization * (1 + roughness * tangentAlignment);
    float3 multiple = trapped * max(1e-7f, 1 - PathDiffuseAlbedo(nl, normalization, roughness)) *
        (max(1e-7f, 1 - PathDiffuseAlbedo(nv, normalization, roughness)) / max(1e-7f, 1 - average));
    return (single + multiple) / kPathPi;
}
#endif

float3 PathEvaluateReflection(PathSurface surface, float3 view, float3 light, thread float& pdf) {
    pdf = 0;
    float nv = dot(surface.normal, view);
    float nl = dot(surface.normal, light);
    if (nv <= 0 || (nl <= 0 && surface.coat.x == 0) || dot(surface.geometric, light) <= 0) {
        return float3(0);
    }
    float diffusePdf = nl / kPathPi;
    if (NXR_PATH_DIFFUSE != 0 || surface.model != 2) {
        pdf = diffusePdf;
        return surface.color * diffusePdf;
    }
    float3 halfVector = normalize(view + light);
    float vh = clamp(dot(view, halfVector), 0.0f, 1.0f);
    float grazing = 1 - vh;
    float grazing2 = grazing * grazing;
    float schlick = grazing2 * grazing2 * grazing;
    float strength = surface.coat.x * (0.04f + 0.96f * schlick);
    float3 weights = PathLobeWeights(surface);
    float3 response = float3(0);
    if (nl > 0) {
        float3 f0 = mix(surface.specular, surface.color, surface.metalness);
        float3 fresnel = f0 + (1 - f0) * schlick;
        float3 terms =
#if NXR_PATH_ANISOTROPY
            surface.anisotropy > 0 ? PathAnisotropicGgx(surface, view, light, halfVector) :
#endif
            PathGgx(surface.roughness, nv, nl, surface.normal, halfVector);
        pdf = weights.x * diffusePdf + weights.y * terms.z;
        float grazingView = (1 - min(nv, 1.0f)) * (1 - surface.roughness * surface.roughness);
        float grazingView2 = grazingView * grazingView;
        float3 diffuse = (1 - surface.metalness) * (1 - surface.specular) * surface.color *
                         ((1 - grazingView2 * grazingView2 * grazingView) / kPathPi);
#if NXR_PATH_ROUGH_DIFFUSE
        if (surface.diffuseRoughness > 1e-7f) {
            float3 layer = (1 - surface.specular) * (1 - grazingView2 * grazingView2 * grazingView);
            diffuse = (1 - surface.metalness) * layer * PathRoughDiffuse(surface, nv, nl, dot(view, light));
        }
#endif
        response = (diffuse + surface.glossScale * fresnel * terms.x * terms.y) * nl;
        response *= 1 - strength;
    }
    if (surface.coat.x > 0) {
#if NXR_PATH_LAYERED_COAT
        float3 coatNormal = surface.coatNormal;
#else
        float3 coatNormal = surface.normal;
#endif
        float coatNv = dot(coatNormal, view);
        float coatNl = dot(coatNormal, light);
        if (coatNv > 0 && coatNl > 0) {
            float3 coat = PathGgx(surface.coat.y, coatNv, coatNl, coatNormal, halfVector);
            pdf += weights.z * coat.z;
            response += strength * coat.x * coat.y * coatNl;
        }
    }
    return response;
}

float3 PathVisibleMicrofacet(
    PathSurface surface, float3 view, float3 tangent, float3 bitangent, float2 disk) {
    float3 n = surface.normal;
    float alpha = surface.roughness * surface.roughness;
    float ax = alpha;
#if NXR_PATH_ANISOTROPY
    if (surface.anisotropy > 0) {
        tangent = surface.tangent;
        bitangent = cross(n, tangent);
        ax = mix(alpha, 1.0f, surface.anisotropy * surface.anisotropy);
    }
#endif
    float3 stretched = normalize(
        float3(ax * dot(view, tangent), alpha * dot(view, bitangent), dot(view, n)));
    float radial2 = dot(stretched.xy, stretched.xy);
    float3 first = radial2 > 0
        ? float3(-stretched.y, stretched.x, 0) * rsqrt(radial2)
        : float3(1, 0, 0);
    float3 second = cross(stretched, first);
    disk.y = mix(sqrt(max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
    float3 projected = disk.x * first + disk.y * second +
                       sqrt(max(0.0f, 1 - dot(disk, disk))) * stretched;
    float3 microfacet = normalize(float3(ax * projected.x, alpha * projected.y, max(0.0f, projected.z)));
    return tangent * microfacet.x + bitangent * microfacet.y + n * microfacet.z;
}

float3 PathSampleReflection(PathSurface surface, float3 view, float3 variates) {
    float selector = variates.x;
    float azimuth = 2 * kPathPi * variates.y;
    float elevation = variates.z;
    float2 disk = float2(cos(azimuth), sin(azimuth)) * sqrt(elevation);
    float3 n = surface.normal;
    float3 axis = abs(n.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 tangent = normalize(cross(axis, n));
    float3 bitangent = cross(n, tangent);
    float3 weights = PathLobeWeights(surface);
    if (selector < weights.x) {
        return tangent * disk.x + bitangent * disk.y + n * sqrt(1 - elevation);
    }
    if (weights.z > 0 && selector >= weights.x + weights.y) {
        surface.roughness = surface.coat.y;
#if NXR_PATH_ANISOTROPY
        surface.anisotropy = 0;
#endif
#if NXR_PATH_LAYERED_COAT
        surface.normal = surface.coatNormal;
        axis = abs(surface.normal.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
        tangent = normalize(cross(axis, surface.normal));
        bitangent = cross(surface.normal, tangent);
#endif
    }
    return reflect(-view, PathVisibleMicrofacet(surface, view, tangent, bitangent, disk));
}

float PathRelativeIor(PathSurface surface) {
    return surface.front || surface.thinWalled ? surface.ior : 1 / surface.ior;
}

bool PathRoughDielectric(PathSurface surface) {
    bool rough = surface.roughness > 0.015f;
#if NXR_PATH_ANISOTROPY
    rough = rough || surface.anisotropy > 0;
#endif
    return surface.ior > 1 && rough;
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

float3 PathDielectricTint(PathSurface surface) {
    return surface.thinWalled ? surface.color : sqrt(surface.color);
}

float3 PathEvaluateDielectric(
    PathSurface surface, float3 view, float3 outgoing, thread float& pdf) {
    pdf = 0;
    float3 normal = surface.normal;
    float nv = dot(normal, view);
    float nl = dot(normal, outgoing);
    if (nv <= 0 || nl * dot(surface.geometric, outgoing) <= 0) {
        return float3(0);
    }
    float eta = PathRelativeIor(surface);
    bool reflected = nl > 0;
    float3 visible = reflected ? outgoing : reflect(outgoing, normal);
    bool refracted = !reflected && !surface.thinWalled;
    float3 sum = refracted ? view + eta * outgoing : view + visible;
    float norm2 = dot(sum, sum);
    if (!(norm2 > 0)) {
        return float3(0);
    }
    float3 halfVector = (dot(sum, normal) < 0 ? -sum : sum) / sqrt(norm2);
    float vh = dot(view, halfVector);
    float lh = dot(refracted ? outgoing : visible, halfVector);
    if (vh <= 0 || (refracted ? lh >= 0 : lh <= 0)) {
        return float3(0);
    }
    float cosine = abs(nl);
    float3 terms =
#if NXR_PATH_ANISOTROPY
        surface.anisotropy > 0 ? PathAnisotropicGgx(surface, view, visible, halfVector) :
#endif
        PathGgx(surface.roughness, nv, cosine, normal, halfVector);
    float fresnel = PathFresnel(vh, eta, surface.thinWalled);
    float response = terms.x * terms.y * cosine;
    if (reflected) {
        pdf = fresnel * terms.z;
        return float3(fresnel * response);
    }
    if (fresnel == 1) {
        return float3(0);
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

float3 PathEvaluate(PathSurface surface, float3 view, float3 outgoing, thread float& pdf) {
    if (NXR_PATH_TRANSMISSION == 0 || surface.transmission == 0) {
        return PathEvaluateReflection(surface, view, outgoing, pdf);
    }
    pdf = 0;
    float3 response = float3(0);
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

PathScatter PathSampleDielectric(PathSurface surface, float3 view, float3 variates) {
    float selector = variates.x;
    float azimuth = 2 * kPathPi * variates.y;
    float elevation = variates.z;
    float eta = PathRelativeIor(surface);
    if (eta == 1) {
        return {-view, PathDielectricTint(surface), true};
    }
    bool rough = PathRoughDielectric(surface);
    float3 normal = surface.normal;
    float3 halfVector = normal;
    if (rough) {
        float3 axis = abs(normal.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
        float3 tangent = normalize(cross(axis, normal));
        halfVector = PathVisibleMicrofacet(
            surface, view, tangent, cross(normal, tangent),
            float2(cos(azimuth), sin(azimuth)) * sqrt(elevation));
    }
    float cosine = dot(view, halfVector);
    if (!(cosine > 0)) {
        return {float3(0), float3(0), false};
    }
    bool reflected = selector < PathFresnel(cosine, eta, surface.thinWalled);
    float3 outgoing = reflect(-view, halfVector);
    if (!reflected) {
        outgoing = surface.thinWalled ? reflect(outgoing, normal) : refract(-view, halfVector, 1 / eta);
    }
    float sign = reflected ? 1.0f : -1.0f;
    if (!(sign * dot(normal, outgoing) > 0 && sign * dot(surface.geometric, outgoing) > 0)) {
        return {float3(0), float3(0), false};
    }
    float ratio = surface.thinWalled ? 1.0f : eta;
    float3 weight = reflected ? float3(1) : PathDielectricTint(surface) / (ratio * ratio);
    return {outgoing, weight, !rough};
}

float3 PathTransmittance(float3 absorption, float distance) {
    if (NXR_PATH_DISTANT != 0 || !any(absorption > 0)) {
        return float3(1);
    }
    return isfinite(distance) ? exp(-absorption * distance) : select(float3(0), float3(1), absorption == 0);
}

bool PathCrossesVolume(PathSurface surface, float3 direction) {
    return NXR_PATH_TRANSMISSION != 0 && surface.transmission > 0 && !surface.thinWalled &&
           dot(surface.geometric, direction) < 0;
}

float3 PathAmbient(constant PathView& view, float3 normal) {
    if (NXR_PATH_DISTANT != 0) return float3(0);
    float3 light = view.ambient.xyz;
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

float3 PathDirect(
    PathSurface surface,
    float3 view,
    PathLight light,
    float3 absorption,
    thread TraceRay& shadow, thread uint& rng) {
    bool rectangle = NXR_PATH_RECT_LIGHT != 0 && light.decay.y != 0;
    float3 direction = light.position.xyz;
    float distance = kPathInfinity;
    float3 energy = light.energy.xyz;
    if (NXR_PATH_DISTANT == 0 && (rectangle || light.position.w >= 0)) {
        float3 point = direction;
        float3 halfWidth = float3(0), halfHeight = float3(0);
        if (rectangle) {
            halfWidth = float3(light.position.w, light.energy.w, light.cone.w);
            halfHeight = light.cone.xyz;
            float u = PathRandom(rng) * 2 - 1;
            float v = PathRandom(rng) * 2 - 1;
            point += u * halfWidth + v * halfHeight;
        }
        float3 offset = point - surface.position;
        distance = length(offset);
        if (!(distance > 1e-6f && isfinite(distance))) {
            return float3(0);
        }
        direction = offset / distance;
        if (rectangle) {
            float projected = dot(direction, cross(halfWidth, halfHeight));
            if (!(projected > 0)) {
                return float3(0);
            }
            energy *= 4 * projected / (distance * distance);
        } else {
            if (light.position.w > 0) {
                if (distance >= light.position.w) {
                    return float3(0);
                }
                float radius = distance / light.position.w;
                float squared = radius * radius;
                float edge = 1 - squared * squared;
                energy *= edge * edge;
            }
            if (light.cone.w > 0) {
                float angle = dot(-direction, light.cone.xyz);
                if (!(angle >= light.cone.w)) {
                    return float3(0);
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
    float3 response;
    if (NXR_PATH_DISTANT == 0 && surface.model == 3 && !rectangle) {
        float coordinate = clamp(0.5f + 0.5f * dot(surface.normal, direction), 0.0f, 1.0f);
        response = surface.color * ((0.7f + 0.3f * smoothstep(
            0.7f - 1e-6f, 0.7f + 1e-6f, coordinate)) / kPathPi);
    } else {
        response = PathEvaluate(surface, view, direction, pdf);
    }
    float3 medium = PathCrossesVolume(surface, direction)
        ? (surface.front ? surface.absorption : float3(0)) : absorption;
    float3 value = response * energy * PathTransmittance(medium, distance);
    if (any(value != float3(0))) {
        shadow = PathSpawnRay(surface, direction, distance);
    }
    return value;
}

float3 PathAtlasTexel(texture2d<float, access::read> atlas, int2 coordinate, bool rgbm) {
    int2 extent = int2(atlas.get_width(), atlas.get_height());
    float4 value = atlas.read(uint2(clamp(coordinate, int2(0), extent - 1)));
    return rgbm ? value.rgb * (16.0f * value.a) : value.rgb;
}

float3 PathAtlasBand(
    texture2d<float, access::read> atlas, uint face, float2 uv, int base, int level, bool rgbm) {
    int extent = max(base >> level, 1);
    int stride = extent + 2;
    int left = level < 2 ? 0 : 3 * (base / 2 + 2);
    int top = level == 0 ? 0 : 2 * (base + 2);
    if (level > 1) {
        top += 2 * (base / 2 - 2 * extent + 2 * (level - 2));
    }
    float2 point = float2(left + int(face % 3u) * stride, top + int(face / 3u) * stride) +
                   0.5f + uv * float(extent);
    int2 lower = int2(floor(point));
    float2 fraction = point - float2(lower);
    return mix(
        mix(PathAtlasTexel(atlas, lower, rgbm), PathAtlasTexel(atlas, lower + int2(1, 0), rgbm), fraction.x),
        mix(PathAtlasTexel(atlas, lower + int2(0, 1), rgbm),
            PathAtlasTexel(atlas, lower + int2(1, 1), rgbm), fraction.x),
        fraction.y);
}

float3 PathRadiance(
    texture2d<float, access::read> atlas, float4 metadata, float2 tilt, float3 direction, float blur) {
    bool rgbm = metadata.w == 2;
    int base = int(atlas.get_width()) / 3 - 2;
    if (NXR_PATH_DISTANT != 0 || base <= 0) {
        return PathAtlasTexel(atlas, int2(0), rgbm) * metadata.z;
    }
    /*
     * Use the inverse orientation for both camera misses and lighting samples.
     * The extra components travel in unused probe lanes, without a second atlas.
     */
    float3 axis = float3(tilt.x, metadata.y, tilt.y);
    float3 turn = 2.0f * cross(axis, direction);
    float3 ray = direction + metadata.x * turn + cross(axis, turn);
    float3 absolute = abs(ray);
    float2 uv;
    uint face;
    if (absolute.x >= absolute.y && absolute.x >= absolute.z) {
        face = ray.x >= 0 ? 0u : 1u;
        uv = float2(ray.x >= 0 ? -ray.z : ray.z, -ray.y) * (0.5f / absolute.x) + 0.5f;
    } else if (absolute.y >= absolute.z) {
        face = ray.y >= 0 ? 2u : 3u;
        uv = float2(ray.x, ray.y >= 0 ? ray.z : -ray.z) * (0.5f / absolute.y) + 0.5f;
    } else {
        face = ray.z >= 0 ? 4u : 5u;
        uv = float2(ray.z >= 0 ? ray.x : -ray.x, -ray.y) * (0.5f / absolute.z) + 0.5f;
    }
    int last = int(atlas.get_height()) == 2 * (base + 2) ? 0 : max(0, 28 - int(clz(uint(base))));
    float lod = clamp(blur, 0.0f, 1.0f) * float(last);
    int level = int(lod);
    float3 low = PathAtlasBand(atlas, face, uv, base, level, rgbm);
    float fraction = lod - float(level);
    return (fraction > 0 ? mix(low, PathAtlasBand(atlas, face, uv, base, level + 1, rgbm), fraction)
                         : low) * metadata.z;
}

float PathEnvironmentPdf(const device float* cdf, float3 direction, bool uniformEnvironment) {
    if (uniformEnvironment) {
        return 1 / (4 * kPathPi);
    }
    float azimuth = atan2(direction.z, direction.x);
    float phi = azimuth < 0 ? azimuth + 2 * kPathPi : azimuth;
    uint column = uint(clamp(int(phi * (256 / (2 * kPathPi))), 0, 255));
    uint row = uint(clamp(int((direction.y + 1) * 64), 0, 127));
    uint index = 256 * row + column;
    float previous = index == 0 ? 0.0f : cdf[index - 1];
    return ((cdf[index] - previous) / cdf[32767]) * (32768 / (4 * kPathPi));
}

float3 PathSampleEnvironment(const device float* cdf, thread uint& rng, bool uniformEnvironment) {
    if (uniformEnvironment) {
        PathRandom(rng);
        float phi = 2 * kPathPi * PathRandom(rng);
        float y = 2 * PathRandom(rng) - 1;
        float radius = sqrt(max(0.0f, 1 - y * y));
        return float3(radius * cos(phi), y, radius * sin(phi));
    }
    float total = cdf[32767];
    float belowTotal = as_type<float>(as_type<uint>(total) - 1u);
    float selector = min(PathRandom(rng) * total, belowTotal);
    uint first = 0, last = 32768;
    while (first < last) {
        uint mid = first + (last - first) / 2;
        if (cdf[mid] <= selector) {
            first = mid + 1;
        } else {
            last = mid;
        }
    }
    float phi = (float(first % 256u) + PathRandom(rng)) * (2 * kPathPi / 256);
    float y = 2 * (float(first / 256u) + PathRandom(rng)) / 128 - 1;
    float radius = sqrt(max(0.0f, 1 - y * y));
    return float3(radius * cos(phi), y, radius * sin(phi));
}

float PathMisWeight(float sampled, float alternative) {
    if (!(alternative > 0)) {
        return 1;
    }
    float ratio = alternative / sampled;
    return 1 / (1 + ratio * ratio);
}

kernel void IntegratePaths(
    device float4* output [[buffer(0)]],
    constant PathView& view [[buffer(1)]],
#if NXR_TRACE_NATIVE
    primitive_acceleration_structure acceleration [[buffer(2)]],
#else
    const device TraceNode* nodes [[buffer(2)]],
    const device TracePrimitive* primitives [[buffer(3)]],
#endif
    constant PathDispatch& dispatch [[buffer(4)]],
    const device float4* vertices [[buffer(5)]],
    const device PathFace* faces [[buffer(6)]],
    const device PathMaterial* materials [[buffer(7)]],
    constant PathLight* lights [[buffer(8)]],
    const device float* environmentCdf [[buffer(9)]],
    const device uint* pixelIndices [[buffer(10)]],
    texture2d<float, access::read> environment [[texture(0)]],
    texture2d<float, access::read> sky [[texture(1)]],
    threadgroup float4* partial [[threadgroup(0)]],
    uint lane [[thread_index_in_threadgroup]],
    uint group [[threadgroup_position_in_grid]],
    uint threadIndex [[thread_position_in_grid]]) {
    const bool split = dispatch.sampling.w == 2;
    uint index = split ? group : threadIndex;
    if (index >= dispatch.tile.z) {
        return;
    }
#if !NXR_TRACE_NATIVE
    uint nodeCount = dispatch.tile.w;
#endif
    // A group of 32 adjacent lanes follows an 8x4 patch for coherent ray traversal.
    // Skip compact indices, incomplete strips and widths that cannot tile exactly.
    const uint stride = min(dispatch.tile.y, dispatch.frame.x);
    if (stride != 0 && (stride & 7u) == 0) {
        const uint strip = stride * 4u;
        const uint local = index % strip;
        const uint start = index - local;
        if (start + strip <= dispatch.tile.z) {
            index = start + (local >> 5u) * 8u + (local & 7u) + ((local >> 3u) & 3u) * stride;
        }
    }
    // Zero width selects the compact list of pixels not yet converged.
    uint pixel = dispatch.tile.y == 0 ? pixelIndices[index] :
        dispatch.tile.x + index % dispatch.tile.y + (index / dispatch.tile.y) * dispatch.frame.x;
    const uint2 pixelCoordinate = uint2(pixel % dispatch.frame.x, pixel / dispatch.frame.x);
    float4 sum = dispatch.sampling.w != 0 ? float4(0) : output[index];
    uint pixelSeed = dispatch.frame.z ^ (pixel * 0x9e3779b9u);
    uint2 scramble = uint2(PathPermute(pixelSeed ^ 0x68bc21ebu), PathPermute(pixelSeed ^ 0xc2b2ae35u));
    const uint azimuthOffset = PathPermute(pixelSeed ^ 0x76d83af5u);
    const uint radiusOffset = PathPermute(pixelSeed ^ 0x1b56c4e9u);
    const uint lobeOffset = PathPermute(pixelSeed ^ 0xe7037ed1u);
    // Keep each lane tracing its next sample as soon as its current path terminates.
    // Only the end of the dispatch waits for the longest chain of bounces.
    const uint maxBounces = dispatch.frame.w;
    /*
     * Keep first-hit guides in two trailing tile planes. Camera misses
     * contribute zero and later bounces cannot overwrite surface detail.
     */
    const bool guided = (dispatch.sampling.z & 0x80000000u) != 0;
    const uint lightCount = dispatch.sampling.z & 0x7fffffffu;
    float3 albedo = float3(0);
    float3 normalSum = float3(0);
    if (guided && dispatch.sampling.w == 0) {
        albedo = output[index + dispatch.tile.z].xyz;
        normalSum = output[index + 2u * dispatch.tile.z].xyz;
    }
    uint bounce = 0;
    uint rng = 0;
    TraceRay ray{};
    float3 radiance = float3(0);
    float3 throughput = float3(1);
    float3 absorption = float3(0);
    float etaScale = 1;
    float coverage = 0;
    float scatteringPdf = 0;
    float minimumPdf = view.gradient[0].w;
    bool hasEnvironment = NXR_PATH_ENVIRONMENT != 0;
    bool uniformEnvironment = hasEnvironment && (NXR_PATH_DISTANT != 0 || (environment.get_width() == 1 && environment.get_height() == 1));
    uint previousLightChoices = 0u;
    uint emitterCount = NXR_PATH_MESH_EMITTERS != 0 ? uint(view.gradient[2].w) : 0u;
    uint previousEnvironmentChoices = 0;
    const uint sampleCount = split ? 1u : dispatch.sampling.y;
    const uint firstSample = dispatch.sampling.x + (split ? lane : 0u);
    for (uint sampleIndex = 0; sampleIndex < sampleCount;) {
        uint sample = firstSample + sampleIndex;
        if (bounce == 0) {
            rng = pixelSeed ^ (sample * 0x85ebca6bu);
            ray = PathCameraRay(view, dispatch.frame.xy, pixelCoordinate, sample, scramble);
        }
        TraceHit hit = PathIntersect(ray, vertices, faces, materials, rng, PATH_ACCELERATION_ARGS);
        if (hit.primitiveIndex == kPathMiss) {
            if (bounce == 0) {
                if (NXR_PATH_SKY != 0) {
                    radiance = PathRadiance(sky, view.sky, float2(view.curvature[2].w, view.curvature[3].w), ray.direction.xyz, view.up.w);
                    coverage = 1;
                } else {
                    radiance = view.background.xyz * view.background.w;
                    coverage = view.background.w;
                }
            } else if (hasEnvironment) {
                float weight = !uniformEnvironment && scatteringPdf > 0 && previousEnvironmentChoices > 0
                    ? PathMisWeight(scatteringPdf, PathEnvironmentPdf(environmentCdf, ray.direction.xyz, uniformEnvironment) / float(previousEnvironmentChoices))
                    : 1.0f;
                radiance += throughput * PathTransmittance(absorption, ray.direction.w) *
                            PathRadiance(environment, view.environment, float2(view.curvature[0].w, view.curvature[1].w), ray.direction.xyz, 0.0f) * weight;
            }
        } else {
            coverage = 1;
            throughput *= PathTransmittance(absorption, hit.distance);
            PathSurface surface = PathReadSurface(ray, hit, vertices, faces, materials);
            if (guided && bounce == 0) {
                albedo += saturate(surface.color);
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
            } else {
                if (surface.metalness > 0) {
                    surface.glossScale = PathMetalScale(view, surface, -dot(surface.normal, ray.direction.xyz));
                }
                if (NXR_PATH_DIFFUSE == 0 && surface.model == 2 && minimumPdf < view.gradient[0].w) {
                    float roughnessFloor = sqrt(0.5f * sqrt(1 - minimumPdf / view.gradient[0].w));
                    surface.roughness = max(surface.roughness, roughnessFloor);
                    if (surface.coat.x > 0) {
                        surface.coat.y = max(surface.coat.y, roughnessFloor);
                    }
                }
                bool sampleEnvironment = hasEnvironment && (!uniformEnvironment || bounce == maxBounces);
                uint lightChoices = lightCount + uint(sampleEnvironment) + uint(emitterCount > 0u);
                previousLightChoices = lightChoices;
                uint lightTriangle = kPathMiss;
                previousEnvironmentChoices = sampleEnvironment ? lightChoices : 0;
                float3 viewDirection = -ray.direction.xyz;
                float ambientWeight = 1 - surface.transmission;
#if NXR_PATH_STANDARD_MAPS
                ambientWeight *= surface.ambientOcclusion;
#endif
                radiance += throughput * surface.color * PathAmbient(view, surface.normal) *
                            ((1 - surface.metalness) * ambientWeight / kPathPi);
                TraceRay shadow{};
                float3 direct = float3(0);
                if (lightChoices > 0) {
                    uint light = 0;
                    if (lightChoices > 1) {
                        uint shift = PathPermute(pixelSeed ^ ((bounce + 1u) * 0xa511e9b3u) ^ ((sample >> 4u) * 0x68bc21ebu));
                        uint lightSequence = reverse_bits(sample ^ (sample >> 1u) ^ (sample >> 2u));
                        float selector = float((shift ^ lightSequence) >> 8u) * 0x1p-24f;
                        light = min(uint(selector * float(lightChoices)), lightChoices - 1);
                    }
                    if (light < lightCount) {
                        direct = throughput * PathDirect(surface, viewDirection, lights[light], absorption, shadow, rng) *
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
                            if (vertices[start + mid].x > selector) hi = mid;
                            else lo = mid + 1u;
                        }
                        float4 entry = vertices[start + lo];
                        lightTriangle = uint(entry.y);
                        uint pos = uint(entry.z);
                        PathFace source = faces[lightTriangle];
                        PathMaterial lamp = materials[source.verticesAndMaterial.w];
                        uint3 ids = source.verticesAndMaterial.xyz;
                        float u = PathRandom(rng);
                        float v = PathRandom(rng);
                        if (u + v > 1.0f) {
                            u = 1.0f - u;
                            v = 1.0f - v;
                        }
                        float3 bary = float3(1.0f - u - v, u, v);
                        float3 delta = vertices[pos + ids.x].xyz * bary.x + vertices[pos + ids.y].xyz * bary.y +
                                     vertices[pos + ids.z].xyz * bary.z - surface.position;
                        float distanceToLight = length(delta);
                        if (distanceToLight > 1e-6f && isfinite(distanceToLight)) {
                            float3 direction = delta / distanceToLight;
                            float cosine = dot(as_type<float4>(source.geometricBits).xyz, direction);
                            uint flags = uint(lamp.coverageFlagsModel.z);
                            uint side = flags & 3u;
                            if (abs(cosine) > 1e-8f && (side != 0u || cosine < 0.0f) &&
                                (side != 1u || cosine > 0.0f)) {
                                float4 emitted = PathEmission(vertices, uint(lamp.absorption.w), ids, bary);
                                float alpha = lamp.coverageFlagsModel.y * PathVertexColor(
                                    vertices, ids, bary, source.geometricBits.w, uint(lamp.transmissionIorThin.w)).a;
                                float opacity = alpha < lamp.coverageFlagsModel.x ? 0.0f :
                                                ((flags & 8u) != 0u ? clamp(alpha, 0.0f, 1.0f) : 1.0f);
                                float pdf = emitted.w * distanceToLight * distanceToLight / abs(cosine);
                                if (pdf > 0.0f) {
                                    float bsdfPdf;
                                    float3 response = PathEvaluate(surface, viewDirection, direction, bsdfPdf);
                                    float weight = bounce < maxBounces
                                        ? PathMisWeight(pdf / float(lightChoices), bsdfPdf) : 1.0f;
                                    float3 medium = PathCrossesVolume(surface, direction)
                                        ? (surface.front ? surface.absorption : float3(0)) : absorption;
                                    direct = throughput * response * PathTransmittance(medium, distanceToLight) *
                                             emitted.xyz * (opacity * weight * float(lightChoices) / pdf);
                                    shadow = PathSpawnRay(surface, direction, distanceToLight);
                                }
                            }
                        }
                    } else {
                        float3 direction = PathSampleEnvironment(environmentCdf, rng, uniformEnvironment);
                        float pdf = PathEnvironmentPdf(environmentCdf, direction, uniformEnvironment);
                        if (pdf > 0) {
                            float brdfPdf;
                            float3 response = PathEvaluate(surface, viewDirection, direction, brdfPdf);
                            float weight = bounce < maxBounces
                                ? PathMisWeight(pdf / float(lightChoices), brdfPdf) : 1.0f;
                            float3 medium = PathCrossesVolume(surface, direction)
                                ? (surface.front ? surface.absorption : float3(0)) : absorption;
                            direct = throughput * response * PathTransmittance(medium, kPathInfinity) *
                                     PathRadiance(environment, view.environment, float2(view.curvature[0].w, view.curvature[1].w), direction, 0.0f) *
                                     (weight * float(lightChoices) / pdf);
                            shadow = PathSpawnRay(surface, direction, kPathInfinity);
                        }
                    }
                }
                bool active = bounce < maxBounces;
                if (active) {
                    bool dielectric = NXR_PATH_TRANSMISSION != 0 && surface.transmission > 0 &&
                                      PathRandom(rng) < surface.transmission;
                    float3 variates;
                    if (bounce == 0) {
                        uint azimuth = azimuthOffset + sample * 0xc13fa9a9u;
                        uint radius = radiusOffset + sample * 0x91e10da5u;
                        uint lobe = lobeOffset + sample * 0x9e3779b9u;
                        variates = float3(float(lobe >> 8u), float(azimuth >> 8u), float(radius >> 8u)) * 5.960464477539063e-8f;
                    } else {
                        variates.x = bounce == 1
                            ? float((PathPermute(pixelSeed ^ 0x94d049bbu) + sample * 0x6a09e667u) >> 8u) * 0x1p-24f
                            : PathRandom(rng);
                        variates.y = PathRandom(rng);
                        variates.z = PathRandom(rng);
                    }
                    PathScatter scatter = dielectric
                        ? PathSampleDielectric(surface, viewDirection, variates)
                        : PathScatter{PathSampleReflection(surface, viewDirection, variates), float3(1), false};
                    float3 next = scatter.direction;
                    active = dot(next, next) > 0;
                    scatteringPdf = 0;
                    if (active && scatter.delta) {
                        throughput *= scatter.weight;
                    } else if (active) {
                        float pdf;
                        float3 response = PathEvaluate(surface, viewDirection, next, pdf);
                        active = pdf > 0;
                        if (active) {
                            throughput *= response / pdf;
                            scatteringPdf = pdf;
                            minimumPdf = min(minimumPdf, pdf);
                        }
                    }
                    if (active && dielectric && PathCrossesVolume(surface, next)) {
                        absorption = surface.front ? surface.absorption : float3(0);
                        float ior2 = surface.ior * surface.ior;
                        etaScale *= surface.front ? ior2 : 1 / ior2;
                    }
                    if (active) {
                        float peak = max(throughput.x, max(throughput.y, throughput.z));
                        active = peak > 0 && isfinite(peak);
                        if (active && bounce >= 3) {
                            float survive = clamp(peak * etaScale, 0.05f, 0.95f);
                            active = PathRandom(rng) < survive;
                            throughput /= survive;
                        }
                        ray = PathSpawnRay(surface, normalize(next), kPathInfinity);
                    }
                }
                if (any(direct != float3(0))) {
                    uint blocker = PathIntersect(shadow, vertices, faces, materials, rng, PATH_ACCELERATION_ARGS)
                        .primitiveIndex;
                    if (blocker == kPathMiss || blocker == lightTriangle) radiance += direct;
                }
                if (active) {
                    ++bounce;
                    continue;
                }
            }
        }
        sum += float4(radiance, coverage);
        ++sampleIndex;
        bounce = 0;
        radiance = float3(0);
        throughput = float3(1);
        absorption = float3(0);
        etaScale = 1;
        coverage = 0;
        scatteringPdf = 0;
        minimumPdf = view.gradient[0].w;
        previousEnvironmentChoices = 0;
        previousLightChoices = 0;
    }
    if (split) {
        // All threads in this group share one pixel. Sum in the same order as the
        // serial path loop so the adaptive error estimate does not depend on occupancy.
        partial[lane] = sum;
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (lane != 0) {
            return;
        }
        for (uint i = 1; i < dispatch.sampling.y; ++i) {
            sum += partial[i];
        }
    }
    output[index] = sum;
    if (guided) {
        output[index + dispatch.tile.z] = float4(albedo, 0);
        output[index + 2u * dispatch.tile.z] = float4(normalSum, 0);
    }
}
