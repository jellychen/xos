// Path sampling, BSDF evaluation and light transport shared by both Vulkan traversal modes.
const float kPathPi = 3.14159265358979323846f;
/*
 * Keep unbounded traversal finite. Some Vulkan compilers lose the
 * occlusion test when an infinite endpoint passes through the ray bias.
 * Use the same sentinel for transmittance through absorbing media.
 */
const float kPathRayLimit = 3.402823466e38f;
const uint kPathMiss = 0xffffffffu;

/**
 * @brief Identifies a sampled phase vertex with no triangle data.
 */
const uint kPathVolume = 0xfffffffeu;

/**
 * @brief Surface model reserved for a discrete portal proposal.
 */
const uint kPathPortal = 13u;

/**
 * @brief Index of the portal counter above nine event and seventeen transparency bits.
 */
const uint kPathPortalShift = 26u;

/**
 * @brief Return the number of skipped alpha hits and portal crossings.
 * @param flags Packed light path events and crossing counters.
 * @return Transparent depth, excluding the portal counter in the upper six bits.
 */
uint PathTransparentDepth(uint flags) {
    return bitfieldExtract(flags, 9, 17);
}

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
    vec4 filmStep; // Raster increments, volume source flag and draw table offset.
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

    /*
     * Matte weight affects the film independently of shadow visibility.
     */
    float holdout;
    vec3 absorption;
    float transmission;
    float diffuseWidth;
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
    vec3 glassScale;
    vec3 glassF0;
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
    view.filmStep = PathReadVector(start + 68u);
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

/**
 * @brief Construct the two procedural coordinates using a binary Pascal transform.
 * @param index Absolute sample number independent of the submission batch.
 * @param shifts Per-coordinate offsets applied before reversing the bits.
 * @return Fixed-point sample pair shared by camera, free-flight and probe sampling.
 */
uvec2 PathProceduralPair(uint index, uvec2 shifts) {
    uint row = index;
    row ^= row >> 16u;
    row ^= (row >> 8u) & 0x00ff00ffu;
    row ^= (row >> 4u) & 0x0f0f0f0fu;
    row ^= (row >> 2u) & 0x33333333u;
    row ^= (row >> 1u) & 0x55555555u;
    return bitfieldReverse(uvec2(index * 0x9e3779b9u, row * 0x85ebca6bu) + shifts);
}

/**
 * @brief Map a stratified square to a uniform disk using concentric rings.
 * @param square Two sample coordinates in [-1, 1].
 * @return Signed radius and angle in radians.
 */
vec2 PathConcentricDiskPolar(vec2 square) {
    bool vertical = abs(square.y) > abs(square.x);
    vec2 axes = vertical ? square.yx : square;
    float ratio = axes.x == 0.0 ? 0.0 : axes.y / axes.x;
    return vec2(axes.x, (vertical ? 2.0 - ratio : ratio) * 0.7853981634);
}

#include "path-occlusion.glsl"

/*
 * Per-invocation film position before the one-ULP visibility tie break.
 * A negative X disables refinement for the rest of the current camera path.
 */
vec2 pathEdgeSample;

TraceRay PathCameraRay(PathView view, uvec2 dimensions, uint pixel, uint absoluteSample,
                       uint span, uvec2 filterKey, uvec2 lensKey) {
    /*
     * Keep the rounded jitter inside the image before projection.
     */
    uint outputRow = pixel / dimensions.x;
    vec2 pixelIndex = vec2(pixel % dimensions.x, outputRow);
    vec2 first = uintBitsToFloat(floatBitsToUint(pixelIndex) + 1u);
    vec2 last = uintBitsToFloat(floatBitsToUint(pixelIndex + 1.0) - 1u);
    vec2 raster;
    uvec2 bits = uvec2(0u);
    pathEdgeSample = vec2(-1.0);
    if (span == 0u) {
        bits = PathProceduralPair(absoluteSample, filterKey);
        raster = pixelIndex + vec2(bits >> 8u) * 5.960464477539063e-8;
    } else {
        vec2 jitter = absoluteSample == 0u ? vec2(511.5 / 1022.0)
                                           : PathFilmPoint(filterKey, absoluteSample, span, 0u);
        /*
         * Preserve the rounding of the bottom-up film coordinate. Reassociating
         * the row conversion can move a point sample across a texel boundary.
         */
        precise float fromBottom = float(dimensions.y - 1u - outputRow) + jitter.y;
        precise float fromTop = float(dimensions.y) - fromBottom;
        raster = vec2(pixelIndex.x + jitter.x, fromTop);
        if (view.rightOrtho.w > 0.0) {
            bool tie = any(equal(raster, pixelIndex)) || any(equal(raster, pixelIndex + 1.0));
            if (!tie) {
                // Preserve both roundings of the inverse projection for nearest texture lookup.
                precise vec2 delta = vec2(raster.x, fromBottom) * view.filmStep.xy;
                precise vec2 xy = view.bounds.xz + delta;
                precise vec3 offset = view.rightOrtho.xyz * xy.x + view.up.xyz * xy.y;
                return TraceRay(vec4(view.eyeNear.xyz + offset, view.eyeNear.w), view.forwardFar);
            }
            pathEdgeSample = raster / vec2(dimensions);
        }
    }
    /*
     * Resolve interior ties toward increasing bottom-up film coordinates.
     * Leave the exterior boundaries clamped to the image.
     */
    vec2 interior = clamp(raster, first, last);
    if (span != 0u) {
        if (pixelIndex.x + 1.0 < float(dimensions.x) && raster.x == pixelIndex.x + 1.0)
            interior.x = uintBitsToFloat(floatBitsToUint(raster.x) + 1u);
        if (outputRow > 0u && raster.y == pixelIndex.y)
            interior.y = uintBitsToFloat(floatBitsToUint(raster.y) - 1u);
    }
    vec2 film = interior / vec2(dimensions);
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
        vec2 polar = PathConcentricDiskPolar(square);
        float phi = polar.y;
        float radius = -view.rightOrtho.w * polar.x;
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
    if (kPathVolumeScatter && surface.model == kPathVolume) {
        return TraceRay(vec4(surface.position, 0.0), vec4(direction, limit));
    }
    vec3 magnitudes = abs(surface.position);
    float bias = max(1e-6f, max(magnitudes.x, max(magnitudes.y, magnitudes.z)) * (6 * 1.1920928955078125e-7f));
    // Preserve the projected hit except when the ray nearly grazes the triangle.
    float cosine = dot(surface.geometric, direction);
    if (abs(cosine) >= 0.25f) {
        float start = bias / abs(cosine);
        return TraceRay(vec4(surface.position, start), vec4(direction, max(start, limit - bias)));
    }
    float side = cosine < 0.0f ? -1.0f : 1.0f;
    return TraceRay(vec4(surface.position + side * bias * surface.geometric, 0),
                    vec4(direction, max(0.0f, limit - bias)));
}

/**
 * @brief Restart a ray at a world-space portal destination.
 * @param leaf Portal holding the position, direction and implicit position flag.
 * @param incident Original unit direction for the zero-vector case.
 * @return Ray with the full scene range and the usual surface bias at a local exit.
 */
TraceRay PathPortalExit(PathSurface leaf, vec3 incident) {
    vec3 destination = leaf.ior == 1.0 ? leaf.position : leaf.specular;
    vec3 displacement = destination - leaf.position;

    /*
     * Scale before normalizing so a finite, nonzero socket does not disappear
     * when its squared magnitude underflows or overflows.
     */
    vec3 magnitude = abs(leaf.absorption);
    float largest = max(magnitude.x, max(magnitude.y, magnitude.z));
    vec3 direction = largest > 0.0 ? normalize(leaf.absorption / largest) : incident;
    if (dot(displacement, displacement) <= 1e-9) {
        leaf.position = destination;
        return PathSpawnRay(leaf, direction, kPathRayLimit);
    }
    return TraceRay(vec4(destination, 0.0), vec4(direction, kPathRayLimit));
}

vec3 PathBarycentric(TraceHit hit) {
    return vec3(1 - hit.u - hit.v, hit.u, hit.v);
}

/**
 * @brief Interpolate the unperturbed vertex normal for material probes.
 * @param face Intersected triangle and unflipped geometric normal.
 * @param weights Barycentric coordinates in corner order.
 * @return World-space unit vector with the geometric plane as fallback.
 */
vec3 PathProbeNormal(PathFace face, vec3 weights) {
    uvec3 indices = face.verticesAndMaterial.xyz;
    vec3 n = PathLoadAttribute(indices.x).xyz * weights.x +
             PathLoadAttribute(indices.y).xyz * weights.y +
             PathLoadAttribute(indices.z).xyz * weights.z;
    float squared = dot(n, n);
    return squared > 0.0 && PathIsFinite(squared) ? n * inversesqrt(squared)
                                                 : uintBitsToFloat(face.geometricBits.xyz);
}

#include "path-bevel.glsl"

/**
 * @brief Orient an interpolated target normal against the material ray.
 * @param hit Accepted triangle intersection with barycentric coordinates.
 * @param incoming World-space direction of the material ray.
 * @return Smooth unit normal flipped together with its face.
 */
vec3 PathRaycastNormal(TraceHit hit, vec3 incoming) {
    PathFace face = PathLoadFace(hit.primitiveIndex);
    vec3 geometric = uintBitsToFloat(face.geometricBits.xyz);
    vec3 n = PathProbeNormal(face, PathBarycentric(hit));
    return dot(geometric, incoming) > 0.0 ? -n : n;
}

/**
 * @brief Query an unnormalized material ray without shading the target.
 * @param ray Staged world position and direction with the exact parameter limit.
 * @param point Current unperturbed shading position.
 * @param source Source triangle, retained for displaced origins.
 * @param onlyLocal Restrict candidates to the receiver's mesh instance.
 * @return Closest triangle in the interval or an empty hit at the authored distance.
 */
TraceHit PathRaycast(TraceRay ray, vec3 point, uint source, bool onlyLocal) {
    if (all(equal(ray.direction.xyz, vec3(0))) || any(isnan(ray.origin.xyz)) ||
        any(isinf(ray.origin.xyz)) || any(isnan(ray.direction.xyz)) ||
        any(isinf(ray.direction.xyz))) {
        return TraceHit(ray.direction.w, 0.0, 0.0, kPathMiss);
    }
    uint table = 0u;
    uint owner = 0u;
    if (onlyLocal) {
        table = uint(uintBitsToFloat(sceneWords[sceneWords[0] + 71u]));
        owner = PathProbeOwner(table, source);
    }
    uint exclude = all(equal(point, ray.origin.xyz)) ? source : kPathMiss;

    /*
     * Both BVH implementations use an exclusive far plane. Extend this
     * query by one representable step to include an exact endpoint hit.
     */
    if (ray.direction.w < kPathRayLimit) {
        ray.direction.w = uintBitsToFloat(floatBitsToUint(ray.direction.w) + 1u);
    }
    return PathProbe(ray, exclude, table, owner, false);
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
 * @brief Resolve the image storage shared by material and photometric reads.
 * @param block First row of the relocated texture descriptor.
 * @return Address-table word offset or first row of inline texels.
 */
uint PathImageBase(uint block) {
#if NXR_TRACE_IMAGE_ADDRESSES
    /*
     * The low bit of sampling.w remains the accumulation reset flag.
     */
    uint slot = uint(PathLoadAttribute(block + 1u).w);
    return (dispatch.sampling.w >> 1u) + 2u * slot;
#else
    return block + 3u;
#endif
}

/**
 * @brief Load one raw RGBA16F texel without filtering or color conversion.
 * @param base Storage selected by PathImageBase.
 * @param index In-bounds row-major texel offset.
 * @return Four signed components expanded to calculation precision.
 */
vec4 PathHalfTexel(uint base, uint index) {
#if NXR_TRACE_IMAGE_ADDRESSES
    PathPixels image = PathPixels(uvec2(sceneWords[base], sceneWords[base + 1u]));
    return vec4(unpackHalf2x16(image.words[2u * index]),
                unpackHalf2x16(image.words[2u * index + 1u]));
#else
    uint offset = sceneWords[1] + 4u * base + 2u * index;
    return vec4(unpackHalf2x16(sceneWords[offset]), unpackHalf2x16(sceneWords[offset + 1u]));
#endif
}

/**
 * Read RGBA8 or half-float image data. Decode only RGB before filtering, keeping coverage linear.
 */
vec4 PathTexelColor(uint base, ivec2 pixel, ivec2 size, uint flags) {
    int x = PathTexel(pixel.x, size.x, flags & 3u);
    int y = PathTexel(pixel.y, size.y, (flags >> 2u) & 3u);
    uint index = uint(y * size.x + x);
    if ((flags & 64u) != 0u) {
        return PathHalfTexel(base, index);
    }
#if NXR_TRACE_IMAGE_ADDRESSES
    PathPixels image = PathPixels(uvec2(sceneWords[base], sceneWords[base + 1u]));
    vec4 color = unpackUnorm4x8(image.words[index]);
#else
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
 * @brief Resolve the descriptor's UV set and transform for implicit image inputs.
 * @param block First row of the descriptor.
 * @param uvBase First vertex UV row selected by the descriptor.
 * @param indices Hit face indices.
 * @param weights Barycentric coordinates in the same vertex order.
 * @return Normalized image position before wrapping.
 */
vec2 PathMeshUv(uint block, uint uvBase, uvec3 indices, vec3 weights) {
    vec2 uv = PathLoadAttribute(uvBase + indices.x).xy * weights.x +
              PathLoadAttribute(uvBase + indices.y).xy * weights.y +
              PathLoadAttribute(uvBase + indices.z).xy * weights.z;
    float u = dot(PathLoadAttribute(block + 1u).xyz, vec3(uv, 1));
    float v = dot(PathLoadAttribute(block + 2u).xyz, vec3(uv, 1));
    return vec2(u, v);
}

/**
 * @brief Resolve the texel taps from final normalized image coordinates.
 * @param block Descriptor address for packed or device-addressed texels.
 * @param header Descriptor dimensions, UV base and sampling flags.
 * @param uv Normalized coordinates, possibly outside the image.
 * @param fromShader Use signed cell selection for a program's image lookup.
 * @return Filtered linear RGBA.
 */
vec4 PathFilterMap(uint block, vec4 header, vec2 uv, bool fromShader) {
    ivec2 size = ivec2(header.xy);
    uint flags = uint(header.w);
    vec2 inputUv = fromShader && (flags & 16u) == 0u ? abs(uv) : uv;
    vec2 st = vec2(PathCoordinate(inputUv.x, flags & 3u), PathCoordinate(inputUv.y, (flags >> 2u) & 3u));
    vec2 point = st * vec2(size) - 0.5f;
    uint base = PathImageBase(block);
    if ((flags & 16u) == 0u) {
        ivec2 cell = ivec2(floor(point + 0.5f));
        if (fromShader) {
            // Reduce absolute UV first so the float adjacent to a seam survives wrapping.
            cell = ivec2(st * vec2(size));
            if (uv.x < 0.0 && !isinf(uv.x)) cell.x = -1 - cell.x;
            if (uv.y < 0.0 && !isinf(uv.y)) cell.y = -1 - cell.y;
        }
        return PathTexelColor(base, cell, size, flags);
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
 * @brief Evaluate a measured distribution on its nonuniform angular grid.
 * @param descriptor Relocated RGBA16F coefficient table.
 * @param angles Clipped azimuth and polar angle in radians.
 * @return Nonnegative normalized intensity before the signal applies its scale and coverage.
 */
float PathPhotometry(uint descriptor, vec2 angles) {
    /*
     * Descriptor dimensions keep the original integer counts even when an axis
     * exceeds binary16 precision. One polar interval spans two coefficient rows.
     * The azimuth has a boundary column plus three extra taps, or one axial tap.
     */
    uvec2 extent = uvec2(PathLoadAttribute(descriptor).xy);
    uint base = PathImageBase(descriptor);
    uvec2 counts = uvec2(extent.x == 2u ? 0u : extent.x - 4u, extent.y / 2u);
    vec2 t = vec2(0.0);
    uint first = extent.x + 1u;
    for (uint axis = counts.x == 0u ? 1u : 0u; axis < 2u; ++axis) {
        /*
         * Use the first interval whose right endpoint includes the angle.
         * Both bounds are stored as a high half and a scaled signed residual.
         */
        uint stride = axis == 0u ? 1u : extent.x;
        uint lo = 0u, hi = counts[axis] - 1u;
        for (;;) {
            uint mid = lo + (hi - lo) / 2u;
            vec4 knot = PathHalfTexel(base, (mid + 1u) * stride);
            vec2 bounds = knot.xz + knot.yw / 4096.0;
            if (mid < hi && angles[axis] > bounds.y) {
                lo = mid + 1u;
            } else if (mid > lo && angles[axis] <= bounds.x) {
                hi = mid - 1u;
            } else {
                float span = bounds.y - bounds.x;
                if (span > 0.0) t[axis] = (angles[axis] - bounds.x) / span;
                first += mid * (axis == 0u ? 1u : 2u * extent.x);
                break;
            }
        }
    }
    /*
     * Preserve signed polar results until the final azimuth interpolation.
     * Axially symmetric measurements need only a single pair of texels.
     */
    vec4 taps = vec4(0.0);
    uint columns = counts.x == 0u ? 1u : 4u;
    for (uint i = 0u; i < columns; ++i) {
        vec4 q = PathHalfTexel(base, first + i) + PathHalfTexel(base, first + i + extent.x) / 4096.0;
        taps[i] = q.x + t.y * (q.y + t.y * (q.z + t.y * q.w));
    }
    float result = taps.x;
    if (columns == 4u) {
        float slope = 0.5 * (taps.z - taps.x);
        float delta = taps.z - taps.y;
        float bend = 0.5 * (taps.w - taps.y) + slope - 2.0 * delta;
        float inner = delta - slope + (t.x - 1.0) * bend;
        result = taps.y + t.x * (slope + t.x * inner);
    }
    return max(0.0, result) / 2048.0;
}

/**
 * Interpolate the draw's selected UV set and sample at texel centers.
 */
vec4 PathBaseMap(uint block, uvec3 indices, vec3 weights) {
    vec4 header = PathLoadAttribute(block);
    return PathFilterMap(block, header, PathMeshUv(block, uint(header.z), indices, weights), false);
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

vec3 PathTransmittance(vec3 absorption, float distance);

/**
 * @brief Assign distinct stratified coordinates to the first two scattering intervals.
 * @param sequence Pixel seed, absolute sample and count of previous free flights.
 * @param rng Random stream reserved for subsequent flights.
 * @return Uniform coordinate covering all collision and escape probabilities.
 */
float PathIntervalSample(inout uvec3 sequence, inout uint rng) {
    uint dimension = sequence.z++;
    if (dimension > 1u) {
        return PathRandom(rng);
    }
    uint bits = dimension == 0u ? bitfieldReverse(sequence.y)
                                : PathProceduralPair(sequence.y, uvec2(0u)).y;
    uint scramble = PathPermute(sequence.x ^ (dimension == 0u ? 0x632be59bu : 0xa24baed5u));
    return float((bits ^ scramble) >> 8u) * 5.960464477539063e-8f;
}

/**
 * @brief Integrate a homogeneous RGB source along the whole segment.
 * @param source Radiance per unit length including throughput at the near endpoint.
 * @param loss Sum of the participating medium and solid attenuation rates.
 * @param tint Transmittance under the combined attenuation rate.
 * @param span Positive ray interval, possibly the distant-light sentinel.
 * @return Integrated radiance with unbounded lossless channels omitted.
 */
vec3 PathSegmentEmission(vec3 source, vec3 loss, vec3 tint, float span) {
    bvec3 absorbing = greaterThan(loss, vec3(0));
    vec3 divisor = mix(vec3(1), loss, absorbing);
    if (span >= kPathRayLimit) {
        return mix(vec3(0), source / divisor, absorbing);
    }

    /*
     * The optical-depth expansion tends to the geometric length for a
     * transparent channel. Limit its argument before squaring dense lanes.
     */
    vec3 depth = min(span * loss, vec3(0.001));
    vec3 relative = 1.0 - depth * (0.5 - depth / 6.0);
    vec3 attenuated = source * (1.0 - tint) / divisor;
    return mix(attenuated, source * (span * relative), lessThan(depth, vec3(0.001)));
}

/**
 * @brief Accumulate the deterministic source before sampling a free flight.
 * @param extinction Total loss per unit distance.
 * @param phase RGB scattering coefficients and their weighted mean cosine.
 * @param emission Source per unit length with an independent active layer count in W.
 * @param absorption Solid attenuation referenced to the origin of this ray.
 * @param nearT Start of the homogeneous segment along the ray.
 * @param end Closest geometry or ray limit, replaced by the collision if sampled.
 * @param sampleVolume Collect source contributions on camera and continuation rays.
 * @param emissionOnly Integrate the final segment without drawing another collision.
 * @param flights Path sequence for positive scattering intervals.
 * @param rng Random state for later free flights.
 * @param energy Throughput corrected by the collision or survival probability.
 * @param radiance Accumulated camera radiance.
 * @return True for scattering strictly inside the segment.
 */
bool PathSampleInterval(vec3 extinction, vec4 phase, vec4 emission, vec3 absorption,
                        float nearT, inout TraceHit end, bool sampleVolume, bool emissionOnly,
                        inout uvec3 flights, inout uint rng, inout vec3 energy,
                        inout vec3 radiance) {
    float limit = end.distance - nearT;
    if (!(limit > 0.0)) {
        return false;
    }
    vec3 survival = PathTransmittance(extinction, limit);
    if (kPathVolumeScatter && sampleVolume && any(notEqual(emission.rgb, vec3(0)))) {
        vec3 source = energy * emission.rgb;
        vec3 loss = extinction;
        vec3 tint = survival;
        if (kPathTransmission && any(greaterThan(absorption, vec3(0)))) {
            /*
             * The surface path applies solid attenuation at the next real
             * vertex. Its prefix to this segment belongs only to the source.
             */
            if (nearT > 0.0) {
                source *= PathTransmittance(absorption, nearT);
            }
            loss += absorption;
            tint = PathTransmittance(loss, limit);
        }
        radiance += PathSegmentEmission(source, loss, tint, limit);
    }
    if (!kPathVolumeScatter || !sampleVolume || emissionOnly ||
        !any(greaterThan(phase.rgb, vec3(0)))) {
        energy *= survival;
        return false;
    }
    float variate = PathIntervalSample(flights, rng);
    vec3 events = vec3(1.0) - survival;
    precise float xi = 3.0 * variate;
    float rate = extinction.r;
    if (xi >= events.r) {
        xi -= events.r;
        rate = extinction.g;
        if (xi >= events.g) {
            xi -= events.g;
            rate = extinction.b;
            if (xi >= events.b) {
                float probability = dot(survival, vec3(1.0 / 3.0));
                energy *= probability > 0.0 ? survival / probability : vec3(0);
                return false;
            }
        }
    }

    /*
     * A selected collision interval necessarily has a positive rate.
     * Reserve the endpoint for the surface even if the ray parameter
     * rounds up after adding the length of the preceding segments.
     */
    float travel = min(-log(1.0 - xi) / rate, limit);
    vec3 tint = PathTransmittance(extinction, travel);
    float density = dot(tint * extinction, vec3(1.0 / 3.0));
    energy *= density > 0.0 ? tint * phase.rgb / density : vec3(0);
    float last = uintBitsToFloat(floatBitsToUint(end.distance) - 1u);
    end = TraceHit(min(nearT + travel, last), 0.0, 0.0, kPathVolume);
    return true;
}

/**
 * @brief Reproject an orthographic film tie onto the triangle chosen by visibility.
 * @param ray Camera ray, updated only if the same triangle covers the exact sample.
 * @param hit Closest geometric hit before opacity or material evaluation.
 */
void PathRefineFilmHit(inout TraceRay ray, inout TraceHit hit) {
    PathView view = PathLoadView();
    vec3 offset = view.rightOrtho.xyz * mix(view.bounds.x, view.bounds.y, pathEdgeSample.x) +
                  view.up.xyz * mix(view.bounds.w, view.bounds.z, pathEdgeSample.y);
    TraceRay exact = TraceRay(vec4(view.eyeNear.xyz + offset, ray.origin.w), ray.direction);
#if NXR_TRACE_NATIVE
    /*
     * Native triangles live in the BLAS. Do not let a different coplanar
     * candidate replace or hide the primitive selected by the biased ray.
     */
    rayQueryEXT query;
    rayQueryInitializeEXT(query, scene, gl_RayFlagsNoOpaqueEXT, 255u,
                          exact.origin.xyz, exact.origin.w, exact.direction.xyz, exact.direction.w);
    while (rayQueryProceedEXT(query)) {
        if (rayQueryGetIntersectionTypeEXT(query, false) != gl_RayQueryCandidateIntersectionTriangleEXT) {
            continue;
        }
        if (rayQueryGetIntersectionPrimitiveIndexEXT(query, false) == hit.primitiveIndex) {
            float t = rayQueryGetIntersectionTEXT(query, false);
            if (t < exact.direction.w) {
                vec2 uv = rayQueryGetIntersectionBarycentricsEXT(query, false);
                hit = TraceHit(t, uv.x, uv.y, hit.primitiveIndex);
                ray = exact;
            }
            rayQueryTerminateEXT(query);
            break;
        }
    }
#else
    TraceHit refined = TraceHit(exact.direction.w, 0.0, 0.0, kPathMiss);
    if (TraceTriangle(exact, hit.primitiveIndex, refined)) {
        hit = refined;
        ray = exact;
    }
#endif
}

/**
 * @brief Advance past a rejected intersection, including either sign of zero
 *        on devices that flush subnormal distances.
 * @param ray Query with an unchanged origin and endpoint.
 * @param distance Rejected hit distance.
 */
void PathAdvanceMinimum(inout TraceRay ray, float distance) {
    uint nearBits = floatBitsToUint(max(ray.origin.w, distance)) & 0x7fffffffu;
    ray.origin.w = uintBitsToFloat(max(nearBits + 1u, 0x00800000u));
}

/**
 * @brief Test the open upper slab of a draw touched by a parallel shadow ray.
 * @param ray Surface shadow query at a triangle edge.
 * @param draw Candidate draw index.
 * @param bounds Receiver geometric normal in XYZ and object table offset in W.
 * @return True if the ray must travel to enter a slab it already leaves at zero.
 */
bool PathRejectShadowEdge(TraceRay ray, uint draw, vec4 bounds) {
    uint box = uint(PathLoadAttribute(uint(bounds.w) + draw).y);
    if (box == 0u) {
        return false;
    }
    vec3 upper = PathLoadAttribute(box + 1u).xyz;
    vec3 p = ray.origin.xyz;
    vec3 d = ray.direction.xyz;
    bool leaving = (d.x == 0.0 && p.x == upper.x) ||
                   (d.y == 0.0 && p.y == upper.y) ||
                   (d.z == 0.0 && p.z == upper.z);
    if (!leaving) {
        return false;
    }

    // Ray Tracing Gems offset applies only to the slab entry test.
    vec3 normal = dot(bounds.xyz, d) < 0.0 ? -bounds.xyz : bounds.xyz;
    ivec3 delta = ivec3(256.0 * normal);
    uvec3 steps = uvec3(mix(delta, -delta, lessThan(p, vec3(0.0))));
    vec3 shifted = uintBitsToFloat(floatBitsToUint(p) + steps);
    shifted = mix(shifted, p + normal * (1.0 / 65536.0), lessThan(abs(p), vec3(1.0 / 32.0)));
    vec3 lower = PathLoadAttribute(box).xyz;
    for (int axis = 0; axis < 3; ++axis) {
        if ((d[axis] > 0.0 && shifted[axis] < lower[axis]) ||
            (d[axis] < 0.0 && shifted[axis] > upper[axis])) {
            return true;
        }
    }
    return false;
}

/*
 * Extinction stores the number of nonempty layers in W. Clearing the last
 * layer exactly avoids attenuating a distant light by a rounding residual.
 */
TraceHit PathIntersect(
    inout TraceRay pathRay,
    vec4 shadowBounds,
    inout uint rng,
    inout uint rayFlags,
    bool sampleVolume,
    bool emissionOnly,
    inout uvec3 flights,
    inout vec4 extinction,
    inout vec4 phase,
    inout uvec2 contributors,
    inout vec4 emission,
    vec3 absorption,
    inout vec3 energy,
    inout vec3 radiance) {
    TraceRay ray = pathRay;
    while (ray.origin.w < ray.direction.w) {
        /*
         * An active source needs evidence of a finite interval even when
         * its next boundary lies beyond the film's far clipping plane.
         */
        bool     emitting = kPathVolumeScatter && sampleVolume && emission.w > 0.0;
        TraceRay search   = ray;
        if (emitting) {
            search.direction.w = kPathRayLimit;
        }
        TraceHit hit = PATH_QUERY(search);
        if (sampleVolume && pathEdgeSample.x >= 0.0) {
            if (hit.primitiveIndex != kPathMiss) {
                PathRefineFilmHit(ray, hit);
                pathRay.origin.xyz = ray.origin.xyz;
            }
            pathEdgeSample.x = -1.0;
        }
        if (emitting && hit.primitiveIndex == kPathMiss) {
            /*
             * A missing exit at a silhouette must not turn the remaining
             * camera range into a luminous segment.
             */
            hit.distance = ray.direction.w;
            return hit;
        }

        /*
         * Preserve the exclusive endpoint while sampling the visible interval.
         */
        if (emitting && hit.distance >= ray.direction.w) {
            hit = TraceHit(ray.direction.w, 0.0, 0.0, kPathMiss);
        }
        if (any(greaterThan(extinction.rgb, vec3(0))) || emitting) {
            if (PathSampleInterval(extinction.rgb, phase, emission, absorption, ray.origin.w,
                                   hit, sampleVolume, emissionOnly, flights, rng, energy, radiance)) {
                return hit;
            }
        }
        if (hit.primitiveIndex == kPathMiss) {
            return hit;
        }
        PathFace face = PathLoadFace(hit.primitiveIndex);
        if (shadowBounds.w > 0.0 && any(lessThanEqual(PathBarycentric(hit), vec3(1e-6))) &&
            PathRejectShadowEdge(ray, face.verticesAndMaterial.w, shadowBounds)) {
            PathAdvanceMinimum(ray, hit.distance);
            continue;
        }
        PathMaterial material = PathLoadMaterial(face.verticesAndMaterial.w);
        uint flags = uint(material.coverageFlagsModel.z);
        uint side = flags & 3u;
        bool front = dot(ray.direction.xyz, uintBitsToFloat(face.geometricBits).xyz) < 0;
        if (material.transmissionIorThin.z == -2.0) {
            /*
             * The fourth component is additive across overlapping volumes.
             * An unpaired back face reveals the medium at the camera, so
             * sample that first segment before processing its exit.
             */
            vec3 change = material.absorption.xyz;
            if (kPathVolumeScatter && sampleVolume) {
                vec4 layer = material.specularMetalness;
                layer.w *= dot(layer.rgb, vec3(1.0 / 3.0));
                uint materialId = face.verticesAndMaterial.w;
                vec3 source = vec3(material.coverageFlagsModel.xy, material.transmissionIorThin.w);
                bool emits = any(notEqual(source, vec3(0)));
                bool scatters = any(greaterThan(layer.rgb, vec3(0)));
                if (!front && hit.distance > 0.0 && extinction.w == 0.0 &&
                    emission.w == 0.0 && (emits || scatters)) {
                    extinction = vec4(change, float(any(greaterThan(change, vec3(0)))));
                    if (scatters) {
                        phase = layer;
                        contributors = uvec2(1u, materialId);
                    }
                    if (emits) {
                        emission = vec4(source, 1.0);
                    }
                    if (PathSampleInterval(change, phase, emission, absorption, 0.0, hit,
                                           true, emissionOnly, flights, rng, energy, radiance)) {
                        return hit;
                    }
                }

                /*
                 * Signed sources can cancel while both objects are active.
                 * Clear the sum exactly when its final contributor leaves.
                 */
                if (emits) {
                    if (front) {
                        emission += vec4(source, 1.0);
                    } else if (emission.w > 1.0) {
                        emission -= vec4(source, 1.0);
                    } else {
                        emission = vec4(0);
                    }
                }
                /*
                 * Track scattering objects independently of absorbers.
                 * XOR restores the single descriptor after a partial exit
                 * without requiring a per-ray material stack.
                 */
                if (scatters && front) {
                    contributors.x++;
                    contributors.y ^= materialId;
                    phase += layer;
                } else if (scatters && contributors.x > 1u) {
                    contributors.x--;
                    contributors.y ^= materialId;
                    /*
                     * For an unpaired exit the recovered owner can be outside
                     * the draw range. Keep the aggregate in that case.
                     */
                    if (contributors.x == 1u && contributors.y >= uint(material.transmissionIorThin.y)) {
                        contributors.y = 0xffffffffu;
                    }
                    phase -= layer;
                    phase.rgb = max(phase.rgb, vec3(0));
                } else if (scatters) {
                    contributors = uvec2(0u);
                    phase = vec4(0);
                }
            }
            if (!front) {
                energy *= PathTransmittance(max(change - extinction.rgb, vec3(0)), hit.distance);
            }
            extinction.rgb = max(extinction.rgb + (front ? change : -change), vec3(0));
            if (kPathVolumeScatter && any(greaterThan(change, vec3(0)))) {
                extinction.w += front ? 1.0 : -1.0;
                if (extinction.w <= 0.0) {
                    extinction = vec4(0);
                    phase = vec4(0);
                    contributors = uvec2(0u);
                }
            }
        } else if ((side != 0 || front) && (side != 1 || !front)) {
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
            if (PathTransparentDepth(rayFlags) < 0x1ffffu) {
                rayFlags += 512u;
            }
        }
        PathAdvanceMinimum(ray, hit.distance);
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

/*
 * Invocation-private registers survive the returns from PathGather and PathDirect.
 * The ray loop visits one receiver at a time. A sampled light may run its own
 * program before the receiver finishes using the original values. Index the two
 * banks directly so PathLayers arguments never copy a register array.
 */
float pathRegisters[2][16];

/**
 * @brief Select the storage for the event which owns this shading point.
 * @param events Light path flags with bit eight reserved for a sampled emitter.
 * @return The receiver bank, or the nested light bank when closure sets are enabled.
 */
uint PathRegisterBank(uint events) {
    return kPathLayers && (events & 256u) != 0u ? 1u : 0u;
}

/**
 * @brief Interpret scalar material rows from the same storage allocation as the hit.
 * @param base Address of the first instruction.
 * @param count Validated row count.
 * @param segment Distance from the previous vertex.
 * @param incidence Absolute shading cosine.
 * @param entering Whether the ray enters the object.
 * @param state Ray mask, transparency count and scattering counters.
 * @param camera Camera-relative position and pixel footprint.
 * @param hitVectors Position, normals and incoming direction at the hit.
 * @param geometry Triangle vertex indices followed by the global primitive index.
 * @param weights Barycentric weights at this intersection.
 * @return Color or scalar gain for independent programs. Shared outputs remain in the bank.
 */
vec3 PathProgram(uint base, uint count, float segment, float incidence, bool entering,
                 uvec4 state, vec4 camera, mat4x3 hitVectors, uvec4 geometry, vec3 weights) {
    uvec3 indices = geometry.xyz;
    uint bank = PathRegisterBank(state.x);
    float value = 0.0;

    /*
     * A descriptor is an exact positive integer in an instruction float.
     * Use the spare high bit to separate computed UVs from mesh UVs,
     * even for identical descriptors at this hit.
     */
    uint cachedAddress = 0u;
    vec2 cachedUv = vec2(0.0);
    vec4 cachedColor = vec4(0.0);

    /*
     * The staging rows double as the last ray's key. A zero limit invalidates
     * it, and its sign separates instance-only queries from global queries.
     * Keep the hit local to this program, including sampled light programs.
     */
    TraceRay probe = TraceRay(vec4(0), vec4(0));
    TraceHit result = TraceHit(0.0, 0.0, 0.0, kPathMiss);
    float key = 0.0;
    vec3 hitNormal = vec3(0.0);
    vec2 bevelKey = vec2(0.0);
    vec3 bevelNormal = vec3(0.0);
    for (uint pc = 0u; pc < min(count, 512u); ++pc) {
        vec4 instruction = PathLoadAttribute(base + pc);
        uint mode = uint(instruction.x);
        uint op = mode & 63u;
        float a = (mode & 64u) != 0u ? pathRegisters[bank][uint(instruction.y)] : instruction.y;
        float b = (mode & 128u) != 0u ? pathRegisters[bank][uint(instruction.z)] : instruction.z;
        float c = (mode & 256u) != 0u ? pathRegisters[bank][uint(instruction.w)] : instruction.w;
        switch (op) {
        case 0u:
            value = kPathOcclusion ? PathPackDirection(vec3(a, b, c)) : -2.0;
            break;
        case 52u: {
            if ((mode & 512u) != 0u) {
                if (kPathOcclusion) {
                    vec3 staged = vec3(a, b, c);
                    bool origin = (mode >> 10u) == 0u;
                    if (any(notEqual(staged, origin ? probe.origin.xyz : probe.direction.xyz))) {
                        key = 0.0;
                    }
                    if (origin) {
                        probe.origin.xyz = staged;
                    } else {
                        probe.direction.xyz = staged;
                    }
                }
                continue;
            }
            uint channel = uint(b);
            value = channel == 2u ? a : 0.0;
            if (!kPathOcclusion || !(a > 0.0)) {
                break;
            }
            float interval = c != 0.0 ? -a : a;
            if (interval != key) {
                probe.direction.w = a;
                result = PathRaycast(probe, hitVectors[0], geometry.w, c != 0.0);
                key = interval;
                hitNormal = vec3(0.0);
            }
            if (result.primitiveIndex == kPathMiss) {
                break;
            }
            if (channel == 0u) {
                value = 1.0;
            } else if (channel == 1u) {
                uint table = uint(uintBitsToFloat(sceneWords[sceneWords[0] + 71u]));
                value = float(PathProbeOwner(table, result.primitiveIndex) ==
                              PathProbeOwner(table, geometry.w));
            } else if (channel == 2u) {
                value = result.distance;
            } else if (channel < 6u) {
                /*
                 * A hit test needs no material or vertex fetches. Defer those
                 * until the first normal channel and reuse all three components.
                 */
                if (all(equal(hitNormal, vec3(0)))) {
                    hitNormal = PathRaycastNormal(result, probe.direction.xyz);
                }
                value = hitNormal[channel - 3u];
            }
            break;
        }
        case 63u:
            value = 1.0;
            if (kPathOcclusion) {
                if ((mode & 512u) == 0u && (uint(b) & 1024u) != 0u) {
                    if (any(notEqual(bevelKey, vec2(a, b)))) {
                        bevelKey = vec2(a, b);
                        bevelNormal = PathBevel(hitVectors[0], hitVectors[1], hitVectors[2],
                                                geometry.w, entering, a, uint(b) & 255u);
                    }
                    value = bevelNormal[uint(c)];
                } else {
                    value = PathAmbientOcclusion(hitVectors[0], hitVectors[1], geometry.w, a, uint(b), c);
                }
            }
            break;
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
        case 43u: value = tanh(clamp(a, -10.0, 10.0)); break;
        case 44u: value = radians(a); break;
        case 45u: value = degrees(a); break;

        /*
         * Keep the gamma exponent's zero case separate from signed POWER.
         * RGB ties prefer red, then green. The following math wraps the hue.
         */
        case 53u: value = b == 0.0 ? 1.0 : (a > 0.0 ? pow(a, b) : a); break;
        case 54u: {
            float peak = max(max(a, b), c);
            float span = peak - min(min(a, b), c);
            if (span == 0.0) {
                value = 0.0;
            } else {
                float numerator = peak == a ? b - c : (peak == b ? c - a : a - b);
                float sector = peak == a ? 0.0 : (peak == b ? 2.0 : 4.0);
                value = sector + numerator / span;
            }
            break;
        }

        /*
         * Reconstruct each RGB channel without clipping the resulting radiance.
         */
        case 55u: value = clamp(abs(a - 3.0) - 1.0, 0.0, 1.0) * b + c; break;
        case 56u: value = clamp(2.0 - abs(a - 2.0), 0.0, 1.0) * b + c; break;
        case 57u: value = clamp(2.0 - abs(a - 4.0), 0.0, 1.0) * b + c; break;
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
        case 48u:
        case 58u:
        case 59u:
        case 60u:
        case 61u:
        case 62u: {
            uint descriptor = uint(a);
            /*
             * The tagged red instruction takes angles, not UVs. Preserve the
             * cached image sample for the next ordinary or fused image read.
             */
            if (kPathLayers && op == 58u && (mode & 512u) != 0u) {
                value = PathPhotometry(descriptor, vec2(b, c));
                break;
            }
            bool fromShader = op != 48u;
            uint key = fromShader ? descriptor | 0x80000000u : descriptor;
            vec2 uv = vec2(b, c);
            if (kPathLayers && (key != cachedAddress || (fromShader && uv != cachedUv))) {
                vec4 header = PathLoadAttribute(descriptor);
                if (!fromShader) {
                    uv = PathMeshUv(descriptor, uint(header.z), indices, weights);
                }
                cachedColor = PathFilterMap(descriptor, header, uv, fromShader);
                cachedAddress = key;
                cachedUv = uv;
            }
            /*
             * Coalesced explicit reads own four consecutive registers. Source
             * UVs have already been consumed, so they may alias this range.
             */
            if (op == 62u) {
                uint destination = mode >> 10u;
                for (uint channel = 0u; channel < 4u; ++channel) {
                    pathRegisters[bank][destination + channel] = cachedColor[channel];
                }
                continue;
            }
            value = cachedColor[fromShader ? op - 58u : uint(b)];
            break;
        }
        case 47u: {
            uint socket = uint(a);
            uint transmissionDepth = kPathVolumeScatter ? state.w & 0xffffu : state.w;
            uint volumeDepth = kPathVolumeScatter ? state.w >> 16u : 0u;
            switch (socket) {
            case 8u: value = segment; break;
            case 9u:
                value = float(state.y + state.z + transmissionDepth + volumeDepth +
                              uint((state.x & 258u) != 0u));
                break;
            case 10u: value = float(state.y); break;
            case 11u: value = float(state.z); break;
            case 12u: value = float(PathTransparentDepth(state.x)); break;
            case 13u: value = float(transmissionDepth); break;
            case 14u: value = float(state.x >> kPathPortalShift); break;
            default: value = float((state.x >> socket) & 1u); break;
            }
            break;
        }
        default: return vec3(0.0);
        }
        if ((mode & 512u) != 0u) value = clamp(value, 0.0, 1.0);
        pathRegisters[bank][mode >> 10u] = value;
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
 * @param camera Camera-relative position with pixel footprint in W.
 * @param inputs Original geometric frame for independent channel evaluation.
 * @param ids Triangle vertex indices and source primitive index for material probes.
 * @param bary Interpolation weights at the current hit.
 * @return Linear channel gain or a unit gain if disconnected.
 */
vec3 PathChannelGain(uint start, vec3 n, vec3 v, bool front, float segment, uvec4 state,
                     vec4 camera, mat4x3 inputs, uvec4 ids, vec3 bary) {
    vec4 header = PathLoadAttribute(start);
    if (header.w == 0.0) {
        return vec3(1);
    }
    vec4 a = PathLoadAttribute(start + 1u);
    bool resolved = kPathLayers && header.w == -0.375;
    if (header.w == -0.5 || header.w == -0.25 || resolved) {
        float gain = header.z;
        if (header.w == -0.25 || resolved) {
            /*
             * A redirected channel names three live roots. The channel's
             * endpoints and clamp mode still apply to scalar signals.
             */
            vec3 tint;
            if (resolved) {
                uvec3 slots = uvec3(header.xyz);
                uint bank = PathRegisterBank(state.x);
                tint = vec3(pathRegisters[bank][slots.x], pathRegisters[bank][slots.y],
                            pathRegisters[bank][slots.z]);
            } else {
                tint = PathProgram(start + uint(header.x), uint(header.y), segment, abs(dot(n, v)),
                                   front, state, camera, inputs, ids, bary);
            }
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
    float diffuseWidth = material.transmissionIorThin.x > 0.0 ? 0.0 : material.absorption.z;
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
        emission = PathEmission(extra, indices, weights);
        bool hasResponse = (uint(material.coverageFlagsModel.z) & 16u) != 0u;
        float diffuseResponse = 1.0;
        if (hasResponse) {
            vec3 v = -ray.direction.xyz;
            float radius = max(hit.distance - ray.origin.w, 0.0);
            uvec4 geometry = uvec4(indices, hit.primitiveIndex);
            material.colorRoughness.xyz *= PathChannelGain(extra + 6u, normal, v, front, radius,
                                                          state, camera, inputs, geometry, weights);
            emission.xyz *= PathChannelGain(extra + 9u, normal, v, front, radius, state, camera,
                                            inputs, geometry, weights);
            /*
             * Portals consume signed vectors. A paired width response carries
             * the diffuse gain in Y, including when read from shared registers.
             */
            vec3 first = PathChannelGain(extra + 12u, normal, v, front, radius, state, camera,
                                         inputs, geometry, weights);
            vec3 second = PathChannelGain(extra + 15u, normal, v, front, radius, state, camera,
                                          inputs, geometry, weights);
            if (material.coverageFlagsModel.w == float(kPathPortal)) {
                material.specularMetalness.xyz *= first;
                material.absorption.xyz *= second;
            } else {
                gains *= vec2(first.x, second.x);
                diffuseResponse = first.y;

                /*
                 * An optional signed normal program follows the four response
                 * descriptors. It reads the same original frame as the gains.
                 */
                float rows = PathLoadAttribute(extra + 8u).w;
                if (rows > 0.0) {
                    vec3 axis = PathProgram(extra + 18u, uint(rows), radius, abs(dot(normal, v)),
                                            front, state, camera, inputs, geometry, weights);
                    float squared = dot(axis, axis);
                    if (squared > 0.0 && PathIsFinite(squared) &&
                        dot(axis, geometric) > 0.0 && dot(axis, v) > 0.0) {
                        vec3 original = normal;
                        normal = axis * inversesqrt(squared);
                        float cosine = dot(original, normal);
                        if (cosine < 1.0) {
                            float variance = (1.0 / max(cosine * cosine, 1e-20) - 1.0) * 0.125;
                            relief = vec4(original, clamp(variance, 0.0, 1.0));
                        }
                    }
                }
            }
        }
        grain = PathGrain(extra, indices, weights, normal);
        float model = material.coverageFlagsModel.w;
        bool glass = (uint(material.coverageFlagsModel.z) & 96u) == 96u;

        /*
         * Standalone Diffuse also uses the original roughness gain. Principled
         * keeps GGX independent. Clamp once after all diffuse factors combine.
         */
        bool standaloneDiffuse = model == 1.0;
        if (standaloneDiffuse || model == 2.0) {
            uint diffuseMap = uint(PathLoadAttribute(extra + 4u).w);
            float width = PathLoadAttribute(extra + 5u).w;
            float gain = standaloneDiffuse ? gains.x : (width < 0.0 ? diffuseResponse : 1.0);
            if (diffuseMap != 0u) {
                gain *= PathBaseMap(diffuseMap, indices, weights).r;
            }
            diffuseWidth = clamp(abs(width) * gain, 0.0, 1.0);
        }
        if (!standaloneDiffuse) {
            float minimum = model >= 6.0 || glass ? 0.0 : 0.015;
            material.colorRoughness.w = clamp(material.colorRoughness.w * gains.x, minimum, 1.0);
        }
        if (glass || model == 6.0 || model == 7.0) {
            material.transmissionIorThin.y = max(1e-5, material.transmissionIorThin.y * gains.y);
        } else {
            material.specularMetalness.w = clamp(material.specularMetalness.w * gains.y, 0.0, 1.0);
        }
    }
    /*
     * Only the nonmetal fraction can transmit. Renormalize Principled
     * reflection after the dielectric sampler takes its share.
     */
    if (kPathTransmission && material.transmissionIorThin.x > 0.0) {
        float metal = material.specularMetalness.w;
        material.transmissionIorThin.x *= 1.0 - metal;
        if (metal >= 1.0) {
            material.absorption.xyz = vec3(0);
        } else if (metal > 0.0 && (uint(material.coverageFlagsModel.z) & 96u) == 64u) {
            material.specularMetalness.w = metal / max(metal, 1.0 - material.transmissionIorThin.x);
        }
    }
    /*
     * Only material 11 consumes a pointer into the attribute buffer.
     * Clamp the integer corner while retaining a full upper-edge fraction.
     */
    if (material.coverageFlagsModel.w == 11.0) {
        vec2 p = 31.0 * vec2(clamp(dot(normal, -ray.direction.xyz), 0.0, 1.0),
                             max(material.colorRoughness.w, 0.001));
        uvec2 base = min(uvec2(p), uvec2(30));
        uint i = uint(material.specularMetalness.x) + base.x + 32u * base.y;
        vec2 f = p - vec2(base);
        vec3 low = mix(PathLoadAttribute(i), PathLoadAttribute(i + 1u), f.x).xyz;
        vec3 high = mix(PathLoadAttribute(i + 32u), PathLoadAttribute(i + 33u), f.x).xyz;
        vec3 fit = mix(low, high, f.y);
        if (min(fit.x, fit.z) < 1e-5) fit = vec3(0);
        material.specularMetalness = vec4(fit, 0.0);
        material.colorRoughness.rgb *= fit.z;
    } else if (material.coverageFlagsModel.w == 12.0) {
        float sigma = max(0.01, material.colorRoughness.w);
        material.specularMetalness.x = 1.0 / (sigma * sigma);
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
        (material.coverageFlagsModel.w == 10.0f ? 1u : uint(material.coverageFlagsModel.w)),
            material.coverageFlagsModel.w == 10.0f ? 1.0f : 0.0f,
        material.absorption.xyz,
        material.transmissionIorThin.x,
        diffuseWidth,
        material.transmissionIorThin.y,
        material.transmissionIorThin.z > 0,
        material.transmissionIorThin.z < 0,
        front,
        vec3(1),
        emission, uint(material.coverageFlagsModel.z) >> 5u, vec4(1), vec4(0,0,0,1), grain, relief,
        vec3(1), vec3(0)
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
    /*
     * Resolve the glass layer before adjusting the paint IOR. The
     * underlying glass has circular slopes even for a brushed metal.
     */
    if (kPathTransmission && model == 2u && s.transmission > 0.0 && !s.thinWalled) {
        s.glassF0 = clamp(s.specular * (a * a), 0.0, 1.0);
        if (multi) {
            float z = sqrt(abs(a));
            bool entering = (s.ior >= 1.0) == s.front;
            float energy = PathBlock(entering ? 1056u : 9504u, s.roughness, mu, z);
            float mean = PathSlice(entering ? 5152u : 13600u, 16u, s.roughness, z);
            s.glassScale = PathReturn(sqrt(clamp(s.color, 0.0, 1.0)), energy, mean);
        }
    }
    if (model == 3u) {
        if (multi) {
            float z = sqrt(abs(a));
            bool entering = (s.ior >= 1.0) == s.front;
            float energy = PathBlock(entering ? 1056u : 9504u, r, mu, z);
            float mean = PathSlice(entering ? 5152u : 13600u, 16u, r, z);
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

/*
 * Return diffuse reflectance times pi. The cosine-weighted sampling
 * density is independent of the diffuse width and medium extinction.
 */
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
    if (surface.diffuseWidth >= 1e-5 && surface.metalness < 1.0) {
        albedo = PathRoughDiffuse(albedo, surface.diffuseWidth, nv, nl, dot(view, light));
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

/*
 * Project the viewer onto the cloth plane without subtracting near-equal vectors.
 */
vec3 PathFiberTangent(vec3 n, vec3 v) {
    vec3 b = cross(n, v);
    if (dot(b, b) < 1e-12) {
        b = abs(n.z) < 0.99 ? vec3(0, 0, 1) : vec3(1, 0, 0);
    }
    return normalize(cross(b, n));
}

vec3 PathSampleReflection(PathSurface surface, vec3 view, vec3 variates, out bool choseDiffuse) {
    float selector = variates.x;
    float azimuth = 2 * kPathPi * variates.y;
    float elevation = variates.z;
    vec2 disk = vec2(cos(azimuth), sin(azimuth)) * sqrt(elevation);
    if (surface.model == 11u || surface.model == 12u) {
        choseDiffuse = true;
        vec3 n = surface.normal;
        vec3 t = PathFiberTangent(n, view);
        vec3 b = cross(n, t);
        vec3 wo;
        if (surface.model == 11u) {
            if (surface.specular.x <= 0.0) return vec3(0);
            float z = sqrt(1.0 - elevation);
            wo = normalize((disk.x - z * surface.specular.y) * t + disk.y * b +
                           z * surface.specular.x * n);
        } else {
            float z = 1.0 - elevation;
            wo = n * z + sqrt(1.0 - z * z) * (cos(azimuth) * t + sin(azimuth) * b);
        }
        return dot(surface.geometric, wo) > 0.0 ? wo : vec3(0);
    }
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
    if (surface.model >= 6u || (surface.scattering & 3u) == 3u) {
        float a = surface.roughness * surface.roughness;
        return abs(PathRelativeIor(surface)-1.0)>=1e-4 && a*a>2e-10;
    }
    bool stretched = surface.grain.w != 0.0 && (surface.thinWalled || (surface.scattering & 3u) != 2u);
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

vec3 PathDielectricTint(PathSurface surface) {
    return (surface.thinWalled || surface.tintInterface) ? surface.color : sqrt(surface.color);
}

/*
 * The probability of each branch comes from the real index. Its tint
 * and multiple-scattering recovery contribute only to throughput.
 */
vec3 PathGlassWeight(PathSurface s, float probability, bool reflected) {
    float a = (s.ior - 1.0) / (s.ior + 1.0);
    float blend = clamp((probability - a*a) / (1.0 - a*a), 0.0, 1.0);
    vec3 reflection = mix(s.glassF0, vec3(1), blend);
    float mass = reflected ? probability : 1.0 - probability;
    vec3 tint = reflected ? reflection : (1.0 - reflection) * sqrt(clamp(s.color, 0.0, 1.0));
    return mass > 0.0 ? s.glassScale * tint / mass : vec3(0);
}

vec3 PathEvaluateDielectric(
    PathSurface surface, vec3 view, vec3 outgoing, out float pdf) {
    pdf = 0;
    vec3 normal = surface.normal;
    float nv = dot(normal, view);
    float nl = dot(normal, outgoing);
    bool mixed = (surface.scattering & 3u) == 2u && !surface.thinWalled;
    bool glass = (surface.scattering & 3u) == 3u || mixed;
    if (nv <= 0 || nl == 0 || (!glass && (surface.model >= 6u ? nl > 0 : nl * dot(surface.geometric, outgoing) <= 0))) {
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
    if (!glass && surface.model < 6u && (vh <= 0 || (refracted ? lh >= 0 : lh <= 0))) {
        return vec3(0);
    }
    float cosine = abs(nl);
    if (glass || surface.model >= 6u) {
        /*
         * Weight both the projected density and response with the same
         * branch probability. Energy recovery only applies to the response.
         */
        if (!glass && 1.0-vh*vh >= eta*eta) return vec3(0);
        float jacobian = reflected ? 0.25 : abs(vh * lh) * eta * eta / norm2;
        vec3 gain = surface.color * surface.glossScale;
        if (glass) {
            float f = PathFresnel(abs(vh), eta, false);
            jacobian *= reflected ? f : 1.0 - f;
            if (mixed) {
                gain = PathGlassWeight(surface, f, reflected);
            }
        }
        if (surface.model != 7u && surface.scattering != 15u) {
            vec3 terms = mixed ? PathGgx(surface.roughness, nv, cosine, normal, halfVector)
                               : PathDirectionalGgx(surface,view,visible,halfVector,nv,cosine);
            pdf = (4.0*jacobian)*terms.z;
            return gain * (4.0*jacobian*terms.x*terms.y*cosine);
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
    vec3 response = vec3(terms.x * terms.y * cosine);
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
        radianceScale = 1 / (eta * eta);
    }
    pdf = (1 - fresnel) * terms.z * conversion;
    return (1 - fresnel) * PathDielectricTint(surface) * (response * conversion * radianceScale);
}

vec3 PathEvaluate(PathSurface surface, vec3 view, vec3 outgoing, out float pdf) {
    if (surface.model == 11u || surface.model == 12u) {
        pdf = 0.0;
        vec3 n = surface.normal;
        float nv = dot(view, n);
        float nl = dot(outgoing, n);
        if (min(nv, nl) <= 0.0 || dot(surface.geometric, outgoing) <= 0.0) return vec3(0);
        if (surface.model == 11u) {
            float a = surface.specular.x;
            if (a == 0.0) return vec3(0);
            vec3 t = PathFiberTangent(n, view);
            vec3 warped = a * outgoing + nl * ((1.0 - a) * n + surface.specular.y * t);
            float norm = a / dot(warped, warped);
            pdf = nl * norm * norm / kPathPi;
            return surface.color * pdf;
        }
        vec3 h = normalize(view + outgoing);
        float nh = dot(h, n);
        float vh = abs(dot(h, view));
        if (abs(nh) >= 0.99999 || vh <= 1e-5) return vec3(0);
        float q = surface.specular.x;
        float inv = 1.0 / (1.0 - nh * nh);
        float d = exp(-q * nh * nh * inv) * q * inv * inv / kPathPi;
        float mask = min(1.0, 2.0 * max(nh / vh, 1e-5) * min(nv, nl));
        pdf = 0.5 / kPathPi;
        return surface.color * (d * mask / (4.0 * nv));
    }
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

PathScatter PathSampleDielectric(PathSurface surface, vec3 view, vec3 variates, inout uint rng) {
    bool mixed = (surface.scattering & 3u) == 2u && !surface.thinWalled;
    if (mixed) {
        surface.grain.w = 0.0;
    }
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
    if (rough && (surface.model == 7u || surface.scattering == 15u)) {
        if (surface.scattering == 15u) variates.x = PathRandom(rng);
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
    float fraction = PathFresnel(cosine, eta, surface.thinWalled);
    bool reflected = selector < fraction;
    vec3 outgoing = reflect(-view, halfVector);
    if (!reflected) {
        outgoing = surface.thinWalled ? reflect(outgoing, normal) : refract(-view, halfVector, 1 / eta);
    }
    float sign = reflected ? 1.0f : -1.0f;
    if (!(sign * dot(normal, outgoing) > 0 && sign * dot(surface.geometric, outgoing) > 0)) {
        return PathScatter(vec3(0), vec3(0), false);
    }
    if (mixed && !rough) {
        return PathScatter(outgoing, PathGlassWeight(surface, fraction, reflected), true);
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

/**
 * @brief Keep the angular distribution independent of the spectral flight weight.
 * @param aggregate RGB scattering strength and the weighted anisotropy.
 * @param contributors Number of scattering objects and XOR of their material indices.
 * @return Phase descriptor including the complete list for a material mixture.
 */
vec4 PathVolumeDescriptor(vec4 aggregate, uvec2 contributors) {
    if (contributors.x == 1u && contributors.y != 0xffffffffu) {
        PathMaterial owner = PathLoadMaterial(contributors.y);
        if (owner.transmissionIorThin.z == -2.0) {
            return owner.colorRoughness;
        }
    }
    float sum = dot(aggregate.rgb, vec3(1.0 / 3.0));
    float g = sum > 0.0 ? aggregate.w / sum : 0.0;
    return vec4(clamp(g, -0.999, 0.999), 0, 0, 0);
}

/**
 * @brief Choose the sampler for a phase continuation without changing throughput.
 * @param descriptor Single phase or the material range of the aggregate proposal.
 * @param rng Random state advanced only for mixtures.
 * @return Phase parameters of the selected leaf.
 */
vec4 PathChooseVolumeLobe(vec4 descriptor, inout uint rng) {
    if (descriptor.y != -2.0) {
        return descriptor;
    }

    /*
     * The selector rolls over only positive masses. Roundoff past the
     * last interval retains its leaf, including a trailing run of zeros.
     */
    uint first = uint(descriptor.x);
    uint limit = first + uint(descriptor.z);
    float selector = PathRandom(rng);
    vec4 chosen = vec4(0);
    for (uint index = first; index < limit; ++index) {
        PathMaterial proposal = PathLoadMaterial(index);
        float mass = proposal.specularMetalness.w;
        if (mass > 0.0) {
            chosen = proposal.colorRoughness;
            if (selector < mass) {
                break;
            }
            selector -= mass;
        }
    }
    return chosen;
}

/**
 * @brief Calculate the Fournier-Forand power quotient through its removable singularity.
 * @param delta Positive scaled angular distance from the forward pole.
 * @param exponent Precomputed power between zero and one.
 * @return Quotient and its derivative with respect to delta.
 */
vec2 PathForandQuotient(float delta, float exponent) {
    float gap = 1.0 - delta;
    if (abs(gap) < 0.02) {
        float quadratic = 0.5 * exponent * (exponent - 1.0);
        float cubic = quadratic * (exponent - 2.0) / 3.0;
        return vec2(1.0 - exponent + gap * (quadratic - gap * cubic),
                    2.0 * gap * cubic - quadratic);
    }
    float value = pow(delta, exponent);
    float derivative = exponent * value / delta;
    return vec2((value - delta) / gap, (derivative * gap + value - 1.0) / (gap * gap));
}

/**
 * @brief Use squared separation from the phase peak to avoid cancellation.
 * @param incident Unit vector along the arriving ray.
 * @param direction Unit vector toward the next vertex.
 * @param g Signed anisotropy bounded by 0.999 in magnitude.
 * @return Henyey-Greenstein density per unit solid angle.
 */
float PathHenyeyGreenstein(vec3 incident, vec3 direction, float g) {
    vec3 delta = g < 0.0 ? incident + direction : incident - direction;
    float magnitude = abs(g);
    float width = 1.0 - magnitude;
    float base = width * width + magnitude * dot(delta, delta);
    return width * (1.0 + magnitude) / (4.0 * kPathPi * base * sqrt(base));
}

/**
 * @brief Evaluate an individual angular proposal.
 * @param axis Unit vector from the previous point.
 * @param next Unit direction toward the light or subsequent vertex.
 * @param lobe HG and Draine pair, or a packed Fournier-Forand coefficient set.
 * @return Probability density with respect to solid angle.
 */
float PathVolumeDensity(vec3 axis, vec3 next, vec4 lobe) {
    float mu = dot(axis, next);
    if (lobe.y < 0.0) {
        if (abs(mu) >= 1.0 || lobe.z == 0.0) {
            return 0.0;
        }
        float t = (1.0 - mu) * 0.5;
        vec2 terms = PathForandQuotient(lobe.x * t, lobe.z);
        float radial = 1.0 - terms.x + (1.0 - t) * lobe.x * terms.y;
        float angular = lobe.w * (3.0 * mu * mu - 1.0) * 0.25;
        return max(0.0, radial + angular) / (4.0 * kPathPi);
    }
    float hg = PathHenyeyGreenstein(axis, next, lobe.x);
    if (lobe.y == 0.0) {
        return hg;
    }
    float correction = 1.0 + lobe.y * min(mu * mu, 1.0);
    float normalization = 1.0 + lobe.y * (1.0 + 2.0 * lobe.x * lobe.x) / 3.0;
    return hg * correction / normalization;
}

/**
 * @brief Marginalize over all phase samplers for both MIS techniques.
 * @param axis Unit direction arriving at the volume.
 * @param next Unit direction toward a light or continuation vertex.
 * @param descriptor Aggregate phase header or a single angular model.
 * @return Scalar density using normalized mean scattering stored in each leaf.
 */
float PathVolumeMixture(vec3 axis, vec3 next, vec4 descriptor) {
    if (descriptor.y != -2.0) {
        return PathVolumeDensity(axis, next, descriptor);
    }
    uint first = uint(descriptor.x);
    uint limit = first + uint(descriptor.z);
    float result = 0.0;
    for (uint index = first; index < limit; ++index) {
        PathMaterial leaf = PathLoadMaterial(index);
        float probability = leaf.specularMetalness.w;
        if (probability > 0.0) {
            result += probability * PathVolumeDensity(axis, next, leaf.colorRoughness);
        }
    }
    return result;
}

/**
 * @brief Resolve a forward peak by searching in the sine of the half angle.
 * @param coefficients Packed q, model flag, exponent and angular correction.
 * @param target Uniform cumulative probability.
 * @return Cosine of the polar angle and radial magnitude.
 */
vec2 PathForandDirection(vec4 coefficients, float target) {
    float lower = 0.0;
    float upper = 1.0;
#ifdef GL_EXT_control_flow_attributes
    [[dont_unroll]]
#endif
    for (int i = 0; i < 20; ++i) {
        float center = (lower + upper) * 0.5;
        float t = center * center;
        float cosine = 1.0 - 2.0 * t;
        float h = PathForandQuotient(coefficients.x * t, coefficients.z).x;
        float probability = t + (1.0 - t) * h +
                            coefficients.w * 0.125 * cosine * (1.0 - cosine * cosine);
        if (probability < target) {
            lower = center;
        } else {
            upper = center;
        }
    }
    float sine = 0.5 * (lower + upper);
    float t = sine * sine;
    return vec2(1.0 - 2.0 * t, 2.0 * sqrt(t * (1.0 - t)));
}

/**
 * @brief Draw the normalized HG or Draine polar direction.
 * @param parameters Signed anisotropy and nonnegative angular correction.
 * @param xi First polar variate, shared with the HG fast path.
 * @param rng State advanced by rejection tests and retries for Draine.
 * @return Cosine and sine of the sampled angle.
 */
vec2 PathDraineDirection(vec2 parameters, float xi, inout uint rng) {
    if (parameters.x == 0.0 && parameters.y == 1.0) {
        float rayleigh = clamp(2.0 * sinh(asinh(4.0 * xi - 2.0) / 3.0), -1.0, 1.0);
        return vec2(rayleigh, sqrt(1.0 - rayleigh * rayleigh));
    }
    float h = abs(parameters.x);
    float height;
    float cosine;
#ifdef GL_EXT_control_flow_attributes
    [[dont_unroll]]
#endif
    for (uint trial = 0u; trial < 96u; ++trial) {
        float scale = (1.0 - h) / (1.0 - h + 2.0 * h * xi);
        height = clamp(2.0 * (1.0 - xi) * (1.0 + h * xi) * scale * scale, 0.0, 2.0);
        cosine = parameters.x < 0.0 ? height - 1.0 : 1.0 - height;
        if (parameters.y == 0.0) {
            break;
        }
        float accept = (1.0 + parameters.y * cosine * cosine) / (1.0 + parameters.y);
        if (PathRandom(rng) < accept || trial == 95u) {
            break;
        }
        xi = PathRandom(rng);
    }
    return vec2(cosine, sqrt(height * (2.0 - height)));
}

/**
 * @brief Apply one common azimuth to the selected phase sampler.
 * @param axis Unit direction along the incoming ray.
 * @param lobe Resolved descriptor of one scattering closure.
 * @param coordinates Uniform points for polar angle and azimuth.
 * @param rng Additional stream for Draine rejection sampling.
 * @return Normalized continuation direction in world space.
 */
vec3 PathScatterVolume(vec3 axis, vec4 lobe, vec2 coordinates, inout uint rng) {
    vec2 polar;
    if (lobe.y < 0.0) {
        if (lobe.z == 0.0) {
            return axis;
        }
        polar = PathForandDirection(lobe, coordinates.x);
    } else {
        polar = PathDraineDirection(lobe.xy, coordinates.x, rng);
    }
    float phi = 2.0 * kPathPi * coordinates.y;
    vec2 xy = vec2(cos(phi), sin(phi)) * polar.y;
    vec3 seed = abs(axis.z) < 0.99 ? vec3(0, 0, 1) : vec3(1, 0, 0);
    vec3 x = normalize(cross(seed, axis));
    return normalize(x * xy.x + cross(axis, x) * xy.y + axis * polar.x);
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

    /*
     * Track whether a mixture includes a portal and whether there is also
     * an ordinary surface to receive direct light and denoising guides.
     */
    bool has_portal_;
    bool has_surface_;

    /*
     * Only a portal above the weighted tint cutoff changes primary sampling.
     */
    bool samples_portal_;
};

/**
 * @brief Evaluate a joint stream or a scalar weight using the original triangle frame.
 * @param layers Root record before summing the independent leaf normals.
 * @param start Base-relative first instruction row.
 * @param count Number of rows in the stream.
 * @return Scalar weight for independent evaluation, unused by the joint stream.
 */
float PathLayerProgram(PathLayers layers, uint start, uint count) {
    return PathProgram(layers.header + start, count,
                       max(layers.hit.distance - layers.ray.origin.w, 0.0),
                       layers.cosine, layers.front, layers.state, layers.camera, layers.vectors,
                       uvec4(layers.face.verticesAndMaterial.xyz, layers.hit.primitiveIndex),
                       PathBarycentric(layers.hit)).x;
}

/**
 * @brief Load one mixture coefficient without changing the authored branch order.
 * @param layers Closure range for the current path vertex.
 * @param index Local leaf index.
 * @return Unnormalized coefficient from a joint result, constant or independent expression.
 */
float PathLayerWeight(PathLayers layers, uint index) {
    vec4 link = PathLoadAttribute(layers.header + 6u + index);
    if (link.w > 0.0) {
        return pathRegisters[PathRegisterBank(layers.state.x)][uint(link.w) - 1u];
    }
    if (link.z == 0.0) return link.x;
    return PathLayerProgram(layers, uint(link.y), uint(link.z));
}

PathSurface PathLayerSurface(PathLayers layers, uint index) {
    return PathReadLeaf(layers.ray, layers.hit, layers.state, layers.camera, layers.face,
                        PathLoadMaterial(layers.first + index));
}

/**
 * @brief Calculate a proposal's contribution to layer selection and mixture PDFs.
 * @param leaf Resolved material after all signed vector and tint responses.
 * @param weight Add or Mix coefficient, including any parent nodes.
 * @return Weighted average importance with negligible portal tints excluded.
 */
float PathLayerMass(PathSurface leaf, float weight) {
    float level = dot(leaf.color, vec3(1.0 / 3.0));
    if (leaf.model == kPathPortal) {
        float mass = level * weight;
        return mass >= 1e-5 ? mass : 0.0;
    }
    return weight * ((leaf.scattering & 3u) == 2u ? max(0.05, level) : level);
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
    layers.hit = hit;
    layers.count = 0u;
    layers.indirect = vec3(0);
    layers.importance = 0.0;
    layers.has_portal_ = false;
    layers.has_surface_ = false;
    layers.samples_portal_ = false;
    if (kPathVolumeScatter && hit.primitiveIndex == kPathVolume) {
        /*
         * The light sampler only needs the actual interior point. A phase
         * vertex has no geometry, surface coverage loss or ambient term.
         */
        vec3 position = ray.origin.xyz + hit.distance * ray.direction.xyz;
        return PathSurface(position, vec3(0), vec3(0), vec3(0), vec3(0), 0.0, 0.0,
                           kPathVolume, 0.0, vec3(0), 0.0, 0.0, 1.0, false, false, false,
                           vec3(0), vec4(0), 0u, vec4(0), vec4(0), vec4(0), vec4(0),
                           vec3(1), vec3(0));
    }
    vec3 toHit = ray.origin.xyz - view.eyeNear.xyz + hit.distance * ray.direction.xyz;
    layers.camera = vec4(toHit * mat3(view.rightOrtho.xyz, view.up.xyz, view.forwardFar.xyz), footprint);
    layers.ray = ray;
    layers.state = state;
    layers.face = PathLoadFace(hit.primitiveIndex);
    layers.minRoughness = minPdf < view.gradient[0].w ?
        sqrt(0.5 * sqrt(1 - minPdf / view.gradient[0].w)) : 0.0;
    PathMaterial material = PathLoadMaterial(layers.face.verticesAndMaterial.w);
    PathSurface root = PathReadLeaf(ray, hit, state, layers.camera, layers.face, material);
    if (!kPathLayers || root.model != 4u) {
        if (!endpoint && root.model != kPathPortal) {
            PathPrepareLayer(root, layers);
            layers.indirect = PathLayerAmbient(view, root);
        }
        return root;
    }
    layers.header = uint(material.absorption.w);
    uvec3 range = uvec3(PathLoadAttribute(layers.header + 3u).xyz);
    layers.first = range.x;
    layers.count = range.y;
    layers.front = root.front;
    layers.vectors = mat4x3(root.position, root.normal, root.geometric, -ray.direction.xyz);
    layers.cosine = abs(dot(root.normal, ray.direction.xyz));

    /*
     * The joint stream immediately follows the leaf directory. In this
     * representation no independent weight or leaf shader can overwrite
     * the saved roots during light evaluation or continuation sampling.
     */
    if (range.z != 0u) {
        PathLayerProgram(layers, 6u + range.y, range.z);
    }
    root.color = vec3(0);
    root.emission.xyz = vec3(0);
    for (uint i = 0u; i < layers.count; ++i) {
        float weight = PathLayerWeight(layers, i);
        if (!(weight > 0.0)) continue;
        PathSurface leaf = PathLayerSurface(layers, i);
        root.holdout += weight * leaf.holdout;
        if (leaf.holdout > 0.0) continue;
        root.emission.xyz += weight * leaf.emission.xyz;
        if (!endpoint) {
            float mass = PathLayerMass(leaf, weight);
            layers.importance += mass;
            if (leaf.model == kPathPortal) {
                layers.has_portal_ = true;
                layers.samples_portal_ = layers.samples_portal_ || mass > 0.0;
                continue;
            }
            layers.has_surface_ = true;
            root.color += weight * leaf.color;
            layers.indirect += weight * PathLayerAmbient(view, leaf);
        }
    }
    return root;
}

/*
 * Spectra use graph weights. Proposal densities use normalized sampling masses.
 */
vec3 PathEvaluateLayers(PathLayers layers, PathSurface surface, vec3 view, vec3 direction, out float pdf) {
    if (kPathVolumeScatter && surface.model == kPathVolume) {
        pdf = PathVolumeMixture(-view, direction, surface.dielectric);
        return vec3(pdf);
    }
    if (!kPathLayers || layers.count == 0u) return PathEvaluate(surface, view, direction, pdf);
    vec3 result = vec3(0);
    pdf = 0.0;
    if (!(layers.importance > 0.0)) return result;
    for (uint i = 0u; i < layers.count; ++i) {
        float weight = PathLayerWeight(layers, i);
        if (!(weight > 0.0)) continue;
        PathSurface leaf = PathLayerSurface(layers, i);
        if (leaf.model == kPathPortal) {
            continue;
        }
        float probability = PathLayerMass(leaf, weight) / layers.importance;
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
        float mass = PathLayerMass(leaf, weight);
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
    vec4 volume = vec4(0);
    vec4 phase = vec4(0);
    vec4 emission = vec4(0);
    uvec2 contributors = uvec2(0u);
    uvec3 flights = uvec3(pixelSeed, absoluteSample, 0u);
    vec3 absorption = vec3(0);
    float coverage = 0;
    float scatteringPdf = 0;
    // A camera ray has no previous scattering event, even with glossy filtering off.
    float minimumPdf = kPathRayLimit;
    bool hasEnvironment = kPathEnvironment;
    bool uniformEnvironment = hasEnvironment && sceneWords[8] == 1u && sceneWords[9] == 1u;
    uint previousLightChoices = 0u;
    uint emitterCount = kPathColorMap ? uint(view.gradient[2].w) : 0u;
    uint previousEnvironmentChoices = 0;
    /*
     * X packs ray flags and separate transparent and portal counters.
     * Y and Z accumulate diffuse and glossy events. W holds transmission
     * depth below the volume count when the phase sampler is enabled.
     */
    vec4 filmStep = view.filmStep;
    bool traceSources = kPathVolumeScatter && filmStep.z > 0.0;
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
    bool emissionOnly = false;
    bool needsGuide = (dispatch.sampling.z & 0x80000000u) != 0u;
    for (uint bounce = 0; bounce <= maxBounces || emissionOnly;) {
        /*
         * A terminal source ray still crosses transparent and null boundaries.
         * Stop before evaluating the endpoint or the world on a miss.
         */
        TraceHit hit = PathIntersect(ray, vec4(0), rng, state.x, true, emissionOnly, flights, volume, phase,
                                     contributors, emission, absorption, throughput, radiance);
        if (emissionOnly) {
            break;
        }
        if (hit.primitiveIndex == kPathMiss) {
            if (bounce == 0) {
                if (kPathSky) {
                    vec2 curvature = vec2(view.curvature[2].w, view.curvature[3].w);
                    radiance += throughput * PathRadiance(1u, view.sky, curvature,
                                                           ray.direction.xyz, view.up.w);
                    return vec4(radiance, 1);
                }
                radiance += throughput * view.background.xyz * view.background.w;
                return vec4(radiance, view.background.w);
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
        throughput *= PathTransmittance(absorption, hit.distance);
        PathLayers layers;
        footprint += spread * hit.distance;
        if (kPathOcclusion) {
            pathOcclusionKey = uvec2(pixelSeed ^ (bounce * 0x9e3779b9u), absoluteSample);
            pathBevelAllowed = minimumPdf >= 8.0;
        }
        PathSurface surface = PathGather(ray, hit, state, view, minimumPdf, false, footprint, layers);
        bool volumeVertex = kPathVolumeScatter && hit.primitiveIndex == kPathVolume;
        bool portal = surface.model == kPathPortal;
        bool portalOnly = portal || (layers.has_portal_ && !layers.has_surface_);
        if (volumeVertex) {
            /*
             * A volume has no dielectric response. Use this quartet for
             * the complete distribution throughout the current vertex.
             */
            surface.dielectric = PathVolumeDescriptor(phase, contributors);
        }
        if (bounce == 0u) {
            coverage = 1.0f - surface.holdout;
            if (coverage == 0.0f) break;
        }
        /*
         * A camera path can reach several hits at bounce zero. A mixed
         * surface owns the guide even if its chosen leaf is a portal.
         */
        if (needsGuide && !volumeVertex && !portalOnly && bounce == 0u) {
            albedo += clamp(surface.color, 0.0, 1.0);
            normalSum += surface.normal;
            needsGuide = false;
        }
        /**
         * Visible radiance survives an empty mesh-light distribution.
         * Evaluate the reverse density only for a competing strategy.
         */
        if (any(notEqual(surface.emission.xyz, vec3(0.0)))) {
            float weight = 1.0f;
            float cosine = abs(dot(surface.geometric, ray.direction.xyz));
            if (emitterCount != 0u && surface.emission.w > 0.0 && scatteringPdf > 0.0 &&
                previousLightChoices != 0u && cosine > 1e-8) {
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
        vec4 shadowBounds = vec4(0);
        vec3 direct = vec3(0);
        if (!portalOnly && lightChoices > 0) {
            uint light = 0;
            if (lightChoices > 1) {
                uint shift = PathPermute(pixelSeed ^ ((bounce + 1u) * 0xa511e9b3u) ^ ((absoluteSample >> 4u) * 0x68bc21ebu));
                uint lightSequence = bitfieldReverse(absoluteSample ^ (absoluteSample >> 1u) ^ (absoluteSample >> 2u));
                float selector = float((shift ^ lightSequence) >> 8u) * 5.960464477539063e-8f;
                light = min(uint(selector * float(lightChoices)), lightChoices - 1u);
            }
            if (light < lightCount) {
                PathLight source = PathLoadLight(light);
                direct = throughput * PathDirect(layers, surface, viewDirection, source, absorption, shadow, rng) *
                         float(lightChoices);
                bool directional = source.position.w < 0.0 && !(kPathRectLight && source.decay.y != 0.0);
                if (filmStep.w > 0.0 && view.rightOrtho.w > 0.0 && !volumeVertex && directional &&
                    any(equal(source.position.xyz, vec3(0.0)))) {
                    shadowBounds = vec4(surface.geometric, filmStep.w);
                }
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
        /*
         * The extra ray cannot reach an emitter through a competing MIS
         * technique. Retain the original direct-light weights above and
         * finish their shadow test before the next traversal.
         */
        emissionOnly = traceSources && bounce == maxBounces;
        bool hasProposal = layers.count == 0u || layers.importance > 0.0;
        bool continues = (bounce < maxBounces || emissionOnly) && hasProposal;
        bool relocated = (state.x >> kPathPortalShift) != 0u;
        if (continues && volumeVertex) {
            /*
             * The phase proposal has unit response over PDF. Its solid
             * angle density still competes with direct sampling at a light.
             */
            vec2 angles = primaryScatter.yz;
            if (bounce > 0u || relocated) {
                angles.x = PathRandom(rng);
                angles.y = PathRandom(rng);
            }
            vec4 proposal = PathChooseVolumeLobe(surface.dielectric, rng);
            vec3 direction = PathScatterVolume(ray.direction.xyz, proposal, angles, rng);
            if (!emissionOnly) {
                scatteringPdf = PathVolumeMixture(ray.direction.xyz, direction, surface.dielectric);
                minimumPdf = min(minimumPdf, scatteringPdf);
            }
            if (kPathColorMap) {
                state.x = (state.x & ~511u) | 128u;
                state.w += 1u << 16u;
            }
            ray = PathSpawnRay(surface, direction, kPathRayLimit);
        } else if (continues || portal || (layers.has_portal_ && hasProposal)) {
            bool dielectric = kPathTransmission && surface.transmission > 0 &&
                              PathRandom(rng) < surface.transmission;
            vec3 variates = primaryScatter;
            if (!portal && (bounce > 0 || relocated)) {
                variates.x = bounce == 1 && !relocated
                    ? float((PathPermute(pixelSeed ^ 0x94d049bbu) + absoluteSample * 0x6a09e667u) >> 8u) * 5.960464477539063e-8f
                    : PathRandom(rng);
                variates.y = PathRandom(rng);
                variates.z = PathRandom(rng);
            } else if (layers.samples_portal_) {
                /*
                 * Stratify the first portal mixture over the absolute film
                 * sequence. Keep the two directional coordinates and RNG
                 * stream independent of the selected closure.
                 */
                uint gray = absoluteSample ^ (absoluteSample >> 1u);
                uint lobeOffset = PathPermute(pixelSeed ^ 0xe7037ed1u);
                uint selector = bitfieldReverse(gray) ^ lobeOffset;
                variates.x = float(selector >> 8u) * 5.960464477539063e-8f;
            }
            float deltaGain = PathSelectLayer(layers, variates.x, surface);
            if (layers.count > 0u) {
                portal = surface.model == kPathPortal;
                dielectric = kPathTransmission && surface.transmission > 0.0 && PathRandom(rng) < surface.transmission;
            }

            /*
             * Selection includes all lobes even at the last shaded vertex.
             * A portal changes only the two crossing depths and starts a
             * new MIS segment. The incoming ray type and media stay intact.
             */
            if (portal) {
                continues = PathTransparentDepth(state.x) < 32u &&
                            (layers.count != 0u || PathLayerMass(surface, 1.0) > 0.0);
                if (continues) {
                    throughput *= deltaGain * surface.color;
                    ray = PathPortalExit(surface, ray.direction.xyz);
                    state.x += (1u << kPathPortalShift) + 512u;
                    emissionOnly = false;
                    minimumPdf = kPathRayLimit;
                    scatteringPdf = 0.0;
                    previousLightChoices = 0u;
                    previousEnvironmentChoices = 0u;
                }
            } else if (continues) {
                bool choseDiffuse = false;
                PathScatter scatter = dielectric
                    ? PathSampleDielectric(surface, viewDirection, variates, rng)
                    : PathScatter(PathSampleReflection(surface, viewDirection, variates,
                                                       choseDiffuse), vec3(1), false);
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
                    if (kPathColorMap) {
                        bool transmit = surface.model == 5u ||
                                        (dielectric && dot(surface.geometric, next) < 0.0);
                        state.x = (state.x & ~511u) | (choseDiffuse ? 4u : 8u) |
                                  (scatter.delta ? 16u : 0u) | (transmit ? 64u : 32u);
                        if (transmit) state.w++;
                        else if (choseDiffuse) state.y++;
                        else state.z++;
                    }
                    ray = PathSpawnRay(surface, normalize(next), kPathRayLimit);
                }
            }
        }
        if (continues) {
            float peak = max(throughput.x, max(throughput.y, throughput.z));
            continues = peak > 0 && PathIsFinite(peak);
            if (continues && !portal && !emissionOnly && bounce >= 3) {
                float survive = sqrt(min(peak, 1.0f));
                continues = PathRandom(rng) < survive;
                throughput /= survive;
            }
        }
        if (any(notEqual(direct, vec3(0)))) {
            uint shadowFlags = 2u;
            vec4 localExtinction = volume;
            vec4 unusedPhase = vec4(0);
            uvec2 unusedContributors = uvec2(0u);
            vec4 unusedEmission = vec4(0);
            uint blocker = PathIntersect(shadow, shadowBounds, rng, shadowFlags, false, false, flights,
                                         localExtinction, unusedPhase, unusedContributors,
                                         unusedEmission, vec3(0), direct, radiance).primitiveIndex;
            if (blocker == kPathMiss || blocker == lightTriangle) radiance += direct;
        }
        if (!continues) {
            break;
        }
        if (!portal) {
            ++bounce;
        }
    }
    return vec4(radiance, coverage);
}
