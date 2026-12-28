// Included after the Metal triangle intersector selected by the host.
#ifndef NXR_RENDER_PATH_CLOSURES
#define NXR_RENDER_PATH_CLOSURES 0
#endif
#ifndef NXR_RENDER_PATH_OCCLUSION
#define NXR_RENDER_PATH_OCCLUSION 0
#endif
#ifndef NXR_RENDER_PATH_TRANSMISSION
#define NXR_RENDER_PATH_TRANSMISSION 1
#endif
#ifndef NXR_RENDER_PATH_VOLUME_SCATTER
#define NXR_RENDER_PATH_VOLUME_SCATTER 1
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
#define PATH_QUERY(ray) PathHardwareHit(ray, rayFlags, acceleration)
#else
#define PATH_ACCELERATION const device TraceNode* nodes, const device TracePrimitive* primitives, uint nodeCount
#define PATH_ACCELERATION_ARGS nodes, primitives, nodeCount
#define PATH_QUERY(ray) QueryClosest(ray, nodeCount, nodes, primitives)
#endif

constant float kPathPi = 3.14159265358979323846f;
constant float kPathInfinity = INFINITY;
constant uint kPathMiss = 0xffffffffu;

/**
 * @brief A sampled interior vertex, distinct from a triangle ID and a miss.
 */
constant uint kPathMediumHit = 0xfffffffeu;

/**
 * @brief A discrete ray relocation with a tint and no solid-angle response.
 */
constant uint kPathPortal = 13u;

/**
 * @brief Bits 9 through 25 count transparent crossings below the six portal bits.
 */
constant uint kPathTransparentBits = 0x03fffe00u;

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

    /*
     * Matte weight affects the film independently of shadow visibility.
     */
    float holdout;
    float3 absorption;
    float transmission;
    float diffuseWidth;
    float ior;
    bool thinWalled;
    bool tintInterface;
    bool front;
    float3 glossScale;
    float4 emission;
    uint scattering;
    /*
     * A surface stores RGB recovery and diffuse weight here. A medium
     * vertex keeps its full phase descriptor for both MIS evaluations.
     */
    float4 dielectric;
    float4 edge; // Metallic F82 coefficient and effective dielectric IOR.
    float4 brush; // Oriented tangent and signed microfacet width control.
    float4 bump; // Smooth normal and GGX variance, negative when disabled.
    float3 glassScale;
    float3 glassF0;
};

struct PathScatter {
    float3 direction;
    float3 weight;
    bool delta;
};

/**
 * @brief Accumulate homogeneous media across null boundaries, starting in vacuum.
 * @details Extinction and scattering are inverse lengths. The moment is the
 * scattering-weighted mean cosine before normalization. Only nonempty layers count.
 */
struct PathMedium {
    float3 extinction_;
    float3 scattering_;
    float  moment_;
    uint   layers_;

    /*
     * Only positive scattering enters this count. XOR recovers the
     * remaining material when overlapping objects separate in any order.
     */
    uint   scattering_layers_;
    uint   material_xor_;

    /*
     * A transparent emitter can remain after the last absorbing layer
     * exits. Track its local radiance per unit distance independently.
     */
    float3 emission_;
    uint   emitters_;
};

uint PathPermute(uint value) {
    uint mixed = ((value >> ((value >> 28u) + 4u)) ^ value) * 277803737u;
    return (mixed >> 22u) ^ mixed;
}

float PathRandom(thread uint& state) {
    state = state * 747796405u + 2891336453u;
    return float(PathPermute(state) >> 8u) * 0x1p-24f;
}

/**
 * @brief Fold the binary Pascal matrix for the second procedural dimension.
 * @param row Absolute sample index.
 * @return Permuted row before the optional digital shift and bit reversal.
 */
uint PathPascalRow(uint row) {
    row ^= row >> 16u;
    row ^= (row >> 8u) & 0x00ff00ffu;
    row ^= (row >> 4u) & 0x0f0f0f0fu;
    row ^= (row >> 2u) & 0x33333333u;
    row ^= (row >> 1u) & 0x55555555u;
    return row * 0x85ebca6bu;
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
                       const device float2* film, uint width, uint2 filterKey, uint2 lensKey,
                       thread float4& edgeOrigin) {
    /*
     * Avoid ties with geometry on either side of the sampled pixel.
     */
    const float2 first = as_type<float2>(as_type<uint2>(float2(coordinate)) + 1u);
    const float2 limit = as_type<float2>(as_type<uint2>(float2(coordinate + 1u)) - 1u);
    float2 raster;
    float fromBottom = 0.f;
    uint2 bits = uint2(0);
    if (width == 0u) {
        bits = reverse_bits(uint2(sample * 0x9e3779b9u, PathPascalRow(sample)) + filterKey);
        raster = float2(coordinate) + float2(bits >> 8u) * 0x1p-24f;
    } else {
        const float2 jitter = sample == 0u ? float2(511.5f / 1022.f)
                                           : film[PathFilmIndex(filterKey, sample, width)];
        /*
         * Round the tabulated sample in bottom-up film space before flipping
         * the row. Flipping the jitter first can select a different texel.
         */
        fromBottom = float(dimensions.y - 1u - coordinate.y) + jitter.y;
        raster = float2(float(coordinate.x) + jitter.x, float(dimensions.y) - fromBottom);
    }
    /*
     * The tabulated film uses half-open cells in bottom-up order. On
     * an interior tie advance by one ULP toward the right or upper cell.
     */
    float2 owned = clamp(raster, first, limit);
    if (width != 0u) {
        if (coordinate.x + 1u < dimensions.x && raster.x == float(coordinate.x + 1u))
            owned.x = as_type<float>(as_type<uint>(raster.x) + 1u);
        if (coordinate.y > 0u && raster.y == float(coordinate.y))
            owned.y = as_type<float>(as_type<uint>(raster.y) - 1u);
    }
    const float2 position = owned / float2(dimensions);
    const float x = position.x;
    const float y = position.y;
    float3 offset = view.rightOrtho.xyz * mix(view.bounds.x, view.bounds.y, x) +
                    view.up.xyz * mix(view.bounds.w, view.bounds.z, y);
    if (view.rightOrtho.w > 0) {
        /*
         * Visibility keeps the half-open cell. Preserve the actual sample
         * separately only when a tabulated coordinate landed on its edge.
         */
        if (width != 0u && (any(raster == float2(coordinate)) ||
                            any(raster == float2(coordinate + 1u)))) {
            const float2 uv = raster / float2(dimensions);
            const float3 exact = view.rightOrtho.xyz * mix(view.bounds.x, view.bounds.y, uv.x) +
                                 view.up.xyz * mix(view.bounds.w, view.bounds.z, uv.y);
            edgeOrigin = float4(view.eyeNear.xyz + exact, 1.f);
        } else if (width != 0u) {
            /*
             * Round the raster product before translation. Pixel coordinates
             * are nonnegative, so the inverse scale determines both signs.
             */
            const float2 scale = view.filmStep.xy;
            const float2 delta = abs(float2(raster.x, fromBottom) * scale);
            const float2 xy = view.bounds.xz + copysign(delta, scale);
            offset = view.rightOrtho.xyz * xy.x + view.up.xyz * xy.y;
        }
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
    if (NXR_RENDER_PATH_VOLUME_SCATTER && surface.model == kPathMediumHit) {
        return {float4(surface.position, 0), float4(direction, limit)};
    }
    float3 magnitudes = abs(surface.position);
    float bias = max(1e-6f, max(magnitudes.x, max(magnitudes.y, magnitudes.z)) * (6 * 0x1p-23f));
    // Keep the light and secondary ray lines fixed across a depth discontinuity.
    float cosine = dot(surface.geometric, direction);
    if (abs(cosine) >= 0.25f) {
        float nearT = bias / abs(cosine);
        return {float4(surface.position, nearT), float4(direction, max(nearT, limit - bias))};
    }
    float side = cosine < 0 ? -1.0f : 1.0f;
    return {float4(surface.position + side * bias * surface.geometric, 0),
            float4(direction, max(0.0f, limit - bias))};
}

/**
 * @brief Continue a portal in world space using its mapped position and direction.
 * @param surface Selected portal with its target in specular and direction in absorption.
 * @param incoming Unit ray direction retained for a zero direction socket.
 * @return An unbounded ray with a surface offset only for a local restart.
 */
TraceRay PathPortalRay(PathSurface surface, float3 incoming) {
    /*
     * The IOR lane distinguishes an unconnected socket from the explicit
     * world origin. Rescaling first keeps very small vector inputs usable.
     */
    const float3 target = surface.ior == 1.f ? surface.position : surface.specular;
    const float3 axis   = surface.absorption;
    const float  scale  = max(abs(axis.x), max(abs(axis.y), abs(axis.z)));
    const float3 next   = scale > 0.f ? normalize(axis / scale) : incoming;
    const float3 delta  = target - surface.position;
    if (dot(delta, delta) > 1.e-9f) {
        return {float4(target, 0), float4(next, kPathInfinity)};
    }
    surface.position = target;
    return PathSpawnRay(surface, next, kPathInfinity);
}

float3 PathBarycentric(TraceHit hit) {
    return float3(1 - hit.u - hit.v, hit.u, hit.v);
}

#if NXR_RENDER_PATH_BINDLESS
struct PathImage {
    texture2d<float, access::read> image;
};
#endif

#if NXR_RENDER_PATH_OCCLUSION
/**
 * @brief Share material probe results across scalar channels and lobe visits.
 * @details One receiver or emitter owns the cache for one sample. The flags
 * distinguish a bevel result from an ambient visibility key at the same radius.
 */
struct PathOcclusionCache {
    float4 normalRadius;
    uint flags;
    float visibility;
    /*
     * Minimum directional density of preceding scattering events.
     */
    float minimumPdf;
    /*
     * A positive limit marks a valid closest-hit entry, including a miss.
     * The saved origin's fourth lane distinguishes local and global queries.
     */
    TraceRay castKey;
    TraceHit castHit;
};

/**
 * @brief Borrow the active traversal resources and the unperturbed shading point's identity.
 * @details Each receiver and sampled emitter owns a copy. Object rows group the draws
 * of a single instance even when its material slots differ.
 */
struct PathOcclusionInputs {
    const device PathFace* faces;
    const device float4* objects;
#if NXR_RENDER_TRACE_NATIVE
    primitive_acceleration_structure acceleration;
#else
    const device TraceNode* nodes;
    const device TracePrimitive* primitives;
    uint nodeCount;
#endif
    uint2 sampleKey;
    uint source;
    thread PathOcclusionCache* cache;
};
#endif

struct PathAttributes {
    const device float4* rows;
#if NXR_RENDER_PATH_BINDLESS
    const device PathImage* images;
#endif
#if NXR_RENDER_PATH_OCCLUSION
    PathOcclusionInputs occlusion;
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

#if NXR_RENDER_PATH_CLOSURES
/*
 * The image is always an unfiltered pair of half4 rows. Address it just
 * like PathTexelColor, without repeating wrapping or transfer functions.
 */
float4 PathIesRead(PathAttributes vertices, uint base, uint stride, uint2 cell) {
#if NXR_RENDER_PATH_BINDLESS
    return vertices.images[base].image.read(cell);
#else
    const device half4* table = reinterpret_cast<const device half4*>(vertices.rows + base);
    return float4(table[cell.x + cell.y * stride]);
#endif
}

/*
 * Decode the original nonuniform grid in both traversal modes. The
 * horizontal filter spans four columns, except on an axial profile.
 */
float PathIes(PathAttributes vertices, uint block, float2 angles) {
    const uint2 size = uint2(vertices.rows[block].xy);
#if NXR_RENDER_PATH_BINDLESS
    const uint base = uint(vertices.rows[block + 1u].w);
#else
    const uint base = block + 3u;
#endif
    const uint2 count(size.x == 2u ? 0u : size.x - 4u, size.y / 2u);
    uint2 cell = uint2(1u);
    float2 t = float2(0.0f);
    for (uint axis = count.x == 0u ? 1u : 0u; axis < 2u; ++axis) {
        const uint2 step = axis == 0u ? uint2(1, 0) : uint2(0, 1);
        uint first = 0u, last = count[axis] - 1u;
        while (true) {
            const uint i = (first + last) >> 1u;
            const float4 record = PathIesRead(vertices, base, size.x, step * (i + 1u));
            const float2 bounds = record.xz + record.yw / 4096.0f;
            if (angles[axis] > bounds.y && i < last) {
                first = i + 1u;
            } else if (angles[axis] <= bounds.x && i > first) {
                last = i - 1u;
            } else {
                cell[axis] += i * (axis + 1u);
                t[axis] = bounds.y > bounds.x
                    ? saturate((angles[axis] - bounds.x) / (bounds.y - bounds.x)) : 0.0f;
                break;
            }
        }
    }
    float4 samples = float4(0);
    const uint taps = count.x == 0u ? 1u : 4u;
    for (uint j = 0u; j < taps; ++j) {
        const float4 high = PathIesRead(vertices, base, size.x, cell + uint2(j, 0));
        const float4 low = PathIesRead(vertices, base, size.x, cell + uint2(j, 1));
        const float4 q = high + low / 4096.0f;
        samples[j] = q.x + t.y * (q.y + t.y * (q.z + t.y * q.w));
    }
    float value = samples.x;
    if (taps == 4u) {
        const float slope = 0.5f * (samples.z - samples.x);
        const float delta = samples.z - samples.y;
        const float bend = 0.5f * (samples.w - samples.y) + slope - 2.0f * delta;
        value = samples.y + t.x * (slope + t.x * (delta - slope + (t.x - 1.0f) * bend));
    }
    return max(value, 0.0f) / 2048.0f;
}
#endif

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
 * @brief Filter an image at the shader's coordinates or the draw's transformed mesh UV.
 * @param vertices Attribute rows and optional bindless image table.
 * @param block Image descriptor in the attribute stream.
 * @param indices Hit triangle's vertex indices.
 * @param weights Barycentric interpolation weights.
 * @param explicitUv Whether the program has already evaluated the Vector socket.
 * @param uv Program coordinates, replaced by interpolated coordinates for native maps.
 * @return Linear RGBA with the descriptor's wrap and filtering modes.
 */
float4 PathImageAtHit(PathAttributes vertices, uint block, uint3 indices, float3 weights,
                      bool explicitUv, float2 uv) {
    float4 header = vertices.rows[block];
    int2 size = int2(header.xy);
    uint flags = uint(header.w);
    if (!explicitUv) {
        const uint uvBase = uint(header.z);
        const float2 mesh = vertices.rows[uvBase + indices.x].xy * weights.x +
                            vertices.rows[uvBase + indices.y].xy * weights.y +
                            vertices.rows[uvBase + indices.z].xy * weights.z;
        uv.x = dot(vertices.rows[block + 1u].xyz, float3(mesh, 1));
        uv.y = dot(vertices.rows[block + 2u].xyz, float3(mesh, 1));
    }
    float2 st = float2(PathCoordinate(uv.x, flags & 3u), PathCoordinate(uv.y, (flags >> 2u) & 3u));
    float2 point = st * float2(size) - 0.5f;
#if NXR_RENDER_PATH_BINDLESS
    uint base = uint(vertices.rows[block + 1u].w);
#else
    uint base = block + 3u;
#endif
    if ((flags & 16u) == 0u) {
        // Procedural masks keep their native cell boundaries.
        int2 cell = int2(floor(point + 0.5f));
        if (explicitUv) {
            const bool2 negative = (uv < 0.0f) & isfinite(uv);
            cell = int2(st * float2(size)) - select(int2(0), int2(1), negative);
        }
        return PathTexelColor(vertices, base, cell, size, flags);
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
 * Interpolate the draw's selected UV set and sample at texel centers.
 */
float4 PathBaseMap(PathAttributes vertices, uint block, uint3 indices, float3 weights) {
    return PathImageAtHit(vertices, block, indices, weights, false, float2(0.0f));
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

float3 PathTransmittance(float3 absorption, float distance);

/**
 * @brief Stratify the first two scattering intervals along an entire path.
 * @param key Absolute sample index and pixel seed.
 * @param flights Count of sampled intervals across all media and cutouts.
 * @param rng Ordinary random stream used only after the second flight.
 * @return Fixed-point uniform variate in the half-open unit interval.
 */
float PathFlightCoordinate(uint2 key, thread uint& flights, thread uint& rng) {
    const uint index = flights++;
    if (index >= 2u) {
        return PathRandom(rng);
    }
    const uint row   = index == 0u ? key.x : PathPascalRow(key.x);
    const uint shift = PathPermute(key.y ^ (index == 0u ? 0x632be59bu : 0xa24baed5u));
    return float((reverse_bits(row) ^ shift) >> 8u) * 0x1p-24f;
}

/**
 * @brief Draw one RGB free flight with a single shared escape interval.
 * @param medium Coefficients of the current nonempty scattering interval.
 * @param start Distance to the interval start along the ray.
 * @param hit Interval endpoint, replaced by a phase vertex on collision.
 * @param weight Path throughput adjusted by the event or survival probability.
 * @param variate Uniform coordinate for the three collision intervals and their escape tail.
 * @param full Transmittance to the endpoint, also used by analytic emission.
 * @return True if the ray scatters before reaching the endpoint.
 */
bool PathFreeFlight(thread const PathMedium& medium, float start,
                    thread TraceHit& hit, thread float3& weight, float variate, float3 full) {
    const float  span = hit.distance - start;
    const float3 loss = 1.0f - full;
    float u = 3.0f * variate;
    uint channel = 0u;
    if (u >= loss.r) {
        u -= loss.r;
        channel = 1u;
        if (u >= loss.g) {
            u -= loss.g;
            channel = 2u;
        }
    }
    const bool collision = channel < 2u || u < loss.b;
    const float3 mean = float3(1.0f / 3.0f);
    float3 tint = full;
    if (collision) {
        /*
         * Only positive-loss channels are selected. Keep the point inside
         * the open upper bound even when adding the origin rounds upward.
         */
        const float distance = min(span, -log(1.f - u) / medium.extinction_[channel]);
        const float last = as_type<float>(as_type<uint>(hit.distance) - 1u);
        tint = PathTransmittance(medium.extinction_, distance);
        hit = {min(start + distance, last), 0, 0, kPathMediumHit};
    }
    const float  mass = dot(collision ? tint * medium.extinction_ : tint, mean);
    const float3 gain = collision ? tint * medium.scattering_ : tint;
    weight *= mass > 0 ? gain / mass : float3(0);
    return collision;
}

/**
 * @brief Integrate a constant source over a homogeneous ray interval.
 * @param source Radiance per unit length weighted at the start of this segment.
 * @param sigma Total attenuation per unit length in this channel.
 * @param transmission Survival over the interval.
 * @param span Positive interval length or the unbounded ray limit.
 * @return Accumulated channel radiance, omitting an unbounded lossless source.
 */
float PathSourceIntegral(float source, float sigma, float transmission, float span) {
    if (source == 0.f) {
        return 0.f;
    }
    if (span >= 0x1.fffffep+127f) {
        return sigma > 0.f ? source / sigma : 0.f;
    }
    const float depth = span * sigma;
    if (depth < 1.e-3f) {
        return source * span * (1.f - depth * (0.5f - depth / 6.f));
    }
    return source * (1.f - transmission) / sigma;
}

/**
 * @brief Integrate one disjoint medium interval before testing for a collision.
 * @param medium Active homogeneous coefficients.
 * @param start Ray parameter immediately after the previous boundary.
 * @param hit Current endpoint, replaced on collision.
 * @param sampleMedium Accumulate volume radiance on non-shadow paths.
 * @param emissionOnly Suppress free flights beyond the last shaded vertex.
 * @param sampleKey Absolute sample and per-pixel seed.
 * @param flights Number of positive scattering intervals already sampled.
 * @param rng Path random stream.
 * @param absorption Separate solid absorption measured from the ray origin.
 * @param weight Throughput updated after accumulating the full source expectation.
 * @param radiance Accumulated camera contribution.
 * @return True when the ray stops inside the medium.
 */
bool PathTransportInterval(thread const PathMedium& medium, float start, thread TraceHit& hit,
                           bool sampleMedium, bool emissionOnly, uint2 sampleKey, thread uint& flights,
                           thread uint& rng, float3 absorption, thread float3& weight,
                           thread float3& radiance) {
    const float span = hit.distance - start;
    if (!(span > 0)) {
        return false;
    }
    const float3 full = PathTransmittance(medium.extinction_, span);
    if (NXR_RENDER_PATH_VOLUME_SCATTER && sampleMedium && any(medium.emission_ != 0)) {
        /*
         * The surface integrator applies the full solid absorption later.
         * For local emission, attenuate only to this interval and then
         * integrate its interior with the combined extinction coefficient.
         */
        float3 source = weight * medium.emission_;
        float3 sigma = medium.extinction_;
        float3 tint = full;
        if (NXR_RENDER_PATH_TRANSMISSION && any(absorption > 0)) {
            if (start > 0) {
                source *= PathTransmittance(absorption, start);
            }
            sigma += absorption;
            tint = PathTransmittance(sigma, span);
        }
        radiance += float3(PathSourceIntegral(source.x, sigma.x, tint.x, span),
                           PathSourceIntegral(source.y, sigma.y, tint.y, span),
                           PathSourceIntegral(source.z, sigma.z, tint.z, span));
    }
    if (NXR_RENDER_PATH_VOLUME_SCATTER && sampleMedium && !emissionOnly &&
        any(medium.scattering_ > 0)) {
        const float variate = PathFlightCoordinate(sampleKey, flights, rng);
        return PathFreeFlight(medium, start, hit, weight, variate, full);
    }
    weight *= full;
    return false;
}

#if NXR_RENDER_TRACE_NATIVE
/**
 * @brief Rebase a missed portal ray on its own line before a second hardware query.
 * @param ray Original visibility interval starting on the source surface.
 * @param flags Path classification, including the count of portals.
 * @param acceleration Native triangle hierarchy.
 * @return Hit in the original ray parameterization.
 */
TraceHit PathHardwareHit(TraceRay ray, uint flags, primitive_acceleration_structure acceleration) {
    TraceHit hit = QueryHardwareClosest(ray, acceleration);
    if (hit.primitiveIndex != kPathMiss || (flags >> 26u) == 0u || !isinf(ray.direction.w)) {
        return hit;
    }
    /*
     * A direction built as target minus hit can aim an entire region at
     * a single shared triangle edge. Rebase just behind the origin to change
     * rounding without widening the ray or moving the target sideways.
     */
    float3 scale = abs(ray.origin.xyz);
    float shift = max(max(scale.x, scale.y), max(scale.z, 1.f)) * 0x1p-18f;
    ray.origin = float4(fma(ray.direction.xyz, -shift, ray.origin.xyz), ray.origin.w + shift);
    hit = QueryHardwareClosest(ray, acceleration);
    hit.distance -= shift;
    return hit;
}
#endif

/**
 * @brief Re-evaluate only the selected triangle at an exact orthographic sample.
 * @param primary Original camera ray, updated only on a successful refinement.
 * @param hit Visibility winner, retaining its primitive identity.
 * @param origin World position before moving a film-edge tie by one ULP.
 * @param PATH_ACCELERATION Current native hierarchy or compute triangle buffers.
 */
void PathRefineEdge(thread TraceRay& primary, thread TraceHit& hit, float3 origin,
                    PATH_ACCELERATION) {
    const uint id = hit.primitiveIndex;
    if (id == kPathMiss || all(primary.origin.xyz == origin)) {
        return;
    }
    const TraceRay exact = {float4(origin, primary.origin.w), primary.direction};
    TraceHit refined = {exact.direction.w, 0.f, 0.f, kPathMiss};
#if NXR_RENDER_TRACE_NATIVE
#if __METAL_VERSION__ >= 240
    /*
     * Native traversal has no separate vertex buffer. Ignore other candidates,
     * including a coincident neighbor that would win a second closest query.
     */
    intersection_params params;
    params.assume_geometry_type(geometry_type::triangle);
    params.force_opacity(forced_opacity::non_opaque);
    const ray probe(origin, exact.direction.xyz, exact.origin.w, exact.direction.w);
    intersection_query<triangle_data> query(probe, acceleration, params);
    while (query.next()) {
        if (query.get_candidate_primitive_id() == id &&
            query.get_candidate_triangle_distance() < exact.direction.w) {
            const float2 uv = query.get_candidate_triangle_barycentric_coord();
            refined = {query.get_candidate_triangle_distance(), uv.x, uv.y, id};
            query.abort();
            break;
        }
    }
#else
    /*
     * Metal 2.3 exposes only the closest committed hit. Keep the existing
     * intersection if the exact sample resolves to another primitive.
     */
    refined = QueryHardwareClosest(exact, acceleration);
#endif
#else
    IntersectsTriangle(primitives[id], id, exact, refined);
#endif
    if (refined.primitiveIndex == id) {
        primary.origin = exact.origin;
        hit = refined;
    }
}

/**
 * @brief Test a zero-distance upper slab exit on an exact parallel shadow edge.
 * @param ray Unmodified visibility segment.
 * @param hit Valid triangle candidate.
 * @param table Receiver geometric normal and draw table offset, zero W disables the test.
 * @param draw Captured draw index for this candidate.
 * @param rows Packed draw metadata followed by world-space lower and upper bounds.
 * @return True if the ray leaves the box before it enters another slab.
 */
bool PathExitsShadowBounds(TraceRay ray, TraceHit hit, float4 table, uint draw,
                          const device float4* rows) {
    if (table.w == 0.f || min(min(hit.u, hit.v), 1.f - hit.u - hit.v) > 1.e-6f) {
        return false;
    }
    const uint address = uint(rows[uint(table.w) + draw].y);
    if (address == 0u) {
        return false;
    }
    const float3 origin = ray.origin.xyz;
    const float3 direction = ray.direction.xyz;
    const float3 upper = rows[address + 1u].xyz;
    if (!any((direction == 0.f) & (origin == upper))) {
        return false;
    }
    /*
     * Ray Tracing Gems, chapter 6. Offset only the slab test so retries
     * through transparent blockers preserve the true segment and endpoint.
     */
    const float3 n = dot(table.xyz, direction) < 0.f ? -table.xyz : table.xyz;
    const int3 steps = int3(n * 256.f);
    const uint3 bits = as_type<uint3>(origin) + uint3(select(steps, -steps, origin < 0.f));
    const float3 p = select(as_type<float3>(bits), origin + n / 65536.f, abs(origin) < 0.03125f);
    return any(((direction > 0.f) & (p < rows[address].xyz)) |
               ((direction < 0.f) & (p > upper)));
}

TraceHit PathIntersect(
    thread TraceRay& initialRay,
    float4 edgeOrigin,
    float4 shadowTable,
    PathAttributes vertices,
    const device PathFace* faces,
    const device PathMaterial* materials,
    thread uint& rng,
    thread uint& rayFlags,
    bool sampleMedium,
    bool emissionOnly,
    uint2 sampleKey,
    thread uint& flights,
    thread PathMedium& medium,
    thread float3& weight,
    float3 absorption,
    thread float3& radiance,
    PATH_ACCELERATION) {
#if NXR_RENDER_PATH_OPAQUE_DOUBLE_SIDED
    TraceHit hit = PATH_QUERY(initialRay);
    if (shadowTable.w != 0.f) {
        TraceRay segment = initialRay;
        while (hit.primitiveIndex != kPathMiss &&
               PathExitsShadowBounds(segment, hit, shadowTable,
                                     faces[hit.primitiveIndex].verticesAndMaterial.w, vertices.rows)) {
            const uint start = as_type<uint>(max(segment.origin.w, hit.distance));
            segment.origin.w = as_type<float>(max(start + 1u, 0x00800000u));
            if (segment.origin.w >= segment.direction.w) {
                return {segment.direction.w, 0.f, 0.f, kPathMiss};
            }
            hit = PATH_QUERY(segment);
        }
    }
    if (edgeOrigin.w != 0.f) {
        PathRefineEdge(initialRay, hit, edgeOrigin.xyz, PATH_ACCELERATION_ARGS);
    }
    return hit;
#else
    TraceRay ray = initialRay;
    while (ray.origin.w < ray.direction.w) {
        /*
         * Look beyond the far plane during the same traversal so a missed
         * exit at a grazing edge cannot extend the source to the camera limit.
         */
        const bool emitting =
            NXR_RENDER_PATH_VOLUME_SCATTER && sampleMedium && medium.emitters_ > 0;
        TraceRay query = ray;
        query.direction.w = emitting ? kPathInfinity : ray.direction.w;
        TraceHit hit = PATH_QUERY(query);
        /*
         * Consume the tie exactly once before coverage or texture lookups.
         * Alpha retries advance the local interval without changing the
         * camera near plane used later to evaluate the accepted material.
         */
        if (edgeOrigin.w != 0.f) {
            PathRefineEdge(initialRay, hit, edgeOrigin.xyz, PATH_ACCELERATION_ARGS);
            ray.origin.xyz = initialRay.origin.xyz;
            edgeOrigin.w = 0.f;
        }
        if (emitting) {
            const TraceHit endpoint = {ray.direction.w, 0, 0, kPathMiss};
            if (hit.primitiveIndex == kPathMiss) {
                return endpoint;
            }

            /*
             * A closed interval may straddle the exclusive ray limit.
             * Retain its visible part for emission and free-flight sampling.
             */
            if (hit.distance >= ray.direction.w) {
                hit = endpoint;
            }
        }
        if (any(medium.extinction_ > 0) || emitting) {
            if (PathTransportInterval(medium, ray.origin.w, hit, sampleMedium, emissionOnly,
                                      sampleKey, flights, rng, absorption, weight, radiance)) {
                return hit;
            }
        }
        if (hit.primitiveIndex == kPathMiss) {
            return hit;
        }
        PathFace face = faces[hit.primitiveIndex];
        if (PathExitsShadowBounds(ray, hit, shadowTable, face.verticesAndMaterial.w, vertices.rows)) {
            const uint start = as_type<uint>(max(ray.origin.w, hit.distance));
            ray.origin.w = as_type<float>(max(start + 1u, 0x00800000u));
            continue;
        }
        PathMaterial material = materials[face.verticesAndMaterial.w];
        uint flags = uint(material.coverageFlagsModel.z);
        uint side = flags & 3u;
        bool front = dot(ray.direction.xyz, as_type<float4>(face.geometricBits).xyz) < 0;
        if (material.transmissionIorThin.z == -2.f) {
            /*
             * The first outward crossing can reveal a camera inside the
             * volume. Recover that segment before removing the medium so
             * a collision keeps it active for shadow and continuation rays.
             */
            const float3 sigma   = material.absorption.xyz;
            const float3 scatter = material.specularMetalness.xyz;
            const float  moment  = dot(scatter, float3(1.f / 3.f)) * material.specularMetalness.w;
            const float3 source  = float3(material.coverageFlagsModel.xy, material.transmissionIorThin.w);
            const bool emits = NXR_RENDER_PATH_VOLUME_SCATTER && sampleMedium && any(source != 0);
            const bool recover = NXR_RENDER_PATH_VOLUME_SCATTER && sampleMedium && !front &&
                                 hit.distance > 0 && medium.layers_ == 0 && medium.emitters_ == 0 &&
                                 (emits || any(scatter > 0));
            if (front || recover) {
                medium.extinction_ += sigma;
                if (emits) {
                    ++medium.emitters_;
                    medium.emission_ += source;
                }
                if (NXR_RENDER_PATH_VOLUME_SCATTER && any(sigma > 0)) {
                    ++medium.layers_;
                }
                if (NXR_RENDER_PATH_VOLUME_SCATTER && sampleMedium && any(scatter > 0)) {
                    ++medium.scattering_layers_;
                    medium.material_xor_ ^= face.verticesAndMaterial.w;
                    medium.scattering_ += scatter;
                    medium.moment_ += moment;
                }
            }
            if (!front) {
                if (recover) {
                    if (PathTransportInterval(medium, 0, hit, true, emissionOnly, sampleKey,
                                              flights, rng, absorption, weight, radiance)) {
                        return hit;
                    }
                } else {
                    weight *= PathTransmittance(max(sigma - medium.extinction_, 0.f), hit.distance);
                }
                /*
                 * Signed sources may cancel while both remain active.
                 * Only the final exit discards the accumulated residual.
                 */
                if (emits && medium.emitters_ > 0) {
                    medium.emission_ = --medium.emitters_ == 0
                        ? float3(0) : medium.emission_ - source;
                }
                medium.extinction_ = max(medium.extinction_ - sigma, 0.f);
                if (NXR_RENDER_PATH_VOLUME_SCATTER && sampleMedium &&
                    any(scatter > 0) && medium.scattering_layers_ > 0) {
                    medium.material_xor_ ^= face.verticesAndMaterial.w;
                    if (--medium.scattering_layers_ == 0) {
                        medium.scattering_ = float3(0);
                        medium.moment_ = 0;
                        medium.material_xor_ = 0u;
                    } else {
                        /*
                         * An unmatched exit can leave a partial set. Null
                         * materials store the exclusive draw limit in IOR.
                         */
                        if (medium.scattering_layers_ == 1u &&
                            medium.material_xor_ >= uint(material.transmissionIorThin.y)) {
                            medium.material_xor_ = 0xffffffffu;
                        }
                        medium.scattering_ = max(medium.scattering_ - scatter, 0.f);
                        medium.moment_ -= moment;
                    }
                }

                /*
                 * After overlapping media, even a tiny positive remainder
                 * would extinguish a ray on its way to a distant source.
                 */
                if (NXR_RENDER_PATH_VOLUME_SCATTER && any(sigma > 0) && medium.layers_ > 0) {
                    if (--medium.layers_ == 0) {
                        medium.extinction_ = float3(0);
                        medium.scattering_ = float3(0);
                        medium.moment_ = 0.f;
                        medium.scattering_layers_ = 0u;
                        medium.material_xor_ = 0u;
                    }
                }
            }
        } else if ((side != 0 || front) && (side != 1 || !front)) {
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
            if ((rayFlags & kPathTransparentBits) != kPathTransparentBits) {
                rayFlags += 512u;
            }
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

#if NXR_RENDER_PATH_OCCLUSION
/**
 * @brief Fold the southern octahedron onto the four corners of the normal square.
 * @param uv Coordinates on the lower or upper projection.
 * @return Reflected coordinates with zero on the positive side of each axis.
 */
float2 PathFoldOctahedron(float2 uv) {
    return select(1.f - abs(uv.yx), abs(uv.yx) - 1.f, uv < 0.f);
}

/**
 * @brief Carry a custom normal in one SVM lane without changing the register layout.
 * @param normal Linked world-space direction before normalization.
 * @return An exact 24-bit numeric code or -2 for a degenerate direction.
 */
float PathPackNormal(float3 normal) {
    const float scale = max(abs(normal.x), max(abs(normal.y), abs(normal.z)));
    if (!(scale > 0.f) || !isfinite(scale)) {
        return -2.f;
    }
    normal /= scale;
    const float2 uv = normal.xy / (abs(normal.x) + abs(normal.y) + abs(normal.z));
    const float2 code = round((normal.z < 0.f ? PathFoldOctahedron(uv) : uv) * 2047.f) + 2047.f;
    return code.x + code.y * 4096.f;
}

/**
 * @brief Restore the orientation of the supplied normal.
 * @param code Nonnegative numeric code from a normal instruction.
 * @return Unit vector in world space.
 */
float3 PathUnpackNormal(uint code) {
    const float2 uv = (float2(code & 4095u, code >> 12u) - 2047.f) / 2047.f;
    const float z = 1.f - abs(uv.x) - abs(uv.y);
    return normalize(float3(z < 0.f ? PathFoldOctahedron(uv) : uv, z));
}

/**
 * @brief Filter material probes by source triangle and optionally by object instance.
 * @param inputs Identity of the current hit and ownership lookup.
 * @param id Candidate triangle.
 * @param excluded Triangle to skip, or the miss tag for a custom origin.
 * @param owner First draw of the required instance, negative for scene-wide queries.
 * @param visibility Apply the additional coplanar edge guard only to ambient occlusion.
 * @return True if this candidate belongs to the requested visibility set.
 */
bool PathAcceptProbe(thread const PathOcclusionInputs& inputs, uint id, uint excluded,
                     float owner, bool visibility) {
    if (id == excluded ||
        (owner >= 0.f && inputs.objects[inputs.faces[id].verticesAndMaterial.w].x != owner)) {
        return false;
    }
#if NXR_RENDER_TRACE_NATIVE
    if (!visibility) {
        return true;
    }
    /*
     * A rounded hardware hit can lie just behind its source plane. At grazing
     * angles that error becomes an arbitrarily long apparent travel distance.
     * An indexed neighbor sharing both an edge and the same plane cannot block
     * a ray leaving that plane. Preserve folds and disconnected parallel sheets.
     */
    const uint4 source = inputs.faces[inputs.source].verticesAndMaterial;
    const uint4 candidate = inputs.faces[id].verticesAndMaterial;
    if (source.w == candidate.w) {
        const uint commonVertices = uint(any(candidate.xyz == uint3(source.x))) +
                                    uint(any(candidate.xyz == uint3(source.y))) +
                                    uint(any(candidate.xyz == uint3(source.z)));
        if (commonVertices >= 2u) {
            const float3 a = as_type<float4>(inputs.faces[inputs.source].geometricBits).xyz;
            const float3 b = as_type<float4>(inputs.faces[id].geometricBits).xyz;
            if (all(abs(cross(a, b)) <= float3(0x1p-21f))) {
                return false;
            }
        }
    }
#endif
    return true;
}

/**
 * @brief Traverse a bounded material query without evaluating a second shader graph.
 * @tparam AnyHit Stop at the first blocker for ambient occlusion.
 * @param inputs Currently bound acceleration structure and hit identity.
 * @param segment World-space ray retaining the supplied direction length.
 * @param excluded Originating triangle, or the miss tag for a custom origin.
 * @param owner Object filter, or a negative value for global visibility.
 * @return Closest eligible triangle, any blocker, or the miss tag at the limit.
 */
template<bool AnyHit>
TraceHit PathTraceProbe(thread const PathOcclusionInputs& inputs, TraceRay segment,
                        uint excluded, float owner) {
    TraceHit hit = {segment.direction.w, 0.f, 0.f, kPathMiss};
#if NXR_RENDER_TRACE_NATIVE
#if __METAL_VERSION__ >= 240
    /*
     * The acceleration structure is opaque for ordinary rays. Override it for
     * this query so rejected primitives never shorten the segment, including
     * when the local object is hidden behind another instance.
     */
    intersection_params params;
    params.assume_geometry_type(geometry_type::triangle);
    params.force_opacity(forced_opacity::non_opaque);
    const ray probe(segment.origin.xyz, segment.direction.xyz, segment.origin.w, segment.direction.w);
    intersection_query<triangle_data> query(probe, inputs.acceleration, params);
    while (query.next()) {
        const uint id = query.get_candidate_primitive_id();
        const float t = query.get_candidate_triangle_distance();
        if (t >= hit.distance || !PathAcceptProbe(inputs, id, excluded, owner, AnyHit)) {
            continue;
        }
        if (AnyHit) {
            hit.primitiveIndex = id;
            query.abort();
            return hit;
        }
        /*
         * Commit only accepted candidates so a closer triangle from an
         * unrelated object cannot prune a valid local intersection.
         */
        const float2 uv = query.get_candidate_triangle_barycentric_coord();
        hit = {t, uv.x, uv.y, id};
        query.commit_triangle_intersection();
    }
#else
    /*
     * MSL 2.3 only exposes a committed hit. Advance by one representable
     * distance after rejection, skipping subnormal lower bounds flushed to zero.
     */
    while (segment.origin.w < segment.direction.w) {
        const TraceHit candidate = QueryHardwareClosest(segment, inputs.acceleration);
        if (candidate.primitiveIndex == kPathMiss ||
            PathAcceptProbe(inputs, candidate.primitiveIndex, excluded, owner, AnyHit)) {
            return candidate;
        }
        const uint nearBits = as_type<uint>(max(candidate.distance, segment.origin.w)) & 0x7fffffffu;
        segment.origin.w = as_type<float>(max(nearBits + 1u, 0x00800000u));
    }
#endif
#else
    /*
     * Test ownership before fetching the triangle. The current best hit
     * tightens both the box and triangle intervals for subsequent leaves.
     */
    const float3 inverse = 1.f / segment.direction.xyz;
    const bool regular = all(isfinite(inverse));
    for (uint index = 0; index < inputs.nodeCount;) {
        const TraceNode node = inputs.nodes[index];
        if (!IntersectsBounds(node, segment, inverse, hit.distance, regular)) {
            index = as_type<uint>(node.low.w);
            continue;
        }
        ++index;
        const uint id = as_type<uint>(node.high.w);
        if (id == kPathMiss || !PathAcceptProbe(inputs, id, excluded, owner, AnyHit)) {
            continue;
        }
        const bool closer = IntersectsTriangle(inputs.primitives[id], id, segment, hit);
        if (AnyHit && closer) {
            return hit;
        }
    }
#endif
    return hit;
}

/**
 * @brief Estimate unoccluded cosine-weighted solid angle in an independent sample stream.
 * @param inputs Traversal resources, source face and absolute path sample.
 * @param frame Unperturbed hit position and oriented shading normal.
 * @param radius Maximum travel in world units.
 * @param flags Low byte sample count, bit eight flips the hemisphere, bit nine restricts the object.
 * @param code Octahedral normal, -1 for the original normal or -2 for an invalid vector.
 * @return Fraction of unblocked rays, shared by all components of the AO color.
 */
float PathAmbientOcclusion(thread const PathOcclusionInputs& inputs, float4x3 frame,
                           float radius, uint flags, float code) {
    const uint count = flags & 255u;
    if (!(radius > 0.f) || count == 0u || code == -2.f) {
        return 1.f;
    }
    const float3 axis = code < 0.f ? frame[1] : PathUnpackNormal(uint(code));
    const float4 key(axis, radius);
    thread PathOcclusionCache& cache = *inputs.cache;
    if (flags == cache.flags && all(key == cache.normalRadius)) {
        return cache.visibility;
    }
    const float owner = (flags & 512u)
        ? inputs.objects[inputs.faces[inputs.source].verticesAndMaterial.w].x : -1.f;
    const float3 n = (flags & 256u) ? -axis : axis;
    const float3 seed = n.x == n.y && n.y == n.z ? float3(-1, 1, 1) : float3(1);
    const float3 tangent = normalize(cross(seed, n));
    const float3 bitangent = cross(n, tangent);

    /*
     * A rounded point on a shared edge can also intersect the adjacent face.
     * Exclude four units of relative roundoff along the ray, capping the
     * exclusion at 1/16384 of the probe so short-range occlusion survives.
     */
    const float3 magnitude = abs(frame[0]);
    const float scale = max(max(magnitude.x, magnitude.y), max(magnitude.z, radius));
    const float nearDistance = min(radius * 0x1p-14f, scale * 0x1p-21f);

    /*
     * Each path sample owns a disjoint block of scrambled Sobol coordinates.
     * Repeated evaluations at the same vertex therefore agree, independently
     * of the order in which MIS reads or selects the lobes.
     */
    const uint2 shifts(PathPermute(inputs.sampleKey.y ^ 0x94d32ad1u),
                       PathPermute(inputs.sampleKey.y ^ 0xe41c6a07u));
    uint visible = 0u;
    for (uint i = 0; i < count; ++i) {
        const uint index = inputs.sampleKey.x * count + i;
        const uint2 pair(index * 0x9e3779b9u, PathPascalRow(index));
        const float2 square = float2(reverse_bits(pair + shifts) >> 8u) * 0x1p-23f - 1.f;
        const bool horizontal = abs(square.x) >= abs(square.y);
        const float2 axes = horizontal ? square : square.yx;
        const float slope = axes.x == 0.f ? 0.f : axes.y / axes.x;
        const float angle = (horizontal ? slope : 2.f - slope) * (0.25f * kPathPi);
        float cosine;
        const float sine = sincos(angle, cosine);
        const float2 disk = float2(cosine, sine) * axes.x;
        const float3 direction = tangent * disk.x + bitangent * disk.y +
                                 n * sqrt(max(0.f, 1.f - dot(disk, disk)));
        const TraceRay segment = {float4(frame[0], nearDistance), float4(direction, radius)};
        const TraceHit blocker = PathTraceProbe<true>(inputs, segment, inputs.source, owner);
        visible += uint(blocker.primitiveIndex == kPathMiss);
    }
    cache.normalRadius = key;
    cache.flags = flags;
    cache.visibility = float(visible) / float(count);
    return cache.visibility;
}

/**
 * @brief Interpolate a probe hit's world normal without orienting it to the probe.
 * @param rows Vertex attributes in scene order.
 * @param face Hit triangle and outward geometric normal.
 * @param hit Barycentric location of the surface sample.
 * @return Normalized smooth vector or the outward normal on a flat triangle.
 */
float3 PathProbeNormal(const device float4* rows, PathFace face, TraceHit hit) {
    const uint3 ids = face.verticesAndMaterial.xyz;
    const float3 bary = PathBarycentric(hit);
    const float3 n = rows[ids.x].xyz * bary.x + rows[ids.y].xyz * bary.y + rows[ids.z].xyz * bary.z;
    const float squared = dot(n, n);
    return squared > 0.f && isfinite(squared) ? n * rsqrt(squared)
                                               : as_type<float4>(face.geometricBits).xyz;
}

/**
 * @brief Invert the normalized radial CDF of a planar cubic falloff.
 * @param target Uniform variate below one.
 * @return Fraction of the selected bevel radius.
 */
float PathBevelRadius(float target) {
    float x = 0.25f;
    for (uint iteration = 0u; iteration < 10u; ++iteration) {
        const float error = x * x * (10.f + x * (-20.f + x * (15.f - 4.f * x))) - target;
        const float tail = 1.f - x;
        const float slope = 20.f * x * tail * tail * tail;
        if (abs(error) < 1e-6f || slope == 0.f) {
            break;
        }
        x = saturate(x - error / slope);
    }
    return x;
}

/**
 * @brief Reservoir-sample distinct surface crossings along one bevel chord.
 * @param hits Four slots owned by this probe.
 * @param total Number of distinct crossings before truncation.
 * @param state Private random stream, advanced only on overflow.
 * @param candidate Eligible triangle in the current object placement.
 */
void PathKeepBevelHit(thread TraceHit* hits, thread uint& total, thread uint& state,
                      TraceHit candidate) {
    for (uint i = 0u; i < min(total, 4u); ++i) {
        if (hits[i].distance == candidate.distance) {
            return;
        }
    }
    uint slot = total++;
    if (slot >= 4u) {
        state = 1664525u * state + 1013904223u;
        slot = state % total;
    }
    if (slot < 4u) {
        hits[slot] = candidate;
    }
}

/**
 * @brief Collect all local crossings, including the receiver triangle itself.
 * @param inputs Current placement lookup and acceleration data.
 * @param segment Bounded chord through the sampling sphere.
 * @param owner First draw of the receiver's placement.
 * @param hits Four uniformly retained intersections.
 * @param state Per-hit reservoir sequence shared by successive disk samples.
 * @return Untruncated hit count for the reservoir correction.
 */
uint PathBevelHits(thread const PathOcclusionInputs& inputs, TraceRay segment, float owner,
                   thread TraceHit* hits, thread uint& state) {
    uint total = 0u;
#if NXR_RENDER_TRACE_NATIVE
#if __METAL_VERSION__ >= 240
    /*
     * Leave every candidate uncommitted. Committing the nearest triangle
     * would shorten the chord and discard all surfaces behind that hit.
     */
    intersection_params params;
    params.assume_geometry_type(geometry_type::triangle);
    params.force_opacity(forced_opacity::non_opaque);
    const ray probe(segment.origin.xyz, segment.direction.xyz, 0.f, segment.direction.w);
    intersection_query<triangle_data> query(probe, inputs.acceleration, params);
    while (query.next()) {
        const uint id = query.get_candidate_primitive_id();
        if (inputs.objects[inputs.faces[id].verticesAndMaterial.w].x != owner) {
            continue;
        }
        const float2 uv = query.get_candidate_triangle_barycentric_coord();
        const TraceHit candidate = {query.get_candidate_triangle_distance(), uv.x, uv.y, id};
        PathKeepBevelHit(hits, total, state, candidate);
    }
#else
    /*
     * Older native intersectors return a single committed hit. Advance
     * through distinct depths, including crossings of unrelated objects.
     */
    while (segment.origin.w < segment.direction.w) {
        const TraceHit candidate = QueryHardwareClosest(segment, inputs.acceleration);
        if (candidate.primitiveIndex == kPathMiss) {
            break;
        }
        const uint draw = inputs.faces[candidate.primitiveIndex].verticesAndMaterial.w;
        if (inputs.objects[draw].x == owner) {
            PathKeepBevelHit(hits, total, state, candidate);
        }
        const uint start = as_type<uint>(max(segment.origin.w, candidate.distance)) & 0x7fffffffu;
        segment.origin.w = as_type<float>(max(start + 1u, 0x00800000u));
    }
#endif
#else
    /*
     * Test each local leaf against the full interval. A closer crossing
     * cannot prune another contribution to the normal integral.
     */
    const float3 inverse = 1.f / segment.direction.xyz;
    const bool regular = all(isfinite(inverse));
    for (uint index = 0u; index < inputs.nodeCount;) {
        const TraceNode node = inputs.nodes[index];
        if (!IntersectsBounds(node, segment, inverse, segment.direction.w, regular)) {
            index = as_type<uint>(node.low.w);
            continue;
        }
        ++index;
        const uint id = as_type<uint>(node.high.w);
        if (id == kPathMiss || inputs.objects[inputs.faces[id].verticesAndMaterial.w].x != owner) {
            continue;
        }
        TraceHit candidate = {segment.direction.w, 0.f, 0.f, kPathMiss};
        if (IntersectsTriangle(inputs.primitives[id], id, segment, candidate)) {
            PathKeepBevelHit(hits, total, state, candidate);
        }
    }
#endif
    return total;
}

/**
 * @brief Average neighboring surface normals over three projected cubic disks.
 * @param vertices Current scene attributes and per-endpoint probe state.
 * @param frame Shading position, smooth normal, geometric normal and incident direction.
 * @param front True for an exterior receiver.
 * @param radius World-space sphere radius.
 * @param flags Bevel tag and low-byte sample budget.
 * @return Signed unit normal oriented to the receiver or its unchanged shading normal.
 */
float3 PathBevel(PathAttributes vertices, float4x3 frame, bool front, float radius, uint flags) {
    thread const PathOcclusionInputs& inputs = vertices.occlusion;
    thread PathOcclusionCache& cache = *inputs.cache;
    const uint count = flags & 255u;
    if (cache.minimumPdf < 8.f || count == 0u || !(radius > 0.f) || !isfinite(radius)) {
        return frame[1];
    }
    if (cache.flags == flags && cache.normalRadius.w == radius) {
        return cache.normalRadius.xyz;
    }

    /*
     * The first column is the selected chord axis. Swapping columns also
     * permutes the axis probabilities used by the power heuristic.
     */
    const float3 n = frame[2];
    const float3 diagonal = n.x == n.y && n.y == n.z ? float3(-1, 1, 1) : float3(1);
    const float3 t = normalize(cross(diagonal, n));
    const float3 b = cross(n, t);
    const float owner = inputs.objects[inputs.faces[inputs.source].verticesAndMaterial.w].x;
    const uint first = inputs.sampleKey.x * count;
    const uint seed = inputs.sampleKey.y;
    const uint2 shifts(PathPermute(seed ^ 0x64c6a40eu), PathPermute(seed ^ 0xd1b54a35u));
    uint state = PathPermute(seed ^ inputs.sampleKey.x ^ 0x92d68ca2u);
    float3 sum = float3(0.f);
    for (uint sample = 0u; sample < count; ++sample) {
        const uint index = first + sample;
        const uint2 pair(index * 0x9e3779b9u, PathPascalRow(index));
        const float2 uv = float2(reverse_bits(pair + shifts) >> 8u) * 0x1p-24f;
        float3x3 basis(n, t, b);
        float3 probabilities(0.5f, 0.25f, 0.25f);
        float phase = uv.x * 2.f;
        if (uv.x >= 0.75f) {
            basis = float3x3(b, t, n);
            probabilities = probabilities.zyx;
            phase = (uv.x - 0.75f) * 4.f;
        } else if (uv.x >= 0.5f) {
            basis = float3x3(t, n, b);
            probabilities = probabilities.yxz;
            phase = (uv.x - 0.5f) * 4.f;
        }
        const float disk = radius * PathBevelRadius(uv.y);
        const float height = sqrt(max(0.f, radius * radius - disk * disk));
        if (!(disk < radius && height > 0.f) || !isfinite(height)) {
            continue;
        }
        float cosine;
        const float sine = sincos(2.f * kPathPi * phase, cosine);
        const float3 offset = basis[1] * (disk * cosine) + basis[2] * (disk * sine);
        const float3 origin = frame[0] + basis[0] * height + offset;
        const TraceRay chord = {float4(origin, 0.f), float4(-basis[0], 2.f * height)};
        TraceHit hits[4];
        const uint total = PathBevelHits(inputs, chord, owner, hits, state);
        const float correction = max(1.f, float(total) * 0.25f);
        for (uint i = 0u; i < min(total, 4u); ++i) {
            const TraceHit hit = hits[i];
            const PathFace face = inputs.faces[hit.primitiveIndex];
            const float3 outward = as_type<float4>(face.geometricBits).xyz;
            const float3 pdf = probabilities * abs(outward * basis);
            const float denominator = dot(pdf, pdf);
            if (!(denominator > 0.f)) {
                continue;
            }
            /*
             * The shared radius normalization cancels in the cubic ratio.
             * Evaluate the distance to the actual surface along the chord.
             */
            const float r = length((origin - basis[0] * hit.distance) - frame[0]);
            const float ratio = max(0.f, radius - r) / (radius - disk);
            const float weight = (pdf.x / denominator) * correction * (ratio * ratio * ratio);
            sum += weight * PathProbeNormal(vertices.rows, face, hit);
        }
    }
    const float squared = dot(sum, sum);
    const float3 normal = squared > 0.f && isfinite(squared)
        ? sum * ((front ? 1.f : -1.f) * rsqrt(squared)) : frame[1];
    cache.flags = flags;
    cache.normalRadius = float4(normal, radius);
    return normal;
}

/**
 * @brief Resolve one scalar output of a material raycast at the current hit.
 * @param vertices Attributes and acceleration resources for the receiver or sampled emitter.
 * @param point Original shading point used for exact self-intersection rejection.
 * @param key Authored origin and direction, with local flag and distance in the fourth lanes.
 * @param output Hit, self, parametric distance or one component of the smooth normal.
 * @return Requested component. A miss preserves the input distance and clears other outputs.
 */
float PathRaycast(PathAttributes vertices, float3 point, TraceRay key, uint output) {
    const float limit = key.direction.w;
    const float miss = output == 2u ? limit : 0.f;
    if (!(limit > 0.f) || all(key.direction.xyz == float3(0.f)) ||
        !all(isfinite(key.direction.xyz)) || !all(isfinite(key.origin.xyz))) {
        return miss;
    }
    thread const PathOcclusionInputs& inputs = vertices.occlusion;
    thread PathOcclusionCache& cache = *inputs.cache;
    if (!all(cache.castKey.origin == key.origin) || !all(cache.castKey.direction == key.direction)) {
        const uint excluded = all(key.origin.xyz == point) ? inputs.source : kPathMiss;
        const float owner = key.origin.w != 0.f
            ? inputs.objects[inputs.faces[inputs.source].verticesAndMaterial.w].x : -1.f;

        /*
         * The shared BVH has an exclusive upper endpoint. Expand by one
         * representable value to include exact-distance hits for this node.
         * Positive IEEE floats are ordered by their bits. Keep infinity
         * unchanged on Metal language versions without nextafter.
         */
        const float upper = as_type<float>(min(as_type<uint>(limit) + 1u, as_type<uint>(kPathInfinity)));
        const TraceRay segment = {float4(key.origin.xyz, 0.f),
                                  float4(key.direction.xyz, upper)};
        cache.castHit = PathTraceProbe<false>(inputs, segment, excluded, owner);
        cache.castKey = key;
    }
    const TraceHit hit = cache.castHit;
    if (hit.primitiveIndex == kPathMiss) {
        return miss;
    }
    if (output == 0u || output == 2u) {
        return output == 0u ? 1.f : hit.distance;
    }
    const PathFace face = inputs.faces[hit.primitiveIndex];
    const uint draw = face.verticesAndMaterial.w;
    if (output == 1u) {
        const uint source = inputs.faces[inputs.source].verticesAndMaterial.w;
        return float(inputs.objects[source].x == inputs.objects[draw].x);
    }
    /*
     * Use the unperturbed vertex normals. The incident side is determined
     * by winding even when an interpolated normal crosses the tangent plane.
     */
    const float3 outward = as_type<float4>(face.geometricBits).xyz;
    const float3 normal = PathProbeNormal(vertices.rows, face, hit);
    const float side = dot(outward, key.direction.xyz) > 0.f ? -1.f : 1.f;
    return normal[output - 3u] * side;
}
#endif

/**
 * @brief Interpolation inputs shared by mapped closure weights and material channels.
 */
struct PathMaskInputs {
    PathAttributes vertices;
    uint3 indices;
    float3 bary;

    /*
     * The hit owns this register file. A joint program leaves all of its
     * roots live, while independent programs reuse it as temporary storage.
     */
    thread float* lanes;
};

/**
 * @brief Execute a material channel or the complete signal stream for a closure set.
 * @param instructions First row in the current device buffer.
 * @param length Number of contiguous instructions.
 * @param travel Distance to the hit in world space.
 * @param incident Absolute cosine at the hit.
 * @param outside True for rays incident from outside.
 * @param history Event, transparent and portal fields in X, other scattering depths in YZW.
 * @param camera Hit relative to the eye, with positive forward depth.
 * @param frame Unperturbed world-space vectors of the hit.
 * @param masks Triangle, attribute table and the current endpoint's registers.
 * @return Color or broadcast scalar for an independent program. Joint programs use the lanes.
 */
float3 PathEvaluateProgram(const device float4* instructions, uint length, float travel,
                           float incident, bool outside, uint4 history, float4 camera,
                           float4x3 frame, PathMaskInputs masks) {
    thread float* lanes = masks.lanes;
    float result = 0.0f;
#if NXR_RENDER_PATH_OCCLUSION
    /*
     * The first two rows of a raycast stage vector operands outside the
     * scalar lane file. Only the terminal row owns a destination register.
     */
    TraceRay cast{};
#endif
#if NXR_RENDER_PATH_CLOSURES
    /*
     * Image addresses fit in the exact integer range of an instruction float.
     * Reserve the high bit of the cache key for program-supplied coordinates.
     * Only those reads need to compare UVs at this fixed shading point.
     */
    uint cachedBlock = 0u;
    float2 cachedUv = float2(0.0f);
    float4 cachedTexel = float4(0.0f);
#endif
    for (uint i = 0; i < min(512u, length); ++i) {
        const float4 row = instructions[i];
        const uint flags = uint(row.x);
        const uint operation = flags & 63u;
        const float x = (flags & 64u) ? lanes[uint(row.y)] : row.y;
        const float y = (flags & 128u) ? lanes[uint(row.z)] : row.z;
        const float z = (flags & 256u) ? lanes[uint(row.w)] : row.w;
#if NXR_RENDER_PATH_OCCLUSION
        if (operation == 0u) {
            result = PathPackNormal(float3(x, y, z));
        } else
#endif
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
                case 43: result = tanh(clamp(x, -10.0f, 10.0f)); break;
                case 44: result = x * 0.01745329252f; break;
                case 45: result = x * 57.29577951f; break;

                /*
                 * Gamma preserves negative radiance except at zero exponent.
                 * Keep the dominant channel's hue in signed sixths of a turn.
                 */
                case 53: result = y == 0.0f ? 1.0f : (x > 0.0f ? pow(x, y) : x); break;
                case 54: {
                    const float peak = max(x, max(y, z));
                    const float span = peak - min(x, min(y, z));
                    if (span == 0.0f) {
                        result = 0.0f;
                    } else {
                        const float offset = peak == x ? 0.0f : (peak == y ? 2.0f : 4.0f);
                        const float delta = peak == x ? y - z : (peak == y ? z - x : x - y);
                        result = offset + delta / span;
                    }
                    break;
                }

                /*
                 * Receive wrapped phase, chroma and gray. Only the hue weight is bounded.
                 */
                case 55: result = saturate(abs(x - 3.0f) - 1.0f) * y + z; break;
                case 56: result = saturate(2.0f - abs(x - 2.0f)) * y + z; break;
                case 57: result = saturate(2.0f - abs(x - 4.0f)) * y + z; break;
                case 46: return float3(x,y,z);
#if NXR_RENDER_PATH_OCCLUSION
                case 52: {
                    if (flags & 512u) {
                        if ((flags >> 10u) == 0u) {
                            cast.origin.xyz = float3(x, y, z);
                        } else {
                            cast.direction.xyz = float3(x, y, z);
                        }
                        continue;
                    }
                    cast.origin.w = z;
                    cast.direction.w = x;
                    result = PathRaycast(masks.vertices, frame[0], cast, uint(y));
                    break;
                }
                case 63: {
                    const uint settings = uint(y);
                    if (settings & 1024u) {
                        result = PathBevel(masks.vertices, frame, outside, x, settings)[uint(z)];
                    } else {
                        result = PathAmbientOcclusion(masks.vertices.occlusion, frame, x, settings, z);
                    }
                    break;
                }
#endif
                case 47: {
                    const uint socket = uint(x);
                    const uint transmitted = NXR_RENDER_PATH_VOLUME_SCATTER ? history.w & 65535u : history.w;
                    const uint scattered = NXR_RENDER_PATH_VOLUME_SCATTER ? history.w >> 16u : 0u;
                    if (socket < 8u) result = float((history.x >> socket) & 1u);
                    else if (socket == 8u) result = travel;
                    else if (socket == 9u) result = float(history.y + history.z + transmitted + scattered +
                                                          uint((history.x & 258u) != 0u));
                    else if (socket == 10u) result = float(history.y);
                    else if (socket == 11u) result = float(history.z);
                    else if (socket == 12u) result = float((history.x & kPathTransparentBits) >> 9u);
                    else if (socket == 13u) result = float(transmitted);
                    else if (socket == 14u) result = float(history.x >> 26u);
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
                case 48:
                case 58:
                case 59:
                case 60:
                case 61:
                case 62: {
                    const uint block = uint(x);
                    if (operation == 58u && (flags & 512u)) {
                        result = PathIes(masks.vertices, block, float2(y, z));
                        break;
                    }
                    const bool explicitUv = operation != 48u;
                    const uint key = block | (explicitUv ? 0x80000000u : 0u);
                    const float2 uv = float2(y, z);
                    if (cachedBlock != key || (explicitUv && any(uv != cachedUv))) {
                        cachedTexel = PathImageAtHit(masks.vertices, block, masks.indices,
                                                     masks.bary, explicitUv, uv);
                        cachedBlock = key;
                        cachedUv = uv;
                    }
                    /*
                     * The explicit UV may use lanes that become the RGBA
                     * destination. Both coordinates were read above. Skip
                     * the scalar tail so it cannot overwrite the red lane.
                     */
                    if (operation == 62u) {
                        const uint first = flags >> 10u;
                        lanes[first] = cachedTexel.r;
                        lanes[first + 1u] = cachedTexel.g;
                        lanes[first + 2u] = cachedTexel.b;
                        lanes[first + 3u] = cachedTexel.a;
                        continue;
                    }
                    result = cachedTexel[explicitUv ? operation - 58u : uint(y)];
                    break;
                }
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
 * @param sample Mesh attributes, triangle weights and the current SVM registers.
 * @return Multiplier in scene-linear space.
 */
float3 PathRayGain(const device float4* term, float3 normal, float3 outgoing, bool exterior,
                   float lengthToHit, uint4 history, float4 camera, float4x3 frame, PathMaskInputs sample) {
    float4 axis = term[0];
    if (axis.w == 0.0f) {
        return float3(1.0f);
    }
    float4 start = term[1];
    const bool linked = NXR_RENDER_PATH_CLOSURES && axis.w == -0.375f;
    if (axis.w == -0.5f || axis.w == -0.25f || linked) {
        /*
         * The output registers store the raw signal. Mapping between
         * endpoints and clamping remain local to the consuming channel.
         */
        float power = axis.z;
        if (axis.w == -0.25f || linked) {
            float3 output;
            if (linked) {
                output = float3(sample.lanes[uint(axis.x)], sample.lanes[uint(axis.y)],
                                sample.lanes[uint(axis.z)]);
            } else {
                output = PathEvaluateProgram(term + uint(axis.x), uint(axis.y), lengthToHit,
                                             abs(dot(normal, outgoing)), exterior, history, camera,
                                             frame, sample);
            }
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

/**
 * @brief Resolve one root or leaf at an accepted hit, including its mapped shading frame.
 * @param ray Incident ray with the camera near offset in its origin.
 * @param hit Triangle, distance and barycentric coordinates.
 * @param vertices Vertex attributes and texture bindings.
 * @param faces Triangle metadata in traversal order.
 * @param material Unmodified optical parameters of the current surface.
 * @param history Ray event flags and bounce counters.
 * @param camera Eye-relative point and ray footprint.
 * @param lanes Current hit's joint outputs or private workspace for independent programs.
 * @return Shading inputs before applying branch weights and GGX compensation.
 */
PathSurface PathReadSurface(
    TraceRay ray,
    TraceHit hit,
    PathAttributes vertices,
    const device PathFace* faces,
    PathMaterial material,
    uint4 history,
    float4 camera,
    thread float* lanes) {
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
    float diffuseWidth = material.transmissionIorThin.x > 0.f ? 0.f : material.absorption.z;
    uint extra = uint(material.absorption.w);
    if (NXR_RENDER_PATH_COLOR_MAP != 0 && extra != 0u) {
        float diffuseGain = 1.f;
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
        emission = PathEmission(vertices, extra, indices, weights);
        if ((uint(material.coverageFlagsModel.z) & 16u) != 0u) {
            const device float4* terms = vertices.rows + extra + 6u;
            const PathMaskInputs sample = {vertices, indices, weights, lanes};
            float3 view = -ray.direction.xyz;
            // Only camera rays have a near-plane offset. Intersection retries work on a copy.
            float travel = max(0.0f, hit.distance - ray.origin.w);
            material.colorRoughness.xyz *= PathRayGain(terms, normal, view, front, travel, history, camera, rawHit, sample);
            emission.xyz *= PathRayGain(terms + 3u, normal, view, front, travel, history, camera, rawHit, sample);
            /*
             * Portal sockets reuse both scalar channels as signed XYZ vectors.
             * Keep the complete output of each program before width clamping.
             */
            const float3 width = PathRayGain(terms + 6u, normal, view, front, travel,
                                             history, camera, rawHit, sample);
            const float3 metal = PathRayGain(terms + 9u, normal, view, front, travel,
                                             history, camera, rawHit, sample);
            if (material.coverageFlagsModel.w == float(kPathPortal)) {
                material.specularMetalness.xyz *= width;
                material.absorption.xyz *= metal;
            } else {
                gains *= float2(width.x, metal.x);
                diffuseGain = width.y;
                /*
                 * Only bound, independent responses can have a signed
                 * normal program after the four fixed headers. Evaluate it
                 * after the gains, using the original hit for every input.
                 */
                if (terms[2].w > 0.f) {
                    const float3 authored = PathEvaluateProgram(
                        terms + 12u, uint(terms[2].w), travel, abs(dot(rawHit[1], view)),
                        front, history, camera, rawHit, sample);
                    const float squared = dot(authored, authored);
                    if (squared > 0.f && isfinite(squared) && dot(authored, geometric) > 0.f &&
                        dot(authored, view) > 0.f) {
                        normal = authored * rsqrt(squared);
                        /*
                         * The diffuse visibility term measures the lobe against
                         * the smooth hit, independent of how the normal was authored.
                         */
                        const float alignment = dot(rawHit[1], normal);
                        if (alignment < 1.f) {
                            const float slope = 1.f / max(alignment * alignment, 1e-20f) - 1.f;
                            bump = float4(rawHit[1], saturate(slope * 0.125f));
                        }
                    }
                }
            }
        }

        /*
         * Construct the anisotropic basis only after choosing the final lobe normal.
         */
        brush = PathBrush(vertices, extra, indices, weights, normal);

        /*
         * Standalone Diffuse uses the full range of the green channel and hit gain.
         * Do not apply the microfacet width floor to this lobe.
         */
        const float kind = material.coverageFlagsModel.w;
        const bool glass = (uint(material.coverageFlagsModel.z) & 96u) == 96u;
        const bool opaque = material.transmissionIorThin.x == 0.f;
        if (kind == 1.f || kind == 2.f) {
            /*
             * A negative width selects the Y output of the roughness
             * terminal. The blue extinction coefficient stays independent.
             */
            const uint field = uint(vertices.rows[extra + 4u].w);
            const float width = vertices.rows[extra + 5u].w;
            float scale = kind == 1.f ? gains.x : (width < 0.f ? diffuseGain : 1.f);
            if (field != 0u) {
                scale *= PathBaseMap(vertices, field, indices, weights).r;
            }
            diffuseWidth = saturate(abs(width) * scale);
        }
        if (kind != 1.f || !opaque) {
            float floorWidth = kind >= 6 || glass ? 0.0f : 0.015f;
            material.colorRoughness.w = clamp(material.colorRoughness.w * gains.x, floorWidth, 1.0f);
        }
        if (glass || kind == 6 || kind == 7) {
            material.transmissionIorThin.y = max(1e-5f, material.transmissionIorThin.y * gains.y);
        } else {
            material.specularMetalness.w = saturate(material.specularMetalness.w * gains.y);
        }
    }
    /*
     * Allocate metal before glass. The reflection sampler sees the
     * conditional metal fraction after the glass branch has been removed.
     */
    if (NXR_RENDER_PATH_TRANSMISSION != 0 && material.transmissionIorThin.x > 0.f) {
        const float metal = material.specularMetalness.w;
        material.transmissionIorThin.x *= 1.f - metal;
        if (metal >= 1.f) {
            material.absorption.xyz = float3(0.f);
        } else if (metal > 0.f && (uint(material.coverageFlagsModel.z) & 96u) == 64u) {
            material.specularMetalness.w = metal / max(metal, 1.f - material.transmissionIorThin.x);
        }
    }
    /*
     * A single scene table serves all cloth leaves. Resolve the transform
     * after normal mapping and SVM evaluation, once per shading point.
     */
    if (material.coverageFlagsModel.w == 11.0f) {
        float2 uv = float2(saturate(-dot(normal, ray.direction.xyz)),
                           max(0.001f, material.colorRoughness.w)) * 31.0f;
        uint2 cell = min(uint2(uv), uint2(30));
        float2 t = uv - float2(cell);
        uint start = uint(material.specularMetalness.x) + cell.y * 32u + cell.x;
        const device float4* rows = vertices.rows + start;
        float3 fit = mix(mix(rows[0], rows[1], t.x), mix(rows[32], rows[33], t.x), t.y).xyz;
        if (fit.x < 1e-5f || fit.z < 1e-5f) fit = float3(0.0f);
        material.specularMetalness = float4(fit, 0.0f);
        material.colorRoughness.xyz *= fit.z;
    } else if (material.coverageFlagsModel.w == 12.0f) {
        float width = max(material.colorRoughness.w, 0.01f);
        material.specularMetalness.x = 1.0f / (width * width);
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
        NXR_RENDER_PATH_BASE_DIELECTRIC ? 2u : (material.coverageFlagsModel.w == 10.0f ? 1u : uint(material.coverageFlagsModel.w)),
            material.coverageFlagsModel.w == 10.0f ? 1.0f : 0.0f,
        NXR_RENDER_PATH_BASE_DIELECTRIC ? float3(0) : material.absorption.xyz,
        NXR_RENDER_PATH_BASE_DIELECTRIC ? 0.0f : material.transmissionIorThin.x,
        diffuseWidth,
        material.transmissionIorThin.y,
        material.transmissionIorThin.z > 0,
        material.transmissionIorThin.z < 0,
        front,
        float3(1),
        emission, uint(material.coverageFlagsModel.z) >> 5u, float4(1), float4(0, 0, 0, 1), brush, bump,
        float3(1), float3(0)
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
    /*
     * Principled uses an isotropic glass closure with the physical IOR.
     * Preserve its Fresnel tint before adjusting the specular layer.
     */
    if (NXR_RENDER_PATH_TRANSMISSION && kind == 2u && s.transmission > 0 && !s.thinWalled) {
        s.glassF0 = saturate(s.specular * (amplitude * amplitude));
        if (multi) {
            const float z = sqrt(abs(amplitude));
            const bool entering = s.front == (s.ior >= 1.0f);
            const float e = PathEnergyVolume(view, entering ? 1056u : 9504u, float2(s.roughness, cosine), z);
            const float avg = PathEnergyPlane(view, entering ? 5152u : 13600u, 16u, float2(s.roughness, z));
            s.glassScale = PathRecovery(sqrt(saturate(s.color)), e, avg);
        }
    }
    if (kind == 3u) {
        if (multi) {
            float z = sqrt(abs(amplitude));
            const bool entering = s.front == (s.ior >= 1.0f);
            float e = PathEnergyVolume(view, entering ? 1056u : 9504u, uv, z);
            float avg = PathEnergyPlane(view, entering ? 5152u : 13600u, 16u, float2(uv.x, z));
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
    if (!NXR_RENDER_PATH_DIFFUSE && surface.diffuseWidth >= 1e-5f && surface.metalness < 1.f) {
        baseColor = PathDiffuseReflectance(baseColor, surface.diffuseWidth, float2(nv, nl), dot(view, light));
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

/*
 * The fiber shear points into the view plane. At normal incidence
 * any orthogonal frame is valid, but replay needs a deterministic one.
 */
float3 PathFiberAxis(float3 n, float3 v) {
    float3 side = cross(n, v);
    if (dot(side, side) < 1e-12f) {
        side = abs(n.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
    }
    return normalize(cross(side, n));
}

float3 PathSampleReflection(PathSurface surface, float3 view, float3 variates, thread bool& diffuse) {
    float selector = variates.x;
    float azimuth = 2 * kPathPi * variates.y;
    float elevation = variates.z;
    float2 disk = float2(cos(azimuth), sin(azimuth)) * sqrt(elevation);
    if (surface.model == 11u || surface.model == 12u) {
        diffuse = true;
        float3 n = surface.normal;
        float3 x = PathFiberAxis(n, view);
        float3 direction;
        if (surface.model == 11u) {
            if (surface.specular.x == 0.0f) return float3(0.0f);
            float z = sqrt(1.0f - elevation);
            direction = normalize(x * (disk.x - z * surface.specular.y) +
                                  cross(n, x) * disk.y + n * (z * surface.specular.x));
        } else {
            float z = 1.0f - elevation;
            direction = z * n + sqrt(1.0f - z * z) *
                        (cos(azimuth) * x + sin(azimuth) * cross(n, x));
        }
        return dot(direction, surface.geometric) > 0 ? direction : float3(0.0f);
    }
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
    if (surface.model >= 6u || (surface.scattering & 3u) == 3u) {
        float alpha = surface.roughness*surface.roughness;
        return abs(PathRelativeIor(surface)-1.0f) >= 1e-4f && alpha*alpha > 2e-10f;
    }
    const bool stretched = surface.brush.w != 0 && ((surface.scattering & 3u) != 2u || surface.thinWalled);
    return surface.ior > 1 && (surface.roughness > 0.015f || stretched);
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

/*
 * Correct the scalar Fresnel proposal for spectral reflection and
 * two-boundary tinting. Total internal reflection cannot transmit.
 */
float3 PathGlassWeight(thread const PathSurface& s, float fresnel, bool reflected) {
    float a = (s.ior - 1.f) / (s.ior + 1.f);
    float t = saturate((fresnel - a*a) / (1.f - a*a));
    float3 power = mix(s.glassF0, float3(1), t);
    float mass = reflected ? fresnel : 1.f - fresnel;
    float3 tint = reflected ? power : (1.f - power) * sqrt(saturate(s.color));
    return mass > 0.f ? s.glassScale * tint / mass : float3(0);
}

float3 PathEvaluateDielectric(
    PathSurface surface, float3 view, float3 outgoing, thread float& pdf) {
    pdf = 0;
    float3 normal = surface.normal;
    float nv = dot(normal, view);
    float nl = dot(normal, outgoing);
    const bool mixed = (surface.scattering & 3u) == 2u && !surface.thinWalled;
    const bool glass = (surface.scattering & 3u) == 3u || mixed;
    if (nv <= 0 || nl == 0 || (!glass && (surface.model >= 6u ? nl > 0 : nl * dot(surface.geometric, outgoing) <= 0))) {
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
    if (!glass && surface.model < 6u && (vh <= 0 || (refracted ? lh >= 0 : lh <= 0))) {
        return float3(0);
    }
    float cosine = abs(nl);
    /*
     * Direct light at a graph boundary uses the absolute conversion on
     * the entire back hemisphere. Both Fresnel lobes share the same tint.
     */
    if (surface.model >= 6u || glass) {
        if (!glass && 1.0f-vh*vh >= eta*eta) return float3(0);
        float change = reflected ? 0.25f : abs(vh * lh) * eta * eta / norm2;
        float3 weight = surface.color * surface.glossScale;
        if (glass) {
            float reflectance = PathFresnel(abs(vh), eta, false);
            change *= reflected ? reflectance : 1.0f - reflectance;
            if (mixed) {
                weight = PathGlassWeight(surface, reflectance, reflected);
            }
        }
        if (surface.model == 7u || surface.scattering == 15u) {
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
        float3 ggx = mixed ? PathGgx(surface.roughness, nv, cosine, normal, halfVector)
                           : PathBaseGgx(surface, view, visible, halfVector, nv, cosine);
        pdf = 4.0f * change * ggx.z;
        return weight * (4.0f * change * ggx.x * ggx.y * cosine);
    }
    float3 terms = PathBaseGgx(surface, view, visible, halfVector, nv, cosine);
    float fresnel = PathFresnel(vh, eta, surface.thinWalled);
    float3 response = float3(terms.x * terms.y * cosine);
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
        radianceScale = 1 / (eta * eta);
    }
    pdf = (1 - fresnel) * terms.z * conversion;
    return (1 - fresnel) * PathDielectricTint(surface) * (response * conversion * radianceScale);
}

float3 PathEvaluate(PathSurface surface, float3 view, float3 outgoing, thread float& pdf) {
    /*
     * Thin diffuse transmission uses solid angle on the far hemisphere.
     * It remains available in pipelines that omit dielectric refraction.
     */
    if (surface.model == 11u || surface.model == 12u) {
        pdf = 0.0f;
        float3 n = surface.normal;
        float nv = dot(n, view);
        float nl = dot(n, outgoing);
        if (nv <= 0 || nl <= 0 || dot(surface.geometric, outgoing) <= 0) return float3(0.0f);
        if (surface.model == 11u) {
            float a = surface.specular.x;
            if (a == 0.0f) return float3(0.0f);
            float3 shear = surface.specular.y * PathFiberAxis(n, view);
            float3 w = a * outgoing + nl * ((1.0f - a) * n + shear);
            float scale = a / dot(w, w);
            pdf = nl * scale * scale / kPathPi;
            return surface.color * pdf;
        }
        float3 h = normalize(view + outgoing);
        float nh = dot(n, h);
        float vh = abs(dot(view, h));
        if (abs(nh) >= 0.99999f || vh <= 1e-5f) return float3(0.0f);
        float s = 1.0f / (1.0f - nh * nh);
        float spread = surface.specular.x;
        float d = spread * s * s * exp(-spread * nh * nh * s) / kPathPi;
        float g = min(1.0f, 2.0f * max(nh / vh, 1e-5f) * min(nv, nl));
        pdf = 0.5f / kPathPi;
        return surface.color * (0.25f * d * g / nv);
    }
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

PathScatter PathSampleDielectric(PathSurface surface, float3 view, float3 variates, thread uint& rng) {
    const bool mixed = (surface.scattering & 3u) == 2u && !surface.thinWalled;
    if (mixed) {
        surface.brush.w = 0.f;
    }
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
    if (rough && (surface.model == 7u || surface.scattering == 15u)) {
        if (surface.scattering == 15u) variates.x = PathRandom(rng);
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
    float fresnel = PathFresnel(cosine, eta, surface.thinWalled);
    bool reflected = selector < fresnel;
    float3 outgoing = reflect(-view, halfVector);
    if (!reflected) {
        outgoing = surface.thinWalled ? reflect(outgoing, normal) : refract(-view, halfVector, 1 / eta);
    }
    float sign = reflected ? 1.0f : -1.0f;
    if (!(sign * dot(normal, outgoing) > 0 && sign * dot(surface.geometric, outgoing) > 0)) {
        return {float3(0), float3(0), false};
    }
    if (mixed && !rough) {
        return {outgoing, PathGlassWeight(surface, fresnel, reflected), true};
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

/**
 * @brief Resolve the full angular distribution at a collision.
 * @param medium Coefficients of the active interval.
 * @param materials Packed descriptors and contiguous scattering leaves.
 * @return Single phase, mixture header or first-moment approximation for overlapping volumes.
 */
float4 PathPhaseRoot(thread const PathMedium& medium, const device PathMaterial* materials) {
    if (medium.scattering_layers_ == 1u && medium.material_xor_ != 0xffffffffu) {
        const device PathMaterial& owner = materials[medium.material_xor_];
        if (owner.transmissionIorThin.z == -2.f) {
            return owner.colorRoughness;
        }
    }
    const float total = dot(medium.scattering_, float3(1.f / 3.f));
    const float g = total > 0 ? medium.moment_ / total : 0.f;
    return float4(clamp(g, -0.999f, 0.999f), 0, 0, 0);
}

/**
 * @brief Select a direction proposal only when a path continues.
 * @param root Full phase descriptor retained for evaluating the mixture PDF.
 * @param materials Scattering leaves with normalized scalar probabilities in W.
 * @param rng Selector consumed only for a mixture.
 * @return Chosen leaf or the last positive proposal on rounding past the CDF.
 */
float4 PathSelectPhase(float4 root, const device PathMaterial* materials, thread uint& rng) {
    if (root.y != -2.f) {
        return root;
    }
    const uint first = uint(root.x);
    float residual = PathRandom(rng);
    float4 selected = float4(0);
    for (uint i = 0; i < uint(root.z); ++i) {
        const float proposal = materials[first + i].specularMetalness.w;
        if (!(proposal > 0)) {
            continue;
        }
        selected = materials[first + i].colorRoughness;
        if (residual < proposal) {
            break;
        }
        residual -= proposal;
    }
    return selected;
}

/**
 * @brief Evaluate the Fournier-Forand CDF factor and its derivative.
 * @param d Positive scaled squared sine of the half-angle.
 * @param a Precomputed power in the open unit interval.
 * @return Factor in X and derivative with respect to d in Y.
 */
float2 PathFournierTerms(float d, float a) {
    const float x = d - 1.f;
    if (abs(x) < 0.02f) {
        const float second = a * (a - 1.f) * 0.5f;
        const float third  = second * (a - 2.f) / 3.f;
        return float2(1.f - a - x * (second + x * third), -second - 2.f * x * third);
    }
    const float power = pow(d, a);
    const float slope = (power - 1.f - a * (power / d) * x) / (x * x);
    return float2((d - power) / x, slope);
}

/**
 * @brief Evaluate the continuous density of a single phase.
 * @param incoming Unit direction of propagation into the collision.
 * @param outgoing Unit direction from the event toward the next vertex.
 * @param phase HG or Draine parameters, or precomputed Fournier-Forand coefficients.
 * @return Probability per unit solid angle, excluding any delta peak.
 */
float PathPhaseDensity(float3 incoming, float3 outgoing, float4 phase) {
    if (phase.y < 0) {
        const float mu = dot(incoming, outgoing);
        if (abs(mu) >= 1 || phase.z == 0) {
            return 0.f;
        }
        const float t = 0.5f * (1.f - mu);
        const float2 terms = PathFournierTerms(phase.x * t, phase.z);
        const float slope = 1.f - terms.x + (1.f - t) * phase.x * terms.y;
        const float tail = 0.25f * phase.w * (3.f * mu * mu - 1.f);
        return max(0.f, slope + tail) / (4.f * kPathPi);
    }

    /*
     * The squared chord remains accurate inside narrow forward or backward
     * peaks. A zero angular correction keeps the original HG fast path.
     */
    const float g = phase.x;
    const float h = abs(g);
    const float3 chord = incoming - (g < 0 ? -outgoing : outgoing);
    const float denominator = (1 - h) * (1 - h) + h * dot(chord, chord);
    const float density = (1 - h) * (1 + h) / (4 * kPathPi * denominator * sqrt(denominator));
    if (phase.y == 0) {
        return density;
    }
    const float cosine = clamp(dot(incoming, outgoing), -1.f, 1.f);
    return density * (1.f + phase.y * cosine * cosine) /
           (1.f + phase.y * (1.f + 2.f * g * g) / 3.f);
}

/**
 * @brief Evaluate the scalar mixture shared by lighting and continuation MIS.
 * @param incoming Incoming unit propagation direction.
 * @param outgoing Outgoing unit direction.
 * @param root Phase parameters or descriptor of a contiguous list of leaves.
 * @param materials Leaf probabilities normalized from their mean RGB scattering.
 * @return Marginal angular density. The free flight already carries the total RGB gain.
 */
float PathPhaseMixture(float3 incoming, float3 outgoing, float4 root,
                       const device PathMaterial* materials) {
    if (root.y != -2.f) {
        return PathPhaseDensity(incoming, outgoing, root);
    }
    float pdf = 0.f;
    for (uint i = 0; i < uint(root.z); ++i) {
        const device PathMaterial& leaf = materials[uint(root.x) + i];
        const float p = leaf.specularMetalness.w;
        if (p > 0) {
            pdf += p * PathPhaseDensity(incoming, outgoing, leaf.colorRoughness);
        }
    }
    return pdf;
}

/**
 * @brief Invert the Fournier-Forand distribution by bisecting the half-angle sine.
 * @param phase Coefficients q, type, a and c for a non-degenerate distribution.
 * @param target Uniform CDF coordinate.
 * @return Cosine and sine of the sampled polar angle.
 */
float2 PathFournierAngle(float4 phase, float target) {
    float low = 0.f;
    float high = 1.f;
#pragma clang loop unroll(disable)
    for (uint step = 0; step < 20u; ++step) {
        const float mid = 0.5f * (low + high);
        const float t = mid * mid;
        const float mu = 1.f - 2.f * t;
        const float factor = PathFournierTerms(phase.x * t, phase.z).x;
        const float cdf = t + (1.f - t) * factor + phase.w * 0.125f * mu * (1.f - mu * mu);
        if (cdf < target) {
            low = mid;
        } else {
            high = mid;
        }
    }
    const float halfSine = (low + high) * 0.5f;
    const float t = halfSine * halfSine;
    return float2(1.f - 2.f * t, 2.f * sqrt(t * (1.f - t)));
}

/**
 * @brief Sample a phase lobe while retaining transverse precision near its poles.
 * @param incoming Unit direction of the previous ray.
 * @param phase Selected phase parameters at this collision.
 * @param angles First polar coordinate and fixed azimuthal coordinate.
 * @param rng Additional variates for Draine rejection sampling only.
 * @return Unit scattering direction in the world frame.
 */
float3 PathSamplePhase(float3 incoming, float4 phase, float2 angles, thread uint& rng) {
    float2 polar;
    if (phase.y < 0) {
        if (phase.z == 0) {
            return incoming;
        }
        polar = PathFournierAngle(phase, angles.x);
    } else if (phase.x == 0 && phase.y == 1) {
        const float mu = clamp(2.f * sinh(asinh(4.f * angles.x - 2.f) / 3.f), -1.f, 1.f);
        polar = float2(mu, sqrt(1.f - mu * mu));
    } else {
        /*
         * Draine multiplies the HG proposal by an even function of the
         * polar cosine. Its rejection step leaves the azimuth independent.
         */
        const float h = abs(phase.x);
        float u = angles.x;
#pragma clang loop unroll(disable)
        for (uint attempt = 0; attempt < 96u; ++attempt) {
            const float ratio = (1 - h) / (1 - h + 2 * h * u);
            const float t = clamp(2 * (1 - u) * (1 + h * u) * ratio * ratio, 0.f, 2.f);
            const float mu = phase.x < 0 ? t - 1 : 1 - t;
            if (phase.y == 0 || PathRandom(rng) < (1.f + phase.y * mu * mu) / (1.f + phase.y) ||
                attempt == 95u) {
                polar = float2(mu, sqrt(t * (2 - t)));
                break;
            }
            u = PathRandom(rng);
        }
    }
    const float azimuth = 2 * kPathPi * angles.y;
    const float3 axis = abs(incoming.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
    const float3 tangent = normalize(cross(axis, incoming));
    return normalize(tangent * (polar.y * cos(azimuth)) +
                     cross(incoming, tangent) * (polar.y * sin(azimuth)) + incoming * polar.x);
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
 * @details The descriptor and graphs live in device memory. The fixed SVM register
 * count is independent of the number of leaves. No pipeline is keyed by graph topology.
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
    thread float* lanes;

    /*
     * Bit zero records a portal, bit one a conventional leaf. Distinguishing
     * all-portal mixtures lets camera guides follow the first real surface.
     */
    uint leaf_kinds_;
};

/**
 * @brief Run a joint schedule or an independent weight in the unperturbed root frame.
 * @param set Current vertex with its own receiver or sampled-emitter register file.
 * @param offset Instruction offset relative to the root extension.
 * @param count Instruction count in rows.
 * @return Weight for a standalone stream, ignored for a joint schedule.
 */
float PathRunClosureProgram(thread const PathClosureContext& set, uint offset, uint count) {
    const uint3 indices = set.faces[set.hit.primitiveIndex].verticesAndMaterial.xyz;
    const PathMaskInputs inputs = {set.vertices, indices, PathBarycentric(set.hit), set.lanes};
    return PathEvaluateProgram(set.vertices.rows + set.block + offset, count,
                               max(0.0f, set.hit.distance - set.ray.origin.w), set.incident,
                               set.front, set.history, set.camera, set.rawHit, inputs).x;
}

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
    if (row.w > 0.0f) {
        weight = set.lanes[uint(row.w) - 1u];
    } else if (row.z > 0.0f) {
        weight = PathRunClosureProgram(set, uint(row.y), uint(row.z));
    }
    if (!(weight > 0.0f)) {
        return 0.0f;
    }
    leaf = PathReadSurface(set.ray, set.hit, set.vertices, set.faces,
                           set.materials[set.first + index], set.history, set.camera, set.lanes);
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
 * @param weight Graph weight before proposal normalization.
 * @return Proposal mass, suppressing portal closures below the weighted tint cutoff.
 */
float PathImportance(thread const PathSurface& leaf, float weight) {
    const float mean = (leaf.color.x + leaf.color.y + leaf.color.z) / 3.0f;
    if (leaf.model == kPathPortal) {
        const float mass = weight * mean;
        return mass >= 1.e-5f ? mass : 0.f;
    }
    return weight * ((leaf.scattering & 3u) == 2u ? max(0.05f, mean) : mean);
}

/**
 * @brief Evaluate emission, diffuse irradiation, denoising guides and total proposal mass.
 * @param set Receives the root's closure span and normalized sampling inputs.
 * @param emitterOnly Skip receiver lighting at a directly sampled emitter.
 * @return Root frame with accumulated radiance and the original light sampling density.
 */
PathSurface PathGatherClosures(thread PathClosureContext& set, bool emitterOnly) {
    if (NXR_RENDER_PATH_VOLUME_SCATTER && set.hit.primitiveIndex == kPathMediumHit) {
        PathSurface mediumSurface{};
        mediumSurface.position = set.ray.origin.xyz + set.ray.direction.xyz * set.hit.distance;
        mediumSurface.model = kPathMediumHit;
        return mediumSurface;
    }
#if NXR_RENDER_PATH_OCCLUSION
    /*
     * A sampled mesh emitter has its own source triangle. Its copy must not
     * change the live receiver when subsequent MIS evaluations revisit it.
     */
    set.vertices.occlusion.source = set.hit.primitiveIndex;
    set.vertices.occlusion.cache->minimumPdf = set.minimumPdf;
#endif
    const float3 offset = (set.ray.origin.xyz - set.view->eyeNear.xyz) +
                          set.ray.direction.xyz * set.hit.distance;
    set.camera.xyz = float3(dot(offset, set.view->rightOrtho.xyz), dot(offset, set.view->up.xyz),
                            dot(offset, set.view->forwardFar.xyz));
    const auto root = set.materials[set.faces[set.hit.primitiveIndex].verticesAndMaterial.w];
    PathSurface surface = PathReadSurface(set.ray, set.hit, set.vertices, set.faces, root,
                                          set.history, set.camera, set.lanes);
    if (!NXR_RENDER_PATH_CLOSURES || surface.model != 4u) {
        return surface;
    }
    set.block = uint(root.absorption.w);
    const float3 range = set.vertices.rows[set.block + 3u].xyz;
    set.first = uint(range.x);
    set.count = uint(range.y);
    set.incident = abs(dot(surface.normal, set.ray.direction.xyz));
    set.front = surface.front;
    set.rawHit = float4x3(surface.position, surface.normal, surface.geometric, -set.ray.direction.xyz);
    /*
     * A nonempty schedule replaces every independent program in this set.
     * The outputs therefore survive all subsequent visits for direct MIS,
     * proposal selection and the PDF of the continuation direction.
     */
    if (range.z > 0.0f) {
        PathRunClosureProgram(set, 6u + set.count, uint(range.z));
    }
    surface.emission.xyz = float3(0);
    surface.color = float3(0);
    float3 normals = float3(0);
    for (uint i = 0; i < set.count; ++i) {
        PathSurface leaf;
        const float weight = PathReadClosure(set, i, leaf);
        if (!(weight > 0)) {
            continue;
        }
        surface.holdout += weight * leaf.holdout;
        if (leaf.holdout > 0) continue;
        surface.emission.xyz += weight * leaf.emission.xyz;
        if (emitterOnly) {
            continue;
        }
        const float mass = PathImportance(leaf, weight);
        set.mass += mass;
        if (leaf.model == kPathPortal) {
            set.leaf_kinds_ |= uint(mass > 0.f);
            continue;
        }
        set.leaf_kinds_ |= 2u;
        surface.color += weight * leaf.color;
        normals += weight * leaf.normal;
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
    if (NXR_RENDER_PATH_VOLUME_SCATTER && surface.model == kPathMediumHit) {
        pdf = PathPhaseMixture(-view, direction, surface.dielectric, set.materials);
        return float3(pdf);
    }
    if (!NXR_RENDER_PATH_CLOSURES || !set.count) {
        return PathEvaluate(surface, view, direction, pdf);
    }
    float3 response = float3(0);
    pdf = 0.0f;
    for (uint i = 0; i < set.count; ++i) {
        PathSurface leaf;
        const float weight = PathReadClosure(set, i, leaf);
        if (!(weight > 0) || leaf.model == kPathPortal) {
            continue;
        }
        const float mass = PathImportance(leaf, weight);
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
        const float probability = PathImportance(leaf, weight) / set.mass;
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
    const bool split = dispatch.sampling.w == 2;
    uint index = split ? group : threadIndex;
    if (index >= dispatch.tile.z) {
        return;
    }
#if !NXR_RENDER_TRACE_NATIVE
    uint nodeCount = dispatch.tile.w;
#endif
    PathAttributes vertices{
        attributes,
#if NXR_RENDER_PATH_BINDLESS
        textureTable,
#endif
#if NXR_RENDER_PATH_OCCLUSION
        {faces, attributes + uint(view.filmStep.w), PATH_ACCELERATION_ARGS, uint2(0), kPathMiss, nullptr}
#endif
    };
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
    const bool traceSources = NXR_RENDER_PATH_VOLUME_SCATTER && view.filmStep.z > 0;
    /*
     * Keep first-hit guides in two trailing tile planes. Camera misses
     * contribute zero and later bounces cannot overwrite surface detail.
     */
    const bool guided = (dispatch.sampling.z & 0x80000000u) != 0;
    bool guideWritten = false;
    const uint lightCount = NXR_RENDER_PATH_ONE_LIGHT ? 1u : dispatch.sampling.z & 0x7fffffffu;
    float3 albedo = float3(0);
    float3 normalSum = float3(0);
    if (guided && dispatch.sampling.w == 0) {
        albedo = output[index + dispatch.tile.z].xyz;
        normalSum = output[index + 2u * dispatch.tile.z].xyz;
    }
    /*
     * The low nine bits in X identify the previous event. Transparent and
     * portal depths above them never consume a scattering bounce.
     */
    uint4 history = uint4(1u, 0u, 0u, 0u);
    uint bounce = 0;
    uint rng = 0;
    uint flights = 0;
    TraceRay ray{};
    float3 radiance = float3(0);
    float3 throughput = float3(1);
    PathMedium volume{};
    float3 absorption = float3(0);
    float coverage = 0;
    float scatteringPdf = 0;
    /*
     * A fresh camera or portal has no preceding scattering density. The
     * glossy filter threshold may be zero even on a sharp primary ray.
     */
    float minimumPdf = kPathInfinity;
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
        /*
         * A camera ray can cross multiple portals before its first bounce.
         * Initialize the camera and RNG just once for this entire chain.
         */
        const uint portalDepth = history.x >> 26u;
        float4 edgeOrigin = float4(0.f);
        if (bounce == 0 && portalDepth == 0u) {
            rng = pixelSeed ^ (sample * 0x85ebca6bu);
            ray = PathCameraRay(view, dispatch.frame.xy, pixelCoordinate, sample,
                                film, width, filterKey, lensKey, edgeOrigin);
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

        /*
         * The final shaded vertex retains direct lighting at full weight.
         * Its optional continuation integrates only the medium source up
         * to the first accepted surface or miss, then finishes the sample.
         */
        const bool emissionOnly = traceSources && bounce > maxBounces;
        uint flagsAtHit = history.x;
        TraceHit hit = PathIntersect(ray, edgeOrigin, float4(0.f), vertices, faces, materials, rng, flagsAtHit, true,
                                     emissionOnly, uint2(sample, pixelSeed), flights, volume, throughput,
                                     absorption, radiance, PATH_ACCELERATION_ARGS);
        history.x = flagsAtHit;
        if (!emissionOnly && hit.primitiveIndex == kPathMiss) {
            if (bounce == 0) {
                if (NXR_RENDER_PATH_SKY != 0) {
                    radiance += throughput * PathRadiance(sky, view.sky, float2(view.curvature[2].w, view.curvature[3].w), ray.direction.xyz, view.up.w);
                    coverage = 1;
                } else {
                    radiance += throughput * view.background.xyz * view.background.w;
                    coverage = view.background.w;
                }
            } else if (hasEnvironment) {
                float weight = !uniformEnvironment && scatteringPdf > 0 && previousEnvironmentChoices > 0
                    ? PathMisWeight(scatteringPdf, PathEnvironmentPdf(environmentCdf, ray.direction.xyz, uniformEnvironment) / float(previousEnvironmentChoices))
                    : 1.0f;
                radiance += throughput * PathTransmittance(absorption, ray.direction.w) *
                            PathRadiance(environment, view.environment, float2(view.curvature[0].w, view.curvature[1].w), ray.direction.xyz, 0.0f) * weight;
            }
        } else if (!emissionOnly) {
            throughput *= PathTransmittance(absorption, hit.distance);
            footprint += spread * hit.distance;
            float receiverLanes[16];
#if NXR_RENDER_PATH_OCCLUSION
            PathOcclusionCache receiverCache{};
            vertices.occlusion.sampleKey = uint2(sample, pixelSeed ^ (bounce * 0x9e3779b9u));
#endif
            PathClosureContext closures = {&view, faces, materials, vertices, ray, hit, history,
                                           minimumPdf, 0, 0, 0, 0, false, 0, float3(0),
                                           float4(0, 0, 0, footprint), {}, receiverLanes, 0u};
#if NXR_RENDER_PATH_OCCLUSION
            closures.vertices.occlusion.cache = &receiverCache;
#endif
            PathSurface surface = PathGatherClosures(closures, false);
            const bool inMedium = NXR_RENDER_PATH_VOLUME_SCATTER && surface.model == kPathMediumHit;
            if (inMedium) {
                surface.dielectric = PathPhaseRoot(volume, materials);
            }
            if (bounce == 0) {
                coverage = 1.0f - surface.holdout;
                if (coverage == 0) {
                    /*
                     * End this sample via the unlit path, retaining the threadgroup reduction.
                     */
                    surface.model = 0;
                    surface.emission = float4(0);
                    surface.color = float3(0);
                }
            }
            bool portal = surface.model == kPathPortal;
            const bool portalOnly = portal || closures.leaf_kinds_ == 1u;
            if (guided && !guideWritten && bounce == 0 && coverage > 0 && !inMedium && !portalOnly) {
                albedo += saturate(surface.color);
                normalSum += surface.normal;
                guideWritten = true;
            }
            /**
             * A visible emitter contributes even when no receiver can sample
             * it. Only a competing light proposal requires a reverse PDF.
             */
            if (any(surface.emission.xyz != 0.f)) {
                float weight = 1.0f;
                float cosine = abs(dot(surface.geometric, ray.direction.xyz));
                if (emitterCount > 0u && surface.emission.w > 0.f && scatteringPdf > 0.f &&
                    previousLightChoices > 0u && cosine > 1e-8f) {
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
                if (!inMedium && !portalOnly) {
                    radiance += throughput * (NXR_RENDER_PATH_CLOSURES && closures.count ? closures.ambient :
                                surface.color * PathAmbient(view, surface.model == 5u ? -surface.normal : surface.normal) *
                                ((1 - surface.metalness) * (1 - surface.transmission) / kPathPi));
                }
                TraceRay shadow{};
                float4 shadowTable = float4(0.f);
                float3 direct = float3(0);
                if (lightChoices > 0 && !portalOnly) {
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
                        if (!inMedium && lights[light].position.w < 0.f && lights[light].decay.y == 0.f &&
                            any(shadow.direction.xyz == 0.f)) {
                            shadowTable = float4(surface.geometric, view.filmStep.w);
                        }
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
                                    /*
                                     * Keep live receiver roots intact until mixture MIS.
                                     * Without closures the receiver has already consumed
                                     * its channels, so the same workspace is available.
                                     */
#if NXR_RENDER_PATH_CLOSURES
                                    float emitterLanes[16];
#else
                                    thread float* emitterLanes = receiverLanes;
#endif
                                    PathClosureContext sourceSet = {
                                        &view, faces, materials, vertices, probe, sampled, endpoint,
                                        minimumPdf, 0, 0, 0, 0, false, 0, float3(0),
                                        float4(0, 0, 0, footprint), {}, emitterLanes, 0u};
#if NXR_RENDER_PATH_OCCLUSION
                                    PathOcclusionCache emitterCache{};
                                    sourceSet.vertices.occlusion.cache = &emitterCache;
#endif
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
                const bool finalSourceRay = traceSources && bounce == maxBounces;
                bool active = bounce < maxBounces || finalSourceRay;
                if (active && inMedium) {
                    /*
                     * The phase and proposal densities cancel. Keep the PDF
                     * for an emitter or environment reached on the next leg.
                     * W packs volume depth above the transmission counter.
                     */
                    float2 angles;
                    if (bounce == 0 && portalDepth == 0u) {
                        const uint2 pair = uint2(azimuthOffset, radiusOffset) +
                                           sample * uint2(0xc13fa9a9u, 0x91e10da5u);
                        angles = float2(pair >> 8u) * 0x1p-24f;
                    } else {
                        angles.x = PathRandom(rng);
                        angles.y = PathRandom(rng);
                    }
                    const float4 lobe = PathSelectPhase(surface.dielectric, materials, rng);
                    const float3 next = PathSamplePhase(ray.direction.xyz, lobe, angles, rng);
                    if (!finalSourceRay) {
                        scatteringPdf = PathPhaseMixture(ray.direction.xyz, next, surface.dielectric, materials);
                        minimumPdf = min(minimumPdf, scatteringPdf);
                    }
                    if (NXR_RENDER_PATH_COLOR_MAP) {
                        history.x = (history.x & ~511u) | 128u;
                        history.w += 1u << 16u;
                    }
                    ray = PathSpawnRay(surface, next, kPathInfinity);
                } else if (active || portal || (closures.leaf_kinds_ & 1u) != 0u) {
                    bool dielectric = NXR_RENDER_PATH_TRANSMISSION != 0 && surface.transmission > 0 &&
                                      PathRandom(rng) < surface.transmission;
                    float3 variates;
                    if (portal) {
                        variates = float3(0);
                    } else if (bounce == 0 && portalDepth == 0u) {
                        uint azimuth = azimuthOffset + sample * 0xc13fa9a9u;
                        uint radius = radiusOffset + sample * 0x91e10da5u;
                        /*
                         * Stratify the first discrete portal choice over every
                         * power-of-two sample prefix. Other lobes retain their
                         * original three-dimensional angular sequence.
                         */
                        uint lobe = (closures.leaf_kinds_ & 1u) != 0u
                            ? lobeOffset ^ reverse_bits(sample ^ (sample >> 1u))
                            : lobeOffset + sample * 0x9e3779b9u;
                        variates = float3(float(lobe >> 8u), float(azimuth >> 8u), float(radius >> 8u)) * 5.960464477539063e-8f;
                    } else {
                        variates.x = bounce == 1 && portalDepth == 0u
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
                        portal = surface.model == kPathPortal;
                        dielectric = NXR_RENDER_PATH_TRANSMISSION && surface.transmission > 0 &&
                                     PathRandom(rng) < surface.transmission;
                    }

                    /*
                     * A portal is discrete. Its selection probability enters
                     * throughput once and no previous light sample competes
                     * with the ray at the destination. Retain its ray class.
                     */
                    if (portal) {
                        active = ((history.x & kPathTransparentBits) >> 9u) < 32u &&
                                 (closures.count > 0u || PathImportance(surface, 1.f) > 0.f);
                        if (active) {
                            ray = PathPortalRay(surface, ray.direction.xyz);
                            throughput *= surface.color * deltaGain;
                            history.x += (1u << 26u) | (1u << 9u);
                            scatteringPdf = 0.f;
                            minimumPdf = kPathInfinity;
                            previousLightChoices = 0u;
                            previousEnvironmentChoices = 0u;
                        }
                    } else if (active) {
                        bool diffuse = false;
                        PathScatter scatter = dielectric
                            ? PathSampleDielectric(surface, viewDirection, variates, rng)
                            : PathScatter{PathSampleReflection(surface, viewDirection, variates,
                                                               diffuse), float3(1), false};
                        float3 next = scatter.direction;
                        active = dot(next, next) > 0;
                        scatteringPdf = 0;
                        if (active && scatter.delta) {
                            throughput *= scatter.weight * deltaGain;
                        } else if (active) {
                            float pdf;
                            float3 response = PathEvaluateMixture(closures, surface, viewDirection,
                                                                 next, pdf);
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
                }
                if (active) {
                    float peak = max(throughput.x, max(throughput.y, throughput.z));
                    active = peak > 0 && isfinite(peak);
                    if (active && !portal && !finalSourceRay && bounce >= 3) {
                        float survive = sqrt(min(peak, 1.0f));
                        active = PathRandom(rng) < survive;
                        throughput /= survive;
                    }
                }
                if (any(direct != float3(0))) {
#if NXR_RENDER_TRACE_NATIVE && NXR_RENDER_PATH_OPAQUE_DOUBLE_SIDED && !NXR_RENDER_PATH_COLOR_MAP
                    /*
                     * Without triangle emitters the endpoint is never a light surface.
                     * Only binary visibility is needed for this opaque shadow ray.
                     */
                    if (shadowTable.w == 0.f) {
                        if (!QueryHardwareOcclusion(shadow, acceleration)) radiance += direct;
                    } else
#endif
                    {
                        uint shadowFlags = 2u;
                        PathMedium visibilityMedium{};
                        visibilityMedium.extinction_ = volume.extinction_;
                        visibilityMedium.layers_ = volume.layers_;
                        uint blocker = PathIntersect(
                            shadow, float4(0.f), shadowTable, vertices, faces, materials,
                            rng, shadowFlags, false, false, uint2(0), flights, visibilityMedium,
                            direct, float3(0), radiance, PATH_ACCELERATION_ARGS).primitiveIndex;
                        if (blocker == kPathMiss || blocker == lightTriangle) {
                            radiance += direct;
                        }
                    }
                }
                if (active) {
                    if (!portal) {
                        ++bounce;
                    }
                    continue;
                }
            }
        }
        sum += float4(radiance, coverage);
        ++sampleIndex;
        history = uint4(1u, 0u, 0u, 0u);
        bounce = 0;
        flights = 0;
        radiance = float3(0);
        throughput = float3(1);
        volume = {};
        absorption = float3(0);
        coverage = 0;
        guideWritten = false;
        scatteringPdf = 0;
        minimumPdf = kPathInfinity;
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
