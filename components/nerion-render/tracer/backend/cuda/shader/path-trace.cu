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
    bool  tintInterface;
    bool  front;
    vec3  glossScale;
    vec4  emission;
    uint  scattering;
    vec4  edge;
    vec4  dielectric;
    vec4  tangentAxis; // Unit tangent and signed GGX stretch.
    vec4  relief; // Original normal and GGX masking variance.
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

    __device__ PathMaterial PathLoadMaterial(uint index) {
        uint start = sceneWords[3] + 20u * index;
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

    /*
     * Fold the eight-bit pattern permutation once per pixel. Both traversal
     * and aperture sampling use the absolute index of the current path.
     */
    __device__ static uvec2 FilmSequence(uint key, uint dimension, uint width) {
        uint p = (((key ^ dimension) * 61u) ^ (key >> 16u)) & 255u;
        p = (((p ^ (p >> 4u) ^ (key >> 8u)) * 63u) ^ (key >> 23u)) & 255u;
        p = ((p ^ (p >> 1u)) * ((key >> 27u) | 1u) * 59u) & 255u;
        p = ((p ^ (p >> 2u)) * 195u) & 255u;
        p = ((p ^ (p >> 2u)) * 223u) & 255u;
        const uint seed = (key ^ 61u ^ dimension) * 9u;
        return uvec2((p ^ (p >> 5u)) * width, (seed ^ (seed >> 4u)) * 0x27d4eb2du);
    }

    __device__ vec2 FilmPoint(uvec2 sequence, uint index, uint width, uint plane) {
        uint bits = __brev(index);
        bits ^= bits * 0x3d20adeau;
        bits = (bits + sequence.y) * ((sequence.y >> 16u) | 1u);
        bits ^= bits * 0x05526c56u;
        bits ^= bits * 0x53a22864u;
        const uint mask = width - 1u;
        const uint shuffled = (index & ~mask) | (__brev(bits) & mask);
        const uint pair = (sequence.x + shuffled) & (256u * width - 1u);
        const uint base = 16u + 2u * (pair + plane * width * 256u);
        return vec2(__uint_as_float(sceneWords[base]), __uint_as_float(sceneWords[base + 1u]));
    }

    __device__ TraceRay
    PathCameraRay(PathView view, uvec2 dimensions, uint pixel, uint sample,
                  uint width, uvec2 filterKey, uvec2 lensKey) {
        vec2 offsetPair;
        uint cx = 0, cy = 0;
        if (width == 0) {
            uint row = sample;
            row ^= row >> 16u;
            row ^= (row >> 8u) & 0x00ff00ffu;
            row ^= (row >> 4u) & 0x0f0f0f0fu;
            row ^= (row >> 2u) & 0x33333333u;
            row ^= (row >> 1u) & 0x55555555u;
            cx = __brev(sample * 0x9e3779b9u + filterKey.x);
            cy = __brev(row * 0x85ebca6bu + filterKey.y);
            offsetPair = vec2(float(cx >> 8u) * 0x1p-24f, float(cy >> 8u) * 0x1p-24f);
        } else {
            offsetPair = sample == 0u ? vec2(511.5f / 1022.f, 511.5f / 1022.f)
                                     : FilmPoint(filterKey, sample, width, 0u);
            offsetPair.y = 1.f - offsetPair.y;
        }
        /*
         * Keep the rounded sum away from both pixel boundaries.
         */
        const float column = float(pixel % dimensions.x);
        const float rowIndex = float(pixel / dimensions.x);
        const float sampleX = column + offsetPair.x;
        const float sampleY = rowIndex + offsetPair.y;
        const float x = fminf(fmaxf(sampleX, nextafterf(column, column + 1.0f)),
                              nextafterf(column + 1.0f, 0.0f)) / float(dimensions.x);
        const float y = fminf(fmaxf(sampleY, nextafterf(rowIndex, rowIndex + 1.0f)),
                              nextafterf(rowIndex + 1.0f, 0.0f)) / float(dimensions.y);
        vec3 offset = PathXyz(view.rightOrtho) * mix(view.bounds.x, view.bounds.y, x) +
                      PathXyz(view.up) * mix(view.bounds.w, view.bounds.z, y);
        if (view.rightOrtho.w > 0) {
            return TraceRay{vec4(PathXyz(view.eyeNear) + offset, view.eyeNear.w), view.forwardFar};
        }
        vec3 origin = PathXyz(view.eyeNear);
        vec3 target = PathXyz(view.forwardFar) * view.eyeNear.w + offset;
        if (view.rightOrtho.w < 0) {
            const vec2 pupil = width ? FilmPoint(lensKey, sample, width, 1u)
                                     : vec2(float(PathPermute(cx ^ 0xb5297a4du) >> 8u) * 0x1p-24f,
                                            float(PathPermute(cy ^ 0x1b56c4e9u) >> 8u) * 0x1p-24f);
            const float u = 2.f * pupil.x - 1.f;
            const float v = 2.f * pupil.y - 1.f;
            bool alongX = fabsf(u) >= fabsf(v);
            float major = alongX ? u : v;
            float ratio = major == 0 ? 0 : (alongX ? v : u) / major;
            float r = -view.rightOrtho.w * major;
            float a = (alongX ? ratio : 2.f - ratio) * 0.7853981634f;
            vec3 lens = (PathXyz(view.rightOrtho) * cosf(a) + PathXyz(view.up) * sinf(a)) * r;
            origin = origin + lens;
            target = target - lens * (view.eyeNear.w / view.curvature[4].w);
        }
        vec3 direction = normalize(target);
        float cosine    = dot(direction, PathXyz(view.forwardFar));
        return TraceRay{
            vec4(origin, view.eyeNear.w / cosine),
            vec4(direction, view.forwardFar.w / cosine)};
    }

    __device__ TraceRay PathSpawnRay(PathSurface surface, vec3 direction, float limit) {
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
     * Read a packed RGBA8 texel. Decode only RGB before filtering, keeping coverage linear.
     */
    __device__ vec4 PathTexelColor(uint base, ivec2 pixel, ivec2 size, uint flags) {
        int x = PathTexel(pixel.x, size.x, flags & 3u);
        int y = PathTexel(pixel.y, size.y, (flags >> 2u) & 3u);
        uint index = uint(y * size.x + x);
        if (flags & 64u) {
            const uint first = sceneWords[1] + base * 4u + index * 2u;
            return vec4(unpackHalf2x16(sceneWords[first]), unpackHalf2x16(sceneWords[first + 1u]));
        }
        uint bits = sceneWords[sceneWords[1] + 4u * base + index];
        vec4 color = vec4(float(bits & 255u), float((bits >> 8) & 255u),
                          float((bits >> 16) & 255u), float(bits >> 24)) * (1.0f / 255.0f);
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
        if (!PathIsFinite(value)) return 0.0f;
        if (wrap == 0u) return clamp(value, 0.0f, 1.0f);
        float period = wrap == 1u ? 1.0f : 2.0f;
        return fmodf(value, period);
    }

    /**
     * Interpolate the draw's selected UV set and sample at texel centers.
     */
    __device__ vec4 PathBaseMap(uint block, uvec3 indices, vec3 weights) {
        vec4 header = PathLoadAttribute(block);
        ivec2 size = ivec2(int(header.x), int(header.y));
        uint uvBase = uint(header.z);
        uint flags = uint(header.w);
        vec2 uv = PathXy(PathLoadAttribute(uvBase + indices.x)) * weights.x +
                  PathXy(PathLoadAttribute(uvBase + indices.y)) * weights.y +
                  PathXy(PathLoadAttribute(uvBase + indices.z)) * weights.z;
        float u = dot(PathXyz(PathLoadAttribute(block + 1u)), vec3(uv, 1));
        float v = dot(PathXyz(PathLoadAttribute(block + 2u)), vec3(uv, 1));
        vec2 st = vec2(PathCoordinate(u, flags & 3u), PathCoordinate(v, (flags >> 2u) & 3u));
        vec2 point = vec2(st.x * size.x - 0.5f, st.y * size.y - 0.5f);
        uint base = block + 3u;
        if ((flags & 16u) == 0u) {
            return PathTexelColor(base, ivec2(int(floorf(point.x + 0.5f)), int(floorf(point.y + 0.5f))), size, flags);
        }
        ivec2 lo = ivec2(int(floorf(point.x)), int(floorf(point.y)));
        vec2 t = vec2(point.x - lo.x, point.y - lo.y);
        vec4 a = PathTexelColor(base, lo, size, flags);
        vec4 b = PathTexelColor(base, lo + ivec2(1, 0), size, flags);
        vec4 c = PathTexelColor(base, lo + ivec2(0, 1), size, flags);
        vec4 d = PathTexelColor(base, lo + ivec2(1, 1), size, flags);
        return (a * (1 - t.x) + b * t.x) * (1 - t.y) + (c * (1 - t.x) + d * t.x) * t.y;
    }

    /**
     * Unmapped draws retain their normal vertex tint even in a mixed scene.
     */
    __device__ vec4 PathVertexColor(uvec3 indices, vec3 weights, uint colorBase, uint block) {
        vec4 tint = vec4(1);
        if (colorBase != 0u) {
            tint = PathLoadAttribute(colorBase + indices.x) * weights.x +
                   PathLoadAttribute(colorBase + indices.y) * weights.y +
                   PathLoadAttribute(colorBase + indices.z) * weights.z;
        }
        if (block != 0u) {
            vec4 texel = PathBaseMap(block, indices, weights);
            tint = vec4(PathXyz(tint) * PathXyz(texel), tint.w * texel.w);
        }
        return tint;
    }

    __device__ TraceHit PathIntersect(TraceRay ray, uint& rng, uint& rayFlags) {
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
                rayFlags += 512u;
            }
            // Move past either sign of zero even on GPUs that flush subnormal distances to zero.
            uint nearBits = __float_as_uint(max(ray.origin.w, hit.distance)) & 0x7fffffffu;
            ray.origin.w  = __uint_as_float(max(nearBits + 1u, 0x00800000u));
        }
        return TraceHit{ray.direction.w, 0, 0, kPathMiss};
    }

    /**
     * Tangents are interpolated after deformation. When absent, derive the frame from
     * the selected UV plane and world edges. Degenerate UVs retain the smooth normal.
     */
    __device__ vec3 PathMappedNormal(uint extra, uvec3 ids, vec3 weights, vec3 normal, bool front) {
        vec4 maps = PathLoadAttribute(extra);
        uint image = uint(maps.x);
        vec4 frame = PathLoadAttribute(extra + 1u);
        const vec4 encoded = PathBaseMap(image, ids, weights);
        if (frame.z == 3.f) {
            const uint start = uint(frame.y);
            const vec3 p = PathXyz(PathLoadAttribute(start + ids.x));
            const vec3 a = PathXyz(PathLoadAttribute(start + ids.y)) - p;
            const vec3 b = PathXyz(PathLoadAttribute(start + ids.z)) - p;
            const vec3 rx = cross(b, normal);
            const vec3 ry = cross(normal, a);
            const float det = dot(a, rx);
            if (fabsf(det) <= 1e-20f) return normal;
            const uint uv = uint(PathLoadAttribute(image).z);
            const vec2 base = PathXy(PathLoadAttribute(uv + ids.x));
            const vec2 slope = vec2(encoded.x * 65280.f + encoded.z * 255.f - 32768.f,
                                    encoded.y * 65280.f + encoded.w * 255.f - 32768.f) * maps.w;
            const vec3 delta = rx * dot(PathXy(PathLoadAttribute(uv + ids.y)) - base, slope) +
                               ry * dot(PathXy(PathLoadAttribute(uv + ids.z)) - base, slope);
            const vec3 tilted = normalize(normal - delta * ((front ? 1.f : -1.f) / det));
            return normalize(mix(normal, tilted, maps.z));
        }
        vec3 mapped = PathXyz(encoded) * 2.f - vec3(1.f);
        if (frame.z == 2.f) mapped.z = mix(1.f, mapped.z, fminf(fmaxf(maps.z, 0.f), 1.f));
        vec3 result;
        if (frame.z == 1.f) {
            result = PathXyz(PathLoadAttribute(extra + 3u)) * mapped.x +
                     PathXyz(PathLoadAttribute(extra + 4u)) * mapped.y +
                     PathXyz(PathLoadAttribute(extra + 5u)) * mapped.z;
            if (!front) result = -result;
        } else {
            const float side = frame.z == 2.f && !front ? -1.f : 1.f;
            const vec3 axisNormal = normal * side;
            uint base = uint(frame.x);
            vec4 tangent = vec4(0);
            if (base != 0u) {
                tangent = PathLoadAttribute(base + ids.x) * weights.x + PathLoadAttribute(base + ids.y) * weights.y +
                          PathLoadAttribute(base + ids.z) * weights.z;
            }
            if (dot(PathXyz(tangent), PathXyz(tangent)) < 1e-12f || tangent.w == 0.0f) {
                uint uv = uint(PathLoadAttribute(image).z);
                vec2 a = PathXy(PathLoadAttribute(uv + ids.x));
                vec2 b = PathXy(PathLoadAttribute(uv + ids.y)) - a;
                vec2 c = PathXy(PathLoadAttribute(uv + ids.z)) - a;
                float det = b.x * c.y - c.x * b.y;
                if (fabsf(det) <= 1e-12f) return normal;
                uint start = uint(frame.y);
                vec3 p = PathXyz(PathLoadAttribute(start + ids.x));
                vec3 e1 = PathXyz(PathLoadAttribute(start + ids.y)) - p;
                vec3 e2 = PathXyz(PathLoadAttribute(start + ids.z)) - p;
                tangent = vec4((c.y * e1 - b.y * e2) / det, 0);
                vec3 second = (b.x * e2 - c.x * e1) / det;
                tangent.w = dot(cross(axisNormal, PathXyz(tangent)), second) < 0.0f ? -1.0f : 1.0f;
            }
            vec3 axis = PathXyz(tangent) - normal * dot(normal, PathXyz(tangent));
            if (dot(axis, axis) <= 0.0f) return normal;
            axis = normalize(axis);
            vec3 second = cross(axisNormal, axis) * (tangent.w < 0.0f ? -1.0f : 1.0f);
            result = (axis * (mapped.x * maps.z) + second * (mapped.y * maps.w)) * side +
                     normal * mapped.z;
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
     * @brief Return the scalar boundary factor shared by compiled and direct channels.
     */
    __device__ float PathAngleFactor(float law, float cosine, bool front) {
        if (law < 0.0f) {
            const float exponent = -law - 1.0f;
            return exponent > 0.0f ? 1.0f - powf(cosine, exponent) : 0.0f;
        }
        const float ratio = front ? law : 1.0f / law;
        const float square = ratio * ratio;
        const float projected = square - 1.0f + cosine * cosine;
        if (projected <= 0.0f) {
            return 1.0f;
        }
        const float t = sqrtf(projected);
        const float p = (cosine * square - t) / (cosine * square + t);
        const float s = (cosine - t) / (cosine + t);
        return (p * p + s * s) * 0.5f;
    }

    /**
     * @brief Preserve the unperturbed intersection while a lobe applies its normal map.
     */
    struct PathGeometry {
        vec3 position;
        vec3 normal;
        vec3 face;
        vec3 incoming;
    };

    /**
     * @brief Run one compact ray expression using the shared register layout.
     * @param pc First device record.
     * @param count Compiler-validated record count.
     * @param distance Travel since the previous scattering event.
     * @param angle Absolute incoming cosine.
     * @param entering True for an outside ray.
     * @param events Current ray mask and accumulated bounce counters.
     * @param camera Position measured from the eye along camera right, up and forward.
     * @param geometry World vectors shared by channel and weight expressions.
     * @param ids Vertex indices for spatial weight operands.
     * @param barycentrics Interpolation weights for the accepted hit.
     * @return Last value computed by this expression.
     */
    __device__ vec3 PathMaterialValue(uint pc, uint count, float distance, float angle, bool entering, uvec4 events, vec4 camera,
                                      const PathGeometry& geometry, uvec3 ids = uvec3(0), vec3 barycentrics = vec3(0)) {
        float lane[16];
        float out = 0;
        for (uint step = 0; step < count && step < 512u; ++step) {
            const vec4 ins = PathLoadAttribute(pc + step);
            const uint mode = uint(ins.x);
            const uint op = mode & 63u;
            const float lhs = (mode & 64u) ? lane[uint(ins.y)] : ins.y;
            const float rhs = (mode & 128u) ? lane[uint(ins.z)] : ins.z;
            const float third = (mode & 256u) ? lane[uint(ins.w)] : ins.w;
            if (op <= 3u) {
                out = lhs;
                if (distance < kPathRayLimit) {
                    const float d2 = distance * distance;
                    if (op > 1u) out *= op == 2u ? distance : d2;
                    if (rhs > 0) out *= d2 / (rhs + d2);
                }
            } else {
                switch (op) {
                case 4u: out = lhs + rhs; break;
                case 5u: out = lhs - rhs; break;
                case 6u: out = lhs * rhs; break;
                case 7u: out = rhs == 0 ? 0.0f : lhs / rhs; break;
                case 8u: out = fminf(lhs, rhs); break;
                case 9u: out = fmaxf(lhs, rhs); break;
                case 10u: out = fabsf(lhs); break;
                case 11u: out = sqrtf(fmaxf(0.0f, lhs)); break;
                case 12u: out = float(lhs < rhs); break;
                case 13u: out = float(lhs > rhs); break;
                case 51u: out = PathAngleFactor(lhs, rhs, entering); break;
                case 14u: out = PathAngleFactor(lhs, angle, entering); break;
                case 15u: out = lhs * rhs + third; break;
                case 16u: {
                    if (!rhs) out = 1.0f;
                    else if (!lhs || (lhs < 0 && truncf(rhs) != rhs)) out = 0.0f;
                    else {
                        out = powf(fabsf(lhs), rhs);
                        if (lhs < 0 && fmodf(rhs, 2.0f) != 0) out = -out;
                    }
                    break;
                }
                case 17u: out = lhs > 0 && rhs > 0 && rhs != 1 ? logf(lhs) / logf(rhs) : 0.0f; break;
                case 18u: out = lhs > 0 ? rsqrtf(lhs) : 0.0f; break;
                case 19u: out = expf(lhs); break;
                case 20u: out = float((lhs > 0) - (lhs < 0)); break;
                case 21u: out = float(lhs == rhs || fabsf(lhs - rhs) <= fmaxf(third, 1.192092896e-7f)); break;
                case 22u:
                case 23u: {
                    const float overlap = third - fabsf(lhs - rhs);
                    const float h = overlap > 0 ? overlap / third : 0.0f;
                    const float delta = h * h * overlap * (1.0f / 6.0f);
                    out = op == 22u ? fminf(lhs, rhs) - delta : fmaxf(lhs, rhs) + delta;
                    break;
                }
                case 24u: out = floorf(lhs + 0.5f); break;
                case 25u: out = floorf(lhs); break;
                case 26u: out = ceilf(lhs); break;
                case 27u: out = truncf(lhs); break;
                case 28u: out = lhs - floorf(lhs); break;
                case 29u: out = rhs ? fmodf(lhs, rhs) : 0.0f; break;
                case 30u: out = rhs ? lhs - floorf(lhs / rhs) * rhs : 0.0f; break;
                case 31u: {
                    const float width = rhs - third;
                    out = width ? lhs - width * floorf((lhs - third) / width) : third;
                    break;
                }
                case 32u: out = rhs ? floorf(lhs / rhs) * rhs : 0.0f; break;
                case 33u: {
                    out = 0.0f;
                    if (rhs) {
                        const float period = 2.0f * rhs;
                        const float phase = (lhs - rhs) / period;
                        out = fabsf((phase - floorf(phase)) * period - rhs);
                    }
                    break;
                }
                case 34u: out = sinf(lhs); break;
                case 35u: out = cosf(lhs); break;
                case 36u: out = tanf(lhs); break;
                case 37u: out = asinf(clamp(lhs, -1.0f, 1.0f)); break;
                case 38u: out = acosf(clamp(lhs, -1.0f, 1.0f)); break;
                case 39u: out = atanf(lhs); break;
                case 40u: out = lhs || rhs ? atan2f(lhs, rhs) : 0.0f; break;
                case 41u: out = sinhf(lhs); break;
                case 42u: out = coshf(lhs); break;
                case 43u: out = tanhf(lhs); break;
                case 44u: out = lhs * 0.01745329252f; break;
                case 45u: out = lhs * 57.29577951f; break;
                case 46u: return vec3(lhs, rhs, third);
                case 50u: {
                    const uint field = uint(lhs);
                    const uint lane = field % 3u;
                    if (field < 3u) out = geometry.position[lane];
                    else if (field < 6u) out = geometry.normal[lane];
                    else if (field < 9u) out = geometry.face[lane];
                    else if (field < 12u) out = geometry.incoming[lane];
                    else if (field == 12u) out = float(!entering);
                    else if (field < 15u) out = barycentrics[field - 13u];
                    else if (field == 15u) {
                        out = 0.f;
                        if (rhs == 0.f) break;
                        const uint plane = uint(third);
                        const vec3 origin = PathXyz(PathLoadAttribute(plane+ids.x));
                        const vec3 ab = PathXyz(PathLoadAttribute(plane+ids.y))-origin;
                        const vec3 ac = PathXyz(PathLoadAttribute(plane+ids.z))-origin;
                        const vec3 area = cross(ab,ac);
                        const float x = barycentrics.x*barycentrics.x / fmaxf(dot(ac-ab,ac-ab),1e-30f);
                        const float y = barycentrics.y*barycentrics.y / fmaxf(dot(ac,ac),1e-30f);
                        const float z = barycentrics.z*barycentrics.z / fmaxf(dot(ab,ab),1e-30f);
                        out = 2.f*sqrtf(dot(area,area)*fminf(x,fminf(y,z)));
                        if (rhs == 2.f) {
                            const vec3 n = geometry.face;
                            const vec3 axis = n.x == n.y && n.x == n.z ? vec3(-1,1,1) : vec3(1);
                            const vec3 tangent = normalize(cross(axis,n));
                            const float u = dot(tangent,geometry.incoming);
                            const float v = dot(cross(n,tangent),geometry.incoming);
                            const float width = sqrtf(fmaxf(0.f,1.f-u*u))+sqrtf(fmaxf(0.f,1.f-v*v));
                            out /= fmaxf(0.5f*camera.w*width,1e-30f);
                        }
                    }
                    else {
                        const uint base = uint(rhs);
                        const vec4 v0 = PathLoadAttribute(base + ids.x);
                        if (field == 20u) {
                            out = v0.w;
                            break;
                        }
                        const vec4 v1 = PathLoadAttribute(base + ids.y);
                        const vec4 v2 = PathLoadAttribute(base + ids.z);
                        if (field >= 21u) {
                            const uint channel = field - 21u;
                            const auto rgb = PathXyz(v0) * barycentrics.x +
                                             PathXyz(v1) * barycentrics.y + PathXyz(v2) * barycentrics.z;
                            out = channel == 3u ? dot(barycentrics, vec3(v0.w,v1.w,v2.w)) : rgb[channel];
                            break;
                        }
                        if (field == 19u) {
                            out = dot(barycentrics, vec3(v0.w,v1.w,v2.w));
                            break;
                        }
                        const vec3 radial = PathXyz(v0) * barycentrics.x + PathXyz(v1) * barycentrics.y +
                                            PathXyz(v2) * barycentrics.z;
                        const vec3 side = cross(radial, geometry.normal);
                        const float n2 = dot(side,side);
                        out = n2 > 0 ? cross(geometry.normal,side)[field - 16u] * rsqrtf(n2) : 0.f;
                    }
                    break;
                }
                case 49u: {
                    const float d = length(PathXyz(camera));
                    if (lhs < 3.f) {
                        const float v = lhs == 0.f ? camera.x : (lhs == 1.f ? camera.y : camera.z);
                        out = v / fmaxf(d, 1e-30f);
                    } else {
                        out = lhs == 3.f ? camera.z : d;
                    }
                    break;
                }
                case 48u: out = PathBaseMap(uint(lhs), ids, barycentrics).x; break;
                case 47u: {
                    const uint index = uint(lhs);
                    switch (index) {
                    case 8: out = distance; break;
                    case 9: out = float(events.y + events.z + events.w + ((events.x & 258u) != 0u)); break;
                    case 10: out = float(events.y); break;
                    case 11: out = float(events.z); break;
                    case 12: out = float(events.x >> 9u); break;
                    case 13: out = float(events.w); break;
                    case 14: out = 0.0f; break;
                    default: out = float((events.x >> index) & 1u); break;
                    }
                    break;
                }
                default: return vec3(0.0f);
                }
            }
            if (mode & 512u) out = clamp(out,0.0f,1.0f);
            lane[mode >> 10u] = out;
        }
        return vec3(out);
    }

    /**
     * @brief Resolve a material response from the incident segment and boundary orientation.
     * @param row Address of the three coefficients in the attribute buffer.
     * @param n Oriented normal at this path vertex.
     * @param view Unit direction toward the previous vertex.
     * @param front Exterior boundary flag.
     * @param range Distance traveled since the preceding bounce.
     * @param events Current ray classification and scattering depths.
     * @param camera Position in camera coordinates.
     * @param geometry World-space hit before normal perturbation.
     * @param ids Attribute indices of the triangle.
     * @param barycentric Three mesh interpolation weights.
     * @return Linear multiplier for the receiving material channel.
     */
    __device__ vec3 PathViewResponse(uint row, vec3 n, vec3 view, bool front, float range, uvec4 events, vec4 camera,
                                       const PathGeometry& geometry, uvec3 ids, vec3 barycentric) {
        const vec4 control = PathLoadAttribute(row);
        if (control.w == 0.0f) {
            return vec3(1.0f);
        }
        const vec4 low = PathLoadAttribute(row + 1u);
        const vec3 high = PathXyz(PathLoadAttribute(row + 2u));
        if (control.w == -0.5f || control.w == -0.25f) {
            float strength = control.z;
            if (control.w == -0.25f) {
                const vec3 channels = PathMaterialValue(row + uint(control.x), uint(control.y), range,
                                             fabsf(dot(n, view)), front, events, camera, geometry, ids, barycentric);
                if (low.w == 0.0f) return channels;
                strength = channels.x;
            } else if (range < kPathRayLimit) {
                const float distance2 = range * range;
                strength *= control.x == 0.0f ? 1.0f : control.x == 1.0f ? range : distance2;
                if (control.y > 0.0f) {
                    strength *= distance2 / (distance2 + control.y);
                }
            }
            if (low.w == 0.0f) {
                return vec3(strength);
            }
            const float weight = low.w > 0.0f ? clamp(strength, 0.0f, 1.0f) : strength;
            return mix(PathXyz(low), high, weight);
        }
        const vec3 axis = low.w > 0.0f ? PathXyz(control) : n;
        const float cosine = fabsf(dot(view, axis));
        return mix(PathXyz(low), high, PathAngleFactor(control.w, cosine, front));
    }

    __device__ vec4 PathMaterialAxis(uint extra, uvec3 ids, vec3 weights, vec3 normal) {
        const uint link = uint(PathLoadAttribute(extra + 3u).w);
        if (!link) {
            return vec4(0);
        }
        const vec4 params = PathLoadAttribute(link);
        float amount = params.y;
        float angle = params.z;
        if (params.w != 0) {
            const vec4 texel = PathBaseMap(uint(params.w), ids, weights);
            amount *= clamp(texel.z, 0.f, 1.f);
            const float x = texel.x * 2.f - 1.f;
            const float y = texel.y * 2.f - 1.f;
            if (x != 0.f || y != 0.f) {
                angle += atan2f(y, x);
            }
        }
        const uint base = uint(params.x);
        vec3 axis = PathXyz(PathLoadAttribute(base + ids.x)) * weights.x +
                    PathXyz(PathLoadAttribute(base + ids.y)) * weights.y +
                    PathXyz(PathLoadAttribute(base + ids.z)) * weights.z;
        axis = axis - dot(normal, axis) * normal;
        if (dot(axis, axis) <= 1.e-20f) {
            axis = cross(fabsf(normal.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0), normal);
        }
        axis = normalize(axis);
        return vec4(cosf(angle) * axis + sinf(angle) * cross(normal, axis), amount);
    }

    __device__ PathSurface PathShadeRecord(TraceRay ray, TraceHit hit, uvec4 events, vec4 camera,
                                            const PathFace& face, PathMaterial material) {
        uvec3        indices   = PathXyz(face.verticesAndMaterial);
        vec3         weights   = PathBarycentric(hit);
        vec3         geometric = PathXyz(PathBitsToFloat(face.geometricBits));
        bool         front     = dot(PathXyz(ray.direction), geometric) < 0;
        geometric              = front ? geometric : -geometric;
        vec3 normal            = geometric;
        if ((uint(material.coverageFlagsModel.z) & 4u) == 0) {
            vec3 interpolated = PathXyz(PathLoadAttribute(indices.x)) * weights.x +
                                PathXyz(PathLoadAttribute(indices.y)) * weights.y +
                                PathXyz(PathLoadAttribute(indices.z)) * weights.z;
            float norm2 = dot(interpolated, interpolated);
            if (norm2 > 0 && PathIsFinite(norm2)) {
                vec3 candidate = (front ? interpolated : -interpolated) * rsqrtf(norm2);
                if (dot(candidate, geometric) > 0 && dot(candidate, PathXyz(ray.direction)) < 0) {
                    normal = candidate;
                }
            }
        }
        const PathGeometry geometry{PathXyz(ray.origin) + hit.distance * PathXyz(ray.direction),
                                    normal, geometric, -PathXyz(ray.direction)};
        vec3 specular = PathXyz(material.specularMetalness);
        vec4 axis = vec4(0);
        vec4 relief = vec4(0, 0, 0, -1);
        vec4 emission = vec4(0);
        uint extra = uint(material.absorption.w);
        if (extra != 0u) {
            vec4 maps = PathLoadAttribute(extra);
            if (maps.x != 0.0f) {
                const vec3 original = normal;
                normal = PathMappedNormal(extra, indices, weights, normal, front);
                if (!(dot(normal, geometric) > 0.0f && dot(normal, PathXyz(ray.direction)) < 0.0f)) {
                    normal = geometric;
                }
                const float c = dot(original, normal);
                if (PathLoadAttribute(extra + 1u).z >= 2.f && c < 1.f) {
                    const float variance = (1.f / fmaxf(c*c, 1e-20f) - 1.f) * 0.125f;
                    relief = vec4(original, fminf(variance, 1.f));
                }
            }
            float roughnessGain = 1.0f;
            float secondaryGain = 1.0f;
            if (maps.y < 0.0f) {
                const vec4 factors = PathBaseMap(uint(-maps.y), indices, weights);
                roughnessGain = factors.y;
                secondaryGain = factors.z;
            } else if (maps.y > 0.0f) {
                specular *= PathBaseMap(uint(maps.y), indices, weights).x;
            }
            axis = PathMaterialAxis(extra, indices, weights, normal);
            emission = PathEmission(extra, indices, weights);
            if ((uint(material.coverageFlagsModel.z) & 16u) != 0u) {
                const vec3 view = -PathXyz(ray.direction);
                const float interval = fmaxf(0.0f, hit.distance - ray.origin.w);
                const vec3 color = PathViewResponse(extra + 6u, normal, view, front, interval, events, camera, geometry, indices, weights);
                const vec3 glow = PathViewResponse(extra + 9u, normal, view, front, interval, events, camera, geometry, indices, weights);
                roughnessGain *= PathViewResponse(extra + 12u, normal, view, front, interval, events, camera, geometry, indices, weights).x;
                secondaryGain *= PathViewResponse(extra + 15u, normal, view, front, interval, events, camera, geometry, indices, weights).x;
                const vec4 base = material.colorRoughness;
                material.colorRoughness = vec4(PathXyz(base) * color, base.w);
                emission = vec4(PathXyz(emission) * glow, emission.w);
            }
            const float model = material.coverageFlagsModel.w;
            material.colorRoughness.w = clamp(material.colorRoughness.w * roughnessGain,
                                               model >= 6.0f ? 0.0f : 0.015f, 1.0f);
            if (model == 6.0f || model == 7.0f) {
                material.transmissionIorThin.y = fmaxf(1e-5f, material.transmissionIorThin.y * secondaryGain);
            } else {
                material.specularMetalness.w = clamp(material.specularMetalness.w * secondaryGain, 0.0f, 1.0f);
            }
        }
        /*
         * Resolve the cone after texture and SVM modulation. The Fresnel lanes
         * hold core, falloff and cap height. Avoid cancellation near zero.
         */
        if (material.coverageFlagsModel.w == 8.0f || material.coverageFlagsModel.w == 9.0f) {
            float core = 1.570796327f * clamp(material.colorRoughness.w, 1e-5f, 1.0f);
            float fade = 1.570796327f * clamp(material.specularMetalness.w, 0.0f, 1.0f);
            float sine = sinf(0.5f * fminf(core + fade, 1.570796327f));
            specular = vec3(core, fade, 2.0f * sine * sine);
            material.specularMetalness.w = 0.0f;
        }
        return PathSurface{
            PathXyz(ray.origin) + hit.distance * PathXyz(ray.direction),
            normal,
            geometric,
            PathMax(
                PathXyz(material.colorRoughness) *
                    PathXyz(PathVertexColor(indices, weights, face.geometricBits.w, uint(material.transmissionIorThin.w))),
                0.0f),
            specular,
            material.colorRoughness.w,
            material.specularMetalness.w,
            uint(material.coverageFlagsModel.w),
            PathXyz(material.absorption),
            material.transmissionIorThin.x,
            material.transmissionIorThin.y,
            material.transmissionIorThin.z > 0,
            material.transmissionIorThin.z < 0,
            front,
            vec3(1), emission, uint(material.coverageFlagsModel.z) >> 5u,
            vec4(0,0,0,1), vec4(1), axis, relief};
    }

    __device__ float PathGgxEnergy(uint index) {
        return __uint_as_float(sceneWords[sceneWords[0] + 72u + index]);
    }

    // Clamp the cell, not its fraction. The upper grid vertex is a valid sample.
    __device__ float PathEnergyRow(uint base, uint side, float r) {
        float x = clamp(r, 0.f, 1.f) * float(side - 1u);
        uint i = min(uint(x), side - 2u);
        return mix(PathGgxEnergy(base+i), PathGgxEnergy(base+i+1u), x - float(i));
    }

    __device__ float PathEnergyPlane(uint base, uint side, float r, float y) {
        float p = clamp(y, 0.f, 1.f) * float(side - 1u);
        uint i = min(uint(p), side - 2u);
        uint row = base + side * i;
        return mix(PathEnergyRow(row, side, r), PathEnergyRow(row+side, side, r), p - float(i));
    }

    __device__ float PathEnergyVolume(uint base, float r, float mu, float z) {
        float p = clamp(z, 0.f, 1.f) * 15.f;
        uint i = min(uint(p), 14u);
        uint slice = base + 256u * i;
        return mix(PathEnergyPlane(slice, 16u, r, mu),
                   PathEnergyPlane(slice+256u, 16u, r, mu), p - float(i));
    }

    __device__ vec3 PathSaturate(vec3 x) {
        return vec3(clamp(x.x, 0.f, 1.f), clamp(x.y, 0.f, 1.f), clamp(x.z, 0.f, 1.f));
    }

    __device__ vec3 PathRecovery(vec3 mean, float e, float avg) {
        vec3 f = PathSaturate(mean);
        vec3 recovered = f * avg / (1.f - f * (1.f - avg));
        return vec3(1) + recovered * (1.f / fmaxf(e, 1e-6f) - 1.f);
    }

    /**
     * @brief Resolve the conductor Fresnel equations for one color channel.
     * @param n Real part of the refractive index.
     * @param k Imaginary part of the refractive index.
     * @param cosine Angle cosine between the view and the microfacet.
     * @return Average reflection for unpolarized light.
     */
    __device__ float PathMetalChannel(float n, float k, float cosine) {
        const float c2 = cosine*cosine;
        const float s2 = 1.f - c2;
        const float d = n*n - k*k - s2;
        const float p = 2.f*n*k;
        const float m = sqrtf(d*d + p*p);
        const float q = 2.f*cosine*sqrtf(fmaxf(0.f, (m+d)*0.5f));
        const float rs = (m+c2-q)/fmaxf(m+c2+q, 1e-30f);
        const float z = m*c2 + s2*s2;
        return rs * z / fmaxf(z+q*s2, 1e-30f);
    }

    /**
     * @brief Evaluate a conductor's three wavelength bands.
     * @param s Prepared metal lobe.
     * @param cosine Angle cosine at the microfacet.
     * @return RGB reflected power.
     */
    __device__ vec3 PathMetalFresnel(const PathSurface& s, float cosine) {
        return vec3(PathMetalChannel(s.specular.x, s.edge.x, cosine),
                    PathMetalChannel(s.specular.y, s.edge.y, cosine),
                    PathMetalChannel(s.specular.z, s.edge.z, cosine));
    }

    __device__ vec2 PathAlphaPair(float alpha, float strength) {
        return strength > 0.f ? vec2(fminf(1.f, alpha * strength), fminf(1.f, alpha / strength))
                              : vec2(mix(alpha, 1.f, strength * strength), alpha);
    }

    __device__ void PathPrepareGgx(PathSurface& s, float mu) {
        uint kind = s.scattering & 3u;
        bool multi = (s.scattering & 4u) == 0u;
        if (kind == 0u && s.metalness <= 0.f) return;
        float r = s.roughness;
        if (s.tangentAxis.w > 0.f) {
            const vec2 width = PathAlphaPair(r * r, s.tangentAxis.w);
            r = sqrtf(sqrtf(width.x * width.y));
        }
        float a = (s.ior-1.f)/(s.ior+1.f);
        if (kind == 3u) {
            if (multi) {
                float z = sqrtf(fabsf(a));
                float e = PathEnergyVolume(s.front ? 1056u : 9504u, r, mu, z);
                float avg = PathEnergyPlane(s.front ? 5152u : 13600u, 16u, r, z);
                s.glossScale = PathRecovery(s.color, e, avg);
            }
            return;
        }
        float e = multi ? PathEnergyPlane(0u, 32u, r, mu) : 1.f;
        float avg = multi ? PathEnergyRow(1024u, 32u, r) : 1.f;
        if (kind == 1u) {
            s.glossScale = PathRecovery(s.color, e, avg);
            return;
        }
        if ((s.scattering >> 3u) == 65535u) {
            s.edge = vec4(s.absorption, 0.f);
            s.absorption = vec3(0);
            if (multi) {
                constexpr float u = 6.f/7.f;
                constexpr float w = u*u*u*u*u;
                const vec3 oblique = PathMetalFresnel(s, 1.f/7.f);
                const vec3 delta = (oblique - mix(s.color, vec3(1), w)) * (1.f/(18.f*u*w));
                const vec3 mean = mix(s.color, vec3(1), 1.f/21.f) + delta;
                s.glossScale = PathRecovery(PathSaturate(mean), e, avg);
            }
            return;
        }
        if (s.metalness > 0.f) {
            vec3 c = PathSaturate(s.color);
            if (kind == 2u) {
                constexpr float g = 6.f/7.f;
                constexpr float w = g*g*g*g*g;
                vec3 edge = mix(c, vec3(1), w) * (7.f/(w*g)) * (1.f - PathSaturate(s.specular));
                s.edge = vec4(edge, 1.f);
            }
            vec3 gain = PathRecovery(c + (1.f-c)/21.f - PathXyz(s.edge)/126.f, e, avg);
            s.glossScale = kind == 0u ? mix(vec3(1), gain, s.metalness) : gain;
        }
        if (kind != 2u) return;
        float power = a*a * (float(s.scattering >> 3u) / 32767.f);
        s.specular = PathSaturate(s.specular * power);
        if (s.metalness >= 1.f || power == 0.f) return;
        float f0 = fminf(power, 0.99f);
        float root = sqrtf(f0);
        float eta = (1.f+root)/(1.f-root);
        s.edge.w = eta;
        float projected = (eta-1.f)/(4.08567f+1.00071f*eta);
        float t = clamp((projected-f0)/(1.f-f0), 0.f, 1.f);
        vec3 gain = PathRecovery(mix(s.specular, vec3(1), t), e, avg);
        float factor = PathEnergyVolume(5408u, r, mu, sqrtf(root));
        vec3 rho = mix(s.specular, vec3(1), factor) * e * gain;
        s.dielectric = vec4(gain, fmaxf(0.f, 1.f - fmaxf(rho.x, fmaxf(rho.y,rho.z))));
    }

    /*
     * Opaque records share the medium slots with coat strength and roughness.
     * The same three probabilities must be used by sampling and environment MIS.
     */
    __device__ vec3 PathLobeWeights(PathSurface surface) {
        if (surface.model != 2) {
            return vec3(1, 0, 0);
        }
        vec3  luminance = vec3(0.2126f, 0.7152f, 0.0722f);
        float diffuse   = dot((1 - surface.metalness) * surface.color, luminance);
        float gloss = 2 * dot(mix(surface.specular, surface.color, surface.metalness), luminance);
        float coat = surface.transmission == 0 ? 0.15f * surface.absorption.x : 0.0f;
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

    __device__ float PathSmithProjection(vec3 w, vec3 u, vec3 v, float cosine) {
        const float x = dot(w, u);
        const float y = dot(w, v);
        return sqrtf(x * x + y * y + cosine * cosine);
    }

    __device__ vec3 PathBaseTerms(const PathSurface& surface, vec3 view, vec3 light,
                                  vec3 halfway, float nv, float nl) {
        const float stretch = surface.tangentAxis.w;
        if (stretch == 0.f) {
            return PathGgx(surface.roughness, nv, nl, surface.normal, halfway);
        }
        const vec3 u = PathXyz(surface.tangentAxis);
        const vec3 v = cross(surface.normal, u);
        const vec2 scale = PathAlphaPair(surface.roughness * surface.roughness, stretch);
        const vec3 h(dot(u, halfway) / scale.x, dot(v, halfway) / scale.y, dot(surface.normal, halfway));
        const float d = dot(h, h);
        const float ndf = 1.f / (kPathPi * scale.x * scale.y * d * d);
        const float mv = PathSmithProjection(view, u * scale.x, v * scale.y, nv);
        const float ml = PathSmithProjection(light, u * scale.x, v * scale.y, nl);
        return vec3(ndf, 0.5f / (nl * mv + nv * ml), 0.5f * ndf / (nv + mv));
    }

    __device__ vec3 PathEvaluateReflection(PathSurface surface, vec3 view, vec3 light, float& pdf) {
        pdf      = 0;
        float nv = dot(surface.normal, view);
        float nl = dot(surface.normal, light);
        if (nv <= 0 || nl <= 0 || dot(surface.geometric, light) <= 0) {
            return vec3(0);
        }
        float visibility = 1.f;
        if (surface.relief.w >= 0.f) {
            const float c = dot(PathXyz(surface.relief), light);
            const float projected = sqrtf(mix(c*c, 1.f, surface.relief.w));
            visibility = c > 1e-6f ? (2.f * c) / (c + projected) : 0.f;
        }
        float diffusePdf = nl / kPathPi;
        if (surface.model != 2) {
            pdf = diffusePdf;
            return surface.color * (diffusePdf * visibility);
        }
        vec3  halfVector  = normalize(view + light);
        float vh          = clamp(dot(view, halfVector), 0.0f, 1.0f);
        float grazing     = 1 - vh;
        float grazing2    = grazing * grazing;
        vec3  f0          = mix(surface.specular, surface.color, surface.metalness);
        vec3  fresnel     = f0 + (1 - f0) * (grazing2 * grazing2 * grazing);
        vec3  terms        = PathBaseTerms(surface, view, light, halfVector, nv, nl);
        vec3  weights      = PathLobeWeights(surface);
        pdf                = weights.x * diffusePdf + weights.y * terms.z;
        float grazingView  = (1 - min(nv, 1.0f)) * (1 - surface.roughness * surface.roughness);
        float grazingView2 = grazingView * grazingView;
        vec3 layer = (1.f - surface.specular) * (1.f - grazingView2 * grazingView2 * grazingView);
        vec3 gloss = surface.glossScale * fresnel;
        uint kind = surface.scattering & 3u;
        if (kind == 1u) {
            gloss = surface.color * surface.glossScale;
        } else if ((surface.scattering >> 3u) == 65535u) {
            gloss = surface.glossScale * PathMetalFresnel(surface, vh);
        } else if (kind == 2u) {
            float w = grazing2 * grazing2 * grazing;
            vec3 metal = mix(surface.color, vec3(1), w) - PathXyz(surface.edge) * (vh * w * grazing);
            float eta = surface.edge.w;
            vec3 spec(0);
            if (eta > 1.f) {
                float a = (eta-1.f)/(eta+1.f);
                float t = clamp((PathFresnel(vh, eta, false)-a*a)/(1.f-a*a), 0.f, 1.f);
                spec = mix(surface.specular,vec3(1),t) * PathXyz(surface.dielectric);
            }
            gloss = mix(spec, metal * surface.glossScale, surface.metalness);
            layer = vec3(surface.dielectric.w);
        }
        vec3 diffuse = visibility * (1.f - surface.metalness) * layer * surface.color / kPathPi;
        vec3 response = (diffuse + gloss * terms.x * terms.y) * nl;
        if (weights.z > 0) {
            vec3 coat = PathGgx(surface.absorption.y, nv, nl, surface.normal, halfVector);
            float strength =
                surface.absorption.x * (0.04f + 0.96f * grazing2 * grazing2 * grazing);
            pdf += weights.z * coat.z;
            response = response * (1 - strength) + vec3(strength * coat.x * coat.y * nl);
        }
        return response;
    }

    __device__ vec3
    PathVisibleMicrofacet(PathSurface surface, vec3 view, vec3 tangent, vec3 bitangent, vec2 disk) {
        vec3  n     = surface.normal;
        float alpha = surface.roughness * surface.roughness;
        vec2 widths(alpha);
        if (surface.tangentAxis.w != 0.f) {
            tangent = PathXyz(surface.tangentAxis);
            bitangent = cross(n, tangent);
            widths = PathAlphaPair(alpha, surface.tangentAxis.w);
        }
        vec3 stretched = normalize(vec3(widths.x * dot(view, tangent),
                                        widths.y * dot(view, bitangent), dot(view, n)));
        float radial2 = dot(PathXy(stretched), PathXy(stretched));
        vec3  first =
            radial2 > 0 ? vec3(-stretched.y, stretched.x, 0) * rsqrtf(radial2) : vec3(1, 0, 0);
        vec3 second = cross(stretched, first);
        disk.y      = mix(sqrtf(max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
        vec3 projected =
            disk.x * first + disk.y * second + sqrtf(max(0.0f, 1 - dot(disk, disk))) * stretched;
        vec3 microfacet = normalize(vec3(widths.x * projected.x, widths.y * projected.y, max(0.f, projected.z)));
        return tangent * microfacet.x + bitangent * microfacet.y + n * microfacet.z;
    }

    __device__ vec3 PathSampleReflection(PathSurface surface, vec3 view, vec3 variates, bool& diffuse) {
        float selector  = variates.x;
        float azimuth   = 2 * kPathPi * variates.y;
        float elevation = variates.z;
        vec2  disk      = vec2(cosf(azimuth), sinf(azimuth)) * sqrtf(elevation);
        if (surface.model == 8u || surface.model == 9u) {
            diffuse = surface.model == 8u;
            vec3 center = diffuse ? surface.normal : reflect(-view, surface.normal);
            vec3 seed = fabsf(center.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
            vec3 x = normalize(cross(seed, center));
            float height = elevation * surface.specular.z;
            float radius = sqrtf(height * (2.0f - height));
            vec3 ray = center * (1.0f - height) +
                      (x * cosf(azimuth) + cross(center, x) * sinf(azimuth)) * radius;
            return dot(ray, surface.normal) > 0 && dot(ray, surface.geometric) > 0 ? ray : vec3(0.0f);
        }
        const bool back = surface.model == 5u;
        vec3  n         = back ? -surface.normal : surface.normal;
        vec3  axis      = fabsf(n.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
        vec3  tangent   = normalize(cross(axis, n));
        vec3  bitangent = cross(n, tangent);
        vec3 weights = PathLobeWeights(surface);
        diffuse = selector < weights.x;
        if (diffuse) {
            const vec3 wo = tangent * disk.x + bitangent * disk.y + n * sqrtf(1 - elevation);
            return back && dot(surface.geometric, wo) >= 0.0f ? vec3(0) : wo;
        }
        if (weights.z > 0 && selector >= weights.x + weights.y) {
            surface.roughness = surface.absorption.y;
            surface.tangentAxis.w = 0.f;
        }
        return reflect(-view, PathVisibleMicrofacet(surface, view, tangent, bitangent, disk));
    }

    __device__ float PathRelativeIor(PathSurface surface) {
        return surface.front || surface.thinWalled ? surface.ior : 1 / surface.ior;
    }

    /*
     * Draw slopes in the plane containing the projected view. A weighted
     * Rayleigh component accounts for positive projected area at grazing angles.
     */
    __device__ vec3 PathSampleGaussian(vec3 n, vec3 v, float a, vec3 u) {
        const float c = clamp(dot(n,v),0.f,1.f);
        const vec3 p = v-c*n;
        const float r = length(p);
        const vec3 axis = fabsf(n.z)<0.99f ? vec3(0,0,1) : vec3(1,0,0);
        const vec3 t = r>1.e-6f ? p/r : normalize(cross(axis,n));
        const float g = a*r;
        const float total = c + 0.28209479177f*g;
        uint rng = uint(u.y*16777216.f) ^ (uint(u.z*16777216.f)<<8);
        for (unsigned trial=0; trial<16; ++trial) {
            const float pick = total*u.x;
            const float radius = sqrtf(-logf(max(1.f-u.z,1.e-8f)));
            const float angle = 2.f*kPathPi*u.y;
            float x = radius*cosf(angle);
            if (pick>=c && total>c) {
                x = sqrtf(-logf(max((pick-c)/(total-c),1.e-8f)));
            } else if (pick>c+g*x) {
                u.x = PathRandom(rng);
                u.y = PathRandom(rng);
                u.z = PathRandom(rng);
                continue;
            }
            const float y = radius*sinf(angle);
            return normalize(n+a*(x*t+y*cross(n,t)));
        }
        return vec3(0);
    }

    __device__ float PathGaussianLambda(float a2,float mu) {
        const float q = a2*max(0.f,1.f/(mu*mu)-1.f);
        if (q<0.39f) return 0.f;
        const float t = rsqrtf(q);
        return (1.f+t*(0.396f*t-1.259f))/(t*(3.535f+2.181f*t));
    }

    __device__ bool PathRoughDielectric(PathSurface surface) {
        if (surface.model>=6u) {
            const float a = surface.roughness*surface.roughness;
            return fabsf(PathRelativeIor(surface)-1.f)>=1.e-4f && a*a>2.e-10f;
        }
        return surface.ior > 1 && (surface.roughness > 0.015f || surface.tangentAxis.w != 0.f);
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

    __device__ vec3 PathDielectricTint(PathSurface surface) {
        return (surface.thinWalled || surface.tintInterface)
                   ? surface.color
                   : vec3(sqrtf(surface.color.x), sqrtf(surface.color.y), sqrtf(surface.color.z));
    }

    __device__ vec3
    PathEvaluateDielectric(PathSurface surface, vec3 view, vec3 outgoing, float& pdf) {
        pdf          = 0;
        vec3  normal = surface.normal;
        float nv     = dot(normal, view);
        float nl     = dot(normal, outgoing);
        if (nv <= 0 || (surface.model >= 6u ? nl >= 0 : nl * dot(surface.geometric, outgoing) <= 0)) {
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
        if (surface.model < 6u && (vh <= 0 || (refracted ? lh >= 0 : lh <= 0))) {
            return vec3(0);
        }
        float cosine   = fabsf(nl);
        if (surface.model>=6u) {
            if (reflected || 1.f-vh*vh>=eta*eta) return vec3(0);
            const float scale = fabsf(lh * vh) * eta * eta / norm2;
            if (surface.model==7u) {
                const float a = surface.roughness*surface.roughness;
                const vec3 p = cross(normal,halfVector);
                const float s = dot(p,p);
                const float z = max(1.f-s,1.e-12f);
                const float d = expf(-s/(a*a*z))/(kPathPi*a*a*z*z);
                const float incidence = 1.f+PathGaussianLambda(a*a,nv);
                const float common = d*scale/nv;
                pdf = common/incidence;
                return surface.color*(common/(incidence+PathGaussianLambda(a*a,cosine)));
            }
            const vec3 ggx = PathBaseTerms(surface,view,visible,halfVector,nv,cosine);
            pdf = 4.f*scale*ggx.z;
            return surface.color*(4.f*scale*ggx.x*ggx.y*cosine);
        }
        vec3  terms    = PathBaseTerms(surface, view, visible, halfVector, nv, cosine);
        float fresnel  = PathFresnel(vh, eta, surface.thinWalled);
        bool glass = (surface.scattering & 3u) == 3u;
        vec3 response = (glass ? surface.glossScale : vec3(1)) * (terms.x * terms.y * cosine);
        if (reflected) {
            pdf = fresnel * terms.z;
            return (surface.tintInterface ? surface.color : vec3(1)) * (fresnel * response);
        }
        if (fresnel == 1) {
            return vec3(0);
        }
        float conversion    = 1;
        float radianceScale = 1;
        if (refracted) {
            float denominator = lh + vh / eta;
            conversion        = 4 * vh * (-lh / max(denominator * denominator, 1e-20f));
            radianceScale     = glass ? 1.f : 1 / (eta * eta);
        }
        pdf = (1 - fresnel) * terms.z * conversion;
        return (1 - fresnel) * PathDielectricTint(surface) *
               (response * conversion * radianceScale);
    }

    __device__ vec3 PathEvaluate(PathSurface surface, vec3 view, vec3 outgoing, float& pdf) {
        /*
         * Diffuse transmission never enters the refraction or absorption path.
         */
        if (surface.model == 8u || surface.model == 9u) {
            pdf = 0.0f;
            if (dot(surface.normal, view) <= 0 || dot(surface.normal, outgoing) <= 0 ||
                dot(surface.geometric, outgoing) <= 0) return vec3(0.0f);
            vec3 cone = surface.specular;
            vec3 center = surface.model == 8u ? surface.normal : reflect(-view, surface.normal);
            float angle = acosf(clamp(dot(outgoing, center), 0.0f, 1.0f));
            if (angle >= fminf(cone.x + cone.y, 1.570796327f)) return vec3(0.0f);
            float gain = angle < cone.x ? 1.0f : 1.0f - (angle - cone.x) / cone.y;
            pdf = 1.0f / (6.283185307f * cone.z);
            return surface.color * (gain * pdf);
        }
        if (surface.model == 5u) {
            const float projected = fmaxf(0.0f, -dot(outgoing, surface.normal));
            pdf = dot(outgoing, surface.geometric) < 0.0f ? projected / kPathPi : 0.0f;
            return surface.color * pdf;
        }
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

    __device__ PathScatter PathSampleDielectric(PathSurface surface, vec3 view, vec3 variates) {
        float selector  = variates.x;
        float azimuth   = 2 * kPathPi * variates.y;
        float elevation = variates.z;
        float eta       = PathRelativeIor(surface);
        if (eta == 1 || (surface.model>=6u && fabsf(eta-1.f)<1.e-4f)) {
            return PathScatter{-view, PathDielectricTint(surface), true};
        }
        bool rough      = PathRoughDielectric(surface);
        vec3 normal     = surface.normal;
        vec3 halfVector = normal;
        if (rough && surface.model == 7u) {
            halfVector = PathSampleGaussian(normal,view,surface.roughness*surface.roughness,variates);
        } else if (rough) {
            vec3 axis    = fabsf(normal.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
            vec3 tangent = normalize(cross(axis, normal));
            halfVector   = PathVisibleMicrofacet(
                surface,
                view,
                tangent,
                cross(normal, tangent),
                vec2(cosf(azimuth), sinf(azimuth)) * sqrtf(elevation));
        }
        float cosine = dot(view, halfVector);
        if (!(cosine > 0)) {
            return PathScatter{vec3(0), vec3(0), false};
        }
        if (surface.model >= 6u) {
            vec3 target = refract(-view, halfVector, 1.f/eta);
            if (dot(normal,target)>=0.f || dot(surface.geometric,target)>=0.f) {
                return PathScatter{vec3(0),vec3(0),false};
            }
            return PathScatter{target,surface.color,!rough};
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
        bool glass = (surface.scattering & 3u) == 3u;
        float ratio  = surface.thinWalled || glass ? 1.0f : eta;
        vec3  weight = reflected ? (surface.tintInterface ? surface.color : vec3(1)) : PathDielectricTint(surface) / (ratio * ratio);
        return PathScatter{outgoing, glass ? weight * surface.glossScale : weight, !rough};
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

    __device__ bool PathCrossesVolume(PathSurface surface, vec3 direction) {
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

    /*
     * Evaluate only live leaves. The cursor borrows the triangle and the
     * barycentric sample shared by emission, direct lighting and scattering.
     */
    struct PathBranches {
        PathGeometry geometry;
        vec4 camera;
        TraceRay ray;
        TraceHit hit;
        PathFace face;
        uvec4 events;
        uint records, first, count;
        float cosine, mass, roughnessFloor;
        bool entering;
        vec3 ambient;
    };

    __device__ float PathBranchWeight(const PathBranches& list, uint i) {
        const vec4 code = PathLoadAttribute(list.records + i);
        if (code.z == 0.f) return code.x;
        const auto range = fmaxf(0.f, list.hit.distance - list.ray.origin.w);
        return PathMaterialValue(list.records - 6u + uint(code.y), uint(code.z), range,
                                 list.cosine, list.entering, list.events, list.camera, list.geometry,
                                 PathXyz(list.face.verticesAndMaterial), PathBarycentric(list.hit)).x;
    }

    __device__ PathSurface PathBranch(const PathBranches& list, uint i) {
        return PathShadeRecord(list.ray, list.hit, list.events, list.camera, list.face, PathLoadMaterial(list.first + i));
    }

    __device__ float PathPower(const PathSurface& lobe) {
        const float mean = (lobe.color.x + lobe.color.y + lobe.color.z) / 3.f;
        return (lobe.scattering & 3u) == 2u ? fmaxf(0.05f, mean) : mean;
    }

    __device__ void PathRegularize(PathSurface& lobe, const PathBranches& list) {
        if (lobe.model != 2u) return;
        PathPrepareGgx(lobe, -dot(lobe.normal, PathXyz(list.ray.direction)));
        if (list.roughnessFloor > 0.f) {
            lobe.roughness = fmaxf(lobe.roughness, list.roughnessFloor);
            if (lobe.transmission == 0 && lobe.absorption.x > 0) {
                lobe.absorption.y = fmaxf(lobe.absorption.y, list.roughnessFloor);
            }
        }
    }

    __device__ vec3 PathIndirect(const PathView& view, const PathSurface& lobe) {
        return lobe.color * PathAmbient(view, lobe.model == 5u ? -lobe.normal : lobe.normal) *
               ((1 - lobe.metalness) * (1 - lobe.transmission) / kPathPi);
    }

    __device__ PathSurface PathResolve(PathBranches& list, TraceRay ray, TraceHit hit,
                                       uvec4 events, const PathView& view, float minimumPdf,
                                       bool emitter, float footprint) {
        const vec3 offset = PathXyz(ray.origin) - PathXyz(view.eyeNear) +
                            PathXyz(ray.direction) * hit.distance;
        list.camera = vec4(dot(offset, PathXyz(view.rightOrtho)), dot(offset, PathXyz(view.up)),
                           dot(offset, PathXyz(view.forwardFar)),footprint);
        list.ray = ray;
        list.hit = hit;
        list.events = events;
        list.face = PathLoadFace(hit.primitiveIndex);
        list.count = 0u;
        list.mass = 0.f;
        list.ambient = vec3(0);
        list.roughnessFloor = minimumPdf < view.gradient[0].w ?
            sqrtf(0.5f * sqrtf(1.f - minimumPdf / view.gradient[0].w)) : 0.f;
        const auto data = PathLoadMaterial(list.face.verticesAndMaterial.w);
        PathSurface root = PathShadeRecord(ray, hit, events, list.camera, list.face, data);
        if (root.model != 4u) {
            if (!emitter) {
                PathRegularize(root, list);
                list.ambient = PathIndirect(view, root);
            }
            return root;
        }
        list.records = uint(data.absorption.w) + 6u;
        const vec4 range = PathLoadAttribute(list.records - 3u);
        list.first = uint(range.x);
        list.count = uint(range.y);
        list.entering = root.front;
        list.geometry = {root.position, root.normal, root.geometric, -PathXyz(ray.direction)};
        list.cosine = fabsf(dot(root.normal, PathXyz(ray.direction)));
        root.color = vec3(0);
        vec3 radiance(0);
        for (uint i = 0; i < list.count; ++i) {
            const float weight = PathBranchWeight(list, i);
            if (!(weight > 0)) continue;
            const auto lobe = PathBranch(list, i);
            radiance += PathXyz(lobe.emission) * weight;
            if (!emitter) {
                root.color += lobe.color * weight;
                list.mass += PathPower(lobe) * weight;
                list.ambient += PathIndirect(view, lobe) * weight;
            }
        }
        root.emission = vec4(radiance, root.emission.w);
        return root;
    }

    /*
     * Use the same mixture for light-sampled and BSDF-sampled directions.
     * Each lobe keeps its own frame and angular response.
     */
    __device__ vec3 PathResponse(const PathBranches& list, const PathSurface& surface,
                                 vec3 view, vec3 direction, float& pdf) {
        if (!list.count) return PathEvaluate(surface, view, direction, pdf);
        vec3 sum(0);
        pdf = 0.f;
        if (!(list.mass > 0)) return sum;
        for (uint i = 0; i < list.count; ++i) {
            const float weight = PathBranchWeight(list, i);
            if (!(weight > 0)) continue;
            auto lobe = PathBranch(list, i);
            const float chance = weight * PathPower(lobe) / list.mass;
            PathRegularize(lobe, list);
            float localPdf = 0.f;
            sum += PathEvaluate(lobe, view, direction, localPdf) * weight;
            pdf += localPdf * chance;
        }
        return sum;
    }

    __device__ float PathChooseBranch(const PathBranches& list, PathSurface& surface, float& u) {
        if (!list.count) return 1.f;
        float remaining = u * list.mass;
        float gain = 0.f;
        for (uint i = 0; i < list.count; ++i) {
            const float weight = PathBranchWeight(list, i);
            if (!(weight > 0)) continue;
            const auto lobe = PathBranch(list, i);
            const float mass = weight * PathPower(lobe);
            if (!(mass > 0)) continue;
            surface = lobe;
            u = fminf(remaining / mass, 0.99999994f);
            gain = weight * list.mass / mass;
            if (remaining < mass) break;
            remaining -= mass;
        }
        PathRegularize(surface, list);
        return gain;
    }

    __device__ vec3 PathDirect(
        const PathBranches& branches,
        PathSurface surface,
        vec3        view,
        PathLight   light,
        vec3        absorption,
        TraceRay&   shadow,
        uint&       rng) {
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
            response = PathResponse(branches, surface, view, direction, pdf);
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
        /*
         * Constant world lighting is already scaled in the view record.
         */
        if (metadata.w == 3.0f) {
            return PathXyz(metadata);
        }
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

    /*
     * Warp the planar emitter sample into solid angle for a nearby light.
     * Return the density conversion independently of the chosen sample so
     * reverse MIS can use the same test without executing the warp.
     */
    __device__ float PathProjectLight(vec3 a, vec3 b, vec3 c, vec2* uv) {
        const vec3 ab = b - a, ac = c - a, bc = c - b;
        const vec3 normal = cross(ab, ac);
        const float bound = fmaxf(dot(ab, ab), fmaxf(dot(ac, ac), dot(bc, bc))) * dot(normal, normal);
        const float h = dot(normal, a);
        if (!(h*h < bound && h*h > 1.e-14f * bound)) return 0.0f;
        const vec3 x = normalize(a), y = normalize(b), z = normalize(c);
        const float triple = fabsf(dot(x, cross(y, z)));
        if (triple <= 1.e-7f) return 0.0f;
        const float angle = 2.0f * atan2f(triple, 1.f + dot(x,y) + dot(y,z) + dot(z,x));
        if (angle <= 1.e-5f) return 0.0f;

        if (uv) {
            /*
             * Sample a spherical sub-area and then the cosine of the last arc.
             * Barycentrics come from the intersection with the original plane.
             */
            const vec3 edge = z - x * dot(x,z);
            const float phase = 0.5f * angle * uv->x;
            const float u = sinf(phase) * (1.f + dot(x,y));
            const float v = cosf(phase) * triple - sinf(phase) * dot(y,edge);
            const float square = u*u*dot(edge,edge);
            const vec3 q = (x * (v*v-square) + edge * (2.f*u*v)) / fmaxf(1.e-30f, v*v+square);
            const float d = clamp(dot(q,y), -1.f, 1.f);
            const float t = mix(1.f, d, uv->y);
            const vec3 axis = q - y*d;
            const vec3 dir = y*t + axis*sqrtf(fmaxf(0.f,1.f-t*t)/fmaxf(1.e-30f,dot(axis,axis)));
            const float p0 = fabsf(dot(dir,cross(b,c)));
            const float p1 = fabsf(dot(dir,cross(c,a)));
            const float p2 = fabsf(dot(dir,cross(a,b)));
            const float sum = fmaxf(1.e-30f,p0+p1+p2);
            *uv = vec2(p1/sum, p2/sum);
        }
        return 0.5f * length(normal) / angle;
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
        float coverage           = 0;
        float scatteringPdf      = 0;
        float minimumPdf                 = view.gradient[0].w;
        bool  hasEnvironment     = kPathEnvironment;
        bool  uniformEnvironment = hasEnvironment && sceneWords[8] == 1u && sceneWords[9] == 1u;
        uint previousLightChoices = 0u;
        uint emitterCount = uint(view.gradient[2].w);
        uint  previousEnvironmentChoices = 0;
        const vec4 step = PathReadVector(sceneWords[0] + 68u);
        float footprint = fabsf(step.x), spread = 0.f;
        if (step.x != 0.f && view.rightOrtho.w <= 0.f) {
            footprint = 0.f;
            vec3 dir = PathXyz(ray.direction);
            vec3 film = dir * (view.eyeNear.w / dot(dir, PathXyz(view.forwardFar)));
            if (view.rightOrtho.w < 0.f) {
                film = film + (PathXyz(ray.origin) - PathXyz(view.eyeNear)) * (view.eyeNear.w / view.curvature[4].w);
                dir = normalize(film);
            }
            const vec3 du = normalize(film + PathXyz(view.rightOrtho)*step.x);
            const vec3 dv = normalize(film + PathXyz(view.up)*step.y);
            spread = 0.5f * (length(du-dir)+length(dv-dir));
        }
        /*
         * Start with the camera bit. Pack transparent crossings above the
         * low nine bits of X. YZW count diffuse, glossy and transmission.
         */
        uvec4 events(1u, 0u, 0u, 0u);
        for (uint bounce = 0; bounce <= maxBounces; ++bounce) {
            TraceHit hit = PathIntersect(ray, rng, events.x);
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
            PathBranches branches;
            footprint += hit.distance * spread;
            PathSurface surface = PathResolve(branches, ray, hit, events, view, minimumPdf, false, footprint);
            /*
             * Reuse each accepted camera hit before any glossy path regularization.
             */
            if (bounce == 0u && (dispatch.sampling.z & 0x80000000u) != 0u) {
                albedo += vec3(clamp(surface.color.x, 0.0f, 1.0f),
                               clamp(surface.color.y, 0.0f, 1.0f),
                               clamp(surface.color.z, 0.0f, 1.0f));
                normalSum += surface.normal;
            }
            /**
             * Weight an emitter reached through BSDF sampling against direct light sampling.
             */
            if (emitterCount > 0u && surface.emission.w > 0.0f) {
                float weight = 1.0f;
                float cosine = fabsf(dot(surface.geometric, PathXyz(ray.direction)));
                if (scatteringPdf > 0.0f && previousLightChoices > 0u && cosine > 1e-8f) {
                    const auto ids = PathXyz(PathLoadFace(hit.primitiveIndex).verticesAndMaterial);
                    const uint base = uint(PathLoadAttribute(uint(view.gradient[1].w)).z);
                    const vec3 origin = PathXyz(ray.origin);
                    const float scale = PathProjectLight(
                        PathXyz(PathLoadAttribute(base + ids.x)) - origin,
                        PathXyz(PathLoadAttribute(base + ids.y)) - origin,
                        PathXyz(PathLoadAttribute(base + ids.z)) - origin, nullptr);
                    float pdf = surface.emission.w * (scale > 0.f ? scale : hit.distance * hit.distance / cosine);
                    weight = PathMisWeight(scatteringPdf, pdf / float(previousLightChoices));
                }
                radiance += throughput * PathXyz(surface.emission) * weight;
            }
            if (surface.model == 0) {
                radiance += throughput * surface.color;
                break;
            }
            bool sampleEnvironment =
                hasEnvironment && (!uniformEnvironment || bounce == maxBounces);
            uint lightChoices      = lightCount + uint(sampleEnvironment) + uint(emitterCount > 0u);
            previousLightChoices = lightChoices;
            uint lightTriangle = kPathMiss;
            previousEnvironmentChoices = sampleEnvironment ? lightChoices : 0;
            vec3 viewDirection         = -PathXyz(ray.direction);
            radiance += throughput * branches.ambient;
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
                            branches, surface, viewDirection, PathLoadLight(light), absorption, shadow, rng) *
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
                    const vec3 a = PathXyz(PathLoadAttribute(pos + ids.x)) - surface.position;
                    const vec3 b = PathXyz(PathLoadAttribute(pos + ids.y)) - surface.position;
                    const vec3 c = PathXyz(PathLoadAttribute(pos + ids.z)) - surface.position;
                    vec2 coords(u,v);
                    const float gain = PathProjectLight(a,b,c,&coords);
                    if (gain == 0.f) coords = coords - vec2(0.5f * fminf(u,v));
                    u = coords.x;
                    v = coords.y;
                    const vec3 bary(1.f-u-v, u, v);
                    const vec3 delta = a*bary.x + b*bary.y + c*bary.z;
                    float distanceToLight = length(delta);
                    if (distanceToLight > 1e-6f && PathIsFinite(distanceToLight)) {
                        vec3 direction = delta / distanceToLight;
                        float cosine = dot(PathXyz(PathBitsToFloat(source.geometricBits)), direction);
                        uint flags = uint(lamp.coverageFlagsModel.z);
                        uint side = flags & 3u;
                        if (fabsf(cosine) > 1e-8f && (side != 0u || cosine < 0.0f) &&
                            (side != 1u || cosine > 0.0f)) {
                            vec4 emitted;
                            if ((flags & 16u) != 0u || lamp.coverageFlagsModel.w == 4.f) {
                                const TraceRay probe{vec4(surface.position, 0), vec4(direction, distanceToLight)};
                                const TraceHit sample{distanceToLight, u, v, lightTriangle};
                                auto endpoint = events;
                                endpoint.x = (events.x & ~511u) | 256u;
                                PathBranches lightBranches;
                                emitted = PathResolve(lightBranches, probe, sample, endpoint, view, minimumPdf, true, footprint).emission;
                            } else {
                                emitted = PathEmission(uint(lamp.absorption.w), ids, bary);
                            }
                            float alpha = lamp.coverageFlagsModel.y * PathVertexColor(
                                ids, bary, source.geometricBits.w, uint(lamp.transmissionIorThin.w)).w;
                            float opacity = alpha < lamp.coverageFlagsModel.x ? 0.0f :
                                            ((flags & 8u) != 0u ? clamp(alpha, 0.0f, 1.0f) : 1.0f);
                            float pdf = emitted.w * (gain > 0.f ? gain : distanceToLight * distanceToLight / fabsf(cosine));
                            if (pdf > 0.0f) {
                                float bsdfPdf;
                                vec3 response = PathResponse(branches, surface, viewDirection, direction, bsdfPdf);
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
                        vec3  response = PathResponse(branches, surface, viewDirection, direction, brdfPdf);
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
            bool continues = bounce < maxBounces && (!branches.count || branches.mass > 0.f);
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
                const float gain = PathChooseBranch(branches, surface, variates.x);
                if (branches.count) {
                    dielectric = kPathTransmission && surface.transmission > 0.f &&
                                 PathRandom(rng) < surface.transmission;
                }
                bool diffuse = false;
                PathScatter scatter =
                    dielectric ? PathSampleDielectric(surface, viewDirection, variates)
                               : PathScatter{
                                     PathSampleReflection(surface, viewDirection, variates, diffuse),
                                     vec3(1),
                                     false};
                vec3 next     = scatter.direction;
                continues     = dot(next, next) > 0;
                scatteringPdf = 0;
                if (continues && scatter.delta) {
                    throughput *= scatter.weight * gain;
                } else if (continues) {
                    float pdf;
                    vec3  response = PathResponse(branches, surface, viewDirection, next, pdf);
                    continues      = pdf > 0;
                    if (continues) {
                        throughput *= response / pdf;
                        scatteringPdf = pdf;
                        minimumPdf    = fminf(minimumPdf, pdf);
                    }
                }
                if (continues && dielectric && PathCrossesVolume(surface, next)) {
                    absorption = surface.front ? surface.absorption : vec3(0);
                }
                if (continues) {
                    float peak = max(throughput.x, max(throughput.y, throughput.z));
                    continues  = peak > 0 && PathIsFinite(peak);
                    if (continues && bounce >= 3) {
                        float survive = sqrtf(min(peak, 1.0f));
                        continues     = PathRandom(rng) < survive;
                        throughput /= survive;
                    }
                    const bool transmission = surface.model == 5u ||
                                              (dielectric && dot(surface.geometric, next) < 0.0f);
                    events.x = (events.x & ~511u) | (diffuse ? 4u : 8u) |
                               (scatter.delta ? 16u : 0u) | (transmission ? 64u : 32u);
                    if (transmission) ++events.w;
                    else if (diffuse) ++events.y;
                    else ++events.z;
                    ray = PathSpawnRay(surface, normalize(next), kPathRayLimit);
                }
            }
            if (direct.x != 0 || direct.y != 0 || direct.z != 0) {
                uint shadowFlags = 2u;
                uint blocker = PathIntersect(shadow, rng, shadowFlags).primitiveIndex;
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
    const uint x = pixel % dispatch.frame.x;
    const uint y = dispatch.frame.y - 1u - pixel / dispatch.frame.x;
    const uint a = 1103515245u * ((x >> 1u) ^ y);
    const uint b = 1103515245u * ((y >> 1u) ^ x);
    const uint key = (1103515245u * (a ^ (b >> 3u))) ^ dispatch.frame.z;
    const uint width = uint(__uint_as_float(sceneWords[12]));
    const uvec2 filterKey = width ? CudaPathTransport::FilmSequence(key, 0u, width)
                                 : uvec2(CudaPathTransport::PathPermute(pixelSeed ^ 0x68bc21ebu),
                                         CudaPathTransport::PathPermute(pixelSeed ^ 0xc2b2ae35u));
    const uvec2 lensKey = width && view.rightOrtho.w < 0 ? CudaPathTransport::FilmSequence(key, 1u, width)
                                               : uvec2(0u, 0u);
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
            transport.PathCameraRay(view, PathXy(dispatch.frame), pixel, sample, width, filterKey, lensKey);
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
