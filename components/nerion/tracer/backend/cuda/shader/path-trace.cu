// Device-side path transport for the CUDA BVH intersector.
using uint = unsigned;

template <typename T>
struct PathVec2 {
    T x, y;

    __device__ PathVec2() = default;

    __device__ explicit PathVec2(T value) : x(value), y(value) {
    }

    __device__ PathVec2(T first, T second) : x(first), y(second) {
    }

    template <typename U>
    __device__ explicit PathVec2(PathVec2<U> value) : x(T(value.x)), y(T(value.y)) {
    }
};

template <typename T>
struct PathVec3 {
    T x, y, z;

    __device__ PathVec3() = default;

    __device__ explicit PathVec3(T value) : x(value), y(value), z(value) {
    }

    __device__ PathVec3(T first, T second, T third) : x(first), y(second), z(third) {
    }

    __device__ PathVec3(PathVec2<T> first, T third) : x(first.x), y(first.y), z(third) {
    }

    __device__ T operator[](uint index) const {
        return index == 0 ? x : index == 1 ? y : z;
    }
};

template <typename T>
struct alignas(16) PathVec4 {
    T x, y, z, w;

    __device__ PathVec4() = default;

    __device__ explicit PathVec4(T value) : x(value), y(value), z(value), w(value) {
    }

    __device__ PathVec4(T a, T b, T c, T d) : x(a), y(b), z(c), w(d) {
    }

    __device__ PathVec4(PathVec3<T> a, T b) : x(a.x), y(a.y), z(a.z), w(b) {
    }

    __device__ PathVec4(PathVec2<T> a, PathVec2<T> b) : x(a.x), y(a.y), z(b.x), w(b.y) {
    }

    __device__ operator TraceFloat4() const {
        return {float(x), float(y), float(z), float(w)};
    }
};

using vec2  = PathVec2<float>;
using vec3  = PathVec3<float>;
using vec4  = PathVec4<float>;
using uvec2 = PathVec2<uint>;
using uvec3 = PathVec3<uint>;
using uvec4 = PathVec4<uint>;
using ivec2 = PathVec2<int>;

template <typename V>
__device__ auto PathXyz(V v) -> PathVec3<decltype(v.x)> {
    return {v.x, v.y, v.z};
}

template <typename V>
__device__ auto PathXy(V v) -> PathVec2<decltype(v.x)> {
    return {v.x, v.y};
}

__device__ vec2 operator+(vec2 a, vec2 b) {
    return {a.x + b.x, a.y + b.y};
}

__device__ vec2 operator+(vec2 a, float b) {
    return {a.x + b, a.y + b};
}

__device__ vec2 operator-(vec2 a, vec2 b) {
    return {a.x - b.x, a.y - b.y};
}

__device__ vec2 operator*(vec2 a, float b) {
    return {a.x * b, a.y * b};
}

__device__ vec2 operator*(float a, vec2 b) {
    return b * a;
}

__device__ ivec2 operator+(ivec2 a, ivec2 b) {
    return {a.x + b.x, a.y + b.y};
}

__device__ ivec2 operator-(ivec2 a, int b) {
    return {a.x - b, a.y - b};
}

__device__ vec3 operator+(vec3 a, vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

__device__ vec3 operator-(vec3 a) {
    return {-a.x, -a.y, -a.z};
}

__device__ vec3 operator-(vec3 a, vec3 b) {
    return a + -b;
}

__device__ vec3 operator-(float a, vec3 b) {
    return vec3(a) - b;
}

__device__ vec3 operator*(vec3 a, vec3 b) {
    return {a.x * b.x, a.y * b.y, a.z * b.z};
}

__device__ vec3 operator*(vec3 a, float b) {
    return a * vec3(b);
}

__device__ vec3 operator*(float a, vec3 b) {
    return b * a;
}

__device__ vec3 operator/(vec3 a, float b) {
    return {a.x / b, a.y / b, a.z / b};
}

__device__ vec3 operator/(vec3 a, vec3 b) {
    return {a.x / b.x, a.y / b.y, a.z / b.z};
}

__device__ vec3& operator+=(vec3& a, vec3 b) {
    return a = a + b;
}

__device__ vec3& operator*=(vec3& a, vec3 b) {
    return a = a * b;
}

__device__ vec3& operator*=(vec3& a, float b) {
    return a = a * b;
}

__device__ vec3& operator/=(vec3& a, float b) {
    return a = a / b;
}

__device__ vec4 operator+(vec4 a, vec4 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

__device__ vec4 operator*(vec4 a, float b) {
    return {a.x * b, a.y * b, a.z * b, a.w * b};
}

__device__ vec4& operator+=(vec4& a, vec4 b) {
    return a = a + b;
}

__device__ float dot(vec2 a, vec2 b) {
    return a.x * b.x + a.y * b.y;
}

__device__ float dot(vec3 a, vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

__device__ vec3 cross(vec3 a, vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

__device__ float length(vec3 a) {
    return sqrtf(dot(a, a));
}

__device__ vec3 normalize(vec3 a) {
    return a * rsqrtf(dot(a, a));
}

__device__ vec3 reflect(vec3 v, vec3 n) {
    return v - (2 * dot(v, n)) * n;
}

__device__ vec3 refract(vec3 v, vec3 n, float eta) {
    const float cosine = dot(n, v);
    const float k      = 1 - eta * eta * (1 - cosine * cosine);
    return k < 0 ? vec3(0) : eta * v - (eta * cosine + sqrtf(k)) * n;
}

__device__ vec3 PathAbs(vec3 v) {
    return {fabsf(v.x), fabsf(v.y), fabsf(v.z)};
}

__device__ vec3 PathMax(vec3 v, float threshold) {
    return {fmaxf(v.x, threshold), fmaxf(v.y, threshold), fmaxf(v.z, threshold)};
}

__device__ vec3 PathExp(vec3 v) {
    return {expf(v.x), expf(v.y), expf(v.z)};
}

__device__ vec2 PathFloor(vec2 v) {
    return {floorf(v.x), floorf(v.y)};
}

__device__ float mix(float a, float b, float t) {
    return a * (1 - t) + b * t;
}

__device__ vec3 mix(vec3 a, vec3 b, float t) {
    return a * (1 - t) + b * t;
}

template <typename T>
__device__ T clamp(T value, T low, T high) {
    return min(max(value, low), high);
}

__device__ ivec2 clamp(ivec2 value, ivec2 low, ivec2 high) {
    return {clamp(value.x, low.x, high.x), clamp(value.y, low.y, high.y)};
}

__device__ float smoothstep(float low, float high, float value) {
    const float t = clamp((value - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

__device__ vec4 PathBitsToFloat(uvec4 value) {
    return {
        __uint_as_float(value.x),
        __uint_as_float(value.y),
        __uint_as_float(value.z),
        __uint_as_float(value.w)};
}

__device__ vec4 unpackUnorm4x8(uint value) {
    constexpr float scale = 1.0f / 255.0f;
    return {
        float(value & 255u) * scale,
        float((value >> 8u) & 255u) * scale,
        float((value >> 16u) & 255u) * scale,
        float(value >> 24u) * scale};
}

__device__ float PathHalf(uint value) {
    const uint sign     = (value & 0x8000u) << 16u;
    const uint exponent = (value >> 10u) & 31u;
    const uint mantissa = value & 1023u;
    if (exponent == 0) {
        return (sign == 0 ? 1.0f : -1.0f) * ldexpf(float(mantissa), -24);
    }
    const uint expBits = exponent == 31u ? 255u : exponent + 112u;
    return __uint_as_float(sign | (expBits << 23u) | (mantissa << 13u));
}

__device__ vec2 unpackHalf2x16(uint value) {
    return {PathHalf(value), PathHalf(value >> 16u)};
}

struct PathDispatch {
    uvec4 frame;
    uvec4 tile;
    uvec4 sampling;
};

static_assert(sizeof(PathDispatch) == 48, "Unexpected CUDA path dispatch size");

constexpr float kPathPi = 3.14159265358979323846f;
/*
 * Use a finite endpoint for distant lights and the identical cutoff
 * when testing attenuation over an unbounded medium.
 */
#define kPathRayLimit 3.402823466e38f
constexpr uint kPathMiss = 0xffffffffu;

/**
 * @brief Scene material features shifted past the per-batch accumulation bit.
 */
constexpr uint kPathStandardMaps      = 1u << 11;
constexpr uint kPathExtendedMaterials = (1u << 8) | (1u << 9) | (1u << 10) | kPathStandardMaps;

#define kPathTransmission ((dispatch.sampling.w & 2u) != 0u)
#define kPathEnvironment ((dispatch.sampling.w & 4u) != 0u)
#define kPathSky ((dispatch.sampling.w & 8u) != 0u)
#define kPathRectLight ((dispatch.sampling.w & 16u) != 0u)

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
    vec3  position;
    vec3  normal;
    vec3  geometric;
    vec3  color;
    vec3  specular;
    float roughness;
    float metalness;
    uint  model;
    vec3  absorption;
    float transmission;
    float ior;
    bool  thinWalled;
    bool  front;
    vec3  glossScale;
    vec4  emission;

    /**
     * @brief Independent base tangent, clearcoat normal and surface scattering controls.
     */
    vec3  tangent_;
    vec3  coat_normal_;
    float coat_;
    float coat_roughness_;
    float diffuse_roughness_;
    float anisotropy_;
    float occlusion_;
};

struct PathScatter {
    vec3 direction;
    vec3 weight;
    bool delta;
};

struct CudaPathTransport {
    const uint*           sceneWords;
    const TraceNode*      nodes;
    const TracePrimitive* primitives;
    const PathDispatch&   dispatch;

    __device__ uvec4 PathReadWords(uint index) {
        return uvec4(
            sceneWords[index],
            sceneWords[index + 1u],
            sceneWords[index + 2u],
            sceneWords[index + 3u]);
    }

    __device__ vec4 PathReadVector(uint index) {
        return PathBitsToFloat(PathReadWords(index));
    }

    __device__ PathView PathLoadView() {
        uint     start = sceneWords[0];
        PathView view;
        view.eyeNear    = PathReadVector(start);
        view.forwardFar = PathReadVector(start + 4u);
        view.rightOrtho = PathReadVector(start + 8u);
        view.up         = PathReadVector(start + 12u);
        view.bounds     = PathReadVector(start + 16u);
        view.background = PathReadVector(start + 20u);
        view.ambient    = PathReadVector(start + 24u);
        for (uint i = 0u; i < 3u; ++i) {
            view.gradient[i] = PathReadVector(start + 28u + 4u * i);
        }
        for (uint i = 0u; i < 5u; ++i) {
            view.curvature[i] = PathReadVector(start + 40u + 4u * i);
        }
        view.environment = PathReadVector(start + 60u);
        view.sky         = PathReadVector(start + 64u);
        return view;
    }

    __device__ vec4 PathLoadAttribute(uint index) {
        return PathReadVector(sceneWords[1] + 4u * index);
    }

    __device__ PathFace PathLoadFace(uint index) {
        uint start = sceneWords[2] + 8u * index;
        return PathFace{PathReadWords(start), PathReadWords(start + 4u)};
    }

    /**
     * @brief Detect seven-vector materials from the features above the batch reset bit.
     * @return True for anisotropy, rough diffuse, layered coats or per-lobe maps.
     */
    __device__ bool HasExtendedMaterials() const {
        return (dispatch.sampling.w & kPathExtendedMaterials) != 0u;
    }

    /**
     * @brief Locate a draw in the scene-wide material stream.
     * @param index Draw index.
     * @return Offset in 32-bit words from the scene start.
     */
    __device__ uint PathMaterialAddress(uint index) const {
        return sceneWords[3] + (HasExtendedMaterials() ? 28u : 20u) * index;
    }

    /**
     * @brief Read the common fields for visibility, emitters and shading.
     * @param index Draw index of the hit triangle.
     * @return Five base vectors using this launch's material stride.
     */
    __device__ PathMaterial PathLoadMaterial(uint index) {
        uint start = PathMaterialAddress(index);
        return PathMaterial{
            PathReadVector(start),
            PathReadVector(start + 4u),
            PathReadVector(start + 8u),
            PathReadVector(start + 12u),
            PathReadVector(start + 16u)};
    }

    __device__ PathLight PathLoadLight(uint index) {
        uint start = sceneWords[4] + 16u * index;
        return PathLight{
            PathReadVector(start),
            PathReadVector(start + 4u),
            PathReadVector(start + 8u),
            PathReadVector(start + 12u)};
    }

    __device__ float PathLoadCdf(uint index) {
        return __uint_as_float(sceneWords[sceneWords[5] + index]);
    }

    __device__ bool PathIsFinite(float value) {
        return (__float_as_uint(value) & 0x7fffffffu) < 0x7f800000u;
    }

    __device__ static uint PathPermute(uint value) {
        const uint mixed = ((value >> ((value >> 28u) + 4u)) ^ value) * 277803737u;
        return (mixed >> 22u) ^ mixed;
    }

    __device__ float PathRandom(uint& state) {
        state = state * 747796405u + 2891336453u;
        return float(PathPermute(state) >> 8u) * 5.960464477539063e-8f;
    }

    __device__ TraceRay
    PathCameraRay(PathView view, uvec2 dimensions, uint pixel, uint sample, uvec2 scramble) {
        // Evaluate the second Sobol dimension by folding the base-two Pascal matrix.
        uint row = sample;
        row ^= (row >> 16u);
        row ^= (row >> 8u) & 0x00ff00ffu;
        row ^= (row >> 4u) & 0x0f0f0f0fu;
        row ^= (row >> 2u) & 0x33333333u;
        row ^= (row >> 1u) & 0x55555555u;
        uint  cx = __brev(sample * 0x9e3779b9u + scramble.x);
        uint  cy = __brev(row * 0x85ebca6bu + scramble.y);
        float x  = (float(pixel % dimensions.x) + float(cx >> 8u) * 5.960464477539063e-8f) /
                  float(dimensions.x);
        float y = (float(pixel / dimensions.x) + float(cy >> 8u) * 5.960464477539063e-8f) /
                  float(dimensions.y);
        vec3 offset = PathXyz(view.rightOrtho) * mix(view.bounds.x, view.bounds.y, x) +
                      PathXyz(view.up) * mix(view.bounds.w, view.bounds.z, y);
        if (view.rightOrtho.w != 0) {
            return TraceRay{vec4(PathXyz(view.eyeNear) + offset, view.eyeNear.w), view.forwardFar};
        }
        vec3  direction = normalize(PathXyz(view.forwardFar) * view.eyeNear.w + offset);
        float cosine    = dot(direction, PathXyz(view.forwardFar));
        return TraceRay{
            vec4(PathXyz(view.eyeNear), view.eyeNear.w / cosine),
            vec4(direction, view.forwardFar.w / cosine)};
    }

    /**
     * @brief Offset a secondary ray to the outgoing side of the geometric surface.
     * @param surface Hit position and geometric normal.
     * @param direction Outgoing unit direction.
     * @param limit Unbiased travel limit.
     * @return Ray interval excluding the original surface.
     */
    __device__ TraceRay PathSpawnRay(const PathSurface& surface, vec3 direction, float limit) {
        vec3  magnitudes = PathAbs(surface.position);
        float bias =
            max(1e-6f,
                max(magnitudes.x, max(magnitudes.y, magnitudes.z)) * (6 * 1.1920928955078125e-7f));
        float sideSign = dot(surface.geometric, direction) < 0 ? -1.0f : 1.0f;
        return TraceRay{
            vec4(surface.position + sideSign * bias * surface.geometric, 0),
            vec4(direction, limit - bias)};
    }

    __device__ vec3 PathBarycentric(TraceHit hit) {
        return vec3(1 - hit.u - hit.v, hit.u, hit.v);
    }

    /**
     * Decode sRGB before interpolation. Alpha always stays linear.
     */
    __device__ float PathLinear(float v) {
        return v <= 0.04045f ? v / 12.92f : powf((v + 0.055f) / 1.055f, 2.4f);
    }

    /**
     * Resolve both taps independently at a wrap seam, including negative UVs.
     */
    __device__ int PathTexel(int index, int size, uint wrap) {
        if (wrap == 0u) return clamp(index, 0, size - 1);
        int period = wrap == 1u ? size : 2 * size;
        int tap = index % period;
        if (tap < 0) tap += period;
        return tap < size ? tap : period - 1 - tap;
    }

    /**
     * @brief Read an RGBA8 texel, retaining linear alpha even on sRGB maps.
     * @param base Payload address in attribute vectors.
     * @param pixel Integer sample location before wrapping.
     * @param size Image dimensions in texels.
     * @param flags Address modes, filter and encoding.
     * @return Linear sample before interpolation.
     */
    __device__ vec4 PathTexelColor(uint base, ivec2 pixel, ivec2 size, uint flags) {
        int  x     = PathTexel(pixel.x, size.x, flags & 3u);
        int  y     = PathTexel(pixel.y, size.y, (flags >> 2u) & 3u);
        uint index = uint(y * size.x + x);
        uint bits  = sceneWords[sceneWords[1] + 4u * base + index];
        vec4 color = unpackUnorm4x8(bits);
        if ((flags & 32u) != 0u) {
            color.x = PathLinear(color.x);
            color.y = PathLinear(color.y);
            color.z = PathLinear(color.z);
        }
        return color;
    }

    /**
     * Reduce unbounded coordinates before integer conversion, matching the host sampler.
     */
    __device__ float PathCoordinate(float value, uint wrap) {
        if (!PathIsFinite(value)) {
            return 0.0f;
        }
        if (wrap == 0u) {
            return clamp(value, 0.0f, 1.0f);
        }
        float period = wrap == 1u ? 1.0f : 2.0f;
        return fmodf(value, period);
    }

    /**
     * @brief Interpolate one plane of the hit triangle's vertex attributes.
     * @param base First vector of the selected plane.
     * @param ids Three vertex indices.
     * @param weights Barycentric interpolation weights.
     * @return Interpolated vector, including handedness for tangent planes.
     */
    __device__ vec4 PathInterpolate(uint base, uvec3 ids, vec3 weights) {
        return PathLoadAttribute(base + ids.x) * weights.x +
               PathLoadAttribute(base + ids.y) * weights.y +
               PathLoadAttribute(base + ids.z) * weights.z;
    }

    /**
     * @brief Transform and filter a texture coordinate in its own sampler.
     * @param block Descriptor address in attribute vectors.
     * @param header Dimensions, UV plane and sampling flags.
     * @param uv Coordinates before the map transform, including any height offset.
     * @return Linear RGBA value.
     */
    __device__ vec4 PathSampleMap(uint block, vec4 header, vec2 uv) {
        ivec2 size  = ivec2(int(header.x), int(header.y));
        uint  flags = uint(header.w);
        vec4  row   = PathLoadAttribute(block + 1u);
        float u     = dot(PathXyz(row), vec3(uv, 1));
        float v     = dot(PathXyz(PathLoadAttribute(block + 2u)), vec3(uv, 1));
        vec2  st    = vec2(PathCoordinate(u, flags & 3u), PathCoordinate(v, (flags >> 2u) & 3u));
        vec2  point = vec2(st.x * size.x - 0.5f, st.y * size.y - 0.5f);
        uint  base  = __float_as_uint(row.w);
        if ((flags & 16u) == 0u) {
            return PathTexelColor(
                base, ivec2(int(floorf(point.x + 0.5f)), int(floorf(point.y + 0.5f))), size, flags);
        }
        ivec2 lo = ivec2(int(floorf(point.x)), int(floorf(point.y)));
        vec2  t  = vec2(point.x - lo.x, point.y - lo.y);
        vec4  a  = PathTexelColor(base, lo, size, flags);
        vec4  b  = PathTexelColor(base, lo + ivec2(1, 0), size, flags);
        vec4  c  = PathTexelColor(base, lo + ivec2(0, 1), size, flags);
        vec4  d  = PathTexelColor(base, lo + ivec2(1, 1), size, flags);
        return (a * (1 - t.x) + b * t.x) * (1 - t.y) + (c * (1 - t.x) + d * t.x) * t.y;
    }

    /**
     * @brief Sample a bound map using the UV plane in its descriptor.
     * @param block Nonzero descriptor address.
     * @param indices Triangle vertex indices.
     * @param weights Barycentric coordinates at the hit.
     * @return Filtered linear color or mask.
     */
    __device__ vec4 PathBaseMap(uint block, uvec3 indices, vec3 weights) {
        vec4 header = PathLoadAttribute(block);
        vec2 uv     = PathXy(PathInterpolate(uint(header.z), indices, weights));
        return PathSampleMap(block, header, uv);
    }

    /**
     * Unmapped draws retain their normal vertex tint even in a mixed scene.
     */
    __device__ vec4 PathVertexColor(uvec3 indices, vec3 weights, uint colorBase, uint block) {
        vec4 tint = vec4(1);
        if (colorBase != 0u) {
            tint = PathInterpolate(colorBase, indices, weights);
        }
        if (block != 0u) {
            vec4 texel = PathBaseMap(block, indices, weights);
            tint = vec4(PathXyz(tint) * PathXyz(texel), tint.w * texel.w);
        }
        return tint;
    }

    __device__ TraceHit PathIntersect(TraceRay ray, uint& rng) {
        while (ray.origin.w < ray.direction.w) {
            TraceHit hit = QueryClosest(ray, dispatch.tile.w, nodes, primitives);
            if (hit.primitiveIndex == kPathMiss) {
                return hit;
            }
            PathFace     face     = PathLoadFace(hit.primitiveIndex);
            PathMaterial material = PathLoadMaterial(face.verticesAndMaterial.w);
            uint         flags    = uint(material.coverageFlagsModel.z);
            uint         side     = flags & 3u;
            bool         front =
                dot(PathXyz(ray.direction), PathXyz(PathBitsToFloat(face.geometricBits))) < 0;
            if ((side != 0 || front) && (side != 1 || !front)) {
                float cutoff = material.coverageFlagsModel.x;
                bool  blend  = (flags & 8u) != 0;
                if (!blend && cutoff <= 0) {
                    return hit;
                }
                float alpha = material.coverageFlagsModel.y * PathVertexColor(
                                                                  PathXyz(face.verticesAndMaterial),
                                                                  PathBarycentric(hit),
                                                                  face.geometricBits.w, uint(material.transmissionIorThin.w))
                                                                  .w;
                if (alpha >= cutoff &&
                    (!blend || alpha >= 1 || (alpha > 0 && PathRandom(rng) < alpha))) {
                    return hit;
                }
            }
            // Move past either sign of zero even on GPUs that flush subnormal distances to zero.
            uint nearBits = __float_as_uint(max(ray.origin.w, hit.distance)) & 0x7fffffffu;
            ray.origin.w  = __uint_as_float(max(nearBits + 1u, 0x00800000u));
        }
        return TraceHit{ray.direction.w, 0, 0, kPathMiss};
    }

    /**
     * @brief Recover a tangent-space normal from forward differences of the height map.
     * @param image Descriptor of the selected height field.
     * @param ids Vertex indices of the hit.
     * @param weights Barycentric weights.
     * @param scale Signed authored bump scale.
     * @return Unnormalized tangent-space direction with unit Z.
     */
    __device__ vec3 PathBumpNormal(uint image, uvec3 ids, vec3 weights, float scale) {
        vec4  header = PathLoadAttribute(image);
        vec2  uv     = PathXy(PathInterpolate(uint(header.z), ids, weights));
        vec2  step   = vec2(1.0f / header.x, 1.0f / header.y);
        float height = PathSampleMap(image, header, uv).x;
        float right  = PathSampleMap(image, header, uv + vec2(step.x, 0)).x;
        float down   = PathSampleMap(image, header, uv + vec2(0, step.y)).x;
        return vec3((height - right) * scale, (height - down) * scale, 1);
    }

    /**
     * @brief Apply object normals, tangent normals or signed height differences.
     * @param extra Auxiliary material address.
     * @param maps Material map bindings and normal or bump scales.
     * @param ids Triangle vertex indices after deformation.
     * @param weights Hit barycentric weights.
     * @param normal Oriented smooth or flat normal before hemisphere validation.
     * @param front Whether the hit is on the front side.
     * @return World-space direction, retaining the base normal for degenerate UVs.
     */
    __device__ vec3
    PathMappedNormal(uint extra, vec4 maps, uvec3 ids, vec3 weights, vec3 normal, bool front) {
        uint image = uint(maps.x);
        vec4 frame = PathLoadAttribute(extra + 1u);
        vec3 result;
        if (frame.z > 0.0f) {
            vec3 mapped = PathXyz(PathBaseMap(image, ids, weights)) * 2.0f - vec3(1.0f);
            result      = PathXyz(PathLoadAttribute(extra + 3u)) * mapped.x +
                     PathXyz(PathLoadAttribute(extra + 4u)) * mapped.y +
                     PathXyz(PathLoadAttribute(extra + 5u)) * mapped.z;
            if (!front) {
                result = -result;
            }
        } else {
            /*
             * Only UV0 may use the authored frame. Derive the other frames from
             * world edges before spending three filtered reads on a height field.
             */
            uint base    = uint(frame.x);
            vec4 tangent = base == 0u ? vec4(0) : PathInterpolate(base, ids, weights);
            if (dot(PathXyz(tangent), PathXyz(tangent)) < 1e-12f || tangent.w == 0.0f) {
                uint  uv  = uint(PathLoadAttribute(image).z);
                vec2  a   = PathXy(PathLoadAttribute(uv + ids.x));
                vec2  b   = PathXy(PathLoadAttribute(uv + ids.y)) - a;
                vec2  c   = PathXy(PathLoadAttribute(uv + ids.z)) - a;
                float det = b.x * c.y - c.x * b.y;
                if (fabsf(det) <= 1e-12f) {
                    return normal;
                }
                uint start  = uint(frame.y);
                vec3 p      = PathXyz(PathLoadAttribute(start + ids.x));
                vec3 e1     = PathXyz(PathLoadAttribute(start + ids.y)) - p;
                vec3 e2     = PathXyz(PathLoadAttribute(start + ids.z)) - p;
                tangent     = vec4((c.y * e1 - b.y * e2) / det, 0);
                vec3 second = (b.x * e2 - c.x * e1) / det;
                tangent.w   = dot(cross(normal, PathXyz(tangent)), second) < 0.0f ? -1.0f : 1.0f;
            }
            vec3  axis  = PathXyz(tangent) - normal * dot(normal, PathXyz(tangent));
            float norm2 = dot(axis, axis);
            axis        = norm2 > 0 && PathIsFinite(norm2) ? axis * rsqrtf(norm2) : vec3(0);
            vec3 second = cross(normal, axis) * (tangent.w < 0.0f ? -1.0f : 1.0f);
            vec3 mapped;
            if (frame.z < 0.0f) {
                mapped = PathBumpNormal(image, ids, weights, maps.z);
            } else {
                mapped = PathXyz(PathBaseMap(image, ids, weights)) * 2.0f - vec3(1.0f);
                mapped.x *= maps.z;
                mapped.y *= maps.w;
            }
            result = axis * mapped.x + second * mapped.y + normal * mapped.z;
        }
        float norm2 = dot(result, result);
        return norm2 > 0.0f && PathIsFinite(norm2) ? result * rsqrtf(norm2) : normal;
    }

    /**
     * RGB is emitted radiance. Alpha carries the area density for the reverse MIS weight.
     */
    __device__ vec4 PathEmission(uint extra, uvec3 ids, vec3 weights) {
        vec4 light = PathLoadAttribute(extra + 2u);
        if (light.w > 0.0f) {
            vec3 rgb = PathXyz(light) * PathXyz(PathBaseMap(uint(light.w), ids, weights));
            light = vec4(rgb, light.w);
        }
        return vec4(PathXyz(light), PathLoadAttribute(extra + 1u).w);
    }

    /**
     * @brief Build a stable tangent when a vertex frame is unavailable.
     * @param normal Unit shading normal.
     * @return Unit tangent orthogonal to the input.
     */
    __device__ vec3 PathDefaultTangent(vec3 normal) {
        vec3 axis = fabsf(normal.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
        return normalize(cross(axis, normal));
    }

    /**
     * @brief Resolve material masks before evaluating the base and coating lobes.
     * @param surface Base material values, updated with texture multipliers.
     * @param extra Auxiliary vector address with two groups of four mask bindings.
     * @param ids Triangle vertex indices.
     * @param weights Hit barycentric coordinates.
     * @param intensity Strength of the ambient occlusion map.
     * @param rotation Precomputed rotation or an authored angle when an axis map is present.
     */
    __device__ void PathApplyMasks(
        PathSurface& surface,
        uint         extra,
        uvec3        ids,
        vec3         weights,
        float        intensity,
        vec2&        rotation) {
        /*
         * A shared descriptor also shares its UV and filter. Reuse one fetch for
         * packed occlusion/roughness/metallic and paired coating channels.
         */
        vec4 base  = PathLoadAttribute(extra + 6u);
        vec4 layer = PathLoadAttribute(extra + 7u);
        vec4 mr    = vec4(1);
        if (base.x != 0) {
            mr                = PathBaseMap(uint(base.x), ids, weights);
            surface.roughness = clamp(surface.roughness * mr.y, 0.015f, 1.0f);
            surface.metalness = clamp(surface.metalness * mr.z, 0.0f, 1.0f);
        }
        if (base.y != 0) {
            float ao = base.y == base.x ? mr.x : PathBaseMap(uint(base.y), ids, weights).x;
            surface.occlusion_ = clamp(mix(1.0f, ao, intensity), 0.0f, 1.0f);
        }
        if (base.z != 0) {
            vec3 axis           = PathXyz(PathBaseMap(uint(base.z), ids, weights));
            surface.anisotropy_ = clamp(surface.anisotropy_ * axis.z, 0.0f, 1.0f);
            float angle         = rotation.x + atan2f(2 * axis.y - 1, 2 * axis.x - 1);
            rotation            = vec2(cosf(angle), sinf(angle));
        }
        if (base.w != 0) {
            float diffuse              = PathBaseMap(uint(base.w), ids, weights).x;
            surface.diffuse_roughness_ = clamp(surface.diffuse_roughness_ * diffuse, 0.0f, 1.0f);
        }
        vec4 coat = vec4(1);
        if (layer.x != 0) {
            coat          = PathBaseMap(uint(layer.x), ids, weights);
            surface.coat_ = clamp(surface.coat_ * coat.x, 0.0f, 1.0f);
        }
        if (layer.y != 0) {
            float roughness =
                layer.y == layer.x ? coat.y : PathBaseMap(uint(layer.y), ids, weights).y;
            surface.coat_roughness_ = clamp(surface.coat_roughness_ * roughness, 0.015f, 1.0f);
        }

        /*
         * The packer defers metal weighting only when a map changes either factor.
         * Volume absorption is active only where the sampled thickness is positive.
         */
        vec4 volume = vec4(1);
        if (surface.transmission > 0 && (base.x != 0 || layer.z != 0)) {
            if (layer.z != 0) {
                volume = PathBaseMap(uint(layer.z), ids, weights);
            }
            surface.transmission =
                (1 - surface.metalness) * clamp(surface.transmission * volume.x, 0.0f, 1.0f);
        }
        if (surface.transmission > 0 && !surface.thinWalled && layer.w != 0) {
            float thickness =
                layer.w == layer.z ? volume.y : PathBaseMap(uint(layer.w), ids, weights).y;
            surface.thinWalled = !(thickness > 0);
        }
    }

    /**
     * @brief Decode the two optional vectors and orient the anisotropy frame.
     * @param surface Hit material, already carrying the perturbed and validated normal.
     * @param face Triangle and draw indices.
     * @param weights Hit barycentric coordinates.
     * @param extra Auxiliary material address or zero for untextured draws.
     */
    __device__ void
    PathApplyExtensions(PathSurface& surface, const PathFace& face, vec3 weights, uint extra) {
        uint  start                = PathMaterialAddress(face.verticesAndMaterial.w);
        vec4  lobes                = PathReadVector(start + 20u);
        vec4  coat                 = PathReadVector(start + 24u);
        uvec3 ids                  = PathXyz(face.verticesAndMaterial);
        vec2  rotation             = vec2(lobes.z, lobes.w);
        surface.diffuse_roughness_ = lobes.x;
        surface.anisotropy_        = fmaxf(0.0f, lobes.y);
        surface.coat_              = coat.x;
        surface.coat_roughness_    = coat.y;
        if (extra != 0u && (dispatch.sampling.w & kPathStandardMaps) != 0u) {
            PathApplyMasks(surface, extra, ids, weights, coat.w, rotation);
        }
        if (surface.anisotropy_ > 0) {
            uint base = __float_as_uint(coat.z);
            vec3 n    = surface.normal;
            vec3 t    = base != 0u ? PathXyz(PathInterpolate(base, ids, weights)) : vec3(0);
            t         = t - n * dot(n, t);
            float len = dot(t, t);
            t         = len > 0 && PathIsFinite(len) ? t * rsqrtf(len) : PathDefaultTangent(n);
            surface.tangent_ = rotation.x * t + rotation.y * cross(n, t);
        }
    }

    /**
     * @brief Keep the evaluated normal on the front side of the oriented surface.
     * @param normal Candidate smooth or perturbed normal.
     * @param geometric Oriented face normal.
     * @param incoming Ray direction.
     * @return Valid shading normal for this layer.
     */
    __device__ vec3 PathValidateNormal(vec3 normal, vec3 geometric, vec3 incoming) {
        return dot(normal, geometric) > 0 && dot(normal, incoming) < 0 ? normal : geometric;
    }

    /**
     * @brief Interpolate a hit and decode its shaded and unperturbed surface layers.
     * @param ray Incoming world-space ray.
     * @param hit Accepted triangle intersection.
     * @return Material and geometry inputs for sampling and lighting.
     */
    __device__ PathSurface PathReadSurface(TraceRay ray, TraceHit hit) {
        PathFace     face      = PathLoadFace(hit.primitiveIndex);
        PathMaterial material  = PathLoadMaterial(face.verticesAndMaterial.w);
        uvec3        indices   = PathXyz(face.verticesAndMaterial);
        vec3         weights   = PathBarycentric(hit);
        vec3         geometric = PathXyz(PathBitsToFloat(face.geometricBits));
        bool         front     = dot(PathXyz(ray.direction), geometric) < 0;
        geometric              = front ? geometric : -geometric;
        vec3 normal            = geometric;
        if ((uint(material.coverageFlagsModel.z) & 4u) == 0) {
            vec3  interpolated = PathXyz(PathInterpolate(0u, indices, weights));
            float norm2        = dot(interpolated, interpolated);
            if (norm2 > 0 && PathIsFinite(norm2)) {
                normal = (front ? interpolated : -interpolated) * rsqrtf(norm2);
            }
        }
        vec3 smooth   = normal;
        vec3 specular = PathXyz(material.specularMetalness);
        vec4 emission = vec4(0);
        uint extra    = uint(material.absorption.w);
        if (extra != 0u) {
            vec4 maps = PathLoadAttribute(extra);
            if (maps.x != 0.0f) {
                normal = PathMappedNormal(extra, maps, indices, weights, normal, front);
            }
            if (maps.y != 0.0f) {
                specular *= PathBaseMap(uint(maps.y), indices, weights).x;
            }
            emission = PathEmission(extra, indices, weights);
        }

        /*
         * A normal map can turn an otherwise rejected smooth normal toward the eye.
         * Test each layer independently after perturbing the substrate.
         */
        vec3 incoming = PathXyz(ray.direction);
        vec4 tint     = PathVertexColor(
            indices, weights, face.geometricBits.w, uint(material.transmissionIorThin.w));
        PathSurface surface{};
        surface.position     = PathXyz(ray.origin) + hit.distance * incoming;
        surface.normal       = PathValidateNormal(normal, geometric, incoming);
        surface.coat_normal_ = PathValidateNormal(smooth, geometric, incoming);
        surface.geometric    = geometric;
        surface.color        = PathMax(PathXyz(material.colorRoughness) * PathXyz(tint), 0.0f);
        surface.specular     = specular;
        surface.roughness    = material.colorRoughness.w;
        surface.metalness    = material.specularMetalness.w;
        surface.model        = uint(material.coverageFlagsModel.w);
        surface.absorption   = PathXyz(material.absorption);
        surface.transmission = material.transmissionIorThin.x;
        surface.ior          = material.transmissionIorThin.y;
        surface.thinWalled   = material.transmissionIorThin.z != 0;
        surface.front        = front;
        surface.glossScale   = vec3(1);
        surface.emission     = emission;
        surface.occlusion_   = 1.0f;
        if (HasExtendedMaterials()) {
            PathApplyExtensions(surface, face, weights, extra);
        } else if (surface.transmission == 0) {
            surface.coat_           = material.absorption.x;
            surface.coat_roughness_ = material.absorption.y;
        }
        return surface;
    }

    __device__ float PathGgxEnergy(uint index) {
        return __uint_as_float(sceneWords[sceneWords[0] + 68u + index]);
    }

    /**
     * @brief Bound the nonnegative base color for multiple-scattering compensation.
     * @param color Linear surface color.
     * @return RGB reflectance capped at one.
     */
    __device__ vec3 PathAlbedo(vec3 color) {
        return vec3(fminf(color.x, 1.0f), fminf(color.y, 1.0f), fminf(color.z, 1.0f));
    }

    /**
     * @brief Compensate the metallic highlight using the directional GGX energy table.
     * @param surface Textured base color, roughness and metalness.
     * @param cosine View cosine.
     * @return RGB gloss multiplier.
     */
    __device__ vec3 PathMetalScale(const PathSurface& surface, float cosine) {
        float x      = clamp(16 * surface.roughness - 0.5f, 0.0f, 15.0f);
        float y      = clamp(16 * cosine - 0.5f, 0.0f, 15.0f);
        uint  a      = uint(x);
        uint  b      = min(a + 1u, 15u);
        uint  top    = uint(y) * 16u;
        uint  bottom = min(top + 16u, 240u);
        float energy =
            mix(mix(PathGgxEnergy(top + a), PathGgxEnergy(top + b), x - float(a)),
                mix(PathGgxEnergy(bottom + a), PathGgxEnergy(bottom + b), x - float(a)),
                y - floorf(y));
        float average = mix(PathGgxEnergy(256u + a), PathGgxEnergy(256u + b), x - float(a));
        vec3  f0       = PathAlbedo(surface.color);
        vec3 fresnel  = f0 + (1 - f0) / 21.0f;
        vec3 multiple = fresnel * average / (1 - fresnel * (1 - average));
        return vec3(1) + surface.metalness * multiple * (1.0f / energy - 1);
    }

    /**
     * @brief Share the same mixture probabilities between sampling and evaluation.
     * @param surface Decoded material controls.
     * @return Diffuse, base gloss and clearcoat probabilities.
     */
    __device__ vec3 PathLobeWeights(const PathSurface& surface) {
        if (surface.model != 2) {
            return vec3(1, 0, 0);
        }
        vec3  luminance = vec3(0.2126f, 0.7152f, 0.0722f);
        float diffuse   = dot((1 - surface.metalness) * surface.color, luminance);
        float gloss = 2 * dot(mix(surface.specular, surface.color, surface.metalness), luminance);
        float coat      = 0.15f * surface.coat_;
        float sum  = diffuse + gloss + coat;
        return sum > 0 ? vec3(diffuse, gloss, coat) / sum : vec3(1, 0, 0);
    }

    __device__ vec3 PathGgx(float roughness, float nv, float nl, vec3 normal, vec3 halfVector) {
        float alpha        = roughness * roughness;
        float alpha2       = alpha * alpha;
        // The squared sine retains subpixel highlights when the cosine rounds to one.
        vec3  tangent      = cross(normal, halfVector);
        float denominator  = alpha2 + (1 - alpha2) * dot(tangent, tangent);
        float distribution = alpha2 / (kPathPi * denominator * denominator);
        float viewMask     = sqrtf(nv * nv * (1 - alpha2) + alpha2);
        float lightMask    = sqrtf(nl * nl * (1 - alpha2) + alpha2);
        float visibility   = 0.5f / (nl * viewMask + nv * lightMask);
        return vec3(distribution, visibility, distribution / (2 * (nv + viewMask)));
    }

    /**
     * @brief Widen the tangential GGX axis for both sampling and evaluation.
     * @param alpha Squared perceptual roughness.
     * @param anisotropy Directional stretch after texture modulation.
     * @return Tangential roughness parameter.
     */
    __device__ float PathAnisotropicWidth(float alpha, float anisotropy) {
        return mix(alpha, 1.0f, anisotropy * anisotropy);
    }

    /**
     * @brief Evaluate the substrate GGX distribution with its visible-normal density.
     * @param surface Oriented normal and width controls.
     * @param view Unit direction to the previous ray vertex.
     * @param light Light direction folded into the upper hemisphere for transmission.
     * @param halfVector Unit microfacet normal.
     * @param nv Positive view cosine.
     * @param nl Absolute light cosine.
     * @return Distribution, visibility and reflected-direction probability density.
     */
    __device__ vec3 PathBaseGgx(
        const PathSurface& surface,
        vec3               view,
        vec3               light,
        vec3               halfVector,
        float              nv,
        float              nl) {
        if (surface.anisotropy_ == 0) {
            return PathGgx(surface.roughness, nv, nl, surface.normal, halfVector);
        }
        vec3  tangent   = surface.tangent_;
        vec3  bitangent = cross(surface.normal, tangent);
        float ay        = surface.roughness * surface.roughness;
        float ax        = PathAnisotropicWidth(ay, surface.anisotropy_);
        vec3  h         = vec3(
            dot(halfVector, tangent) / ax,
            dot(halfVector, bitangent) / ay,
            dot(halfVector, surface.normal));
        float d            = dot(h, h);
        float distribution = 1 / (kPathPi * ax * ay * d * d);
        float viewMask     = length(vec3(ax * dot(view, tangent), ay * dot(view, bitangent), nv));
        float lightMask    = length(vec3(ax * dot(light, tangent), ay * dot(light, bitangent), nl));
        float visibility   = 0.5f / (nl * viewMask + nv * lightMask);
        return vec3(distribution, visibility, distribution / (2 * (nv + viewMask)));
    }

    /**
     * @brief Evaluate the fitted fraction of diffuse energy available for multiple scattering.
     * @param cosine Positive incidence cosine.
     * @param roughness Diffuse roughness.
     * @param scale Single-scatter normalization.
     * @return Residual fraction, bounded away from zero at grazing angles.
     */
    __device__ float PathDiffuseResidual(float cosine, float roughness, float scale) {
        float m   = 1 - cosine;
        float fit = m * (0.05710853f + m * (0.49188187f + m * (-0.33218144f + m * 0.071442995f)));
        return fmaxf(1e-7f, 1 - scale * (1 + roughness * fit));
    }

    /**
     * @brief Restore multiple scattering for rough diffuse surfaces.
     * @param surface Linear base color and authored diffuse roughness.
     * @param nv View cosine.
     * @param nl Light cosine.
     * @param alignment Dot product between the view and light directions.
     * @return Diffuse BRDF before metallic and Fresnel weighting.
     */
    __device__ vec3 PathDiffuse(const PathSurface& surface, float nv, float nl, float alignment) {
        float roughness = surface.diffuse_roughness_;
        if (roughness <= 1e-7f) {
            return surface.color / kPathPi;
        }
        vec3  color   = PathAlbedo(surface.color);
        float scale   = 1 / (1 + (0.5f - 2 / (3 * kPathPi)) * roughness);
        float average = scale * (1 + (2.0f / 3 - 28 / (15 * kPathPi)) * roughness);
        float tangent = alignment - nl * nv;
        if (tangent > 0) {
            tangent /= fmaxf(1e-7f, fmaxf(nl, nv));
        }
        vec3  single   = color * scale * (1 + roughness * tangent);
        vec3  trapped  = color * color * average / PathMax(1 - color * (1 - average), 1e-7f);
        float exit     = PathDiffuseResidual(nv, roughness, scale) / fmaxf(1e-7f, 1 - average);
        vec3  multiple = trapped * PathDiffuseResidual(nl, roughness, scale) * exit;
        return (single + multiple) / kPathPi;
    }

    /**
     * @brief Layer isotropic clearcoat over a separately perturbed base.
     * @param surface Decoded material and shading frames.
     * @param view Direction toward the preceding path vertex.
     * @param light Direction toward the sampled light.
     * @param pdf Combined directional density.
     * @return Cosine-weighted response from all visible lobes.
     */
    __device__ vec3
    PathEvaluateReflection(const PathSurface& surface, vec3 view, vec3 light, float& pdf) {
        pdf      = 0;
        float nv = dot(surface.normal, view);
        float nl = dot(surface.normal, light);
        if (nv <= 0 || (nl <= 0 && surface.coat_ == 0) || dot(surface.geometric, light) <= 0) {
            return vec3(0);
        }
        float diffusePdf = nl / kPathPi;
        if (surface.model != 2) {
            pdf = diffusePdf;
            return surface.color * diffusePdf;
        }
        vec3  halfVector  = normalize(view + light);
        float vh          = clamp(dot(view, halfVector), 0.0f, 1.0f);
        float grazing     = 1 - vh;
        float grazing2    = grazing * grazing;
        float schlick     = grazing2 * grazing2 * grazing;
        float strength    = surface.coat_ * (0.04f + 0.96f * schlick);
        vec3  weights     = PathLobeWeights(surface);
        vec3  response    = vec3(0);
        if (nl > 0) {
            vec3 f0      = mix(surface.specular, surface.color, surface.metalness);
            vec3 fresnel = f0 + (1 - f0) * schlick;
            vec3 terms   = PathBaseGgx(surface, view, light, halfVector, nv, nl);
            pdf          = weights.x * diffusePdf + weights.y * terms.z;
            float edge   = (1 - min(nv, 1.0f)) * (1 - surface.roughness * surface.roughness);
            float edge2  = edge * edge;
            vec3  layer  = (1 - surface.specular) * (1 - edge2 * edge2 * edge);
            vec3  diffuse =
                (1 - surface.metalness) * layer * PathDiffuse(surface, nv, nl, dot(view, light));
            vec3 gloss = surface.glossScale * fresnel * terms.x * terms.y;
            response   = (diffuse + gloss) * ((1 - strength) * nl);
        }
        if (surface.coat_ > 0) {
            float coatNv = dot(surface.coat_normal_, view);
            float coatNl = dot(surface.coat_normal_, light);
            if (coatNv > 0 && coatNl > 0) {
                vec3 coat = PathGgx(
                    surface.coat_roughness_, coatNv, coatNl, surface.coat_normal_, halfVector);
                pdf += weights.z * coat.z;
                response += vec3(strength * coat.x * coat.y * coatNl);
            }
        }
        return response;
    }

    /**
     * @brief Sample a visible GGX normal in the selected layer's tangent frame.
     * @param surface Base and coating parameters.
     * @param view Direction toward the previous vertex.
     * @param disk Uniform point on the projected unit disk.
     * @param coat Select the unperturbed, isotropic coating.
     * @return World-space unit microfacet normal.
     */
    __device__ vec3
    PathVisibleMicrofacet(const PathSurface& surface, vec3 view, vec2 disk, bool coat) {
        vec3  n         = coat ? surface.coat_normal_ : surface.normal;
        float roughness = coat ? surface.coat_roughness_ : surface.roughness;
        float strength  = coat ? 0.0f : surface.anisotropy_;
        float ay        = roughness * roughness;
        float ax        = PathAnisotropicWidth(ay, strength);
        vec3  tangent   = strength > 0 ? surface.tangent_ : PathDefaultTangent(n);
        vec3  bitangent = cross(n, tangent);
        vec3  stretched =
            normalize(vec3(ax * dot(view, tangent), ay * dot(view, bitangent), dot(view, n)));
        float radial2 = dot(PathXy(stretched), PathXy(stretched));
        vec3  first =
            radial2 > 0 ? vec3(-stretched.y, stretched.x, 0) * rsqrtf(radial2) : vec3(1, 0, 0);
        vec3 second = cross(stretched, first);
        disk.y      = mix(sqrtf(max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
        vec3 projected =
            disk.x * first + disk.y * second + sqrtf(max(0.0f, 1 - dot(disk, disk))) * stretched;
        vec3 microfacet =
            normalize(vec3(ax * projected.x, ay * projected.y, max(0.0f, projected.z)));
        return tangent * microfacet.x + bitangent * microfacet.y + n * microfacet.z;
    }

    /**
     * @brief Select and sample one reflected lobe.
     * @param surface Material controls and shading frames.
     * @param view Unit direction toward the previous vertex.
     * @param variates Lobe, azimuth and squared radius samples.
     * @return Cosine-weighted or specular outgoing direction.
     */
    __device__ vec3 PathSampleReflection(const PathSurface& surface, vec3 view, vec3 variates) {
        float selector  = variates.x;
        float azimuth   = 2 * kPathPi * variates.y;
        float elevation = variates.z;
        vec2  disk      = vec2(cosf(azimuth), sinf(azimuth)) * sqrtf(elevation);
        vec3 weights = PathLobeWeights(surface);
        if (selector < weights.x) {
            vec3 n       = surface.normal;
            vec3 tangent = PathDefaultTangent(n);
            return tangent * disk.x + cross(n, tangent) * disk.y + n * sqrtf(1 - elevation);
        }
        bool coat = weights.z > 0 && selector >= weights.x + weights.y;
        return reflect(-view, PathVisibleMicrofacet(surface, view, disk, coat));
    }

    /**
     * @brief Resolve the IOR ratio for this side of a boundary.
     * @param surface Oriented medium parameters.
     * @return Destination IOR divided by the incident IOR.
     */
    __device__ float PathRelativeIor(const PathSurface& surface) {
        return surface.front || surface.thinWalled ? surface.ior : 1 / surface.ior;
    }

    /**
     * @brief Determine whether the dielectric needs a continuous directional density.
     * @param surface Boundary IOR and roughness on both axes.
     * @return True for a rough or stretched refracting interface.
     */
    __device__ bool PathRoughDielectric(const PathSurface& surface) {
        return surface.ior > 1 && (surface.roughness > 0.015f || surface.anisotropy_ > 0);
    }

    __device__ float PathFresnel(float cosine, float eta, bool thinWalled) {
        cosine     = clamp(cosine, 0.0f, 1.0f);
        float sin2 = (1 - cosine * cosine) / (eta * eta);
        if (sin2 >= 1) {
            return 1;
        }
        float transmitted = sqrtf(1 - sin2);
        float s           = (cosine - eta * transmitted) / (cosine + eta * transmitted);
        float p           = (eta * cosine - transmitted) / (eta * cosine + transmitted);
        float value       = 0.5f * (s * s + p * p);
        return thinWalled ? 2 * value / (1 + value) : value;
    }

    /**
     * @brief Distribute transmission tint over the interfaces of a volume.
     * @param surface Linear surface color and thin-wall setting.
     * @return Tint for one crossing.
     */
    __device__ vec3 PathDielectricTint(const PathSurface& surface) {
        return surface.thinWalled
                   ? surface.color
                   : vec3(sqrtf(surface.color.x), sqrtf(surface.color.y), sqrtf(surface.color.z));
    }

    /**
     * @brief Evaluate a rough dielectric with matching reflection and refraction densities.
     * @param surface Interface and substrate frame.
     * @param view Direction to the preceding vertex.
     * @param outgoing Direction sampled from the surface.
     * @param pdf Directional density of the dielectric lobe.
     * @return Cosine-weighted dielectric response.
     */
    __device__ vec3
    PathEvaluateDielectric(const PathSurface& surface, vec3 view, vec3 outgoing, float& pdf) {
        pdf          = 0;
        vec3  normal = surface.normal;
        float nv     = dot(normal, view);
        float nl     = dot(normal, outgoing);
        if (nv <= 0 || nl * dot(surface.geometric, outgoing) <= 0) {
            return vec3(0);
        }
        float eta       = PathRelativeIor(surface);
        bool  reflected = nl > 0;
        vec3  visible   = reflected ? outgoing : reflect(outgoing, normal);
        bool  refracted = !reflected && !surface.thinWalled;
        vec3  sum       = refracted ? view + eta * outgoing : view + visible;
        float norm2     = dot(sum, sum);
        if (!(norm2 > 0)) {
            return vec3(0);
        }
        vec3  halfVector = (dot(sum, normal) < 0 ? -sum : sum) / sqrtf(norm2);
        float vh         = dot(view, halfVector);
        float lh         = dot(refracted ? outgoing : visible, halfVector);
        if (vh <= 0 || (refracted ? lh >= 0 : lh <= 0)) {
            return vec3(0);
        }
        float cosine   = fabsf(nl);
        vec3  terms    = PathBaseGgx(surface, view, visible, halfVector, nv, cosine);
        float fresnel  = PathFresnel(vh, eta, surface.thinWalled);
        float response = terms.x * terms.y * cosine;
        if (reflected) {
            pdf = fresnel * terms.z;
            return vec3(fresnel * response);
        }
        if (fresnel == 1) {
            return vec3(0);
        }
        float conversion    = 1;
        float radianceScale = 1;
        if (refracted) {
            float denominator = lh + vh / eta;
            conversion        = 4 * vh * (-lh / max(denominator * denominator, 1e-20f));
            radianceScale     = 1 / (eta * eta);
        }
        pdf = (1 - fresnel) * terms.z * conversion;
        return (1 - fresnel) * PathDielectricTint(surface) *
               (response * conversion * radianceScale);
    }

    /**
     * @brief Mix reflection and continuous transmission for direct and indirect lighting.
     * @param surface Shaded material.
     * @param view Direction to the preceding vertex.
     * @param outgoing Unit direction toward the next vertex.
     * @param pdf Combined density used in the light sampling weights.
     * @return Cosine-weighted scattering response.
     */
    __device__ vec3 PathEvaluate(const PathSurface& surface, vec3 view, vec3 outgoing, float& pdf) {
        if (!kPathTransmission || surface.transmission == 0) {
            return PathEvaluateReflection(surface, view, outgoing, pdf);
        }
        pdf           = 0;
        vec3 response = vec3(0);
        if (surface.transmission < 1) {
            response =
                PathEvaluateReflection(surface, view, outgoing, pdf) * (1 - surface.transmission);
            pdf *= 1 - surface.transmission;
        }
        if (PathRoughDielectric(surface)) {
            float dielectricPdf;
            response += PathEvaluateDielectric(surface, view, outgoing, dielectricPdf) *
                        surface.transmission;
            pdf += dielectricPdf * surface.transmission;
        }
        return response;
    }

    /**
     * @brief Select a Fresnel event on a smooth or anisotropic dielectric.
     * @param surface Oriented interface.
     * @param view Direction to the previous path vertex.
     * @param variates Branch, azimuth and projected radius samples.
     * @return Outgoing direction with a discrete weight or zero on rejection.
     */
    __device__ PathScatter
    PathSampleDielectric(const PathSurface& surface, vec3 view, vec3 variates) {
        float selector  = variates.x;
        float azimuth   = 2 * kPathPi * variates.y;
        float elevation = variates.z;
        float eta       = PathRelativeIor(surface);
        if (eta == 1) {
            return PathScatter{-view, PathDielectricTint(surface), true};
        }
        bool rough      = PathRoughDielectric(surface);
        vec3 normal     = surface.normal;
        vec3 halfVector = normal;
        if (rough) {
            vec2 disk  = vec2(cosf(azimuth), sinf(azimuth)) * sqrtf(elevation);
            halfVector = PathVisibleMicrofacet(surface, view, disk, false);
        }
        float cosine = dot(view, halfVector);
        if (!(cosine > 0)) {
            return PathScatter{vec3(0), vec3(0), false};
        }
        bool reflected = selector < PathFresnel(cosine, eta, surface.thinWalled);
        vec3 outgoing  = reflect(-view, halfVector);
        if (!reflected) {
            outgoing = surface.thinWalled ? reflect(outgoing, normal)
                                          : refract(-view, halfVector, 1 / eta);
        }
        float sideSign = reflected ? 1.0f : -1.0f;
        if (!(sideSign * dot(normal, outgoing) > 0 &&
              sideSign * dot(surface.geometric, outgoing) > 0)) {
            return PathScatter{vec3(0), vec3(0), false};
        }
        float ratio  = surface.thinWalled ? 1.0f : eta;
        vec3  weight = reflected ? vec3(1) : PathDielectricTint(surface) / (ratio * ratio);
        return PathScatter{outgoing, weight, !rough};
    }

    __device__ vec3 PathTransmittance(vec3 absorption, float distance) {
        if (absorption.x <= 0 && absorption.y <= 0 && absorption.z <= 0) {
            return vec3(1);
        }
        return distance < kPathRayLimit ? PathExp(-absorption * distance)
                                        : vec3(
                                              float(absorption.x == 0),
                                              float(absorption.y == 0),
                                              float(absorption.z == 0));
    }

    /**
     * @brief Determine whether this ray changes its absorbing medium.
     * @param surface Material with sampled transmission and thickness.
     * @param direction Outgoing ray direction.
     * @return True when passing through the geometric interface of a solid.
     */
    __device__ bool PathCrossesVolume(const PathSurface& surface, vec3 direction) {
        return kPathTransmission && surface.transmission > 0 && !surface.thinWalled &&
               dot(surface.geometric, direction) < 0;
    }

    __device__ vec3 PathAmbient(PathView view, vec3 normal) {
        vec3 light = PathXyz(view.ambient);
        if (view.ambient.w >= 1) {
            for (uint index = 0; index < 3; ++index) {
                light += PathXyz(view.gradient[index]) * normal[index];
            }
        }
        if (view.ambient.w >= 2) {
            float x = normal.x, y = normal.y, z = normal.z;
            light += PathXyz(view.curvature[0]) * (x * y) + PathXyz(view.curvature[1]) * (y * z) +
                     PathXyz(view.curvature[2]) * (z * z) + PathXyz(view.curvature[3]) * (x * z) +
                     PathXyz(view.curvature[4]) * (x * x - y * y);
        }
        return PathMax(light, 0.0f);
    }

    /**
     * @brief Evaluate one sampled punctual or rectangular light.
     * @param surface Hit surface and material.
     * @param view Direction toward the previous vertex.
     * @param light Selected emitter parameters.
     * @param absorption Extinction of the incoming medium.
     * @param shadow Visibility segment for a nonzero contribution.
     * @param rng Path state used for area sampling.
     * @return Incident radiance multiplied by the scattering response.
     */
    __device__ vec3 PathDirect(
        const PathSurface& surface,
        vec3               view,
        const PathLight&   light,
        vec3               absorption,
        TraceRay&          shadow,
        uint&              rng) {
        bool  rectangle = kPathRectLight && light.decay.y != 0;
        vec3  direction = PathXyz(light.position);
        float distance  = kPathRayLimit;
        vec3  energy    = PathXyz(light.energy);
        if (rectangle || light.position.w >= 0) {
            vec3 point     = direction;
            vec3 halfWidth = vec3(0), halfHeight = vec3(0);
            if (rectangle) {
                halfWidth  = vec3(light.position.w, light.energy.w, light.cone.w);
                halfHeight = PathXyz(light.cone);
                float u    = PathRandom(rng) * 2 - 1;
                float v    = PathRandom(rng) * 2 - 1;
                point += u * halfWidth + v * halfHeight;
            }
            vec3 offset = point - surface.position;
            distance    = length(offset);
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
                    float radius  = distance / light.position.w;
                    float squared = radius * radius;
                    float edge    = 1 - squared * squared;
                    energy *= edge * edge;
                }
                if (light.cone.w > 0) {
                    float angle = dot(-direction, PathXyz(light.cone));
                    if (!(angle >= light.cone.w)) {
                        return vec3(0);
                    }
                    if (light.energy.w > light.cone.w) {
                        energy *= smoothstep(light.cone.w, light.energy.w, angle);
                    }
                }
                float decay   = max(0.0f, light.decay.x);
                float falloff = decay == 2 ? distance * distance : powf(distance, decay);
                energy /= max(0.01f, falloff);
            }
        }
        float pdf;
        vec3  response;
        if (surface.model == 3 && !rectangle) {
            float coordinate = clamp(0.5f + 0.5f * dot(surface.normal, direction), 0.0f, 1.0f);
            response =
                surface.color *
                ((0.7f + 0.3f * smoothstep(0.7f - 1e-6f, 0.7f + 1e-6f, coordinate)) / kPathPi);
        } else {
            response = PathEvaluate(surface, view, direction, pdf);
        }
        vec3 medium = PathCrossesVolume(surface, direction)
                          ? (surface.front ? surface.absorption : vec3(0))
                          : absorption;
        vec3 value  = response * energy * PathTransmittance(medium, distance);
        if (value.x != 0 || value.y != 0 || value.z != 0) {
            shadow = PathSpawnRay(surface, direction, distance);
        }
        return value;
    }

    __device__ vec3 PathAtlasTexel(uint atlas, ivec2 coordinate, bool rgbm) {
        ivec2 extent = ivec2(sceneWords[8u + atlas * 2u], sceneWords[9u + atlas * 2u]);
        uvec2 point  = uvec2(clamp(coordinate, ivec2(0), extent - 1));
        uint  pixel  = point.y * uint(extent.x) + point.x;
        uint  start  = sceneWords[6u + atlas];
        vec4  value  = rgbm ? unpackUnorm4x8(sceneWords[start + pixel])
                            : vec4(
                                unpackHalf2x16(sceneWords[start + 2u * pixel]),
                                unpackHalf2x16(sceneWords[start + 2u * pixel + 1u]));
        return rgbm ? PathXyz(value) * (16.0f * value.w) : PathXyz(value);
    }

    __device__ vec3 PathAtlasBand(uint atlas, uint face, vec2 uv, int base, int level, bool rgbm) {
        int extent = max(base >> level, 1);
        int stride = extent + 2;
        int left   = level < 2 ? 0 : 3 * (base / 2 + 2);
        int top    = level == 0 ? 0 : 2 * (base + 2);
        if (level > 1) {
            top += 2 * (base / 2 - 2 * extent + 2 * (level - 2));
        }
        vec2 point = vec2(left + int(face % 3u) * stride, top + int(face / 3u) * stride) + 0.5f +
                     uv * float(extent);
        ivec2 lower    = ivec2(PathFloor(point));
        vec2  fraction = point - vec2(lower);
        return mix(
            mix(PathAtlasTexel(atlas, lower, rgbm),
                PathAtlasTexel(atlas, lower + ivec2(1, 0), rgbm),
                fraction.x),
            mix(PathAtlasTexel(atlas, lower + ivec2(0, 1), rgbm),
                PathAtlasTexel(atlas, lower + ivec2(1, 1), rgbm),
                fraction.x),
            fraction.y);
    }

    __device__ vec3 PathRadiance(uint atlas, vec4 metadata, vec2 tilt, vec3 direction, float blur) {
        bool rgbm = metadata.w == 2;
        int  base = int(sceneWords[8u + atlas * 2u]) / 3 - 2;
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
        vec3 absolute = PathAbs(ray);
        vec2 uv;
        uint face;
        if (absolute.x >= absolute.y && absolute.x >= absolute.z) {
            face = ray.x >= 0 ? 0u : 1u;
            uv   = vec2(ray.x >= 0 ? -ray.z : ray.z, -ray.y) * (0.5f / absolute.x) + 0.5f;
        } else if (absolute.y >= absolute.z) {
            face = ray.y >= 0 ? 2u : 3u;
            uv   = vec2(ray.x, ray.y >= 0 ? ray.z : -ray.z) * (0.5f / absolute.y) + 0.5f;
        } else {
            face = ray.z >= 0 ? 4u : 5u;
            uv   = vec2(ray.z >= 0 ? ray.x : -ray.x, -ray.y) * (0.5f / absolute.z) + 0.5f;
        }
        int last =
            int(sceneWords[9u + atlas * 2u]) == 2 * (base + 2) ? 0 : max(0, 28 - __clz(base));
        float lod      = clamp(blur, 0.0f, 1.0f) * float(last);
        int   level    = int(lod);
        vec3  low      = PathAtlasBand(atlas, face, uv, base, level, rgbm);
        float fraction = lod - float(level);
        return (fraction > 0
                    ? mix(low, PathAtlasBand(atlas, face, uv, base, level + 1, rgbm), fraction)
                    : low) *
               metadata.z;
    }

    __device__ float PathEnvironmentPdf(vec3 direction, bool uniformEnvironment) {
        if (uniformEnvironment) {
            return 1 / (4 * kPathPi);
        }
        float azimuth  = atan2f(direction.z, direction.x);
        float phi      = azimuth < 0 ? azimuth + 2 * kPathPi : azimuth;
        uint  column   = uint(clamp(int(phi * (256 / (2 * kPathPi))), 0, 255));
        uint  row      = uint(clamp(int((direction.y + 1) * 64), 0, 127));
        uint  index    = 256u * row + column;
        float previous = index == 0 ? 0.0f : PathLoadCdf(index - 1);
        return ((PathLoadCdf(index) - previous) / PathLoadCdf(32767)) * (32768 / (4 * kPathPi));
    }

    __device__ vec3 PathSampleEnvironment(uint& rng, bool uniformEnvironment) {
        if (uniformEnvironment) {
            PathRandom(rng);
            float phi    = 2 * kPathPi * PathRandom(rng);
            float y      = 2 * PathRandom(rng) - 1;
            float radius = sqrtf(max(0.0f, 1 - y * y));
            return vec3(radius * cosf(phi), y, radius * sinf(phi));
        }
        float total    = PathLoadCdf(32767);
        float selector = min(PathRandom(rng) * total, __uint_as_float(__float_as_uint(total) - 1u));
        uint  first = 0u, last = 32768u;
        while (first < last) {
            uint mid = first + (last - first) / 2;
            if (PathLoadCdf(mid) <= selector) {
                first = mid + 1;
            } else {
                last = mid;
            }
        }
        float phi    = (float(first % 256u) + PathRandom(rng)) * (2 * kPathPi / 256);
        float y      = 2 * (float(first / 256u) + PathRandom(rng)) / 128 - 1;
        float radius = sqrtf(max(0.0f, 1 - y * y));
        return vec3(radius * cosf(phi), y, radius * sinf(phi));
    }

    __device__ float PathMisWeight(float sampled, float alternative) {
        if (!(alternative > 0)) {
            return 1;
        }
        float ratio = alternative / sampled;
        return 1 / (1 + ratio * ratio);
    }

    __device__ vec4 Integrate(
        TraceRay ray,
        uint     maxBounces,
        uint     lightCount,
        PathView view,
        uint     pixelSeed,
        uint     sample,
        vec3     primaryScatter,
        uint&    rng,
        vec3&    albedo,
        vec3&    normalSum) {
        vec3  radiance           = vec3(0);
        vec3  throughput         = vec3(1);
        vec3  absorption         = vec3(0);
        float etaScale           = 1;
        float coverage           = 0;
        float scatteringPdf      = 0;
        float minimumPdf                 = view.gradient[0].w;
        bool  hasEnvironment     = kPathEnvironment;
        bool  uniformEnvironment = hasEnvironment && sceneWords[8] == 1u && sceneWords[9] == 1u;
        uint previousLightChoices = 0u;
        uint emitterCount = uint(view.gradient[2].w);
        uint  previousEnvironmentChoices = 0;
        for (uint bounce = 0; bounce <= maxBounces; ++bounce) {
            TraceHit hit = PathIntersect(ray, rng);
            if (hit.primitiveIndex == kPathMiss) {
                if (bounce == 0) {
                    if (kPathSky) {
                        return vec4(
                            PathRadiance(1u, view.sky, vec2(view.curvature[2].w, view.curvature[3].w), PathXyz(ray.direction), view.up.w), 1);
                    }
                    return vec4(PathXyz(view.background) * view.background.w, view.background.w);
                }
                if (hasEnvironment) {
                    float weight =
                        scatteringPdf > 0 && previousEnvironmentChoices > 0
                            ? PathMisWeight(
                                  scatteringPdf,
                                  PathEnvironmentPdf(PathXyz(ray.direction), uniformEnvironment) /
                                      float(previousEnvironmentChoices))
                            : 1.0f;
                    radiance += throughput * PathTransmittance(absorption, ray.direction.w) *
                                PathRadiance(0u, view.environment, vec2(view.curvature[0].w, view.curvature[1].w), PathXyz(ray.direction), 0.0f) *
                                weight;
                }
                break;
            }
            coverage = 1;
            throughput *= PathTransmittance(absorption, hit.distance);
            PathSurface surface = PathReadSurface(ray, hit);
            /*
             * Reuse each accepted camera hit before any glossy path regularization.
             */
            if (bounce == 0u && (dispatch.sampling.z & 0x80000000u) != 0u) {
                albedo += PathAlbedo(surface.color);
                normalSum += surface.normal;
            }
            /**
             * Weight an emitter reached through BSDF sampling against direct light sampling.
             */
            if (emitterCount > 0u && surface.emission.w > 0.0f) {
                float weight = 1.0f;
                float cosine = fabsf(dot(surface.geometric, PathXyz(ray.direction)));
                if (scatteringPdf > 0.0f && previousLightChoices > 0u && cosine > 1e-8f) {
                    float pdf = surface.emission.w * hit.distance * hit.distance / cosine;
                    weight = PathMisWeight(scatteringPdf, pdf / float(previousLightChoices));
                }
                radiance += throughput * PathXyz(surface.emission) * weight;
            }
            if (surface.model == 0) {
                radiance += throughput * surface.color;
                break;
            }
            if (surface.metalness > 0) {
                surface.glossScale =
                    PathMetalScale(surface, -dot(surface.normal, PathXyz(ray.direction)));
            }
            if (surface.model == 2 && minimumPdf < view.gradient[0].w) {
                float roughnessFloor = sqrtf(0.5f * sqrtf(1 - minimumPdf / view.gradient[0].w));
                surface.roughness    = fmaxf(surface.roughness, roughnessFloor);
                if (surface.coat_ > 0) {
                    surface.coat_roughness_ = fmaxf(surface.coat_roughness_, roughnessFloor);
                }
            }
            bool sampleEnvironment =
                hasEnvironment && (!uniformEnvironment || bounce == maxBounces);
            uint lightChoices      = lightCount + uint(sampleEnvironment) + uint(emitterCount > 0u);
            previousLightChoices = lightChoices;
            uint lightTriangle = kPathMiss;
            previousEnvironmentChoices = sampleEnvironment ? lightChoices : 0;
            vec3 viewDirection         = -PathXyz(ray.direction);
            radiance += throughput * surface.color * PathAmbient(view, surface.normal) *
                        (surface.occlusion_ * (1 - surface.metalness) * (1 - surface.transmission) /
                         kPathPi);
            TraceRay shadow{};
            vec3     direct = vec3(0);
            if (lightChoices > 0) {
                uint light = 0;
                if (lightChoices > 1) {
                    uint shift = PathPermute(
                        pixelSeed ^ ((bounce + 1u) * 0xa511e9b3u) ^ ((sample >> 4u) * 0x68bc21ebu));
                    uint  lightSequence = __brev(sample ^ (sample >> 1u) ^ (sample >> 2u));
                    float selector = float((shift ^ lightSequence) >> 8u) * 5.960464477539063e-8f;
                    light          = min(uint(selector * float(lightChoices)), lightChoices - 1u);
                }
                if (light < lightCount) {
                    direct =
                        throughput *
                        PathDirect(
                            surface, viewDirection, PathLoadLight(light), absorption, shadow, rng) *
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
                    uvec3 ids = PathXyz(source.verticesAndMaterial);
                    float u = PathRandom(rng);
                    float v = PathRandom(rng);
                    if (u + v > 1.0f) {
                        u = 1.0f - u;
                        v = 1.0f - v;
                    }
                    vec3 bary = vec3(1.0f - u - v, u, v);
                    vec3 delta = PathXyz(PathLoadAttribute(pos + ids.x)) * bary.x + PathXyz(PathLoadAttribute(pos + ids.y)) * bary.y +
                                 PathXyz(PathLoadAttribute(pos + ids.z)) * bary.z - surface.position;
                    float distanceToLight = length(delta);
                    if (distanceToLight > 1e-6f && PathIsFinite(distanceToLight)) {
                        vec3 direction = delta / distanceToLight;
                        float cosine = dot(PathXyz(PathBitsToFloat(source.geometricBits)), direction);
                        uint flags = uint(lamp.coverageFlagsModel.z);
                        uint side = flags & 3u;
                        if (fabsf(cosine) > 1e-8f && (side != 0u || cosine < 0.0f) &&
                            (side != 1u || cosine > 0.0f)) {
                            vec4 emitted = PathEmission(uint(lamp.absorption.w), ids, bary);
                            float alpha = lamp.coverageFlagsModel.y * PathVertexColor(
                                ids, bary, source.geometricBits.w, uint(lamp.transmissionIorThin.w)).w;
                            float opacity = alpha < lamp.coverageFlagsModel.x ? 0.0f :
                                            ((flags & 8u) != 0u ? clamp(alpha, 0.0f, 1.0f) : 1.0f);
                            float pdf = emitted.w * distanceToLight * distanceToLight / fabsf(cosine);
                            if (pdf > 0.0f) {
                                float bsdfPdf;
                                vec3 response = PathEvaluate(surface, viewDirection, direction, bsdfPdf);
                                float weight = bounce < maxBounces
                                    ? PathMisWeight(pdf / float(lightChoices), bsdfPdf) : 1.0f;
                                vec3 medium = PathCrossesVolume(surface, direction)
                                    ? (surface.front ? surface.absorption : vec3(0)) : absorption;
                                direct = throughput * response * PathTransmittance(medium, distanceToLight) *
                                         PathXyz(emitted) * (opacity * weight * float(lightChoices) / pdf);
                                shadow = PathSpawnRay(surface, direction, distanceToLight);
                            }
                        }
                    }
                } else {
                    vec3  direction = PathSampleEnvironment(rng, uniformEnvironment);
                    float pdf       = PathEnvironmentPdf(direction, uniformEnvironment);
                    if (pdf > 0) {
                        float brdfPdf;
                        vec3  response = PathEvaluate(surface, viewDirection, direction, brdfPdf);
                        float weight   = bounce < maxBounces
                                             ? PathMisWeight(pdf / float(lightChoices), brdfPdf)
                                             : 1.0f;
                        vec3  medium   = PathCrossesVolume(surface, direction)
                                             ? (surface.front ? surface.absorption : vec3(0))
                                             : absorption;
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
                    variates.x =
                        bounce == 1
                            ? float(
                                  (PathPermute(pixelSeed ^ 0x94d049bbu) + sample * 0x6a09e667u) >>
                                  8u) *
                                  5.960464477539063e-8f
                            : PathRandom(rng);
                    variates.y = PathRandom(rng);
                    variates.z = PathRandom(rng);
                }
                PathScatter scatter =
                    dielectric ? PathSampleDielectric(surface, viewDirection, variates)
                               : PathScatter{
                                     PathSampleReflection(surface, viewDirection, variates),
                                     vec3(1),
                                     false};
                vec3 next     = scatter.direction;
                continues     = dot(next, next) > 0;
                scatteringPdf = 0;
                if (continues && scatter.delta) {
                    throughput *= scatter.weight;
                } else if (continues) {
                    float pdf;
                    vec3  response = PathEvaluate(surface, viewDirection, next, pdf);
                    continues      = pdf > 0;
                    if (continues) {
                        throughput *= response / pdf;
                        scatteringPdf = pdf;
                        minimumPdf    = fminf(minimumPdf, pdf);
                    }
                }
                if (continues && dielectric && PathCrossesVolume(surface, next)) {
                    absorption = surface.front ? surface.absorption : vec3(0);
                    float ior2 = surface.ior * surface.ior;
                    etaScale *= surface.front ? ior2 : 1 / ior2;
                }
                if (continues) {
                    float peak = max(throughput.x, max(throughput.y, throughput.z));
                    continues  = peak > 0 && PathIsFinite(peak);
                    if (continues && bounce >= 3) {
                        float survive = clamp(peak * etaScale, 0.05f, 0.95f);
                        continues     = PathRandom(rng) < survive;
                        throughput /= survive;
                    }
                    ray = PathSpawnRay(surface, normalize(next), kPathRayLimit);
                }
            }
            if (direct.x != 0 || direct.y != 0 || direct.z != 0) {
                uint blocker = PathIntersect(shadow, rng).primitiveIndex;
                if (blocker == kPathMiss || blocker == lightTriangle) radiance += direct;
            }
            if (!continues) {
                break;
            }
        }
        return vec4(radiance, coverage);
    }
};

#undef kPathTransmission
#undef kPathEnvironment
#undef kPathSky
#undef kPathRectLight
#undef kPathRayLimit

extern "C" __global__ void IntegratePaths(
    const uint*           sceneWords,
    vec4*                 sums,
    const TraceNode*      nodes,
    const TracePrimitive* primitives,
    PathDispatch          dispatch) {
    const uint index = blockIdx.x * blockDim.x + threadIdx.x;
    if (index >= dispatch.tile.z) {
        return;
    }
    const uint pixel =
        dispatch.tile.x + index % dispatch.tile.y + (index / dispatch.tile.y) * dispatch.frame.x;
    CudaPathTransport transport{sceneWords, nodes, primitives, dispatch};
    const PathView    view        = transport.PathLoadView();
    vec4              sum         = (dispatch.sampling.w & 1u) != 0u ? vec4(0) : sums[index];
    const bool guided = (dispatch.sampling.z & 0x80000000u) != 0u;
    vec3 albedo = vec3(0);
    vec3 normalSum = vec3(0);
    if (guided && (dispatch.sampling.w & 1u) == 0u) {
        albedo = PathXyz(sums[index + dispatch.tile.z]);
        normalSum = PathXyz(sums[index + 2u * dispatch.tile.z]);
    }
    const uint        pixelSeed   = dispatch.frame.z ^ (pixel * 0x9e3779b9u);
    uvec2             scramble    = uvec2(
        CudaPathTransport::PathPermute(pixelSeed ^ 0x68bc21ebu),
        CudaPathTransport::PathPermute(pixelSeed ^ 0xc2b2ae35u));
    const uint azimuthOffset = CudaPathTransport::PathPermute(pixelSeed ^ 0x76d83af5u);
    const uint radiusOffset  = CudaPathTransport::PathPermute(pixelSeed ^ 0x1b56c4e9u);
    const uint lobeOffset    = CudaPathTransport::PathPermute(pixelSeed ^ 0xe7037ed1u);
    for (uint sampleIndex = 0; sampleIndex < dispatch.sampling.y; ++sampleIndex) {
        const uint  sample = dispatch.sampling.x + sampleIndex;
        uint        rng    = pixelSeed ^ (sample * 0x85ebca6bu);
        uint        azimuth = azimuthOffset + sample * 0xc13fa9a9u;
        uint        radius  = radiusOffset + sample * 0x91e10da5u;
        uint        lobe    = lobeOffset + sample * 0x9e3779b9u;
        vec3 primaryScatter = vec3(float(lobe >> 8u), float(azimuth >> 8u), float(radius >> 8u)) *
                              5.960464477539063e-8f;
        const TraceRay ray =
            transport.PathCameraRay(view, PathXy(dispatch.frame), pixel, sample, scramble);
        sum += transport.Integrate(
            ray,
            dispatch.frame.w,
            dispatch.sampling.z & 0x7fffffffu,
            view,
            pixelSeed,
            sample,
            primaryScatter,
            rng,
            albedo,
            normalSum);
    }
    sums[index] = sum;
    if (guided) {
        sums[index + dispatch.tile.z] = vec4(albedo, 0);
        sums[index + 2u * dispatch.tile.z] = vec4(normalSum, 0);
    }
}
