// Included after the Metal triangle intersector selected by the host.
#ifndef NXR_RENDER_PATH_CLOSURES
#define NXR_RENDER_PATH_CLOSURES 0
#endif
#ifndef NXR_RENDER_PATH_TRANSMISSION
#define NXR_RENDER_PATH_TRANSMISSION 1
#endif
#ifndef NXR_RENDER_PATH_ENVIRONMENT
#define NXR_RENDER_PATH_ENVIRONMENT 1
#endif
#ifndef NXR_RENDER_PATH_SKY
#define NXR_RENDER_PATH_SKY 1
#endif
#ifndef NXR_RENDER_PATH_RECT_LIGHT
#define NXR_RENDER_PATH_RECT_LIGHT 1
#endif

#ifndef NXR_RENDER_PATH_DISTANT
#define NXR_RENDER_PATH_DISTANT 0
#endif
#ifndef NXR_RENDER_PATH_DIFFUSE
#define NXR_RENDER_PATH_DIFFUSE 0
#endif
#ifndef NXR_RENDER_PATH_OPAQUE_DOUBLE_SIDED
#define NXR_RENDER_PATH_OPAQUE_DOUBLE_SIDED 0
#endif
#ifndef NXR_RENDER_PATH_BASE_DIELECTRIC
#define NXR_RENDER_PATH_BASE_DIELECTRIC 0
#endif
#ifndef NXR_RENDER_PATH_ONE_LIGHT
#define NXR_RENDER_PATH_ONE_LIGHT 0
#endif

#if NXR_RENDER_TRACE_NATIVE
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
    float4 filmStep;
    float ggx[13856];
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
    bool tintInterface;
    bool front;
    float3 glossScale;
    float4 emission;
    uint scattering;
    float4 dielectric; // RGB recovery and the remaining diffuse layer weight.
    float4 edge; // Metallic F82 coefficient and effective dielectric IOR.
    float4 brush; // Oriented tangent and signed microfacet width control.
    float4 bump; // Smooth normal and GGX variance, negative when disabled.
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

/*
 * The pattern and intra-pattern permutation stay constant across a pixel's
 * sample loop. Unsigned wraparound is part of both permutations.
 */
uint2 PathFilmSequence(uint key, uint dimension, uint width) {
    uint p = (((key ^ dimension) * 61u) ^ (key >> 16u)) & 255u;
    p = ((p ^ (p >> 4u) ^ (key >> 8u)) * 63u ^ (key >> 23u)) & 255u;
    p = ((p ^ (p >> 1u)) * ((key >> 27u) | 1u) * 59u) & 255u;
    p = ((p ^ (p >> 2u)) * 195u) & 255u;
    p = ((p ^ (p >> 2u)) * 223u) & 255u;
    uint seed = (key ^ dimension ^ 61u) * 9u;
    return uint2((p ^ (p >> 5u)) * width, (seed ^ (seed >> 4u)) * 0x27d4eb2du);
}

uint PathFilmIndex(uint2 sequence, uint sample, uint width) {
    uint bits = reverse_bits(sample);
    bits ^= bits * 0x3d20adeau;
    bits = (bits + sequence.y) * ((sequence.y >> 16u) | 1u);
    bits ^= bits * 0x05526c56u;
    bits ^= bits * 0x53a22864u;
    uint shuffled = (sample & ~(width - 1u)) | (reverse_bits(bits) & (width - 1u));
    return 2u + ((sequence.x + shuffled) & (256u * width - 1u));
}

TraceRay PathCameraRay(constant PathView& view, uint2 dimensions, uint2 coordinate, uint sample,
                       const device float2* film, uint width, uint2 filterKey, uint2 lensKey) {
    /*
     * Avoid ties with geometry on either side of the sampled pixel.
     */
    const float2 first = as_type<float2>(as_type<uint2>(float2(coordinate)) + 1u);
    const float2 limit = as_type<float2>(as_type<uint2>(float2(coordinate + 1u)) - 1u);
    float2 subpixel;
    uint2 bits = uint2(0);
    if (width == 0u) {
        /*
         * Evaluate the binary Pascal matrix directly for the table-free mode.
         */
        uint row = sample;
        row ^= row >> 16u;
        row ^= (row >> 8u) & 0x00ff00ffu;
        row ^= (row >> 4u) & 0x0f0f0f0fu;
        row ^= (row >> 2u) & 0x33333333u;
        row ^= (row >> 1u) & 0x55555555u;
        bits = reverse_bits(uint2(sample * 0x9e3779b9u, row * 0x85ebca6bu) + filterKey);
        subpixel = float2(bits >> 8u) * 0x1p-24f;
    } else {
        subpixel = sample == 0u ? float2(511.5f / 1022.f)
                                : film[PathFilmIndex(filterKey, sample, width)];
        subpixel.y = 1.0f - subpixel.y;
    }
    const float2 position = clamp(float2(coordinate) + subpixel, first, limit) / float2(dimensions);
    const float x = position.x;
    const float y = position.y;
    float3 offset = view.rightOrtho.xyz * mix(view.bounds.x, view.bounds.y, x) +
                    view.up.xyz * mix(view.bounds.w, view.bounds.z, y);
    if (view.rightOrtho.w > 0) {
        return {float4(view.eyeNear.xyz + offset, view.eyeNear.w), view.forwardFar};
    }
    float3 origin = view.eyeNear.xyz;
    float3 target = view.forwardFar.xyz * view.eyeNear.w + offset;
    if (view.rightOrtho.w < 0) {
        float2 square;
        if (width == 0u) {
            square = float2(PathPermute(bits.x ^ 0xb5297a4du) >> 8u,
                            PathPermute(bits.y ^ 0x1b56c4e9u) >> 8u) * 0x1p-23f - 1.0f;
        } else {
            square = film[256u * width + PathFilmIndex(lensKey, sample, width)] * 2.0f - 1.0f;
        }
        bool alongX = abs(square.x) >= abs(square.y);
        float2 axes = alongX ? square : square.yx;
        float slope = axes.x == 0 ? 0 : axes.y / axes.x;
        float angle = (alongX ? slope : 2.0f - slope) * 0.7853981634f;
        float radius = -view.rightOrtho.w * axes.x;
        float3 shift = radius * (cos(angle) * view.rightOrtho.xyz + sin(angle) * view.up.xyz);
        origin += shift;
        target -= shift * (view.eyeNear.w / view.curvature[4].w);
    }
    float3 direction = normalize(target);
    float cosine = dot(direction, view.forwardFar.xyz);
    return {float4(origin, view.eyeNear.w / cosine),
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

#if NXR_RENDER_PATH_BINDLESS
struct PathImage {
    texture2d<float, access::read> image;
};
#endif

struct PathAttributes {
    const device float4* rows;
#if NXR_RENDER_PATH_BINDLESS
    const device PathImage* images;
#endif
};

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
 * Read one half-float or RGBA8 texel. Decode only RGB before filtering, keeping coverage linear.
 */
float4 PathTexelColor(PathAttributes vertices, uint base, int2 pixel, int2 size, uint flags) {
    int x = PathTexel(pixel.x, size.x, flags & 3u);
    int y = PathTexel(pixel.y, size.y, (flags >> 2u) & 3u);
#if NXR_RENDER_PATH_BINDLESS
    float4 color = vertices.images[base].image.read(uint2(x, y));
    if ((flags & 64u) != 0u) return color;
#else
    uint index = uint(y * size.x + x);
    if ((flags & 64u) != 0u) {
        return float4(reinterpret_cast<const device half4*>(vertices.rows + base)[index]);
    }
    float4 color = float4(reinterpret_cast<const device uchar4*>(vertices.rows + base)[index]) / 255.0f;
#endif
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

/**
 * Interpolate the draw's selected UV set and sample at texel centers.
 */
float4 PathBaseMap(PathAttributes vertices, uint block, uint3 indices, float3 weights) {
    float4 header = vertices.rows[block];
    int2 size = int2(header.xy);
    uint uvBase = uint(header.z);
    uint flags = uint(header.w);
    float2 uv = vertices.rows[uvBase + indices.x].xy * weights.x +
              vertices.rows[uvBase + indices.y].xy * weights.y +
              vertices.rows[uvBase + indices.z].xy * weights.z;
    float u = dot(vertices.rows[block + 1u].xyz, float3(uv, 1));
    float v = dot(vertices.rows[block + 2u].xyz, float3(uv, 1));
    float2 st = float2(PathCoordinate(u, flags & 3u), PathCoordinate(v, (flags >> 2u) & 3u));
    float2 point = st * float2(size) - 0.5f;
#if NXR_RENDER_PATH_BINDLESS
    uint base = uint(vertices.rows[block + 1u].w);
#else
    uint base = block + 3u;
#endif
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

/**
 * Unmapped draws retain their normal vertex tint even in a mixed scene.
 */
float4 PathVertexColor(PathAttributes vertices, uint3 indices, float3 weights, uint colorBase, uint block) {
    float4 tint = float4(1);
    if (colorBase != 0u) {
        tint = vertices.rows[colorBase + indices.x] * weights.x +
               vertices.rows[colorBase + indices.y] * weights.y +
               vertices.rows[colorBase + indices.z] * weights.z;
    }
    if (NXR_RENDER_PATH_COLOR_MAP != 0 && block != 0u) {
        tint *= PathBaseMap(vertices, block, indices, weights);
    }
    return tint;
}

TraceHit PathIntersect(
    TraceRay ray,
    PathAttributes vertices,
    const device PathFace* faces,
    const device PathMaterial* materials,
    thread uint& rng,
    thread uint& rayFlags,
    PATH_ACCELERATION) {
#if NXR_RENDER_PATH_OPAQUE_DOUBLE_SIDED
    return PATH_QUERY(ray);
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
            if (NXR_RENDER_PATH_DISTANT != 0 || (!blend && cutoff <= 0)) {
                return hit;
            }
            float alpha = material.coverageFlagsModel.y *
                          PathVertexColor(vertices, face.verticesAndMaterial.xyz, PathBarycentric(hit), face.geometricBits.w,
                                          uint(material.transmissionIorThin.w)).a;
            if (alpha >= cutoff &&
                (!blend || alpha >= 1 || (alpha > 0 && PathRandom(rng) < alpha))) {
                return hit;
            }
            /*
             * Rejected alpha advances Transparent Depth, preserving the
             * preceding ray class even when a camera ray remains visible.
             */
            rayFlags += 512u;
        }
        // Move past either sign of zero even on GPUs that flush subnormal distances to zero.
        uint nearBits = as_type<uint>(max(ray.origin.w, hit.distance)) & 0x7fffffffu;
        ray.origin.w = as_type<float>(max(nearBits + 1u, 0x00800000u));
    }
    return {ray.direction.w, 0, 0, kPathMiss};
#endif
}

/**
 * Tangents are interpolated after deformation. When absent, derive the frame from
 * the selected UV plane and world edges. Degenerate UVs retain the smooth normal.
 */
float3 PathMappedNormal(PathAttributes vertices, uint extra, uint3 ids, float3 weights, float3 normal, bool front) {
    float4 maps = vertices.rows[extra];
    uint image = uint(maps.x);
    float4 frame = vertices.rows[extra + 1u];
    float4 texel = PathBaseMap(vertices, image, ids, weights);
    if (frame.z == 3.0f) {
        // Pull the UV gradient back through this deformed triangle.
        uint positions = uint(frame.y);
        uint channel = uint(vertices.rows[image].z);
        float3 p = vertices.rows[positions + ids.x].xyz;
        float3 e = vertices.rows[positions + ids.y].xyz - p;
        float3 rx = cross(vertices.rows[positions + ids.z].xyz - p, normal);
        float3 ry = cross(normal, e);
        float area = dot(rx, e);
        if (abs(area) <= 1e-20f) return normal;
        float2 uv = vertices.rows[channel + ids.x].xy;
        float2 slope = (texel.rg * 65280.0f + texel.ba * 255.0f - 32768.0f) * maps.w;
        float3 delta = rx * dot(vertices.rows[channel + ids.y].xy - uv, slope)
                     + ry * dot(vertices.rows[channel + ids.z].xy - uv, slope);
        float3 target = normalize(normal - delta * ((front ? 1.0f : -1.0f) / area));
        return normalize(mix(normal, target, maps.z));
    }
    float3 mapped = texel.xyz * 2.0f - 1.0f;
    bool flip = frame.z == 2.0f && !front;
    if (frame.z == 2.0f) mapped.z = mix(1.0f, mapped.z, saturate(maps.z));
    float3 result;
    if (frame.z == 1.0f) {
        result = vertices.rows[extra + 3u].xyz * mapped.x +
                 vertices.rows[extra + 4u].xyz * mapped.y +
                 vertices.rows[extra + 5u].xyz * mapped.z;
        if (!front) result = -result;
    } else {
        float3 basis = flip ? -normal : normal;
        uint base = uint(frame.x);
        float4 tangent = float4(0);
        if (base != 0u) {
            tangent = vertices.rows[base + ids.x] * weights.x + vertices.rows[base + ids.y] * weights.y +
                      vertices.rows[base + ids.z] * weights.z;
        }
        if (dot(tangent.xyz, tangent.xyz) < 1e-12f || tangent.w == 0.0f) {
            uint uv = uint(vertices.rows[image].z);
            float2 a = vertices.rows[uv + ids.x].xy;
            float2 b = vertices.rows[uv + ids.y].xy - a;
            float2 c = vertices.rows[uv + ids.z].xy - a;
            float det = b.x * c.y - c.x * b.y;
            if (abs(det) <= 1e-12f) return normal;
            uint start = uint(frame.y);
            float3 p = vertices.rows[start + ids.x].xyz;
            float3 e1 = vertices.rows[start + ids.y].xyz - p;
            float3 e2 = vertices.rows[start + ids.z].xyz - p;
            tangent.xyz = (c.y * e1 - b.y * e2) / det;
            float3 second = (b.x * e2 - c.x * e1) / det;
            tangent.w = dot(cross(basis, tangent.xyz), second) < 0.0f ? -1.0f : 1.0f;
        }
        float3 axis = tangent.xyz - normal * dot(normal, tangent.xyz);
        if (dot(axis, axis) <= 0.0f) return normal;
        axis = normalize(axis);
        float3 second = cross(basis, axis) * (tangent.w < 0.0f ? -1.0f : 1.0f);
        result = axis * (mapped.x * maps.z) + second * (mapped.y * maps.w) + basis * mapped.z;
        if (flip) result = -result;
    }
    float norm2 = dot(result, result);
    return norm2 > 0.0f && isfinite(norm2) ? result * rsqrt(norm2) : normal;
}

/**
 * RGB is emitted radiance. Alpha carries the area density for the reverse MIS weight.
 */
float4 PathEmission(PathAttributes vertices, uint extra, uint3 ids, float3 weights) {
    float4 light = vertices.rows[extra + 2u];
    if (light.w > 0.0f) {
        light.xyz *= PathBaseMap(vertices, uint(light.w), ids, weights).xyz;
    }
    return float4(light.xyz, vertices.rows[extra + 1u].w);
}

/**
 * @brief Evaluate the same boundary law for direct links and program inputs.
 */
float PathBoundary(float code, float cosine, bool exterior) {
    float blend = 1.0f;
    if (code > 0.0f) {
        float eta = exterior ? code : 1.0f / code;
        float projected = eta * eta - 1.0f + cosine * cosine;
        if (projected > 0.0f) {
            float refracted = sqrt(projected);
            float parallel = cosine * eta * eta;
            float rp = (parallel - refracted) / (parallel + refracted);
            float rs = (cosine - refracted) / (cosine + refracted);
            blend = 0.5f * (rp * rp + rs * rs);
        }
    } else {
        float exponent = -code - 1.0f;
        blend = exponent == 0.0f ? 0.0f : 1.0f - pow(cosine, exponent);
    }
    return blend;
}

/**
 * @brief Interpolation inputs shared by the mapped SVM weights at a hit.
 */
struct PathMaskInputs {
    PathAttributes vertices;
    uint3 indices;
    float3 bary;
};

/**
 * @brief Run the scalar instruction stream associated with one surface channel.
 * @param instructions First row in the current device buffer.
 * @param length Number of contiguous instructions.
 * @param travel Distance to the hit in world space.
 * @param incident Absolute cosine at the hit.
 * @param outside True for rays incident from outside.
 * @param history Ray flags and transparency count in X, diffuse, glossy and transmission in YZW.
 * @param camera Hit relative to the eye, with positive forward depth.
 * @param frame Unperturbed world-space vectors of the hit.
 * @param masks Spatial sampling inputs for weight instructions.
 * @return Color or broadcast scalar before optional interpolation.
 */
float3 PathEvaluateProgram(const device float4* instructions, uint length, float travel, float incident, bool outside, uint4 history, float4 camera, float4x3 frame, PathMaskInputs masks) {
    float lanes[16];
    float result = 0.0f;
    for (uint i = 0; i < min(512u, length); ++i) {
        const float4 row = instructions[i];
        const uint flags = uint(row.x);
        const uint operation = flags & 63u;
        const float x = (flags & 64u) ? lanes[uint(row.y)] : row.y;
        const float y = (flags & 128u) ? lanes[uint(row.z)] : row.z;
        const float z = (flags & 256u) ? lanes[uint(row.w)] : row.w;
        if (operation <= 3u) {
            result = x;
            if (travel < 3.402823466e38f) {
                float radius2 = travel * travel;
                result *= operation == 1u ? 1.0f : (operation == 2u ? travel : radius2);
                if (y > 0.0f) result *= radius2 / (y + radius2);
            }
        } else {
            switch (operation) {
                case 4: result = x + y; break;
                case 5: result = x - y; break;
                case 6: result = x * y; break;
                case 7: result = y != 0.0f ? x / y : 0.0f; break;
                case 8: result = min(x, y); break;
                case 9: result = max(x, y); break;
                case 10: result = abs(x); break;
                case 11: result = sqrt(max(0.0f, x)); break;
                case 12: result = x < y; break;
                case 13: result = x > y; break;
                case 51: result = PathBoundary(x, y, outside); break;
                case 14: result = PathBoundary(x, incident, outside); break;
                case 15: result = x * y + z; break;
                case 16: {
                    if (y == 0.0f) result = 1.0f;
                    else if (x == 0.0f || (x < 0.0f && y != trunc(y))) result = 0.0f;
                    else {
                        result = pow(abs(x), y);
                        if (x < 0.0f && fmod(y, 2.0f) != 0.0f) result = -result;
                    }
                    break;
                }
                case 17: result = x > 0 && y > 0 && y != 1 ? log(x) / log(y) : 0.0f; break;
                case 18: result = x > 0 ? rsqrt(x) : 0.0f; break;
                case 19: result = exp(x); break;
                case 20: result = sign(x); break;
                case 21: result = x == y || abs(x - y) <= max(z, 1.192092896e-7f); break;
                case 22:
                case 23: {
                    float overlap = max(0.0f, z - abs(x - y));
                    float unit = z > 0 ? overlap / z : 0.0f;
                    float delta = unit * unit * overlap / 6.0f;
                    result = operation == 22 ? min(x, y) - delta : max(x, y) + delta;
                    break;
                }
                case 24: result = floor(x + 0.5f); break;
                case 25: result = floor(x); break;
                case 26: result = ceil(x); break;
                case 27: result = trunc(x); break;
                case 28: result = fract(x); break;
                case 29: result = y == 0 ? 0.0f : fmod(x, y); break;
                case 30: result = y == 0 ? 0.0f : x - floor(x / y) * y; break;
                case 31: result = y == z ? z : x - floor((x - z) / (y - z)) * (y - z); break;
                case 32: result = y == 0 ? 0.0f : floor(x / y) * y; break;
                case 33: {
                    float period = y * 2.0f;
                    result = y == 0 ? 0.0f : abs(fract((x - y) / period) * period - y);
                    break;
                }
                case 34: result = sin(x); break;
                case 35: result = cos(x); break;
                case 36: result = tan(x); break;
                case 37: result = asin(clamp(x, -1.0f, 1.0f)); break;
                case 38: result = acos(clamp(x, -1.0f, 1.0f)); break;
                case 39: result = atan(x); break;
                case 40: result = x == 0 && y == 0 ? 0.0f : atan2(x, y); break;
                case 41: result = sinh(x); break;
                case 42: result = cosh(x); break;
                case 43: result = tanh(x); break;
                case 44: result = x * 0.01745329252f; break;
                case 45: result = x * 57.29577951f; break;
                case 46: return float3(x,y,z);
                case 47: {
                    const uint socket = uint(x);
                    if (socket < 8u) result = float((history.x >> socket) & 1u);
                    else if (socket == 8u) result = travel;
                    else if (socket == 9u) result = float(history.y + history.z + history.w +
                                                          uint((history.x & 258u) != 0u));
                    else if (socket == 10u) result = float(history.y);
                    else if (socket == 11u) result = float(history.z);
                    else if (socket == 12u) result = float(history.x >> 9u);
                    else if (socket == 13u) result = float(history.w);
                    else result = 0.0f;
                    break;
                }
                case 50: {
                    uint field = uint(x);
                    if (field < 12u) {
                        result = frame[field / 3u][field % 3u];
                    } else if (field == 12u) {
                        result = float(!outside);
                    } else if (field < 15u) {
                        result = masks.bary[field - 13u];
                    } else if (field == 15u) {
                        result = 0.0f;
                        if (y == 0.0f) break;
                        const device float4* points = masks.vertices.rows + uint(z);
                        const float3 a = points[masks.indices.x].xyz;
                        const float3 ab = points[masks.indices.y].xyz - a;
                        const float3 ac = points[masks.indices.z].xyz - a;
                        const float3 bc = ac - ab;
                        const float3 sides(dot(bc,bc),dot(ac,ac),dot(ab,ab));
                        const float3 h = masks.bary * masks.bary / max(sides, float3(1e-30f));
                        const float3 area = cross(ab,ac);
                        result = 2.0f * sqrt(dot(area,area) * min(h.x, min(h.y,h.z)));
                        if (y == 2.0f) {
                            const float3 n = frame[2];
                            const float3 seed = n.x == n.y && n.x == n.z ? float3(-1,1,1) : float3(1);
                            const float3 u = normalize(cross(seed,n));
                            const float2 facing(dot(u,frame[3]), dot(cross(n,u),frame[3]));
                            const float2 projected = sqrt(saturate(1.0f - facing*facing));
                            result /= max(0.5f * camera.w * (projected.x + projected.y), 1e-30f);
                        }
                    } else if (field == 20u) {
                        result = masks.vertices.rows[uint(y) + masks.indices.x].w;
                    } else {
                        const device float4* plane = masks.vertices.rows + uint(y);
                        float4 attr = plane[masks.indices.x] * masks.bary.x +
                                      plane[masks.indices.y] * masks.bary.y +
                                      plane[masks.indices.z] * masks.bary.z;
                        if (field > 20u) {
                            result = attr[field - 21u];
                        } else if (field == 19u) {
                            result = attr.w;
                        } else {
                            float3 side = cross(attr.xyz, frame[1]);
                            float squared = dot(side, side);
                            result = squared > 0 ? cross(frame[1], side * rsqrt(squared))[field - 16u] : 0.0f;
                        }
                    }
                    break;
                }
                case 49: {
                    float radius = sqrt(dot(camera.xyz, camera.xyz));
                    result = x < 3 ? camera[min(uint(x), 2u)] / max(radius, 1e-30f)
                                   : (x == 3 ? camera.z : radius);
                    break;
                }
#if NXR_RENDER_PATH_CLOSURES
                case 48: result = PathBaseMap(masks.vertices, uint(x), masks.indices, masks.bary).r; break;
#endif
                default: return float3(0.0f);
            }
        }
        if (flags & 512u) result = saturate(result);
        lanes[flags >> 10u] = result;
    }
    return float3(result);
}

/**
 * @brief Evaluate a compiled ray response at a ray hit.
 * @param term Three rows from the material extension.
 * @param normal Surface normal in world space.
 * @param outgoing Direction to the preceding vertex.
 * @param exterior Whether the ray entered the surface from the front.
 * @param lengthToHit Travel from the previous path vertex.
 * @param history Light Path state at this hit.
 * @param camera The same hit in the camera frame.
 * @param frame Geometry sockets before any normal perturbation.
 * @param sample Mesh attribute addresses and triangle weights.
 * @return Multiplier in scene-linear space.
 */
float3 PathRayGain(const device float4* term, float3 normal, float3 outgoing, bool exterior,
                   float lengthToHit, uint4 history, float4 camera, float4x3 frame, PathMaskInputs sample) {
    float4 axis = term[0];
    if (axis.w == 0.0f) {
        return float3(1.0f);
    }
    float4 start = term[1];
    if (axis.w == -0.5f || axis.w == -0.25f) {
        // Falloff is applied at both emitter samples and camera or continuation hits.
        float power = axis.z;
        if (axis.w == -0.25f) {
            const float3 output = PathEvaluateProgram(term + uint(axis.x), uint(axis.y), lengthToHit,
                                        abs(dot(normal, outgoing)), exterior, history, camera, frame, sample);
            if (start.w == 0.0f) return output;
            power = output.x;
        } else if (lengthToHit < 3.402823466e38f) {
            float r2 = lengthToHit * lengthToHit;
            power *= axis.x == 2.0f ? r2 : (axis.x == 1.0f ? lengthToHit : 1.0f);
            if (axis.y > 0.0f) {
                power *= r2 / (axis.y + r2);
            }
        }
        if (start.w == 0.0f) {
            return float3(power);
        }
        return mix(start.xyz, term[2].xyz, start.w > 0.0f ? saturate(power) : power);
    }
    float cosine = abs(dot(outgoing, start.w != 0.0f ? axis.xyz : normal));
    float blend = PathBoundary(axis.w, cosine, exterior);
    return mix(start.xyz, term[2].xyz, blend);
}

/**
 * @brief Recover the interpolated tangent after normal and bump mapping.
 * @param vertices Captured attribute and texture storage.
 * @param extra Optional surface extension.
 * @param indices Triangle vertex IDs.
 * @param weights Barycentric coordinates at the hit.
 * @param normal Oriented shading normal.
 * @return A unit tangent and its signed GGX control, or zero for circular lobes.
 */
float4 PathBrush(PathAttributes vertices, uint extra, uint3 indices, float3 weights, float3 normal) {
    const uint address = uint(vertices.rows[extra + 3].w);
    if (!address) return float4(0);
    float4 state = vertices.rows[address];
    uint3 ids = indices + uint(state.x);
    float3 t = weights.x * vertices.rows[ids.x].xyz + weights.y * vertices.rows[ids.y].xyz +
               weights.z * vertices.rows[ids.z].xyz;
    if (state.w > 0) {
        const float3 sample = PathBaseMap(vertices, uint(state.w), indices, weights).xyz;
        state.y *= saturate(sample.z);
        const float2 axis = 2 * sample.xy - 1;
        if (dot(axis,axis) > 0) state.z += atan2(axis.y,axis.x);
    }
    t -= normal * dot(normal,t);
    if (dot(t,t) <= 1e-20f) {
        t = cross(abs(normal.z) < 0.99f ? float3(0,0,1) : float3(1,0,0),normal);
    }
    t = normalize(t);
    float c;
    float s = sincos(state.z, c);
    return float4(c * t + s * cross(normal,t), state.y);
}

PathSurface PathReadSurface(
    TraceRay ray,
    TraceHit hit,
    PathAttributes vertices,
    const device PathFace* faces,
    PathMaterial material,
    uint4 history, float4 camera) {
    PathFace face = faces[hit.primitiveIndex];
    uint3 indices = face.verticesAndMaterial.xyz;
    float3 weights = PathBarycentric(hit);
    float3 geometric = as_type<float4>(face.geometricBits).xyz;
    bool front = dot(ray.direction.xyz, geometric) < 0;
    geometric = front ? geometric : -geometric;
    float3 normal = geometric;
    if ((uint(material.coverageFlagsModel.z) & 4u) == 0) {
        float3 interpolated = vertices.rows[indices.x].xyz * weights.x +
                              vertices.rows[indices.y].xyz * weights.y +
                              vertices.rows[indices.z].xyz * weights.z;
        float norm2 = dot(interpolated, interpolated);
        if (norm2 > 0 && isfinite(norm2)) {
            float3 candidate = (front ? interpolated : -interpolated) * rsqrt(norm2);
            if (dot(candidate, geometric) > 0 && dot(candidate, ray.direction.xyz) < 0) {
                normal = candidate;
            }
        }
    }
    const float4x3 rawHit(ray.origin.xyz + ray.direction.xyz * hit.distance, normal, geometric, -ray.direction.xyz);
    float4 brush = float4(0);
    float4 bump = float4(0, 0, 0, -1);
    float4 emission = float4(0);
    float2 gains = float2(1.0f);
    uint extra = uint(material.absorption.w);
    if (NXR_RENDER_PATH_COLOR_MAP != 0 && extra != 0u) {
        float4 maps = vertices.rows[extra];
        if (maps.x != 0.0f) {
            float3 smooth = normal;
            normal = PathMappedNormal(vertices, extra, indices, weights, normal, front);
            if (!(dot(normal, geometric) > 0.0f && dot(normal, ray.direction.xyz) < 0.0f)) {
                normal = geometric;
            }
            float c = dot(smooth, normal);
            if (vertices.rows[extra + 1u].z >= 2.0f && c < 1.0f) {
                bump = float4(smooth, saturate(0.125f * (1.0f / max(c*c, 1e-20f) - 1.0f)));
            }
        }
        if (maps.y < 0.0f) {
            gains = PathBaseMap(vertices, uint(-maps.y), indices, weights).gb;
        } else if (maps.y > 0.0f) {
            material.specularMetalness.xyz *= PathBaseMap(vertices, uint(maps.y), indices, weights).r;
        }
        brush = PathBrush(vertices, extra, indices, weights, normal);
        emission = PathEmission(vertices, extra, indices, weights);
        if ((uint(material.coverageFlagsModel.z) & 16u) != 0u) {
            const device float4* terms = vertices.rows + extra + 6u;
            const PathMaskInputs sample = {vertices, indices, weights};
            float3 view = -ray.direction.xyz;
            // Only camera rays have a near-plane offset. Intersection retries work on a copy.
            float travel = max(0.0f, hit.distance - ray.origin.w);
            material.colorRoughness.xyz *= PathRayGain(terms, normal, view, front, travel, history, camera, rawHit, sample);
            emission.xyz *= PathRayGain(terms + 3u, normal, view, front, travel, history, camera, rawHit, sample);
            gains.x *= PathRayGain(terms + 6u, normal, view, front, travel, history, camera, rawHit, sample).x;
            gains.y *= PathRayGain(terms + 9u, normal, view, front, travel, history, camera, rawHit, sample).x;
        }
        /*
         * Only metalness and cone parameters saturate. Apply the lower bound
         * to the complete exterior IOR before taking its back-face reciprocal.
         */
        const float kind = material.coverageFlagsModel.w;
        material.colorRoughness.w = clamp(material.colorRoughness.w * gains.x, kind >= 6 ? 0.0f : 0.015f, 1.0f);
        if (kind == 6 || kind == 7) {
            material.transmissionIorThin.y = max(1e-5f, material.transmissionIorThin.y * gains.y);
        } else {
            material.specularMetalness.w = saturate(material.specularMetalness.w * gains.y);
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
        material.specularMetalness = float4(core, fade, 2.0f * sine * sine, 0.0f);
    }
    return {
        ray.origin.xyz + hit.distance * ray.direction.xyz,
        normal,
        geometric,
        max(material.colorRoughness.xyz * PathVertexColor(vertices, indices, weights, face.geometricBits.w,
                                                           uint(material.transmissionIorThin.w)).xyz, 0.0f),
        material.specularMetalness.xyz,
        material.colorRoughness.w,
        (NXR_RENDER_PATH_DIFFUSE || NXR_RENDER_PATH_BASE_DIELECTRIC) ? 0.0f : material.specularMetalness.w,
        NXR_RENDER_PATH_BASE_DIELECTRIC ? 2u : uint(material.coverageFlagsModel.w),
        NXR_RENDER_PATH_BASE_DIELECTRIC ? float3(0) : material.absorption.xyz,
        NXR_RENDER_PATH_BASE_DIELECTRIC ? 0.0f : material.transmissionIorThin.x,
        material.transmissionIorThin.y,
        material.transmissionIorThin.z > 0,
        material.transmissionIorThin.z < 0,
        front,
        float3(1),
        emission, uint(material.coverageFlagsModel.z) >> 5u, float4(1), float4(0, 0, 0, 1), brush, bump
    };
}

// In a 16- or 32-wide slice, keep both taps in range even at the final grid point.
float PathEnergyPlane(constant PathView& view, uint base, uint side, float2 uv) {
    float2 p = saturate(uv) * float(side - 1u);
    uint2 cell = min(uint2(p), uint2(side - 2u));
    float2 d = p - float2(cell);
    uint i = base + cell.y * side + cell.x;
    return mix(mix(view.ggx[i], view.ggx[i+1], d.x),
               mix(view.ggx[i+side], view.ggx[i+side+1], d.x), d.y);
}

float PathEnergyVolume(constant PathView& view, uint base, float2 uv, float z) {
    float p = saturate(z) * 15.0f;
    uint layer = min(uint(p), 14u);
    uint i = base + layer * 256u;
    return mix(PathEnergyPlane(view, i, 16u, uv),
               PathEnergyPlane(view, i+256u, 16u, uv), p - float(layer));
}

float3 PathRecovery(float3 mean, float energy, float average) {
    float3 f = saturate(mean);
    return 1.0f + (1.0f / max(energy, 1e-6f) - 1.0f) * f * average / (1.0f - f * (1.0f - average));
}

/**
 * @brief Unpolarized metal reflectance from a complex refractive index.
 * @param mu Incident half-angle cosine.
 * @param n Real refractive indices.
 * @param k Extinction coefficients.
 * @return Reflected power for each wavelength band.
 */
float3 PathConductor(float mu, float3 n, float3 k) {
    float m2 = mu * mu;
    float sin2 = 1.0f - m2;
    float3 re = n*n - k*k - sin2;
    float3 im = 2.0f*n*k;
    float3 norm = sqrt(re*re + im*im);
    float3 crossTerm = mu * sqrt(max(2.0f*(norm+re), 0.0f));
    float3 sum = norm + m2;
    float3 base = m2*norm + sin2*sin2;
    float3 s = (sum-crossTerm) / max(sum+crossTerm, 1e-30f);
    return s * base / max(base + sin2*crossTerm, 1e-30f);
}

// Prepare only once, before direct lighting and continuation sample the same closure.
float2 PathSlopeWidths(float alpha, float stretch) {
    if (stretch > 0) return saturate(float2(alpha * stretch, alpha / stretch));
    return float2(mix(alpha, 1.0f, stretch * stretch), alpha);
}

void PathPrepareGgx(constant PathView& view, thread PathSurface& s, float cosine) {
    uint kind = s.scattering & 3u;
    bool multi = (s.scattering & 4u) == 0u;
    if (kind == 0u && s.metalness == 0.0f) return;
    float2 uv = float2(s.roughness, cosine);
    if (s.brush.w > 0.0f) {
        const float2 alpha = PathSlopeWidths(uv.x * uv.x, s.brush.w);
        uv.x = sqrt(sqrt(alpha.x * alpha.y));
    }
    float amplitude = (s.ior - 1.0f) / (s.ior + 1.0f);
    if (kind == 3u) {
        if (multi) {
            float z = sqrt(abs(amplitude));
            float e = PathEnergyVolume(view, s.front ? 1056u : 9504u, uv, z);
            float avg = PathEnergyPlane(view, s.front ? 5152u : 13600u, 16u, float2(uv.x, z));
            s.glossScale = PathRecovery(s.color, e, avg);
        }
        return;
    }
    float e = 1.0f, avg = 1.0f;
    if (multi) {
        e = PathEnergyPlane(view, 0u, 32u, uv);
        float p = uv.x * 31.0f;
        uint i = min(uint(p), 30u);
        avg = mix(view.ggx[1024u+i], view.ggx[1025u+i], p - float(i));
    }
    if (kind == 1u) {
        s.glossScale = PathRecovery(s.color, e, avg);
        return;
    }
    if ((s.scattering >> 3u) == 65535u) {
        s.edge = float4(s.absorption, 0);
        s.absorption = float3(0);
        if (multi) {
            constexpr float a = 6.0f / 7.0f;
            constexpr float p = a*a*a*a*a;
            float3 edge = PathConductor(1.0f/7.0f, s.specular, s.edge.xyz);
            float3 b = (mix(s.color, float3(1), p) - edge) * (7.0f / (a*p));
            s.glossScale = PathRecovery(saturate(s.color + (1-s.color)/21.0f - b/126.0f), e, avg);
        }
        return;
    }
    if (s.metalness > 0.0f) {
        float3 c = saturate(s.color);
        if (kind == 2u) {
            constexpr float g = 6.0f / 7.0f;
            constexpr float w = g*g*g*g*g;
            s.edge.xyz = mix(c, float3(1), w) * (7.0f / (w*g)) * (1.0f - saturate(s.specular));
        }
        float3 gain = PathRecovery(c + (1.0f-c)/21.0f - s.edge.xyz/126.0f, e, avg);
        s.glossScale = kind == 0u ? mix(float3(1), gain, s.metalness) : gain;
    }
    if (kind != 2u) return;
    float power = amplitude * amplitude * (float(s.scattering >> 3u) / 32767.0f);
    s.specular = saturate(s.specular * power);
    if (s.metalness == 1.0f || power == 0.0f) return;
    float f0 = min(power, 0.99f);
    float root = sqrt(f0);
    float eta = (1.0f + root) / (1.0f - root);
    s.edge.w = eta;
    float mean = (eta - 1.0f) / (4.08567f + 1.00071f*eta);
    float fraction = saturate((mean-f0)/(1.0f-f0));
    s.dielectric.xyz = PathRecovery(mix(s.specular, float3(1), fraction), e, avg);
    float factor = PathEnergyVolume(view, 5408u, uv, sqrt(root));
    float3 albedo = mix(s.specular, float3(1), factor) * e * s.dielectric.xyz;
    s.dielectric.w = saturate(1.0f - max(albedo.r, max(albedo.g, albedo.b)));
}

float PathFresnel(float cosine, float eta, bool thinWalled);

/*
 * Match the sampling probabilities to the diffuse, base GGX and coat mixture.
 * A transmitting surface uses the same lanes for its actual extinction coefficient.
 */
float3 PathLobeWeights(PathSurface surface) {
    if (NXR_RENDER_PATH_DIFFUSE != 0 || surface.model != 2) {
        return float3(1, 0, 0);
    }
    float3 luminance = float3(0.2126f, 0.7152f, 0.0722f);
    float diffuse = dot((1 - surface.metalness) * surface.color, luminance);
    float gloss = 2 * dot(mix(surface.specular, surface.color, surface.metalness), luminance);
    float coat = surface.transmission == 0 ? 0.15f * surface.absorption.x : 0.0f;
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

// Graph widths have constant geometric mean. The imported convention
// instead interpolates only the tangent width toward a unit slope.
float3 PathBaseGgx(PathSurface s, float3 v, float3 l, float3 h, float nv, float nl) {
    if (s.brush.w == 0.0f) return PathGgx(s.roughness, nv, nl, s.normal, h);
    const float2 width = PathSlopeWidths(s.roughness * s.roughness, s.brush.w);
    const float3 t = s.brush.xyz;
    const float3 b = cross(s.normal,t);
    const float3 localH = float3(dot(h,t) / width.x, dot(h,b) / width.y, dot(h,s.normal));
    const float q = dot(localH, localH);
    const float d = 1.0f / (kPathPi * width.x * width.y * q * q);
    const float2 viewSlope = width * float2(dot(v,t),dot(v,b));
    const float2 lightSlope = width * float2(dot(l,t),dot(l,b));
    const float sv = sqrt(dot(viewSlope,viewSlope) + nv * nv);
    const float sl = sqrt(dot(lightSlope,lightSlope) + nl * nl);
    return float3(d, 0.5f / (nl * sv + nv * sl), 0.5f * d / (nv + sv));
}

// Energy-preserving rough diffuse for an opaque base layer. Evaluate the two
// directional albedos together and keep the output in reflectance units.
float3 PathDiffuseReflectance(float3 reflectance, float sigma, float2 cosines, float viewLight) {
    float2 c = saturate(cosines);
    float2 s = sqrt((1.0f - c) * (1.0f + c));
    // (1 - s^3) / c = c * (1 + s^2 / (1 + s)), also valid at c = 0.
    float2 g = s * (acos(c) - c * s + (2.0f / 3.0f) * (c * (1.0f + s*s / (1.0f + s)) - 1.0f));
    float peak = kPathPi * 0.5f - 2.0f / 3.0f;
    float mean = (2.0f * kPathPi - 5.6f) / 3.0f;
    float amplitude = 1.0f / (kPathPi + sigma * peak);
    float projected = viewLight - cosines.x * cosines.y;
    if (projected > 0.0f) {
        projected /= max(cosines.x, cosines.y);
    }
    float single = kPathPi * amplitude * (1.0f + sigma * projected);
    // Cancel the common roughness factor before division at the smooth limit.
    float lost = sigma * amplitude * (peak - mean);
    float2 residual = max(peak - g, 0.0f) / (peak - mean);
    float3 a = saturate(reflectance);
    float bounce = lost * (1.0f - lost) * residual.x * residual.y;
    return reflectance * (single + bounce * a * a / (1.0f - a * lost));
}

float3 PathEvaluateReflection(PathSurface surface, float3 view, float3 light, thread float& pdf) {
    pdf = 0;
    float nv = dot(surface.normal, view);
    float nl = dot(surface.normal, light);
    if (nv <= 0 || nl <= 0 || dot(surface.geometric, light) <= 0) {
        return float3(0);
    }
    // Mask the diffuse response only. Sampling still uses the perturbed cosine.
    float visibility = 1.0f;
    if (surface.bump.w >= 0.0f) {
        float c = dot(surface.bump.xyz, light);
        visibility = c > 1e-6f ? 2.0f*c / (c + sqrt(mix(c*c, 1.0f, surface.bump.w))) : 0.0f;
    }
    float diffusePdf = nl / kPathPi;
    float3 baseColor = surface.color;
    if (!NXR_RENDER_PATH_DIFFUSE && surface.transmission == 0.0f && surface.absorption.z > 0.0f) {
        baseColor = PathDiffuseReflectance(baseColor, surface.absorption.z, float2(nv, nl), dot(view, light));
    }
    if (NXR_RENDER_PATH_DIFFUSE != 0 || surface.model != 2) {
        pdf = diffusePdf;
        return baseColor * (diffusePdf * visibility);
    }
    float3 halfVector = normalize(view + light);
    float vh = clamp(dot(view, halfVector), 0.0f, 1.0f);
    float grazing = 1 - vh;
    float grazing2 = grazing * grazing;
    float3 f0 = mix(surface.specular, surface.color, surface.metalness);
    float3 fresnel = f0 + (1 - f0) * (grazing2 * grazing2 * grazing);
    float3 terms = PathBaseGgx(surface, view, light, halfVector, nv, nl);
    float3 weights = PathLobeWeights(surface);
    pdf = weights.x * diffusePdf + weights.y * terms.z;
    float grazingView = (1 - min(nv, 1.0f)) * (1 - surface.roughness * surface.roughness);
    float grazingView2 = grazingView * grazingView;
    float3 layer = (1 - surface.specular) * (1 - grazingView2 * grazingView2 * grazingView);
    float3 reflection = surface.glossScale * fresnel;
    uint kind = surface.scattering & 3u;
    if (kind == 1u) {
        reflection = surface.color * surface.glossScale;
    } else if ((surface.scattering >> 3u) == 65535u) {
        reflection = surface.glossScale * PathConductor(vh, surface.specular, surface.edge.xyz);
    } else if (kind == 2u) {
        float w = grazing2 * grazing2 * grazing;
        float3 metal = mix(surface.color, float3(1), w) - surface.edge.xyz * (vh * w * grazing);
        float eta = surface.edge.w;
        float3 spec = float3(0);
        if (eta > 1.0f) {
            float a = (eta-1)/(eta+1);
            float t = saturate((PathFresnel(vh, eta, false) - a*a)/(1-a*a));
            spec = mix(surface.specular, float3(1), t) * surface.dielectric.xyz;
        }
        reflection = mix(spec, metal * surface.glossScale, surface.metalness);
        layer = float3(surface.dielectric.w);
    }
    float3 diffuse = visibility * (1 - surface.metalness) * layer * baseColor / kPathPi;
    float3 response = (diffuse + reflection * terms.x * terms.y) * nl;
    if (weights.z > 0) {
        /*
         * The outer interface reflects part of the light before it reaches the base.
         * Both lobes contribute to the density used for environment MIS.
         */
        float3 coat = PathGgx(surface.absorption.y, nv, nl, surface.normal, halfVector);
        float strength = surface.absorption.x * (0.04f + 0.96f * grazing2 * grazing2 * grazing);
        pdf += weights.z * coat.z;
        response = response * (1 - strength) + strength * coat.x * coat.y * nl;
    }
    return response;
}

float3 PathVisibleMicrofacet(
    PathSurface surface, float3 view, float3 tangent, float3 bitangent, float2 disk) {
    float3 n = surface.normal;
    if (surface.brush.w != 0.0f) {
        tangent = surface.brush.xyz;
        bitangent = cross(n,tangent);
    }
    const float2 widths = PathSlopeWidths(surface.roughness * surface.roughness, surface.brush.w);
    float3 stretched = normalize(
        float3(widths * float2(dot(view,tangent), dot(view,bitangent)), dot(view,n)));
    float radial2 = dot(stretched.xy, stretched.xy);
    float3 first = radial2 > 0
        ? float3(-stretched.y, stretched.x, 0) * rsqrt(radial2)
        : float3(1, 0, 0);
    float3 second = cross(stretched, first);
    disk.y = mix(sqrt(max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
    float3 projected = disk.x * first + disk.y * second +
                       sqrt(max(0.0f, 1 - dot(disk, disk))) * stretched;
    float3 microfacet = normalize(float3(widths * projected.xy, max(0.0f, projected.z)));
    return tangent * microfacet.x + bitangent * microfacet.y + n * microfacet.z;
}

float3 PathSampleReflection(PathSurface surface, float3 view, float3 variates, thread bool& diffuse) {
    float selector = variates.x;
    float azimuth = 2 * kPathPi * variates.y;
    float elevation = variates.z;
    float2 disk = float2(cos(azimuth), sin(azimuth)) * sqrt(elevation);
    if (surface.model == 8u || surface.model == 9u) {
        diffuse = surface.model == 8u;
        float3 center = diffuse ? surface.normal : reflect(-view, surface.normal);
        float3 seed = abs(center.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
        float3 x = normalize(cross(seed, center));
        float height = elevation * surface.specular.z;
        float radius = sqrt(height * (2.0f - height));
        float3 ray = center * (1.0f - height) +
                  (x * cos(azimuth) + cross(center, x) * sin(azimuth)) * radius;
        return dot(ray, surface.normal) > 0 && dot(ray, surface.geometric) > 0 ? ray : float3(0.0f);
    }
    const bool sheet = surface.model == 5u;
    float3 n = sheet ? -surface.normal : surface.normal;
    float3 axis = abs(n.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 tangent = normalize(cross(axis, n));
    float3 bitangent = cross(n, tangent);
    float3 weights = PathLobeWeights(surface);
    diffuse = selector < weights.x;
    if (diffuse) {
        float3 wo = tangent * disk.x + bitangent * disk.y + n * sqrt(1 - elevation);
        return sheet && dot(surface.geometric, wo) >= 0 ? float3(0) : wo;
    }
    if (weights.z > 0 && selector >= weights.x + weights.y) {
        surface.roughness = surface.absorption.y;
        surface.brush.w = 0.0f;
    }
    return reflect(-view, PathVisibleMicrofacet(surface, view, tangent, bitangent, disk));
}

float PathRelativeIor(PathSurface surface) {
    return surface.front || surface.thinWalled ? surface.ior : 1 / surface.ior;
}

/*
 * A Gaussian slope projected onto the viewing direction has a linear weight.
 * Draw a Gaussian or a positive Rayleigh slope and reject the occluded part.
 * Keep the retry sequence private to the scattering event.
 */
float3 PathBeckmannNormal(float3 n, float3 v, float width, float3 u) {
    float mu = saturate(dot(n, v));
    float3 projected = v - mu * n;
    float lateral = length(projected);
    float3 axis = abs(n.z) < 0.99f ? float3(0,0,1) : float3(1,0,0);
    float3 t = lateral > 1e-6f ? projected / lateral : normalize(cross(axis, n));
    float gain = width * lateral;
    float mass = mu + gain * 0.28209479177f;
    uint rng = uint(u.y * 16777216) ^ (uint(u.z * 16777216) << 8u);
    for (uint trial = 0u; trial < 16u; ++trial) {
        float pick = mass * u.x;
        float radius = sqrt(-log(max(1.0f-u.z, 1e-8f)));
        float c;
        float y = radius * sincos(2 * kPathPi * u.y, c);
        float x = radius * c;
        if (pick >= mu && mass > mu) {
            x = sqrt(-log(max((pick-mu)/(mass-mu), 1e-8f)));
        } else if (pick > mu + gain*x) {
            u.x = PathRandom(rng);
            u.y = PathRandom(rng);
            u.z = PathRandom(rng);
            continue;
        }
        return normalize(n + width * (x*t + y*cross(n,t)));
    }
    return float3(0);
}

float PathGaussianLambda(float a2, float cosine) {
    float q = a2 * max(0.0f, 1.0f/(cosine*cosine)-1.0f);
    if (q < 0.39f) return 0.0f;
    float t = rsqrt(q);
    return (1.0f + t*(0.396f*t-1.259f))/(t*(3.535f+2.181f*t));
}

bool PathRoughDielectric(PathSurface surface) {
    if (surface.model >= 6u) {
        float alpha = surface.roughness*surface.roughness;
        return abs(PathRelativeIor(surface)-1.0f) >= 1e-4f && alpha*alpha > 2e-10f;
    }
    return surface.ior > 1 && (surface.roughness > 0.015f || surface.brush.w != 0);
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
    return (surface.thinWalled || surface.tintInterface) ? surface.color : sqrt(surface.color);
}

float3 PathEvaluateDielectric(
    PathSurface surface, float3 view, float3 outgoing, thread float& pdf) {
    pdf = 0;
    float3 normal = surface.normal;
    float nv = dot(normal, view);
    float nl = dot(normal, outgoing);
    if (nv <= 0 || (surface.model >= 6u ? nl >= 0 : nl * dot(surface.geometric, outgoing) <= 0)) {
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
    if (surface.model < 6u && (vh <= 0 || (refracted ? lh >= 0 : lh <= 0))) {
        return float3(0);
    }
    float cosine = abs(nl);
    /*
     * Pure refraction samples only the opposite hemisphere. The half-vector
     * Jacobian converts both the visible density and the transmitted value.
     */
    if (surface.model >= 6u) {
        if (reflected || 1.0f-vh*vh >= eta*eta) return float3(0);
        float change = abs(vh * lh) * eta * eta / norm2;
        if (surface.model == 7u) {
            float slope = surface.roughness*surface.roughness;
            float a2 = slope*slope;
            float3 lateral = cross(normal, halfVector);
            float sin2 = dot(lateral, lateral);
            float cos2 = max(1.0f-sin2, 1e-12f);
            float density = exp(-sin2/(a2*cos2))/(kPathPi*a2*cos2*cos2);
            float inMask = 1.0f + PathGaussianLambda(a2,nv);
            float common = density * change / nv;
            pdf = common/inMask;
            return surface.color * (common/(inMask+PathGaussianLambda(a2,cosine)));
        }
        float3 ggx = PathBaseGgx(surface, view, visible, halfVector, nv, cosine);
        pdf = 4.0f * change * ggx.z;
        return surface.color * (4.0f * change * ggx.x * ggx.y * cosine);
    }
    float3 terms = PathBaseGgx(surface, view, visible, halfVector, nv, cosine);
    float fresnel = PathFresnel(vh, eta, surface.thinWalled);
    bool glass = (surface.scattering & 3u) == 3u;
    float3 response = (glass ? surface.glossScale : float3(1)) * (terms.x * terms.y * cosine);
    if (reflected) {
        pdf = fresnel * terms.z;
        return (surface.tintInterface ? surface.color : float3(1)) * (fresnel * response);
    }
    if (fresnel == 1) {
        return float3(0);
    }
    float conversion = 1;
    float radianceScale = 1;
    if (refracted) {
        float denominator = lh + vh / eta;
        conversion = 4 * vh * (-lh / max(denominator * denominator, 1e-20f));
        radianceScale = glass ? 1.0f : 1 / (eta * eta);
    }
    pdf = (1 - fresnel) * terms.z * conversion;
    return (1 - fresnel) * PathDielectricTint(surface) * (response * conversion * radianceScale);
}

float3 PathEvaluate(PathSurface surface, float3 view, float3 outgoing, thread float& pdf) {
    /*
     * Thin diffuse transmission uses solid angle on the far hemisphere.
     * It remains available in pipelines that omit dielectric refraction.
     */
    if (surface.model == 8u || surface.model == 9u) {
        pdf = 0.0f;
        if (dot(surface.normal, view) <= 0 || dot(surface.normal, outgoing) <= 0 ||
            dot(surface.geometric, outgoing) <= 0) return float3(0.0f);
        float3 cone = surface.specular;
        float3 center = surface.model == 8u ? surface.normal : reflect(-view, surface.normal);
        float angle = acos(clamp(dot(outgoing, center), 0.0f, 1.0f));
        if (angle >= min(cone.x + cone.y, 1.570796327f)) return float3(0.0f);
        float gain = angle < cone.x ? 1.0f : 1.0f - (angle - cone.x) / cone.y;
        pdf = 1.0f / (6.283185307f * cone.z);
        return surface.color * (gain * pdf);
    }
    if (surface.model == 5u) {
        pdf = dot(surface.geometric, outgoing) < 0.0f
                  ? max(-dot(surface.normal, outgoing), 0.0f) / kPathPi : 0.0f;
        return pdf * surface.color;
    }
    if (NXR_RENDER_PATH_TRANSMISSION == 0 || surface.transmission == 0) {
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
    if (eta == 1 || (surface.model >= 6u && abs(eta-1.0f) < 1e-4f)) {
        return {-view, PathDielectricTint(surface), true};
    }
    bool rough = PathRoughDielectric(surface);
    float3 normal = surface.normal;
    float3 halfVector = normal;
    if (rough && surface.model == 7u) {
        halfVector = PathBeckmannNormal(normal,view,surface.roughness*surface.roughness,variates);
    } else if (rough) {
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
    if (surface.model >= 6u) {
        float3 direction = refract(-view,halfVector,1.0f/eta);
        if (dot(normal,direction) >= 0 || dot(surface.geometric,direction) >= 0) {
            return {float3(0), float3(0), false};
        }
        return {direction, surface.color, !rough};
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
    bool glass = (surface.scattering & 3u) == 3u;
    float ratio = surface.thinWalled || glass ? 1.0f : eta;
    float3 weight = reflected ? (surface.tintInterface ? surface.color : float3(1)) : PathDielectricTint(surface) / (ratio * ratio);
    return {outgoing, glass ? weight * surface.glossScale : weight, !rough};
}

float3 PathTransmittance(float3 absorption, float distance) {
    if (NXR_RENDER_PATH_DISTANT != 0 || !any(absorption > 0)) {
        return float3(1);
    }
    return isfinite(distance) ? exp(-absorption * distance) : select(float3(0), float3(1), absorption == 0);
}

bool PathCrossesVolume(PathSurface surface, float3 direction) {
    return NXR_RENDER_PATH_TRANSMISSION != 0 && surface.transmission > 0 && !surface.thinWalled &&
           dot(surface.geometric, direction) < 0;
}

float3 PathAmbient(constant PathView& view, float3 normal) {
    if (NXR_RENDER_PATH_DISTANT != 0) return float3(0);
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

/**
 * @brief Describe an intersection once while streaming an arbitrary number of lobes.
 * @details The descriptor and graphs live in device memory. No thread-local array or
 * topology-specific pipeline is needed. The compiler removes this path for ordinary scenes.
 */
struct PathClosureContext {
    constant PathView* view;
    const device PathFace* faces;
    const device PathMaterial* materials;
    PathAttributes vertices;
    TraceRay ray;
    TraceHit hit;
    uint4 history;
    float minimumPdf;
    uint block;
    uint first;
    uint count;
    float incident;
    bool front;
    float mass;
    float3 ambient;
    float4 camera;
    float4x3 rawHit;
};

/**
 * @brief Read one lobe at the same intersection as its parent.
 * @param set Surface inputs including the unperturbed incidence.
 * @param index Local index into the closure table.
 * @param leaf Receives the mapped BSDF when its weight is positive.
 * @return Contribution weight before proposal normalization.
 */
float PathReadClosure(thread const PathClosureContext& set, uint index, thread PathSurface& leaf) {
    const float4 row = set.vertices.rows[set.block + 6u + index];
    float weight = row.x;
    if (row.z > 0.0f) {
        const PathMaskInputs inputs = {set.vertices, set.faces[set.hit.primitiveIndex].verticesAndMaterial.xyz,
                                      PathBarycentric(set.hit)};
        weight = PathEvaluateProgram(set.vertices.rows + set.block + uint(row.y), uint(row.z),
                                     max(0.0f, set.hit.distance - set.ray.origin.w), set.incident,
                                     set.front, set.history, set.camera, set.rawHit, inputs).x;
    }
    if (!(weight > 0.0f)) {
        return 0.0f;
    }
    leaf = PathReadSurface(set.ray, set.hit, set.vertices, set.faces,
                           set.materials[set.first + index], set.history, set.camera);
    return weight;
}

/**
 * @brief Apply GGX energy compensation and path regularization to a single BSDF.
 * @param set Path entering the current intersection.
 * @param surface Material lobe sampled at this vertex.
 */
void PathPrepareClosure(thread const PathClosureContext& set, thread PathSurface& surface) {
    if (surface.model != 2u) {
        return;
    }
    PathPrepareGgx(*set.view, surface, -dot(surface.normal, set.ray.direction.xyz));
    const float filter = set.view->gradient[0].w;
    if (!NXR_RENDER_PATH_DIFFUSE && set.minimumPdf < filter) {
        float roughnessFloor = sqrt(0.5f * sqrt(1 - set.minimumPdf / filter));
        surface.roughness = max(surface.roughness, roughnessFloor);
        if (surface.transmission == 0 && surface.absorption.x > 0) {
            surface.absorption.y = max(surface.absorption.y, roughnessFloor);
        }
    }
}

/**
 * @brief Choose proposals by average spectral importance, retaining black dielectric reflections.
 * @param leaf Scattering parameters after texture and view modulation.
 * @return Unnormalized proposal mass per unit graph weight.
 */
float PathImportance(thread const PathSurface& leaf) {
    const float mean = (leaf.color.x + leaf.color.y + leaf.color.z) / 3.0f;
    return (leaf.scattering & 3u) == 2u ? max(0.05f, mean) : mean;
}

/**
 * @brief Evaluate emission, diffuse irradiation, denoising guides and total proposal mass.
 * @param set Receives the root's closure span and normalized sampling inputs.
 * @param emitterOnly Skip receiver lighting at a directly sampled emitter.
 * @return Root frame with accumulated radiance and the original light sampling density.
 */
PathSurface PathGatherClosures(thread PathClosureContext& set, bool emitterOnly) {
    const float3 offset = (set.ray.origin.xyz - set.view->eyeNear.xyz) +
                          set.ray.direction.xyz * set.hit.distance;
    set.camera.xyz = float3(dot(offset, set.view->rightOrtho.xyz), dot(offset, set.view->up.xyz),
                            dot(offset, set.view->forwardFar.xyz));
    const auto root = set.materials[set.faces[set.hit.primitiveIndex].verticesAndMaterial.w];
    PathSurface surface = PathReadSurface(set.ray, set.hit, set.vertices, set.faces, root, set.history, set.camera);
    if (!NXR_RENDER_PATH_CLOSURES || surface.model != 4u) {
        return surface;
    }
    set.block = uint(root.absorption.w);
    const float2 range = set.vertices.rows[set.block + 3u].xy;
    set.first = uint(range.x);
    set.count = uint(range.y);
    set.incident = abs(dot(surface.normal, set.ray.direction.xyz));
    set.front = surface.front;
    set.rawHit = float4x3(surface.position, surface.normal, surface.geometric, -set.ray.direction.xyz);
    surface.emission.xyz = float3(0);
    surface.color = float3(0);
    float3 normals = float3(0);
    for (uint i = 0; i < set.count; ++i) {
        PathSurface leaf;
        const float weight = PathReadClosure(set, i, leaf);
        if (!(weight > 0)) {
            continue;
        }
        surface.emission.xyz += weight * leaf.emission.xyz;
        if (emitterOnly) {
            continue;
        }
        surface.color += weight * leaf.color;
        normals += weight * leaf.normal;
        set.mass += weight * PathImportance(leaf);
        set.ambient += weight * leaf.color * PathAmbient(*set.view, leaf.model == 5u ? -leaf.normal : leaf.normal) *
                       ((1 - leaf.metalness) * (1 - leaf.transmission) / kPathPi);
    }
    if (dot(normals, normals) > 0) surface.normal = normalize(normals);
    return surface;
}

/**
 * @brief Sum directional responses and proposal densities for direct and continuation MIS.
 * @param set Prepared closure span at the current vertex.
 * @param surface Prepared BSDF for the single-surface fast path.
 * @param view Direction toward the previous vertex.
 * @param direction Direction toward the candidate next vertex.
 * @param pdf Receives the normalized mixture density.
 * @return Sum of responses with their original additive or mixed graph weights.
 */
float3 PathEvaluateMixture(thread const PathClosureContext& set, PathSurface surface,
                           float3 view, float3 direction, thread float& pdf) {
    if (!NXR_RENDER_PATH_CLOSURES || !set.count) {
        return PathEvaluate(surface, view, direction, pdf);
    }
    float3 response = float3(0);
    pdf = 0.0f;
    for (uint i = 0; i < set.count; ++i) {
        PathSurface leaf;
        const float weight = PathReadClosure(set, i, leaf);
        if (!(weight > 0)) {
            continue;
        }
        const float mass = weight * PathImportance(leaf);
        if (!(mass > 0)) {
            continue;
        }
        PathPrepareClosure(set, leaf);
        float density;
        response += weight * PathEvaluate(leaf, view, direction, density);
        pdf += (mass / set.mass) * density;
    }
    return response;
}

/**
 * @brief Pick a proposal and remap its selection interval to the unit interval.
 * @param set Nonempty list with positive total mass.
 * @param selector Receives the residual uniform variate for the selected BSDF.
 * @param selected Receives the selected lobe with its independent normal and roughness.
 * @return Weight divided by probability for discrete events.
 */
float PathPickClosure(thread const PathClosureContext& set, thread float& selector,
                      thread PathSurface& selected) {
    float gain = 0.0f;
    float residual = 0.0f;
    for (uint i = 0; i < set.count; ++i) {
        PathSurface leaf;
        const float weight = PathReadClosure(set, i, leaf);
        if (!(weight > 0)) {
            continue;
        }
        const float probability = weight * PathImportance(leaf) / set.mass;
        if (!(probability > 0)) {
            continue;
        }
        selected = leaf;
        gain = weight / probability;
        residual = selector / probability;
        if (selector < probability) {
            break;
        }
        selector -= probability;
    }
    selector = min(residual, 0x1.fffffep-1f);
    PathPrepareClosure(set, selected);
    return gain;
}

float3 PathDirect(
    thread const PathClosureContext& set,
    PathSurface surface,
    float3 view,
    PathLight light,
    float3 absorption,
    thread TraceRay& shadow, thread uint& rng) {
    bool rectangle = NXR_RENDER_PATH_RECT_LIGHT != 0 && light.decay.y != 0;
    float3 direction = light.position.xyz;
    float distance = kPathInfinity;
    float3 energy = light.energy.xyz;
    if (NXR_RENDER_PATH_DISTANT == 0 && (rectangle || light.position.w >= 0)) {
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
    if (NXR_RENDER_PATH_DISTANT == 0 && surface.model == 3 && !rectangle) {
        float coordinate = clamp(0.5f + 0.5f * dot(surface.normal, direction), 0.0f, 1.0f);
        response = surface.color * ((0.7f + 0.3f * smoothstep(
            0.7f - 1e-6f, 0.7f + 1e-6f, coordinate)) / kPathPi);
    } else {
        response = PathEvaluateMixture(set, surface, view, direction, pdf);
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
    /*
     * Constant world lighting is already scaled in the view record.
     */
    if (metadata.w == 3.0f) {
        return metadata.xyz;
    }
    bool rgbm = metadata.w == 2;
    int base = int(atlas.get_width()) / 3 - 2;
    if (NXR_RENDER_PATH_DISTANT != 0 || base <= 0) {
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

/*
 * Project a mesh emitter into solid angle. XYZ holds the planar barycentrics
 * for the light shader. W converts its area density to a directional PDF.
 * A zero W selects ordinary area sampling with its distance Jacobian.
 */
float4 PathProjectEmitter(float3 a, float3 b, float3 c, float2 random, bool samplePoint) {
    const float3 ab = b - a, ac = c - a, bc = c - b;
    const float3 plane = cross(ab, ac);
    const float extent = max(dot(ab, ab), max(dot(ac, ac), dot(bc, bc)));
    const float side = dot(plane, a);
    const float product = extent * dot(plane, plane);
    const float2 uv = random - 0.5f * min(random.x, random.y);
    const float4 planar(1.0f - uv.x - uv.y, uv, 0.0f);
    if (!(side * side < product && side * side > product * 1.e-14f)) return planar;

    const float3 x = normalize(a), y = normalize(b), z = normalize(c);
    const float triple = abs(dot(x, cross(y, z)));
    if (triple <= 1.e-7f) return planar;
    const float area = 2.0f * atan2(triple, 1.0f + dot(x, y) + dot(y, z) + dot(z, x));
    if (area <= 1.e-5f) return planar;
    const float density = 0.5f * length(plane) / area;
    if (!samplePoint) return float4(0, 0, 0, density);

    /*
     * Invert a fractional spherical area on the arc XZ, then sample
     * the cosine of the remaining arc toward Y.
     */
    const float3 tangent = z - x * dot(x, z);
    float cosine;
    const float sine = sincos(0.5f * random.x * area, cosine);
    const float u = sine * (1.0f + dot(x, y));
    const float v = cosine * triple - sine * dot(y, tangent);
    const float uu = u * u * dot(tangent, tangent);
    const float3 q = ((v * v - uu) * x + 2.0f * u * v * tangent) / max(1.e-30f, v * v + uu);
    const float d = clamp(dot(q, y), -1.0f, 1.0f);
    const float3 edge = q - d * y;
    const float t = mix(1.0f, d, random.y);
    const float3 ray = t * y + edge * sqrt(max(0.0f, 1.0f - t*t) / max(dot(edge, edge), 1.e-30f));
    const float3 weights = abs(float3(dot(ray, cross(b, c)), dot(ray, cross(c, a)), dot(ray, cross(a, b))));
    return float4(weights / max(1.e-30f, weights.x + weights.y + weights.z), density);
}

kernel void IntegratePaths(
    device float4* output [[buffer(0)]],
    constant PathView& view [[buffer(1)]],
#if NXR_RENDER_TRACE_NATIVE
    primitive_acceleration_structure acceleration [[buffer(2)]],
#else
    const device TraceNode* nodes [[buffer(2)]],
    const device TracePrimitive* primitives [[buffer(3)]],
#endif
    constant PathDispatch& dispatch [[buffer(4)]],
    const device float4* attributes [[buffer(5)]],
#if NXR_RENDER_PATH_BINDLESS
    const device PathImage* textureTable [[buffer(11)]],
#endif
    const device PathFace* faces [[buffer(6)]],
    const device PathMaterial* materials [[buffer(7)]],
    constant PathLight* lights [[buffer(8)]],
    const device float* environmentCdf [[buffer(9)]],
    const device uint* pixelIndices [[buffer(10)]],
    const device float2* film [[buffer(12)]],
    texture2d<float, access::read> environment [[texture(0)]],
    texture2d<float, access::read> sky [[texture(1)]],
    threadgroup float4* partial [[threadgroup(0)]],
    uint lane [[thread_index_in_threadgroup]],
    uint group [[threadgroup_position_in_grid]],
    uint threadIndex [[thread_position_in_grid]]) {
#if NXR_RENDER_PATH_BINDLESS
    PathAttributes vertices{attributes, textureTable};
#else
    PathAttributes vertices{attributes};
#endif
    const bool split = dispatch.sampling.w == 2;
    uint index = split ? group : threadIndex;
    if (index >= dispatch.tile.z) {
        return;
    }
#if !NXR_RENDER_TRACE_NATIVE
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
    const uint2 coord = uint2(pixelCoordinate.x, dispatch.frame.y - 1u - pixelCoordinate.y);
    const uint2 hashed = ((coord >> 1u) ^ coord.yx) * 1103515245u;
    const uint key = dispatch.frame.z ^ (1103515245u * (hashed.x ^ (hashed.y >> 3u)));
    const uint width = uint(film[0].x);
    const uint2 filterKey = width == 0u ? uint2(PathPermute(pixelSeed ^ 0x68bc21ebu),
                                                PathPermute(pixelSeed ^ 0xc2b2ae35u))
                                        : PathFilmSequence(key, 0u, width);
    const uint2 lensKey = width && view.rightOrtho.w < 0 ? PathFilmSequence(key, 1u, width) : uint2(0);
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
    const uint lightCount = NXR_RENDER_PATH_ONE_LIGHT ? 1u : dispatch.sampling.z & 0x7fffffffu;
    float3 albedo = float3(0);
    float3 normalSum = float3(0);
    if (guided && dispatch.sampling.w == 0) {
        albedo = output[index + dispatch.tile.z].xyz;
        normalSum = output[index + 2u * dispatch.tile.z].xyz;
    }
    /*
     * The low nine bits in X identify the previous event. Alpha crossings
     * occupy the remaining bits so they never consume a scattering bounce.
     */
    uint4 history = uint4(1u, 0u, 0u, 0u);
    uint bounce = 0;
    uint rng = 0;
    TraceRay ray{};
    float3 radiance = float3(0);
    float3 throughput = float3(1);
    float3 absorption = float3(0);
    float coverage = 0;
    float scatteringPdf = 0;
    float minimumPdf = view.gradient[0].w;
    bool hasEnvironment = NXR_RENDER_PATH_ENVIRONMENT != 0;
    bool uniformEnvironment = hasEnvironment && (NXR_RENDER_PATH_DISTANT != 0 || (environment.get_width() == 1 && environment.get_height() == 1));
    uint previousLightChoices = 0u;
    uint emitterCount = NXR_RENDER_PATH_COLOR_MAP && !NXR_RENDER_PATH_ONE_LIGHT ? uint(view.gradient[2].w) : 0u;
    uint previousEnvironmentChoices = 0;
    float footprint = 0, spread = 0;
    const uint sampleCount = split ? 1u : dispatch.sampling.y;
    const uint firstSample = dispatch.sampling.x + (split ? lane : 0u);
    for (uint sampleIndex = 0; sampleIndex < sampleCount;) {
        uint sample = firstSample + sampleIndex;
        if (bounce == 0) {
            rng = pixelSeed ^ (sample * 0x85ebca6bu);
            ray = PathCameraRay(view, dispatch.frame.xy, pixelCoordinate, sample,
                                film, width, filterKey, lensKey);
            if (view.filmStep.x != 0.0f) {
                footprint = abs(view.filmStep.x);
                if (view.rightOrtho.w <= 0.0f) {
                    footprint = 0.0f;
                    float3 dir = ray.direction.xyz;
                    float3 filmRay = dir * (view.eyeNear.w / dot(dir, view.forwardFar.xyz));
                    if (view.rightOrtho.w < 0.0f) {
                        filmRay += (ray.origin.xyz - view.eyeNear.xyz) * (view.eyeNear.w / view.curvature[4].w);
                        dir = normalize(filmRay);
                    }
                    const float3 x = normalize(filmRay + view.rightOrtho.xyz * view.filmStep.x);
                    const float3 y = normalize(filmRay + view.up.xyz * view.filmStep.y);
                    spread = 0.5f * (length(x-dir) + length(y-dir));
                }
            }
        }
        uint flagsAtHit = history.x;
        TraceHit hit = PathIntersect(ray, vertices, faces, materials, rng, flagsAtHit, PATH_ACCELERATION_ARGS);
        history.x = flagsAtHit;
        if (hit.primitiveIndex == kPathMiss) {
            if (bounce == 0) {
                if (NXR_RENDER_PATH_SKY != 0) {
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
            footprint += spread * hit.distance;
            PathClosureContext closures = {&view, faces, materials, vertices, ray, hit, history, minimumPdf,
                                           0, 0, 0, 0, false, 0, float3(0), float4(0, 0, 0, footprint), {}};
            PathSurface surface = PathGatherClosures(closures, false);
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
                    const uint3 ids = faces[hit.primitiveIndex].verticesAndMaterial.xyz;
                    const uint pos = uint(vertices.rows[uint(view.gradient[1].w)].z);
                    const float scale = PathProjectEmitter(
                        vertices.rows[pos + ids.x].xyz - ray.origin.xyz,
                        vertices.rows[pos + ids.y].xyz - ray.origin.xyz,
                        vertices.rows[pos + ids.z].xyz - ray.origin.xyz, float2(0), false).w;
                    float pdf = surface.emission.w * (scale > 0.0f ? scale : hit.distance * hit.distance / cosine);
                    weight = PathMisWeight(scatteringPdf, pdf / float(previousLightChoices));
                }
                radiance += throughput * surface.emission.xyz * weight;
            }
            if (surface.model == 0) {
                radiance += throughput * surface.color;
            } else if (!NXR_RENDER_PATH_CLOSURES || !closures.count || closures.mass > 0) {
                PathPrepareClosure(closures, surface);
                bool sampleEnvironment = hasEnvironment && (!uniformEnvironment || bounce == maxBounces);
                uint lightChoices = lightCount + uint(sampleEnvironment) + uint(emitterCount > 0u);
                previousLightChoices = lightChoices;
                uint lightTriangle = kPathMiss;
                previousEnvironmentChoices = sampleEnvironment ? lightChoices : 0;
                float3 viewDirection = -ray.direction.xyz;
                radiance += throughput * (NXR_RENDER_PATH_CLOSURES && closures.count ? closures.ambient :
                            surface.color * PathAmbient(view, surface.model == 5u ? -surface.normal : surface.normal) *
                            ((1 - surface.metalness) * (1 - surface.transmission) / kPathPi));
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
                        direct = throughput * PathDirect(closures, surface, viewDirection, lights[light], absorption, shadow, rng) *
                                 float(lightChoices);
                    } else if (emitterCount > 0u && light + 1u == lightChoices) {
                        /**
                         * Select by emitted power and sample nearby emitters in solid angle.
                         * Keep the endpoint ID to avoid treating the sampled emitter as an occluder.
                         */
                        uint start = uint(view.gradient[1].w);
                        uint lo = 0u;
                        uint hi = emitterCount - 1u;
                        float selector = PathRandom(rng);
                        while (lo < hi) {
                            uint mid = (lo + hi) / 2u;
                            if (vertices.rows[start + mid].x > selector) hi = mid;
                            else lo = mid + 1u;
                        }
                        float4 entry = vertices.rows[start + lo];
                        lightTriangle = uint(entry.y);
                        uint pos = uint(entry.z);
                        PathFace source = faces[lightTriangle];
                        PathMaterial lamp = materials[source.verticesAndMaterial.w];
                        uint3 ids = source.verticesAndMaterial.xyz;
                        float u = PathRandom(rng);
                        float v = PathRandom(rng);
                        const float3 a = vertices.rows[pos + ids.x].xyz - surface.position;
                        const float3 b = vertices.rows[pos + ids.y].xyz - surface.position;
                        const float3 c = vertices.rows[pos + ids.z].xyz - surface.position;
                        const float4 projection = PathProjectEmitter(a, b, c, float2(u, v), true);
                        const float3 bary = projection.xyz;
                        u = bary.y;
                        v = bary.z;
                        const float3 delta = a * bary.x + b * bary.y + c * bary.z;
                        float distanceToLight = length(delta);
                        if (distanceToLight > 1e-6f && isfinite(distanceToLight)) {
                            float3 direction = delta / distanceToLight;
                            float cosine = dot(as_type<float4>(source.geometricBits).xyz, direction);
                            uint flags = uint(lamp.coverageFlagsModel.z);
                            uint side = flags & 3u;
                            if (abs(cosine) > 1e-8f && (side != 0u || cosine < 0.0f) &&
                                (side != 1u || cosine > 0.0f)) {
                                float4 emitted = PathEmission(vertices, uint(lamp.absorption.w), ids, bary);
                                /*
                                 * Evaluate the sampled emitter toward the receiver with the same
                                 * material and normal frame used by a BSDF continuation ray.
                                 */
                                if ((flags & 16u) != 0u || (NXR_RENDER_PATH_CLOSURES && lamp.coverageFlagsModel.w == 4)) {
                                    TraceRay probe;
                                    probe.origin = float4(surface.position, 0);
                                    probe.direction = float4(direction, distanceToLight);
                                    TraceHit sampled;
                                    sampled.primitiveIndex = lightTriangle;
                                    sampled.distance = distanceToLight;
                                    sampled.u = u;
                                    sampled.v = v;
                                    uint4 endpoint = history;
                                    endpoint.x = (history.x & ~511u) | 256u;
                                    PathClosureContext sourceSet = {&view, faces, materials, vertices, probe, sampled,
                                                                    endpoint, minimumPdf, 0, 0, 0, 0, false, 0, float3(0), float4(0, 0, 0, footprint), {}};
                                    emitted = PathGatherClosures(sourceSet, true).emission;
                                }
                                float alpha = lamp.coverageFlagsModel.y * PathVertexColor(
                                    vertices, ids, bary, source.geometricBits.w, uint(lamp.transmissionIorThin.w)).a;
                                float opacity = alpha < lamp.coverageFlagsModel.x ? 0.0f :
                                                ((flags & 8u) != 0u ? clamp(alpha, 0.0f, 1.0f) : 1.0f);
                                float pdf = emitted.w * (projection.w > 0 ? projection.w : distanceToLight * distanceToLight / abs(cosine));
                                if (pdf > 0.0f) {
                                    float bsdfPdf;
                                    float3 response = PathEvaluateMixture(closures, surface, viewDirection, direction, bsdfPdf);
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
                            float3 response = PathEvaluateMixture(closures, surface, viewDirection, direction, brdfPdf);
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
                    bool dielectric = NXR_RENDER_PATH_TRANSMISSION != 0 && surface.transmission > 0 &&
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
                    float deltaGain = 1.0f;
                    if (NXR_RENDER_PATH_CLOSURES && closures.count) {
                        float selector = variates.x;
                        deltaGain = PathPickClosure(closures, selector, surface);
                        variates.x = selector;
                        dielectric = NXR_RENDER_PATH_TRANSMISSION && surface.transmission > 0 &&
                                     PathRandom(rng) < surface.transmission;
                    }
                    bool diffuse = false;
                    PathScatter scatter = dielectric
                        ? PathSampleDielectric(surface, viewDirection, variates)
                        : PathScatter{PathSampleReflection(surface, viewDirection, variates, diffuse), float3(1), false};
                    float3 next = scatter.direction;
                    active = dot(next, next) > 0;
                    scatteringPdf = 0;
                    if (active && scatter.delta) {
                        throughput *= scatter.weight * deltaGain;
                    } else if (active) {
                        float pdf;
                        float3 response = PathEvaluateMixture(closures, surface, viewDirection, next, pdf);
                        active = pdf > 0;
                        if (active) {
                            throughput *= response / pdf;
                            scatteringPdf = pdf;
                            minimumPdf = min(minimumPdf, pdf);
                        }
                    }
                    if (active && dielectric && PathCrossesVolume(surface, next)) {
                        absorption = surface.front ? surface.absorption : float3(0);
                    }
                    if (active) {
                        float peak = max(throughput.x, max(throughput.y, throughput.z));
                        active = peak > 0 && isfinite(peak);
                        if (active && bounce >= 3) {
                            float survive = sqrt(min(peak, 1.0f));
                            active = PathRandom(rng) < survive;
                            throughput /= survive;
                        }
                        if (NXR_RENDER_PATH_COLOR_MAP != 0) {
                            const bool transmission = surface.model == 5u ||
                                                      (dielectric && dot(surface.geometric, next) < 0);
                            history.x = (history.x & ~511u) | (diffuse ? 4u : 8u) |
                                        (scatter.delta ? 16u : 0u) | (transmission ? 64u : 32u);
                            if (transmission) ++history.w;
                            else if (diffuse) ++history.y;
                            else ++history.z;
                        }
                        ray = PathSpawnRay(surface, normalize(next), kPathInfinity);
                    }
                }
                if (any(direct != float3(0))) {
#if NXR_RENDER_TRACE_NATIVE && NXR_RENDER_PATH_OPAQUE_DOUBLE_SIDED && !NXR_RENDER_PATH_COLOR_MAP
                    /*
                     * Without triangle emitters the endpoint is never a light surface.
                     * Only binary visibility is needed for this opaque shadow ray.
                     */
                    if (!QueryHardwareOcclusion(shadow, acceleration)) radiance += direct;
#else
                    uint shadowFlags = 2u;
                    uint blocker = PathIntersect(shadow, vertices, faces, materials, rng, shadowFlags, PATH_ACCELERATION_ARGS)
                        .primitiveIndex;
                    if (blocker == kPathMiss || blocker == lightTriangle) radiance += direct;
#endif
                }
                if (active) {
                    ++bounce;
                    continue;
                }
            }
        }
        sum += float4(radiance, coverage);
        ++sampleIndex;
        history = uint4(1u, 0u, 0u, 0u);
        bounce = 0;
        radiance = float3(0);
        throughput = float3(1);
        absorption = float3(0);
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
