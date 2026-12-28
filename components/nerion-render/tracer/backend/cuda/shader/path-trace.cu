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

/*
 * The low nine history bits classify the incoming ray. Transparent
 * depth occupies the next seventeen bits and portal depth the top six.
 */
constexpr uint kPathPortal           = 13u;
constexpr uint kPathTransparentStep  = 1u << 9u;
constexpr uint kPathPortalShift      = 26u;
constexpr uint kPathTransparentMask  = (1u << kPathPortalShift) - kPathTransparentStep;
constexpr uint kPathTransparentLimit = 32u * kPathTransparentStep;

/*
 * A collision in the interior has no primitive or material index. The same
 * marker selects phase evaluation at the receiver without a synthetic face.
 */
constexpr uint kPathVolume = 0xfffffffeu;
#define kPathTransmission ((dispatch.sampling.w & 2u) != 0u)
#define kPathEnvironment ((dispatch.sampling.w & 4u) != 0u)
#define kPathSky ((dispatch.sampling.w & 8u) != 0u)
#define kPathRectLight ((dispatch.sampling.w & 16u) != 0u)
#define kPathScattering ((dispatch.sampling.w & (1u << 13u)) != 0u)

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
    vec4 filmStep;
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

    /*
     * Matte weight affects the film independently of shadow visibility.
     */
    float holdout;
    vec3  absorption;
    float transmission;
    float diffuseWidth;
    float ior;
    bool  thinWalled;
    bool  tintInterface;
    bool  front;
    vec3  glossScale;
    /*
     * Principled glass stays independent of the conductor scale and
     * the specular-level adjustment on the reflected dielectric.
     */
    vec3  glassScale;
    vec3  glassF0;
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

/**
 * @brief Carry the active homogeneous coefficients across real path vertices.
 * @details The signed first moment is additive across overlapping boundaries.
 */
struct PathMedium {
    /*
     * Extinction and scattering per world unit, followed by mean(sigma_s) * g.
     */
    vec3  extinction_;
    vec3  scattering_;
    float moment_;

    /*
     * Number of nonempty shells. The last exit restores exact vacuum.
     */
    uint layers_;

    /*
     * Count only scattering shells. XOR recovers the remaining material
     * when an overlap ends, even if shells exit in a different order.
     */
    uint scattering_layers_;
    uint material_xor_;

    /*
     * Radiance emitted per world unit. A transparent emitter contributes
     * no extinction and can outlive the last absorbing shell.
     */
    vec3 emission_;
    uint emitting_layers_;
};

struct CudaPathTransport {
    const uint*           sceneWords;
    const TraceNode*      nodes;
    const TracePrimitive* primitives;
    const PathDispatch&   dispatch;

    /*
     * Per-invocation Sobol key and absolute camera sample. A sampled light
     * uses the same branch pair without advancing the transport RNG.
     */
    uvec2 occlusionSequence;

    /*
     * Unbiased orthographic film position. X is negative after the first
     * geometric query, and throughout procedural and perspective paths.
     */
    vec2 edgeSample;

    // False for indirect paths that already sampled a broad scattering lobe.
    bool bevelAllowed;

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
        view.filmStep    = PathReadVector(start + 68u);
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

    /**
     * @brief Fold the second binary Pascal coordinate before scrambling.
     * @param sample Absolute path sample, independent of dispatch boundaries.
     * @return Oddly permuted bits before adding the film shift and reversal.
     */
    __device__ static uint PathPascal(uint sample) {
        uint row = sample;
        row ^= row >> 16u;
        row ^= (row >> 8u) & 0x00ff00ffu;
        row ^= (row >> 4u) & 0x0f0f0f0fu;
        row ^= (row >> 2u) & 0x33333333u;
        row ^= (row >> 1u) & 0x55555555u;
        return row * 0x85ebca6bu;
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
        const uint imageRow = pixel / dimensions.x;
        const float column = float(pixel % dimensions.x);
        const float rowIndex = float(imageRow);
        vec2 film;
        edgeSample = vec2(-1.f);
        uint cx = 0, cy = 0;
        if (width == 0) {
            cx = __brev(sample * 0x9e3779b9u + filterKey.x);
            cy = __brev(PathPascal(sample) + filterKey.y);
            film = vec2(column, rowIndex) +
                   vec2(float(cx >> 8u) * 0x1p-24f, float(cy >> 8u) * 0x1p-24f);
        } else {
            /*
             * Table samples start at the bottom of the film. Round the absolute
             * position before flipping it so fast math cannot move a sample
             * across a pixel edge by reassociating the two operations.
             */
            const vec2 jitter = sample == 0u ? vec2(511.5f / 1022.f)
                                             : FilmPoint(filterKey, sample, width, 0u);
            const float fromBottom = __fadd_rn(float(dimensions.y - 1u - imageRow), jitter.y);
            film = vec2(column + jitter.x, __fsub_rn(float(dimensions.y), fromBottom));
            if (view.rightOrtho.w > 0.f) {
                /*
                 * Only ties require the one-ULP visibility ray below. Interior
                 * table samples use the inverse projection directly. Round the
                 * pixel products before translating into the camera rectangle.
                 */
                if (film.x != column && film.x != column + 1.f &&
                    film.y != rowIndex && film.y != rowIndex + 1.f) {
                    const float dx = __fmul_rn(film.x, view.filmStep.x);
                    const float dy = __fmul_rn(fromBottom, view.filmStep.y);
                    const vec3 offset =
                        PathXyz(view.rightOrtho) * __fadd_rn(view.bounds.x, dx) +
                        PathXyz(view.up) * __fadd_rn(view.bounds.z, dy);
                    return TraceRay{vec4(PathXyz(view.eyeNear) + offset, view.eyeNear.w),
                                    view.forwardFar};
                }
                edgeSample = vec2(film.x / float(dimensions.x), film.y / float(dimensions.y));
            }
        }

        /*
         * Keep the rounded sum away from both pixel boundaries.
         */
        float x = fminf(fmaxf(film.x, nextafterf(column, column + 1.0f)),
                        nextafterf(column + 1.0f, 0.0f));
        float y = fminf(fmaxf(film.y, nextafterf(rowIndex, rowIndex + 1.0f)),
                        nextafterf(rowIndex + 1.0f, 0.0f));
        /*
         * Resolve shared edges in the coordinate system of the sample bank.
         * Only the table uses bottom-up rows. Preserve procedural jitter.
         */
        if (width != 0u) {
            if (column + 1.f < float(dimensions.x) && film.x == column + 1.f)
                x = nextafterf(film.x, float(dimensions.x));
            if (imageRow != 0u && film.y == rowIndex)
                y = nextafterf(film.y, 0.f);
        }
        x /= float(dimensions.x);
        y /= float(dimensions.y);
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
        if (surface.model == kPathVolume) {
            return TraceRay{vec4(surface.position, 0.f), vec4(direction, limit)};
        }
        vec3  magnitudes = PathAbs(surface.position);
        float bias =
            max(1e-6f,
                max(magnitudes.x, max(magnitudes.y, magnitudes.z)) * (6 * 1.1920928955078125e-7f));
        // Bound the skipped segment by four times the geometric error.
        float cosine = dot(surface.geometric, direction);
        if (fabsf(cosine) >= 0.25f) {
            float nearT = bias / fabsf(cosine);
            return TraceRay{
                vec4(surface.position, nearT),
                vec4(direction, max(nearT, limit - bias))};
        }
        float sideSign = cosine < 0 ? -1.0f : 1.0f;
        return TraceRay{
            vec4(surface.position + sideSign * bias * surface.geometric, 0),
            vec4(direction, max(0.0f, limit - bias))};
    }

    /**
     * @brief Launch a portal ray without inheriting the camera clipping range.
     * @param surface Selected portal with signed world position and direction.
     * @param ray Incident segment, replaced only when the new launch is valid.
     * @return False if a nonfinite destination or direction prevents traversal.
     */
    __device__ bool PathPortalRay(const PathSurface& surface, TraceRay& ray) {
        const vec3  axis    = PathAbs(surface.absorption);
        const float scale   = max(axis.x, max(axis.y, axis.z));
        const vec3  target  = surface.ior == 1.f ? surface.position : surface.specular;
        const vec3  offset  = target - surface.position;
        const float squared = dot(offset, offset);
        if (!PathIsFinite(scale) || !PathIsFinite(squared)) {
            return false;
        }

        /*
         * Scale before normalization to protect very small or large inputs.
         * Local departures use the actual surface hit and its geometric bias.
         */
        const vec3 next = scale > 0.f ? normalize(surface.absorption / scale)
                                      : PathXyz(ray.direction);
        ray = squared > 1.e-9f ? TraceRay{vec4(target, 0.f), vec4(next, kPathRayLimit)}
                               : PathSpawnRay(surface, next, kPathRayLimit);
        return true;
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
     * @brief Read a packed texture with optional program-supplied coordinates.
     * @param block Image descriptor row in the attribute stream.
     * @param indices Hit triangle corner indices.
     * @param weights Barycentrics for the selected vertex UV channel.
     * @param fromGraph Whether to bypass vertex interpolation and the view transform.
     * @param uv Normalized image position when fromGraph is true.
     * @return Linear color and the independent alpha sample.
     */
    __device__ vec4 PathBaseMap(uint block, uvec3 indices, vec3 weights,
                                bool fromGraph = false, vec2 uv = vec2(0.f)) {
        vec4 header = PathLoadAttribute(block);
        ivec2 size = ivec2(int(header.x), int(header.y));
        uint flags = uint(header.w);
        if (!fromGraph) {
            const uint first = uint(header.z);
            const vec2 vertex = PathXy(PathLoadAttribute(first + indices.x)) * weights.x +
                                PathXy(PathLoadAttribute(first + indices.y)) * weights.y +
                                PathXy(PathLoadAttribute(first + indices.z)) * weights.z;
            uv.x = dot(PathXyz(PathLoadAttribute(block + 1u)), vec3(vertex, 1));
            uv.y = dot(PathXyz(PathLoadAttribute(block + 2u)), vec3(vertex, 1));
        }
        vec2 st = vec2(PathCoordinate(uv.x, flags & 3u), PathCoordinate(uv.y, (flags >> 2u) & 3u));
        vec2 point = vec2(st.x * size.x - 0.5f, st.y * size.y - 0.5f);
        uint base = block + 3u;
        if ((flags & 16u) == 0u) {
            if (!fromGraph) {
                const ivec2 cell(int(floorf(point.x + 0.5f)), int(floorf(point.y + 0.5f)));
                return PathTexelColor(base, cell, size, flags);
            }
            // Negative coordinates select the preceding cell, including exact boundaries.
            const int ix = int(st.x * size.x) - int(uv.x < 0.f && PathIsFinite(uv.x));
            const int iy = int(st.y * size.y) - int(uv.y < 0.f && PathIsFinite(uv.y));
            return PathTexelColor(base, ivec2(ix, iy), size, flags);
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
     * @brief Load a signed RGBA16F measurement without filtering or color transfer.
     * @param base First pixel in the scene word array.
     * @param index Row-major texel index in the original view.
     * @return Decoded high and residual values or four polynomial coefficients.
     */
    __device__ vec4 PathIesRead(uint base, uint index) {
        const uint address = base + 2u * index;
        return vec4(unpackHalf2x16(sceneWords[address]), unpackHalf2x16(sceneWords[address + 1u]));
    }

    /**
     * @brief Find an angular span in a measured, nonuniform photometric grid.
     * @param base Scene word offset of the first texel.
     * @param stride Number of texels separating consecutive knot pairs.
     * @param count Number of measured intervals.
     * @param angle Clipped incident angle in radians.
     * @param fraction Receives the normalized coordinate in that span.
     * @return First interval ending at or above the supplied angle.
     */
    __device__ uint PathIesInterval(uint base, uint stride, uint count, float angle,
                                    float& fraction) {
        uint first = 0u;
        uint end = count;
        vec2 span(0.f);
        /*
         * Retain the enclosing texel. The last interval also catches the
         * small residual error of a rounded upper endpoint.
         */
        while (first < end) {
            const uint mid = first + (end - first) / 2u;
            const vec4 row = PathIesRead(base, (mid + 1u) * stride);
            const float upper = row.z + row.w * (1.f / 4096.f);
            if (angle > upper && mid + 1u < count) {
                first = mid + 1u;
            } else {
                end = mid;
                span = vec2(row.x + row.y * (1.f / 4096.f), upper);
            }
        }
        fraction = span.y > span.x ? clamp((angle - span.x) / (span.y - span.x), 0.f, 1.f) : 0.f;
        return first;
    }

    /**
     * @brief Evaluate a compact IES instruction directly in the packed image buffer.
     * @param block Relocated texture descriptor.
     * @param azimuth Horizontal angle in radians, clipped to the measured range.
     * @param polar Vertical angle in radians, clipped to the measured range.
     * @return Nonnegative normalized intensity before the outer gain and coverage.
     */
    __device__ float PathPhotometry(uint block, float azimuth, float polar) {
        /*
         * Full descriptor extents avoid half precision limits. Axial tables
         * have one data column. Other tables pad their azimuth samples.
         */
        const vec4 descriptor = PathLoadAttribute(block);
        const uint width = uint(descriptor.x);
        const uint rows = uint(descriptor.y) / 2u;
        const uint base = sceneWords[1] + 4u * (block + 3u);
        const bool axial = width == 2u;
        float tx = 0.f;
        float ty;
        const uint ix = axial ? 0u : PathIesInterval(base, 1u, width - 4u, azimuth, tx);
        const uint iy = PathIesInterval(base, width, rows, polar, ty);
        const uint start = (2u * iy + 1u) * width + ix + 1u;

        /*
         * Keep all taps in registers. Each polar cubic has one coarse row
         * and one signed residual row at the same azimuth.
         */
        vec4 taps(0.f);
#pragma unroll 1
        for (uint i = 0; i < (axial ? 1u : 4u); ++i) {
            const vec4 high = PathIesRead(base, start + i);
            const vec4 low = PathIesRead(base, start + width + i);
            const vec4 q = high + low * (1.f / 4096.f);
            const float value = q.x + ty * (q.y + ty * (q.z + ty * q.w));
            taps = vec4(taps.y, taps.z, taps.w, value);
        }
        float result = taps.w;
        if (!axial) {
            const float slope = 0.5f * (taps.z - taps.x);
            const float delta = taps.z - taps.y;
            const float bend = 0.5f * (taps.w - taps.y) + slope - 2.f * delta;
            result = taps.y + tx * (slope + tx * (delta - slope + (tx - 1.f) * bend));
        }
        return fmaxf(result, 0.f) * (1.f / 2048.f);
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

    /**
     * @brief Stratify the first two scattering intervals in one path.
     * @param index Count of previous positive-length scattering intervals.
     * @param pixelSeed Key shared by all samples at this pixel.
     * @param sample Absolute path sample index.
     * @param rng Advanced only for the third and subsequent intervals.
     * @return One coordinate in [0,1) for the RGB mixture.
     */
    __device__ float PathFlightCoordinate(uint index, uint pixelSeed, uint sample, uint& rng) {
        if (index >= 2u) {
            return PathRandom(rng);
        }
        const uint key  = PathPermute(pixelSeed ^ (index ? 0xa24baed5u : 0x632be59bu));
        const uint bits = __brev(index ? PathPascal(sample) : sample);
        return float((bits ^ key) >> 8u) * 0x1p-24f;
    }

    /**
     * @brief Place all three exponential tails in one contiguous escape interval.
     * @param medium Homogeneous coefficients at the start of the interval.
     * @param start First accepted ray distance.
     * @param end Exclusive distance to the next surface or clip plane.
     * @param variate One coordinate for both channel selection and distance.
     * @param full Full interval survival, also used for analytic source integration.
     * @param flux In-out spectral throughput including the mixture density ratio.
     * @return Absolute collision distance, or end for a surviving path.
     */
    __device__ float PathFreeFlight(
        const PathMedium& medium, float start, float end, float variate, vec3 full, vec3& flux) {
        const float extent = end - start;
        const vec3  mass   = 1.f - full;
        float       u      = 3.f * variate;
        uint        channel = 0u;
        if (u >= mass.x) {
            u -= mass.x;
            channel = 1u;
            if (u >= mass.y) {
                u -= mass.y;
                channel = 2u;
            }
        }
        const bool scatter = channel < 2u || u < mass.z;
        float      distance = end;
        vec3       tr = full;
        if (scatter) {
            /*
             * Both inversion and adding a large origin distance can round
             * onto the endpoint. Keep the already selected event inside.
             */
            const float d = fminf(-logf(1.f - u) / medium.extinction_[channel], extent);
            distance = fminf(start + d, nextafterf(end, 0.f));
            tr = PathTransmittance(medium.extinction_, d);
        }
        const vec3  density = scatter ? tr * medium.extinction_ : tr;
        const float pdf     = dot(density, vec3(1.f / 3.f));
        flux *= pdf > 0.f ? (scatter ? tr * medium.scattering_ : tr) / pdf : vec3(0.f);
        return distance;
    }

    /**
     * @brief Integrate one emitted spectral component over a homogeneous interval.
     * @param source Radiance per unit length weighted at the interval entrance.
     * @param sigma Combined medium and glass extinction for this component.
     * @param survival Transmittance across the full interval.
     * @param extent Positive world-space length, or the unbounded ray sentinel.
     * @return Weighted radiance, excluding a divergent unattenuated infinite source.
     */
    __device__ float PathSourceIntegral(float source, float sigma, float survival, float extent) {
        if (source == 0.f) {
            return 0.f;
        }
        if (extent >= kPathRayLimit) {
            return sigma > 0.f ? source / sigma : 0.f;
        }

        /*
         * Expand (1 - exp(-x)) / x around zero, including clear emitters.
         */
        const float x = sigma * extent;
        if (x < 0.01f) {
            const float scale = 1.f - x * (0.5f - x * (1.f / 6.f - x / 24.f));
            return source * (extent * scale);
        }
        return source * (1.f - survival) / sigma;
    }

    /**
     * @brief Integrate the complete interval before deciding where to scatter.
     * @param medium Homogeneous coefficients at the lower ray bound.
     * @param start Absolute distance to the start of this interval.
     * @param end Distance to the next candidate or ray limit.
     * @param absorption Independent glass absorption from the original ray origin.
     * @param flux Throughput including previous null intervals, excluding glass absorption.
     * @param radiance Receives the source contribution on transport rays only.
     * @param transport False for shadows and scenes without scattering or emission.
     * @param emissionOnly Integrate the terminal segment without another free flight.
     * @param flights Persistent ordinal of the next stochastic interval.
     * @param pixelSeed Pixel key for stratified flight dimensions.
     * @param sample Absolute sample number.
     * @param rng Stream for later scattering intervals.
     * @return Absolute collision distance or end if no collision occurs.
     */
    __device__ float PathAdvanceMedium(
        const PathMedium& medium, float start, float end, vec3 absorption, vec3& flux,
        vec3& radiance, bool transport, bool emissionOnly,
        uint& flights, uint pixelSeed, uint sample, uint& rng) {
        if (!(end > start)) {
            return end;
        }
        const float extent = end - start;
        const vec3  full   = PathTransmittance(medium.extinction_, extent);
        if (transport && medium.emitting_layers_) {
            /*
             * Glass is applied to the continuing path at the final hit.
             * Its attenuation to this interval belongs only to this source.
             */
            vec3 source   = flux * medium.emission_;
            vec3 sigma    = medium.extinction_;
            vec3 survival = full;
            if (absorption.x > 0.f || absorption.y > 0.f || absorption.z > 0.f) {
                source *= PathTransmittance(absorption, start);
                sigma += absorption;
                survival = PathTransmittance(sigma, extent);
            }
            radiance += vec3(PathSourceIntegral(source.x, sigma.x, survival.x, extent),
                             PathSourceIntegral(source.y, sigma.y, survival.y, extent),
                             PathSourceIntegral(source.z, sigma.z, survival.z, extent));
        }
        const vec3 s = medium.scattering_;
        if (transport && !emissionOnly && (s.x > 0.f || s.y > 0.f || s.z > 0.f)) {
            const float u = PathFlightCoordinate(flights++, pixelSeed, sample, rng);
            return PathFreeFlight(medium, start, end, u, full, flux);
        }
        flux *= full;
        return end;
    }

    /**
     * @brief Recover exact texture coordinates without changing edge ownership.
     * @param ray Camera ray with its original clipping interval.
     * @param hit Biased visibility result, retained when reprojection misses.
     */
    __device__ void RefineFilmHit(TraceRay& ray, TraceHit& hit) {
        const PathView view   = PathLoadView();
        const vec3     offset =
            PathXyz(view.rightOrtho) * mix(view.bounds.x, view.bounds.y, edgeSample.x) +
            PathXyz(view.up) * mix(view.bounds.w, view.bounds.z, edgeSample.y);
        const TraceRay exact{vec4(PathXyz(view.eyeNear) + offset, ray.origin.w), ray.direction};
        TraceHit       refined{ray.direction.w, 0.f, 0.f, kPathMiss};
        const uint     id = hit.primitiveIndex;
        if (TraceTriangle(exact, primitives[id], id, refined)) {
            ray = exact;
            hit = refined;
        }
    }

    /**
     * @brief Classify a directional shadow on the open side of a draw slab.
     * @param ray Visibility interval in world space.
     * @param slab Receiver geometric normal and base row of the optional draw table.
     * @param draw Draw index of the candidate edge.
     * @return True when the projected upper edge belongs to the adjacent footprint.
     */
    __device__ bool PathOpenShadowEdge(const TraceRay& ray, vec4 slab, uint draw) {
        const uint first = uint(PathLoadAttribute(uint(slab.w) + draw).y);
        if (!first) {
            return false;
        }
        const vec3 upper     = PathXyz(PathLoadAttribute(first + 1u));
        const vec3 origin    = PathXyz(ray.origin);
        const vec3 direction = PathXyz(ray.direction);
        if (!(direction.x == 0.f && origin.x == upper.x) &&
            !(direction.y == 0.f && origin.y == upper.y) &&
            !(direction.z == 0.f && origin.z == upper.z)) {
            return false;
        }

        /*
         * Apply the Ray Tracing Gems offset solely to the slab classifier.
         * The real origin, pending volume segment and light endpoint stay put.
         */
        const vec3 lower = PathXyz(PathLoadAttribute(first));
        const vec3 ng    = PathXyz(slab);
        const vec3 side  = dot(ng, direction) < 0.f ? -ng : ng;
        for (uint axis = 0; axis < 3u; ++axis) {
            const float p = origin[axis];
            const float n = side[axis];
            const int steps = int(256.f * n);
            const uint bits = __float_as_uint(p) + uint(p < 0.f ? -steps : steps);
            const float shifted = fabsf(p) < 0.03125f ? p + n / 65536.f : __uint_as_float(bits);
            if ((direction[axis] > 0.f && shifted < lower[axis]) ||
                (direction[axis] < 0.f && shifted > upper[axis])) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Skip accepted null boundaries and rejected edges by one representable step.
     * @param start Current lower bound of the traversal.
     * @param distance Candidate distance, which may be either sign of zero.
     * @return Strictly larger lower bound even on hardware that flushes subnormals.
     */
    __device__ float PathNextBoundary(float start, float distance) {
        const uint bits = __float_as_uint(max(start, distance)) & 0x7fffffffu;
        return __uint_as_float(max(bits + 1u, 0x00800000u));
    }

    /**
     * @brief Traverse null boundaries without spending a scattering bounce.
     * @param pathRay Receives the refined primary origin, preserving the original interval.
     * @param rng Path random state shared with stochastic opacity.
     * @param rayFlags Incoming event bits and transparent crossing count.
     * @param medium Active coefficients, copied for visibility queries.
     * @param flux Path or shadow weight after transport to the returned point.
     * @param transport Enable volume sources and free flights, never on shadows.
     * @param emissionOnly Follow transparent crossings without sampling a volume vertex.
     * @param absorption Independent attenuation of the surrounding glass.
     * @param radiance Receives the integrated volume source along this ray.
     * @param flights Path-wide interval index, independent of the current medium.
     * @param pixelSeed Key for the two stratified flight dimensions.
     * @param sample Absolute path sample number.
     * @param slab Receiver normal and table base for axis-parallel sunlight, zero otherwise.
     * @return Surface, interior collision or miss with distance from the ray origin.
     */
    __device__ TraceHit PathIntersect(
        TraceRay& pathRay, uint& rng, uint& rayFlags, PathMedium& medium, vec3& flux,
        bool transport, bool emissionOnly, vec3 absorption, vec3& radiance,
        uint& flights, uint pixelSeed, uint sample, vec4 slab) {
        TraceRay ray = pathRay;
        while (ray.origin.w < ray.direction.w) {
            /*
             * Only extend the geometric query inside an emitting shell.
             * A true miss leaves no closing boundary and must not integrate
             * a spurious source all the way to the far plane.
             */
            const bool seekExit = transport && medium.emitting_layers_ != 0u;
            TraceRay   query    = ray;
            if (seekExit) {
                query.direction.w = kPathRayLimit;
            }
            TraceHit hit = QueryClosest(query, dispatch.tile.w, nodes, primitives);
            if (edgeSample.x >= 0.f) {
                if (hit.primitiveIndex != kPathMiss) {
                    RefineFilmHit(ray, hit);
                    pathRay.origin = ray.origin;
                }
                edgeSample.x = -1.f;
            }
            if (seekExit) {
                if (hit.primitiveIndex == kPathMiss) {
                    return TraceHit{ray.direction.w, 0.f, 0.f, kPathMiss};
                }

                /*
                 * A farther hit validates the clipped interval. Its interior
                 * still participates in free flight up to the original limit.
                 */
                if (hit.distance >= ray.direction.w) {
                    hit = TraceHit{ray.direction.w, 0.f, 0.f, kPathMiss};
                }
            }
            if (medium.layers_ || seekExit) {
                const float end = hit.primitiveIndex == kPathMiss ? ray.direction.w : hit.distance;
                const float d = PathAdvanceMedium(
                    medium, ray.origin.w, end, absorption, flux, radiance,
                    transport, emissionOnly, flights, pixelSeed, sample, rng);
                if (d < end) {
                    return TraceHit{d, 0.f, 0.f, kPathVolume};
                }
            }
            if (hit.primitiveIndex == kPathMiss) {
                return hit;
            }
            const PathFace face = PathLoadFace(hit.primitiveIndex);
            if (slab.w > 0.f && min(min(hit.u, hit.v), 1.f - hit.u - hit.v) <= 1e-6f &&
                PathOpenShadowEdge(ray, slab, face.verticesAndMaterial.w)) {
                ray.origin.w = PathNextBoundary(ray.origin.w, hit.distance);
                continue;
            }
            PathMaterial material = PathLoadMaterial(face.verticesAndMaterial.w);
            uint         flags    = uint(material.coverageFlagsModel.z);
            uint         side     = flags & 3u;
            bool         front =
                dot(PathXyz(ray.direction), PathXyz(PathBitsToFloat(face.geometricBits))) < 0;
            if (material.transmissionIorThin.z == -2.f) {
                const vec3  attenuation = PathXyz(material.absorption);
                const vec3  scatter     = PathXyz(material.specularMetalness);
                const float strength    = dot(scatter, vec3(1.f / 3.f));
                const float moment      = strength * material.specularMetalness.w;
                const bool  nonempty    = dot(attenuation, vec3(1.f)) > 0.f;
                const bool  scattering  = transport && dot(scatter, vec3(1.f)) > 0.f;
                const vec3 source(
                    PathXy(material.coverageFlagsModel), material.transmissionIorThin.w);
                const bool emitting = transport &&
                                      (source.x != 0.f || source.y != 0.f || source.z != 0.f);
                if (front) {
                    medium.layers_ += uint(nonempty);
                    medium.extinction_ += attenuation;
                    if (scattering) {
                        ++medium.scattering_layers_;
                        medium.material_xor_ ^= face.verticesAndMaterial.w;
                        medium.scattering_ += scatter;
                        medium.moment_ += moment;
                    }
                    if (emitting) {
                        ++medium.emitting_layers_;
                        medium.emission_ += source;
                    }
                } else if ((scattering || emitting) && !medium.layers_ &&
                           !medium.emitting_layers_ && hit.distance > 0.f) {
                    /*
                     * An unmatched first exit reveals a camera inside the shell.
                     * A collision keeps the inferred medium for both outgoing rays.
                     */
                    const PathMedium inside{
                        attenuation, scatter, moment, uint(nonempty), uint(scattering),
                        scattering ? face.verticesAndMaterial.w : 0u, source, uint(emitting)};
                    const float d = PathAdvanceMedium(
                        inside, 0.f, hit.distance, absorption, flux, radiance,
                        true, emissionOnly, flights, pixelSeed, sample, rng);
                    if (d < hit.distance) {
                        medium = inside;
                        return TraceHit{d, 0.f, 0.f, kPathVolume};
                    }
                } else {
                    /*
                     * Signed sources may cancel inside an overlap. Remove
                     * exactly one contribution and clear only on the last exit.
                     */
                    if (emitting && medium.emitting_layers_) {
                        --medium.emitting_layers_;
                        medium.emission_ =
                            medium.emitting_layers_ ? medium.emission_ - source : vec3(0.f);
                    }
                    if (nonempty) {
                        const vec3 missing = PathMax(attenuation - medium.extinction_, 0.f);
                        flux *= PathTransmittance(missing, hit.distance);
                    }
                    if (nonempty && medium.layers_ <= 1u) {
                        medium.extinction_       = vec3(0.f);
                        medium.scattering_       = vec3(0.f);
                        medium.moment_           = 0.f;
                        medium.layers_           = 0u;
                        medium.scattering_layers_ = 0u;
                        medium.material_xor_     = 0u;
                    } else if (nonempty) {
                        --medium.layers_;
                        medium.extinction_ = PathMax(medium.extinction_ - attenuation, 0.f);
                        if (scattering && medium.scattering_layers_ > 0u) {
                            --medium.scattering_layers_;
                            medium.material_xor_ ^= face.verticesAndMaterial.w;
                            if (medium.scattering_layers_ == 0u) {
                                medium.scattering_   = vec3(0.f);
                                medium.moment_       = 0.f;
                                medium.material_xor_ = 0u;
                            } else {
                                /*
                                 * Reject a partial overlap index before the
                                 * next event can read an unowned material.
                                 */
                                const uint limit = uint(material.transmissionIorThin.y);
                                if (medium.scattering_layers_ == 1u && medium.material_xor_ >= limit) {
                                    medium.material_xor_ = ~0u;
                                }
                                medium.scattering_ = PathMax(medium.scattering_ - scatter, 0.f);
                                medium.moment_ -= moment;
                            }
                        }
                    }
                }
            } else if ((side != 0 || front) && (side != 1 || !front)) {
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
                /*
                 * Saturate alpha skips before they can carry into portal depth.
                 */
                if ((rayFlags & kPathTransparentMask) != kPathTransparentMask) {
                    rayFlags += kPathTransparentStep;
                }
            }
            ray.origin.w = PathNextBoundary(ray.origin.w, hit.distance);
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
        uint primitive;
    };

    /**
     * @brief Pack a world-space normal into two exact twelve-bit codes.
     * @param normal Unnormalized material vector.
     * @return Octahedral coordinates, or -2 for a linked zero vector.
     */
    __device__ float PathEncodeAxis(vec3 normal) {
        const vec3 magnitude = PathAbs(normal);
        const float peak = fmaxf(magnitude.x, fmaxf(magnitude.y, magnitude.z));
        if (!(peak > 0.f) || !PathIsFinite(peak)) {
            return -2.f;
        }
        normal /= peak;
        const vec3 weights = PathAbs(normal);
        normal /= weights.x + weights.y + weights.z;
        const float x = normal.z < 0.f ? (normal.x < 0.f ? -1.f : 1.f) * (1.f - fabsf(normal.y)) : normal.x;
        const float y = normal.z < 0.f ? (normal.y < 0.f ? -1.f : 1.f) * (1.f - fabsf(normal.x)) : normal.y;
        return (roundf(x * 2047.f) + 2047.f) + 4096.f * (roundf(y * 2047.f) + 2047.f);
    }

    /**
     * @brief Recover the oriented unit hemisphere of an explicit direction.
     * @param code Nonnegative packed projection.
     * @return Normalized world-space direction.
     */
    __device__ vec3 PathDecodeAxis(uint code) {
        const float x = (float(code & 4095u) - 2047.f) / 2047.f;
        const float y = (float(code >> 12u) - 2047.f) / 2047.f;
        const float z = 1.f - fabsf(x) - fabsf(y);
        const float fold = fmaxf(0.f, -z);
        return normalize(vec3(x + (x < 0.f ? fold : -fold), y + (y < 0.f ? fold : -fold), z));
    }

    /**
     * @brief Resolve a global triangle to its object instance across draw groups.
     * @param owners Base attribute row of the placement table.
     * @param triangle Index in the original triangle stream.
     * @return Exact identifier of the first draw in this placement.
     */
    __device__ float PathProbeObject(uint owners, uint triangle) {
        const uint draw = PathLoadFace(triangle).verticesAndMaterial.w;
        return PathLoadAttribute(owners + draw).x;
    }

    /**
     * @brief Walk the threaded BVH without evaluating the crossed material.
     * @tparam FirstBlocker Stop at the first eligible triangle for ambient visibility.
     * @param ray Probe in the same world coordinates as the frozen scene.
     * @param source Excluded primitive, or the miss sentinel for a custom ray origin.
     * @param owners Attribute row containing the first object identifier.
     * @param object Receiver instance identifier, or -1 for global visibility.
     * @return A blocker or the closest acceptable crossing, depending on the query.
     */
    template <bool FirstBlocker>
    __device__ TraceHit PathProbe(TraceRay ray, uint source, uint owners, float object) {
        const TraceFloat3 inverse = 1.f / TraceXyz(ray.direction);
        TraceHit hit{ray.direction.w, 0.f, 0.f, kPathMiss};
        for (uint cursor = 0; cursor < dispatch.tile.w;) {
            const TraceNode node = nodes[cursor++];
            if (!IntersectsBounds(node, ray, inverse, hit.distance)) {
                cursor = __float_as_uint(node.low.w);
                continue;
            }
            const uint id = __float_as_uint(node.high.w);
            if (id == kPathMiss || id == source) {
                continue;
            }
            if (object >= 0.f && PathProbeObject(owners, id) != object) {
                continue;
            }
            if (TraceTriangle(ray, primitives[id], id, hit) && FirstBlocker) {
                break;
            }
        }
        return hit;
    }

    /**
     * @brief Compare all three authored coordinates without a geometric tolerance.
     * @param a First position or direction.
     * @param b Second position or direction.
     * @return True only for an exact match.
     */
    __device__ static bool PathSameVector(vec3 a, vec3 b) {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    }

    /**
     * @brief Cast a material ray, preserving the parameterization of its direction.
     * @param geometry Original receiver frame and primitive.
     * @param origin Evaluated position socket.
     * @param direction Evaluated direction socket.
     * @param distance Positive inclusive parameter limit.
     * @param local Search the entire placement, including its other material groups.
     * @return Nearest eligible crossing with barycentric weights or a miss.
     */
    __device__ TraceHit PathCast(const PathGeometry& geometry, vec3 origin, vec3 direction,
                                 float distance, bool local) {
        if (!dispatch.tile.w || PathSameVector(direction, vec3(0.f)) ||
            !PathIsFinite(origin.x) || !PathIsFinite(origin.y) || !PathIsFinite(origin.z) ||
            !PathIsFinite(direction.x) || !PathIsFinite(direction.y) ||
            !PathIsFinite(direction.z)) {
            return TraceHit{distance, 0.f, 0.f, kPathMiss};
        }

        /*
         * The triangle predicate has an open far end. Widen it by one
         * representable step and retain the first hit on a distance tie.
         * A moved origin may intersect the original triangle at any depth.
         */
        const float end = nextafterf(distance, __uint_as_float(0x7f800000u));
        const TraceRay ray{vec4(origin, 0.f), vec4(direction, end)};
        const bool same = PathSameVector(origin, geometry.position);
        const uint source = same ? geometry.primitive : kPathMiss;
        const uint owners = local ? uint(PathReadVector(sceneWords[0] + 68u).w) : 0u;
        const float object = local ? PathProbeObject(owners, geometry.primitive) : -1.f;
        return PathProbe<false>(ray, source, owners, object);
    }

    /**
     * @brief Interpolate an unflipped smooth target normal for material rays.
     * @param face Captured triangle with its original vertex indices.
     * @param hit Crossing carrying the barycentric coordinates.
     * @return Normalized vertex sum, falling back to the triangle plane.
     */
    __device__ vec3 PathProbeNormal(const PathFace& face, TraceHit hit) {
        const uvec3 ids = PathXyz(face.verticesAndMaterial);
        const vec3 weights = PathBarycentric(hit);
        const vec3 n = PathXyz(PathLoadAttribute(ids.x)) * weights.x +
                       PathXyz(PathLoadAttribute(ids.y)) * weights.y +
                       PathXyz(PathLoadAttribute(ids.z)) * weights.z;
        const float norm2 = dot(n, n);
        return norm2 > 0.f && PathIsFinite(norm2) ? n * rsqrtf(norm2)
                                                 : PathXyz(PathBitsToFloat(face.geometricBits));
    }

    /**
     * @brief Orient a raycast normal against its query direction.
     * @param hit Closest eligible intersection.
     * @param direction Authored ray vector.
     * @return Unit vector with the same orientation as the incident side.
     */
    __device__ vec3 PathCastNormal(TraceHit hit, vec3 direction) {
        const PathFace face = PathLoadFace(hit.primitiveIndex);
        const vec3 plane = PathXyz(PathBitsToFloat(face.geometricBits));
        const vec3 normal = PathProbeNormal(face, hit);
        return dot(direction, plane) > 0.f ? -normal : normal;
    }

    /**
     * @brief Collect distinct local intersections on a sphere chord.
     * @param ray Full chord, including the source triangle and both endpoints.
     * @param table First placement attribute.
     * @param owner Identifier shared by all draw groups in this placement.
     * @param random Reservoir stream independent of surface sampling.
     * @param kept Fixed-size random subset of the intersections.
     * @return Total crossings before reservoir selection.
     */
    __device__ uint BevelHits(const TraceRay& ray, uint table, float owner,
                              uint& random, TraceHit (&kept)[4]) {
        const TraceFloat3 inverse = 1.f / TraceXyz(ray.direction);
        const float upper = nextafterf(ray.direction.w, kPathRayLimit);
        uint total = 0u;
        for (uint nodeIndex = 0u; nodeIndex < dispatch.tile.w;) {
            const TraceNode node = nodes[nodeIndex++];
            if (!IntersectsBounds(node, ray, inverse, ray.direction.w)) {
                nodeIndex = __float_as_uint(node.low.w);
                continue;
            }
            const uint index = __float_as_uint(node.high.w);
            if (index == kPathMiss || PathProbeObject(table, index) != owner) {
                continue;
            }
            TraceHit hit{upper, 0.f, 0.f, kPathMiss};
            if (!TraceTriangle(ray, primitives[index], index, hit)) {
                continue;
            }

            /*
             * Unroll both fixed scans so the reservoir can remain in registers.
             * A shared triangle edge must contribute only one crossing.
             */
            bool duplicate = false;
#pragma unroll
            for (uint j = 0u; j < 4u; ++j) {
                duplicate |= j < total && kept[j].distance == hit.distance;
            }
            if (duplicate) {
                continue;
            }
            uint chosen = total++;
            if (chosen >= 4u) {
                random = random * 1664525u + 1013904223u;
                chosen = random % total;
            }
#pragma unroll
            for (uint j = 0u; j < 4u; ++j) {
                if (j == chosen) {
                    kept[j] = hit;
                }
            }
        }
        return total;
    }

    /**
     * @brief Invert the integrated planar density 20 x (1 - x)^3.
     * @param quantile Unit sample from the second procedural dimension.
     * @return Normalized distance from the disk center.
     */
    __device__ static float BevelQuantile(float quantile) {
        float x = 0.25f;
#pragma unroll 1
        for (int step = 0; step != 10; ++step) {
            const float residual = x * x * (10.f + x * (-20.f + x * (15.f - 4.f * x))) - quantile;
            const float tail = 1.f - x;
            const float derivative = 20.f * x * tail * tail * tail;
            if (fabsf(residual) < 1e-6f || !(derivative > 0.f)) {
                break;
            }
            x = __saturatef(x - residual / derivative);
        }
        return x;
    }

    /**
     * @brief Integrate the local surface normal over a sphere with cubic falloff.
     * @param frame Original receiver geometry before BSDF normal evaluation.
     * @param front Side of the receiver, independent of the projection axis.
     * @param radius Support of the smoothing kernel in world units.
     * @param count Number of independent chord probes.
     * @return Oriented unit estimate or the receiver's original shading normal.
     */
    __device__ vec3 PathBevel(const PathGeometry& frame, bool front, float radius, uint count) {
        const float square = radius * radius;
        if (!bevelAllowed || !(radius > 0.f) || !(square > 0.f) || !PathIsFinite(square) ||
            count == 0u || dispatch.tile.w == 0u || frame.primitive == kPathMiss ||
            !(dot(frame.face, frame.face) > 0.f)) {
            return frame.normal;
        }
        const uint table = uint(PathReadVector(sceneWords[0] + 68u).w);
        if (table == 0u) {
            return frame.normal;
        }
        const float owner = PathProbeObject(table, frame.primitive);
        const vec3 n = frame.face;
        const vec3 ref = n.x == n.y && n.y == n.z ? vec3(-1, 1, 1) : vec3(1);
        const vec3 t = normalize(cross(ref, n));
        const vec3 b = cross(n, t);
        const uint shiftU = PathPermute(occlusionSequence.x ^ 0x64c6a40eu);
        const uint shiftV = PathPermute(occlusionSequence.x ^ 0xd1b54a35u);
        const uint start = occlusionSequence.y * count;
        uint random = PathPermute(occlusionSequence.x ^ occlusionSequence.y ^ 0x92d68ca2u);
        vec3 sum(0.f);
#pragma unroll 1
        for (uint branch = 0; branch < count; ++branch) {
            const uint index = start + branch;
            const float u = float(__brev(index * 0x9e3779b9u + shiftU) >> 8u) * 0x1p-24f;
            const float v = float(__brev(PathPascal(index) + shiftV) >> 8u) * 0x1p-24f;
            const uint axis = u < 0.5f ? 0u : (u < 0.75f ? 1u : 2u);
            const vec3 pole = axis == 0u ? n : (axis == 1u ? t : b);
            const float angle = (axis ? 4.f * u - float(axis + 1u) : 2.f * u) * (2.f * kPathPi);
            const float disk = radius * BevelQuantile(v);
            const float height = sqrtf(fmaxf(square - disk * disk, 0.f));
            if (!(height > 0.f) || !(radius > disk)) {
                continue;
            }
            const vec3 lateral = (axis == 1u ? n : t) * (disk * cosf(angle)) +
                                 (axis == 2u ? n : b) * (disk * sinf(angle));
            const vec3 origin = frame.position + pole * height + lateral;
            const TraceRay chord{vec4(origin, 0.f), vec4(-pole, 2.f * height)};
            TraceHit hits[4];
            const uint population = BevelHits(chord, table, owner, random, hits);
            const float multiplicity = fmaxf(1.f, float(population) * 0.25f);
#pragma unroll
            for (uint j = 0; j < 4u; ++j) {
                if (j >= population) {
                    break;
                }
                const TraceHit hit = hits[j];
                const vec3 delta = origin - pole * hit.distance - frame.position;
                const float r = sqrtf(dot(delta, delta));
                if (!(r < radius)) {
                    continue;
                }

                /*
                 * The power heuristic cancels one axis density. The two
                 * radial densities differ only in the cube of their tails.
                 */
                const PathFace face = PathLoadFace(hit.primitiveIndex);
                const vec3 plane = PathXyz(PathBitsToFloat(face.geometricBits));
                const vec3 pdf(0.5f * dot(n, plane), 0.25f * dot(t, plane), 0.25f * dot(b, plane));
                const float power = dot(pdf, pdf);
                if (!(power > 0.f)) {
                    continue;
                }
                const float ratio = (radius - r) / (radius - disk);
                const float mis = fabsf(pdf[axis]) / power;
                sum += PathProbeNormal(face, hit) * (multiplicity * mis * (ratio * ratio * ratio));
            }
        }
        const float norm2 = dot(sum, sum);
        return norm2 > 0.f && PathIsFinite(norm2) ? (front ? sum : -sum) * rsqrtf(norm2)
                                                 : frame.normal;
    }

    /**
     * @brief Integrate the visible fraction of a cosine-weighted hemisphere.
     * @param geometry World-space hit before any lobe-specific perturbation.
     * @param distance Exclusive probe length in scene units.
     * @param settings Low eight bits hold the sample count, then Inside and Only Local.
     * @param packed Explicit axis, -1 for the surface normal or -2 for zero.
     * @return Fraction of visible directions without consuming transport variates.
     */
    __device__ float PathOcclusion(
        const PathGeometry& geometry, float distance, uint settings, float packed) {
        const uint count = settings & 255u;
        if (!count || !(distance > 0.f) || packed == -2.f || !dispatch.tile.w) {
            return 1.f;
        }
        const vec3 axis = packed < 0.f ? geometry.normal : PathDecodeAxis(uint(packed));
        if (!(dot(axis, axis) > 0.f)) {
            return 1.f;
        }
        const vec3 n = (settings & 256u) ? -axis : axis;
        const vec3 reference = n.x == n.y && n.y == n.z ? vec3(-1, 1, 1) : vec3(1);
        const vec3 tangent = normalize(cross(reference, n));
        const vec3 bitangent = cross(n, tangent);

        /*
         * Row 17 of the view stores the owner table after film and volume
         * controls. Several material groups may resolve to a single instance.
         */
        uint owners = 0u;
        float object = -1.f;
        if (settings & 512u) {
            owners = uint(PathReadVector(sceneWords[0] + 68u).w);
            object = PathProbeObject(owners, geometry.primitive);
        }
        const uint shiftX = PathPermute(occlusionSequence.x ^ 0x94d32ad1u);
        const uint shiftY = PathPermute(occlusionSequence.x ^ 0xe41c6a07u);
        const uint first = occlusionSequence.y * count;
        /*
         * A reconstructed point may lie just behind the other triangle
         * of its own plane. Cap the guard relative to the requested radius.
         */
        const vec3 extent = PathAbs(geometry.position);
        const float scale = fmaxf(fmaxf(extent.x, extent.y), fmaxf(extent.z, distance));
        const float lower = fminf(distance * 0x1p-14f, scale * 0x1p-21f);
        uint visible = 0u;
        for (uint i = 0; i < count; ++i) {
            /*
             * Convert the signed square to concentric rings. The center has
             * zero radius and never needs a division by its major axis.
             */
            const uint index = first + i;
            const float x = float(__brev(index * 0x9e3779b9u + shiftX) >> 8u) * 0x1p-23f - 1.f;
            const float y = float(__brev(PathPascal(index) + shiftY) >> 8u) * 0x1p-23f - 1.f;
            const bool horizontal = fabsf(x) >= fabsf(y);
            const float radius = horizontal ? x : y;
            const float ratio = radius == 0.f ? 0.f : (horizontal ? y : x) / radius;
            const float phi = (horizontal ? ratio : 2.f - ratio) * (kPathPi * 0.25f);
            const vec2 disk(radius * cosf(phi), radius * sinf(phi));
            const vec3 direction = tangent * disk.x + bitangent * disk.y +
                                   n * sqrtf(fmaxf(0.f, 1.f - dot(disk, disk)));
            const TraceRay ray{vec4(geometry.position, lower), vec4(direction, distance)};
            const TraceHit blocker = PathProbe<true>(ray, geometry.primitive, owners, object);
            visible += blocker.primitiveIndex == kPathMiss;
        }
        return float(visible) / float(count);
    }

    /**
     * @brief One register file for all material evaluations at a path vertex.
     * @details A joined program pins its outputs until the final scattering estimate.
     * Independent programs instead recycle this space for each invocation.
     */
    using PathRegisters = float[16];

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
     * @param ids Triangle vertex indices for mapped channels and weights.
     * @param barycentrics Interpolation weights for the accepted hit.
     * @param lane Per-hit workspace, retaining every live output for a joined program.
     * @return Last scalar or terminal RGB for an independent expression. Joined callers
     *         obtain their results from the register file instead.
     */
    __device__ vec3 PathMaterialValue(
        uint                pc,
        uint                count,
        float               distance,
        float               angle,
        bool                entering,
        uvec4               events,
        vec4                camera,
        const PathGeometry& geometry,
        uvec3               ids,
        vec3                barycentrics,
        PathRegisters&      lane) {
        float out = 0;

        /*
         * Positive descriptor indices fit exactly in a float. Tag the high
         * bit for program UVs and keep their coordinates alongside the key.
         */
        uint lastBlock = 0u;
        vec2 lastUv(0.f);
        vec4 texel(0.0f);

        /*
         * A material can read several scalar sockets of the same query.
         * Retain the staged vectors and most recent result for this invocation.
         * No register is consumed until the final scalar row is executed.
         */
        vec3 castOrigin(0.f);
        vec3 castDirection(0.f);
        vec3 castNormal(0.f);
        float castLimit = 0.f;
        bool castLocal = false;
        TraceHit castHit{0.f, 0.f, 0.f, kPathMiss};
        uint bevelTag = 0u;
        float bevelRadius = 0.f;
        vec3 bevelNormal(0.f);
        for (uint step = 0; step < count && step < 512u; ++step) {
            const vec4 ins = PathLoadAttribute(pc + step);
            const uint mode = uint(ins.x);
            const uint op = mode & 63u;
            const float lhs = (mode & 64u) ? lane[uint(ins.y)] : ins.y;
            const float rhs = (mode & 128u) ? lane[uint(ins.z)] : ins.z;
            const float third = (mode & 256u) ? lane[uint(ins.w)] : ins.w;
            if (op == 0u) {
                out = PathEncodeAxis(vec3(lhs, rhs, third));
            } else if (op <= 3u) {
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
                case 52u: {
                    if (mode & 512u) {
                        const vec3 staged(lhs, rhs, third);
                        const bool origin = (mode >> 10u) == 0u;
                        if (!PathSameVector(origin ? castOrigin : castDirection, staged)) {
                            castLimit = 0.f;
                        }
                        if (origin) {
                            castOrigin = staged;
                        } else {
                            castDirection = staged;
                        }
                        continue;
                    }
                    const uint socket = uint(rhs);
                    out = socket == 2u ? lhs : 0.f;
                    if (!(lhs > 0.f)) {
                        break;
                    }
                    const bool local = third != 0.f;
                    if (lhs != castLimit || local != castLocal) {
                        castHit = PathCast(geometry, castOrigin, castDirection, lhs, local);
                        castLimit = lhs;
                        castLocal = local;
                        castNormal = vec3(0.f);
                    }
                    if (castHit.primitiveIndex == kPathMiss) {
                        break;
                    }
                    if (socket == 0u) {
                        out = 1.f;
                    } else if (socket == 1u) {
                        const uint owners = uint(PathReadVector(sceneWords[0] + 68u).w);
                        out = float(local || PathProbeObject(owners, geometry.primitive) ==
                                             PathProbeObject(owners, castHit.primitiveIndex));
                    } else if (socket == 2u) {
                        out = castHit.distance;
                    } else if (socket < 6u) {
                        if (PathSameVector(castNormal, vec3(0.f))) {
                            castNormal = PathCastNormal(castHit, castDirection);
                        }
                        out = castNormal[socket - 3u];
                    }
                    break;
                }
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

                /*
                 * Gamma zero maps all signed channels to one. A gray RGB triple
                 * has no preferred hue, so skip the division for zero chroma.
                 */
                case 53u: out = rhs == 0.0f ? 1.0f : (lhs > 0.0f ? powf(lhs, rhs) : lhs); break;
                case 54u: {
                    const float peak = fmaxf(lhs, fmaxf(rhs, third));
                    const float span = peak - fminf(lhs, fminf(rhs, third));
                    out = 0.0f;
                    if (span != 0.0f) {
                        const float sector = peak == lhs ? 0.0f : (peak == rhs ? 2.0f : 4.0f);
                        const float delta = peak == lhs ? rhs - third
                                                       : (peak == rhs ? third - lhs : lhs - rhs);
                        out = sector + delta / span;
                    }
                    break;
                }

                /*
                 * The three phase weights preserve HDR chroma and gray levels.
                 */
                case 55u: out = __saturatef(fabsf(lhs - 3.0f) - 1.0f) * rhs + third; break;
                case 56u: out = __saturatef(2.0f - fabsf(lhs - 2.0f)) * rhs + third; break;
                case 57u: out = __saturatef(2.0f - fabsf(lhs - 4.0f)) * rhs + third; break;
                case 46u: return vec3(lhs, rhs, third);
                case 63u: {
                    const uint tag = uint(rhs);
                    if ((mode & 512u) != 0u || (tag & 1024u) == 0u) {
                        out = PathOcclusion(geometry, lhs, tag, third);
                    } else {
                        if (bevelTag != tag || bevelRadius != lhs) {
                            bevelTag = tag;
                            bevelRadius = lhs;
                            bevelNormal = PathBevel(geometry, entering, lhs, tag & 255u);
                        }
                        out = bevelNormal[uint(third)];
                    }
                    break;
                }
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
                case 48u:
                case 58u:
                case 59u:
                case 60u:
                case 61u:
                case 62u: {
                    const uint block = uint(lhs);
                    /*
                     * A tagged red read carries angular operands. Keep it
                     * independent of the previous ordinary image sample.
                     */
                    if (op == 58u && (mode & 512u) != 0u) {
                        out = PathPhotometry(block, rhs, third);
                        break;
                    }
                    const bool fromGraph = op != 48u;
                    const uint key = block | (fromGraph ? 0x80000000u : 0u);
                    if (lastBlock != key || (fromGraph && (lastUv.x != rhs || lastUv.y != third))) {
                        lastUv = vec2(rhs, third);
                        texel = PathBaseMap(block, ids, barycentrics, fromGraph, lastUv);
                        lastBlock = key;
                    }

                    /*
                     * Both UV operands were read before the fetch. The allocator can
                     * therefore reuse either source lane for the four-channel result.
                     * A joined image instruction has no scalar write or clamp.
                     */
                    if (op == 62u) {
                        const uint first = mode >> 10u;
                        lane[first] = texel.x;
                        lane[first + 1u] = texel.y;
                        lane[first + 2u] = texel.z;
                        lane[first + 3u] = texel.w;
                        continue;
                    }
                    const uint channel = fromGraph ? op - 58u : uint(rhs);
                    out = channel < 2u ? (channel == 0u ? texel.x : texel.y)
                                       : (channel == 2u ? texel.z : texel.w);
                    break;
                }
                case 47u: {
                    const uint index = uint(lhs);
                    switch (index) {
                    case 8: out = distance; break;
                    case 9: out = float(events.y + events.z + (events.w & 65535u) +
                                        (events.w >> 16u) + ((events.x & 258u) != 0u)); break;
                    case 10: out = float(events.y); break;
                    case 11: out = float(events.z); break;
                    case 12: out = float((events.x & kPathTransparentMask) >> 9u); break;
                    case 13: out = float(events.w & 65535u); break;
                    case 14: out = float(events.x >> kPathPortalShift); break;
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
     * @param lane Pinned joint outputs or temporary storage for a private expression.
     * @return Linear multiplier for the receiving material channel.
     */
    __device__ vec3 PathViewResponse(uint row, vec3 n, vec3 view, bool front, float range, uvec4 events, vec4 camera,
                                       const PathGeometry& geometry, uvec3 ids, vec3 barycentric,
                                       PathRegisters& lane) {
        const vec4 control = PathLoadAttribute(row);
        if (control.w == 0.0f) {
            return vec3(1.0f);
        }
        const vec4 low = PathLoadAttribute(row + 1u);
        const vec3 high = PathXyz(PathLoadAttribute(row + 2u));
        const bool joined = control.w == -0.375f;
        if (control.w == -0.5f || control.w == -0.25f || joined) {
            float strength = control.z;
            if (joined || control.w == -0.25f) {
                const vec3 channels = joined
                    ? vec3(lane[uint(control.x)], lane[uint(control.y)], lane[uint(control.z)])
                    : PathMaterialValue(row + uint(control.x), uint(control.y), range,
                                        fabsf(dot(n, view)), front, events, camera, geometry,
                                        ids, barycentric, lane);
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

    /**
     * @brief Resolve a single surface with the hit's shared or private material inputs.
     * @param ray Incident ray including its near-plane offset.
     * @param hit Accepted triangle intersection.
     * @param events Path type and scattering depths.
     * @param camera Position in the camera basis and footprint.
     * @param face World normal and vertex indices.
     * @param material Private copy of the surface record.
     * @param lane Register file for this hit, independent of sampled emitters.
     * @return Surface parameters after map and view modulation.
     */
    __device__ PathSurface PathShadeRecord(TraceRay ray, TraceHit hit, uvec4 events, vec4 camera,
                                            const PathFace& face, PathMaterial material,
                                            PathRegisters& lane) {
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
                                    normal, geometric, -PathXyz(ray.direction), hit.primitiveIndex};
        vec3 specular = PathXyz(material.specularMetalness);
        vec4 axis = vec4(0);
        vec4 relief = vec4(0, 0, 0, -1);
        vec4 emission = vec4(0);
        float diffuseWidth = material.transmissionIorThin.x > 0.f ? 0.f : material.absorption.z;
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
            float diffuseSignal = 1.0f;
            if (maps.y < 0.0f) {
                const vec4 factors = PathBaseMap(uint(-maps.y), indices, weights);
                roughnessGain = factors.y;
                secondaryGain = factors.z;
            } else if (maps.y > 0.0f) {
                specular *= PathBaseMap(uint(maps.y), indices, weights).x;
            }
            emission = PathEmission(extra, indices, weights);
            if ((uint(material.coverageFlagsModel.z) & 16u) != 0u) {
                const vec3 view = -PathXyz(ray.direction);
                const float interval = fmaxf(0.0f, hit.distance - ray.origin.w);
                const vec3 color = PathViewResponse(extra + 6u, normal, view, front, interval,
                                                      events, camera, geometry, indices, weights, lane);
                const vec3 glow = PathViewResponse(extra + 9u, normal, view, front, interval,
                                                     events, camera, geometry, indices, weights, lane);
                const vec3 first = PathViewResponse(extra + 12u, normal, view, front, interval,
                                                    events, camera, geometry, indices, weights, lane);
                const vec3 second = PathViewResponse(extra + 15u, normal, view, front, interval,
                                                     events, camera, geometry, indices, weights, lane);
                if (material.coverageFlagsModel.w == float(kPathPortal)) {
                    /*
                     * Portal slots carry signed world vectors. Preserve the
                     * extension index in the fourth absorption component.
                     */
                    specular *= first;
                    material.absorption = vec4(PathXyz(material.absorption) * second,
                                               material.absorption.w);
                } else {
                    roughnessGain *= first.x;
                    diffuseSignal = first.y;
                    secondaryGain *= second.x;
                    /*
                     * A fifth, signed program uses the unmodified hit frame.
                     * It may replace only the normal of this particular lobe.
                     */
                    const float rows = PathLoadAttribute(extra + 8u).w;
                    if (rows > 0.f) {
                        const vec3 result = PathMaterialValue(
                            extra + 18u, uint(rows), interval, fabsf(dot(normal, view)), front,
                            events, camera, geometry, indices, weights, lane);
                        const float length2 = dot(result, result);
                        if (length2 > 0.f && PathIsFinite(length2) &&
                            dot(result, geometric) > 0.f && dot(result, view) > 0.f) {
                            const vec3  next = result * rsqrtf(length2);
                            const float c    = dot(normal, next);
                            if (c < 1.f) {
                                const float variance = (1.f / fmaxf(c * c, 1e-20f) - 1.f) * 0.125f;
                                relief = vec4(normal, __saturatef(variance));
                            }
                            normal = next;
                        }
                    }
                }
                const vec4 base = material.colorRoughness;
                material.colorRoughness = vec4(PathXyz(base) * color, base.w);
                emission = vec4(PathXyz(emission) * glow, emission.w);
            }
            axis = PathMaterialAxis(extra, indices, weights, normal);
            const float model = material.coverageFlagsModel.w;
            const bool glass = (uint(material.coverageFlagsModel.z) & 96u) == 96u;

            /*
             * Diffuse BSDF uses the original scalar gain. Principled keeps
             * that gain on the glossy lobe and reads a separate width only
             * when the hit program or a texture supplies it. Clamp once so
             * an over-range signal can still be attenuated by the map.
             */
            const bool diffuse = model == 1.0f;
            if (diffuse || model == 2.0f) {
                const uint map = uint(PathLoadAttribute(extra + 4u).w);
                const float width = PathLoadAttribute(extra + 5u).w;
                float gain = diffuse ? roughnessGain : (width < 0.f ? diffuseSignal : 1.f);
                if (map) {
                    gain *= PathBaseMap(map, indices, weights).x;
                }
                diffuseWidth = clamp(fabsf(width) * gain, 0.f, 1.f);
            }
            if (!diffuse) {
                const float lower = model >= 6.0f || glass ? 0.0f : 0.015f;
                material.colorRoughness.w =
                    clamp(material.colorRoughness.w * roughnessGain, lower, 1.0f);
            }
            if (glass || model == 6.0f || model == 7.0f) {
                material.transmissionIorThin.y = fmaxf(1e-5f, material.transmissionIorThin.y * secondaryGain);
            } else {
                material.specularMetalness.w = clamp(material.specularMetalness.w * secondaryGain, 0.0f, 1.0f);
            }
        }
        /*
         * Resolve transmission after the metallic map. The reflection
         * branch is conditional on the path having skipped glass.
         */
        if (kPathTransmission && material.transmissionIorThin.x > 0.f) {
            const float metal = material.specularMetalness.w;
            material.transmissionIorThin.x *= 1.f - metal;
            if (metal >= 1.f) {
                material.absorption = vec4(0);
            } else if (metal > 0.f && (uint(material.coverageFlagsModel.z) & 96u) == 64u) {
                material.specularMetalness.w = metal / fmaxf(metal, 1.f - material.transmissionIorThin.x);
            }
        }
        /*
         * Interpolate the view-dependent inverse transform using four
         * read-only attribute rows. Other materials need no extra rows.
         */
        if (material.coverageFlagsModel.w == 11.0f) {
            float x = 31.0f * clamp(dot(normal, -PathXyz(ray.direction)), 0.0f, 1.0f);
            float y = 31.0f * fmaxf(material.colorRoughness.w, 0.001f);
            uint u = min(uint(x), 30u);
            uint v = min(uint(y), 30u);
            uint offset = uint(specular.x) + 32u * v + u;
            vec3 low = mix(PathXyz(PathLoadAttribute(offset)),
                           PathXyz(PathLoadAttribute(offset + 1u)), x - float(u));
            vec3 high = mix(PathXyz(PathLoadAttribute(offset + 32u)),
                            PathXyz(PathLoadAttribute(offset + 33u)), x - float(u));
            specular = mix(low, high, y - float(v));
            if (specular.x < 1e-5f || specular.z < 1e-5f) specular = vec3(0);
            vec4 base = material.colorRoughness;
            material.colorRoughness = vec4(PathXyz(base) * specular.z, base.w);
        } else if (material.coverageFlagsModel.w == 12.0f) {
            float width = fmaxf(0.01f, material.colorRoughness.w);
            specular.x = 1.0f / (width * width);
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
            (material.coverageFlagsModel.w == 10.0f ? 1u : uint(material.coverageFlagsModel.w)),
            material.coverageFlagsModel.w == 10.0f ? 1.0f : 0.0f,
            PathXyz(material.absorption),
            material.transmissionIorThin.x,
            diffuseWidth,
            material.transmissionIorThin.y,
            material.transmissionIorThin.z > 0,
            material.transmissionIorThin.z < 0,
            front,
            vec3(1), vec3(1), vec3(0), emission, uint(material.coverageFlagsModel.z) >> 5u,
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

    /**
     * @brief Identify the transmitting solid component of a Principled surface.
     * @param surface Evaluated hit with texture and SVM gains applied.
     * @return True when the glass layer carries nonzero energy.
     */
    __device__ bool PathHasPrincipledGlass(const PathSurface& surface) {
        return (surface.scattering & 3u) == 2u && surface.transmission > 0.f &&
               !surface.thinWalled;
    }

    /**
     * @brief Convert a two-interface base color into one boundary tint.
     * @param color Linear albedo before the transmission split.
     * @return Bounded color applied once at each interface.
     */
    __device__ vec3 PathGlassTint(vec3 color) {
        const vec3 tint = PathSaturate(color);
        return vec3(sqrtf(tint.x), sqrtf(tint.y), sqrtf(tint.z));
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
        if (PathHasPrincipledGlass(s)) {
            /*
             * The glass interface uses the physical index even when the
             * user scales the opaque dielectric. Its slopes are isotropic.
             */
            s.glassF0 = PathSaturate(s.specular * (a * a));
            if (multi) {
                const bool entering = s.front == (s.ior >= 1.f);
                const float z = sqrtf(fabsf(a));
                const float energy =
                    PathEnergyVolume(entering ? 1056u : 9504u, s.roughness, mu, z);
                const float mean =
                    PathEnergyPlane(entering ? 5152u : 13600u, 16u, s.roughness, z);
                s.glassScale = PathRecovery(PathGlassTint(s.color), energy, mean);
            }
        }
        if (kind == 3u) {
            if (multi) {
                float z = sqrtf(fabsf(a));
                const bool entering = s.front == (s.ior >= 1.f);
                float e = PathEnergyVolume(entering ? 1056u : 9504u, r, mu, z);
                float avg = PathEnergyPlane(entering ? 5152u : 13600u, 16u, r, z);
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

    /**
     * @brief Evaluate the angular energy deficit of the Fujii diffuse lobe.
     * @param cosine Positive projection of a unit direction onto the shading normal.
     * @return Directional deficit before scaling by the roughness coefficient.
     */
    __device__ float PathDiffuseLoss(float cosine) {
        const float c = fminf(cosine, 1.0f);
        const float s = sqrtf((1.0f - c) * (1.0f + c));

        /*
         * Factor the cubic sine difference to remove the pole at grazing incidence.
         */
        const float ratio = c * (1.0f + s * s / (1.0f + s));
        const float g     = s * (acosf(c) - c * s + (2.0f / 3.0f) * (ratio - 1.0f));
        return fmaxf(0.0f, kPathPi * 0.5f - 2.0f / 3.0f - g);
    }

    /**
     * @brief Compute energy-preserving rough diffuse reflectance for the cosine sampler.
     * @param color Nonnegative linear closure weight, possibly above one.
     * @param width Diffuse roughness in the unit interval.
     * @param nv Positive view cosine.
     * @param nl Positive light cosine.
     * @param vl Dot product of the view and light directions.
     * @return Reflectance before multiplying by the cosine density.
     */
    __device__ vec3 PathDiffuseAlbedo(vec3 color, float width, float nv, float nl, float vl) {
        constexpr float peak = 0.5f * kPathPi - 2.0f / 3.0f;
        constexpr float mean = (2.0f * kPathPi - 5.6f) / 3.0f;
        const float     a    = 1.0f / (kPathPi + width * peak);
        const float     b    = width * a;
        const float     t    = vl - nv * nl;
        const float single = kPathPi * (a + b * (t > 0.0f ? t / fmaxf(nv, nl) : t));

        /*
         * Cancel the common factor b from the two directional deficits and
         * their average, avoiding cancellation for nearly smooth surfaces.
         */
        const float loss   = b * (peak - mean);
        const float bounce = b * (1.0f - loss) * PathDiffuseLoss(nv) * PathDiffuseLoss(nl) /
                             (peak - mean);
        const vec3 albedo = PathSaturate(color);
        return color * (vec3(single) + albedo * albedo * bounce / (1.0f - albedo * loss));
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
        const float diffusePdf = nl / kPathPi;
        vec3        diffuseRgb = surface.color;
        if (surface.diffuseWidth >= 1e-5f && surface.metalness < 1.f) {
            diffuseRgb = PathDiffuseAlbedo(
                surface.color, surface.diffuseWidth, nv, nl, dot(view, light));
        }
        if (surface.model != 2) {
            pdf = diffusePdf;
            return diffuseRgb * (diffusePdf * visibility);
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
        vec3 diffuse = visibility * (1.f - surface.metalness) * layer * diffuseRgb / kPathPi;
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

    /*
     * The view selects the direction of the shear except at the pole.
     */
    __device__ vec3 PathFiberTangent(vec3 n, vec3 v) {
        vec3 side = cross(n, v);
        if (dot(side, side) < 1e-12f) {
            side = fabsf(n.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
        }
        return normalize(cross(side, n));
    }

    __device__ vec3 PathSampleReflection(PathSurface surface, vec3 view, vec3 variates, bool& diffuse) {
        float selector  = variates.x;
        float azimuth   = 2 * kPathPi * variates.y;
        float elevation = variates.z;
        vec2  disk      = vec2(cosf(azimuth), sinf(azimuth)) * sqrtf(elevation);
        if (surface.model == 11u || surface.model == 12u) {
            diffuse = true;
            vec3 n = surface.normal;
            vec3 t = PathFiberTangent(n, view);
            vec3 b = cross(n, t);
            vec3 ray;
            if (surface.model == 11u) {
                if (surface.specular.x == 0.0f) return vec3(0);
                float z = sqrtf(1.0f - elevation);
                ray = normalize(t * (disk.x - surface.specular.y * z) + b * disk.y +
                                n * (surface.specular.x * z));
            } else {
                float z = 1.0f - elevation;
                ray = n * z + (t * cosf(azimuth) + b * sinf(azimuth)) * sqrtf(1.0f - z * z);
            }
            return dot(surface.geometric, ray) > 0 ? ray : vec3(0);
        }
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
        /*
         * Isotropic glass remains singular at the roughness floor even
         * if a separate metallic reflection has an anisotropic tangent.
         */
        if (PathHasPrincipledGlass(surface)) {
            return surface.ior > 1.f && surface.roughness > 0.015f;
        }
        if (surface.model >= 6u || (surface.scattering & 3u) == 3u) {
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

    /**
     * @brief Use the physical Fresnel ramp to interpolate tinted glass reflectance.
     * @param surface Hit with original specular tint folded into the true-IOR F0.
     * @param fresnel Scalar dielectric reflectance used for sampling.
     * @param reflected True for the reflective side of the interface.
     * @return RGB response including multiple scattering and the selected Fresnel share.
     */
    __device__ vec3 PathGlassResponse(const PathSurface& surface, float fresnel, bool reflected) {
        const float amplitude = (surface.ior - 1.f) / (surface.ior + 1.f);
        const float f0 = amplitude * amplitude;
        const float ramp = clamp((fresnel - f0) / fmaxf(1.f - f0, 1.e-8f), 0.f, 1.f);
        const vec3 tint = mix(surface.glassF0, vec3(1), ramp);
        return surface.glassScale * (reflected ? tint : (1.f - tint) * PathGlassTint(surface.color));
    }

    __device__ vec3
    PathEvaluateDielectric(PathSurface surface, vec3 view, vec3 outgoing, float& pdf) {
        pdf          = 0;
        vec3  normal = surface.normal;
        float nv     = dot(normal, view);
        float nl     = dot(normal, outgoing);
        const bool glass = (surface.scattering & 3u) == 3u;
        const bool principled = PathHasPrincipledGlass(surface);
        if (nv <= 0 || nl == 0 ||
            (!glass && !principled &&
             (surface.model >= 6u ? nl > 0 : nl * dot(surface.geometric, outgoing) <= 0))) {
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
        if (principled) {
            /*
             * The distribution is expressed in reflected solid angle.
             * Change measures only on transmission. Keep the scalar
             * selection probability out of the tinted energy term.
             */
            const float fresnel = PathFresnel(fabsf(vh), eta, false);
            const float conversion = reflected ? 1.f : 4.f * fabsf(lh * vh) * eta * eta / norm2;
            const vec3 terms = PathGgx(surface.roughness, nv, fabsf(nl), normal, halfVector);
            pdf = terms.z * conversion * (reflected ? fresnel : 1.f - fresnel);
            return PathGlassResponse(surface, fresnel, reflected) *
                   (terms.x * terms.y * fabsf(nl) * conversion);
        }
        if (!glass && surface.model < 6u && (vh <= 0 || (refracted ? lh >= 0 : lh <= 0))) {
            return vec3(0);
        }
        float cosine   = fabsf(nl);
        if (glass || surface.model >= 6u) {
            if (!glass && 1.f-vh*vh>=eta*eta) return vec3(0);
            float scale = reflected ? 0.25f : fabsf(lh * vh) * eta * eta / norm2;
            if (glass) {
                const float reflection = PathFresnel(fabsf(vh),eta,false);
                scale *= reflected ? reflection : 1.f-reflection;
            }
            if (surface.model == 7u || surface.scattering == 15u) {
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
            return surface.color * surface.glossScale * (4.f*scale*ggx.x*ggx.y*cosine);
        }
        vec3  terms    = PathBaseTerms(surface, view, visible, halfVector, nv, cosine);
        float fresnel  = PathFresnel(vh, eta, surface.thinWalled);
        vec3 response = vec3(terms.x * terms.y * cosine);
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
            radianceScale     = 1 / (eta * eta);
        }
        pdf = (1 - fresnel) * terms.z * conversion;
        return (1 - fresnel) * PathDielectricTint(surface) *
               (response * conversion * radianceScale);
    }

    __device__ vec3 PathEvaluate(PathSurface surface, vec3 view, vec3 outgoing, float& pdf) {
        /*
         * Portal energy is carried only by its discrete branch selection.
         */
        if (surface.model == kPathPortal) {
            pdf = 0.f;
            return vec3(0.f);
        }

        /*
         * Diffuse transmission never enters the refraction or absorption path.
         */
        if (surface.model == 11u || surface.model == 12u) {
            pdf = 0.0f;
            vec3 n = surface.normal;
            float nv = dot(view, n);
            float nl = dot(outgoing, n);
            if (nv <= 0 || nl <= 0 || dot(surface.geometric, outgoing) <= 0) return vec3(0);
            if (surface.model == 11u) {
                float a = surface.specular.x;
                if (a == 0.0f) return vec3(0);
                vec3 t = PathFiberTangent(n, view);
                vec3 w = outgoing * a + ((1.0f - a) * n + surface.specular.y * t) * nl;
                float scale = a / dot(w, w);
                pdf = nl * scale * scale / kPathPi;
                return surface.color * pdf;
            }
            vec3 h = normalize(view + outgoing);
            float nh = dot(h, n);
            float vh = fabsf(dot(h, view));
            if (fabsf(nh) >= 0.99999f || vh <= 1e-5f) return vec3(0);
            float inv = 1.0f / (1.0f - nh * nh);
            float q = surface.specular.x;
            float d = expf(-q * nh * nh * inv) * q * inv * inv / kPathPi;
            float g = fminf(1.0f, 2.0f * fmaxf(nh / vh, 1e-5f) * fminf(nl, nv));
            pdf = 0.5f / kPathPi;
            return surface.color * (0.25f * d * g / nv);
        }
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

    __device__ PathScatter PathSampleDielectric(PathSurface surface, vec3 view, vec3 variates, uint& rng) {
        float selector  = variates.x;
        float azimuth   = 2 * kPathPi * variates.y;
        float elevation = variates.z;
        float eta       = PathRelativeIor(surface);
        const bool principled = PathHasPrincipledGlass(surface);
        if (eta == 1 || (surface.model>=6u && fabsf(eta-1.f)<1.e-4f)) {
            if (principled) {
                return PathScatter{-view, PathGlassResponse(surface, 0.f, false), true};
            }
            return PathScatter{-view, PathDielectricTint(surface), true};
        }
        bool rough      = PathRoughDielectric(surface);
        vec3 normal     = surface.normal;
        vec3 halfVector = normal;
        if (rough && (surface.model == 7u || surface.scattering == 15u)) {
            if (surface.scattering == 15u) variates.x = PathRandom(rng);
            halfVector = PathSampleGaussian(normal,view,surface.roughness*surface.roughness,variates);
        } else if (rough) {
            /*
             * The local proposal must match the isotropic glass density,
             * without changing the tangent on the metal reflection.
             */
            if (principled) {
                surface.tangentAxis.w = 0.f;
            }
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
        const float fresnel = PathFresnel(cosine, eta, surface.thinWalled);
        bool reflected = selector < fresnel;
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
        if (principled) {
            /*
             * Continuous events are re-evaluated with the full material.
             * Only a singular direction consumes the sampled weight here.
             */
            if (rough) {
                return PathScatter{outgoing, vec3(1), false};
            }
            const float mass = reflected ? fresnel : 1.f - fresnel;
            const vec3 response = PathGlassResponse(surface, fresnel, reflected);
            return PathScatter{outgoing, mass > 0.f ? response / mass : vec3(0), true};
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

    /**
     * @brief Retain one intersection and its shared results across all proposals.
     * @details The sampled emitter has a separate instance so its evaluation cannot
     * displace the receiver's registers before direct and continuation MIS.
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

        /*
         * A portal proposal can still be selected at the last shaded vertex.
         * Only a hit without other visible leaves defers its denoising guides.
         */
        bool has_portal_;
        bool portal_only_;

        /*
         * The phase root stays live through direct sampling and continuation
         * MIS. A surface hit leaves this field unused.
         */
        vec4 phase_;

        /*
         * Shared results or independent expression scratch for this vertex only.
         */
        PathRegisters registers_;
    };

    /**
     * @brief Resolve a uniform, retained or independent branch weight.
     * @param list Hit-local material inputs and workspace.
     * @param i Branch index relative to the root's first record.
     * @return Graph weight before proposal normalization.
     */
    __device__ float PathBranchWeight(PathBranches& list, uint i) {
        const vec4 code = PathLoadAttribute(list.records + i);
        if (code.w > 0.f) {
            return list.registers_[uint(code.w) - 1u];
        }
        if (code.z == 0.f) {
            return code.x;
        }
        const auto range = fmaxf(0.f, list.hit.distance - list.ray.origin.w);
        return PathMaterialValue(list.records - 6u + uint(code.y), uint(code.z), range,
                                 list.cosine, list.entering, list.events, list.camera, list.geometry,
                                 PathXyz(list.face.verticesAndMaterial), PathBarycentric(list.hit),
                                 list.registers_).x;
    }

    /**
     * @brief Evaluate one selected lobe in the original hit frame.
     * @param list Path vertex and its material register file.
     * @param i Branch index in the compiled list.
     * @return Mapped parameters for this independent BSDF.
     */
    __device__ PathSurface PathBranch(PathBranches& list, uint i) {
        return PathShadeRecord(list.ray, list.hit, list.events, list.camera, list.face,
                               PathLoadMaterial(list.first + i), list.registers_);
    }

    /**
     * @brief Compute the proposal mass used for selection and MIS.
     * @param lobe Fully evaluated surface parameters.
     * @param weight Positive branch multiplier from the material graph.
     * @return Weighted proposal power, zero for a negligible portal.
     */
    __device__ float PathProposalMass(const PathSurface& lobe, float weight) {
        const float mean = (lobe.color.x + lobe.color.y + lobe.color.z) / 3.f;
        if (lobe.model == kPathPortal) {
            const float mass = mean * weight;
            return mass >= 1.e-5f ? mass : 0.f;
        }
        return weight * ((lobe.scattering & 3u) == 2u ? fmaxf(0.05f, mean) : mean);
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
        if (lobe.model == kPathPortal) {
            return vec3(0.f);
        }
        return lobe.color * PathAmbient(view, lobe.model == 5u ? -lobe.normal : lobe.normal) *
               ((1 - lobe.metalness) * (1 - lobe.transmission) / kPathPi);
    }

    /**
     * @brief Run the joint expression once before reducing the surface branches.
     * @param list Receives the frame, retained registers and proposal normalization.
     * @param ray Incoming segment.
     * @param hit Accepted point or sampled emitter endpoint.
     * @param events Light Path state at this specific endpoint.
     * @param view Camera basis and ambient radiance.
     * @param minimumPdf Minimum density for path regularization.
     * @param emitter Skip receiver lighting at a sampled light.
     * @param footprint Projected area control for geometric inputs.
     * @return Reduced emission and surface data for the current vertex.
     */
    __device__ PathSurface PathResolve(PathBranches& list, TraceRay ray, TraceHit hit,
                                       uvec4 events, const PathView& view, float minimumPdf,
                                       bool emitter, float footprint) {
        /*
         * A redirected camera retains its classification but no longer has
         * a lens clip interval. Exclude the traversal bias from the local
         * shading copy so every signal reads the full new segment length.
         */
        if (events.x >> kPathPortalShift) {
            ray.origin.w = 0.f;
        }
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
        PathSurface root =
            PathShadeRecord(ray, hit, events, list.camera, list.face, data, list.registers_);
        list.has_portal_ = root.model == kPathPortal;
        list.portal_only_ = list.has_portal_;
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
        list.geometry = {root.position, root.normal, root.geometric, -PathXyz(ray.direction),
                         hit.primitiveIndex};
        list.cosine = fabsf(dot(root.normal, PathXyz(ray.direction)));

        /*
         * Programs following the weight directory consume the original frame.
         * A nonzero length guarantees that every subsequent branch reads only
         * constants or retained lanes and leaves this register file intact.
         */
        if (range.z > 0.f) {
            PathMaterialValue(list.records + list.count, uint(range.z),
                              fmaxf(0.f, hit.distance - ray.origin.w), list.cosine,
                              list.entering, events, list.camera, list.geometry,
                              PathXyz(list.face.verticesAndMaterial), PathBarycentric(hit),
                              list.registers_);
        }
        /*
         * Emission remains visible even when its leaf has no sampling mass.
         * Portal tint never belongs to a surface guide or ambient response.
         */
        const bool guided = (events.x & 1u) && (dispatch.sampling.z & 0x80000000u);
        bool       conventional = false;
        vec3       guideNormal(0.f);
        vec3       radiance(0.f);
        root.color = vec3(0.f);
        for (uint i = 0; i < list.count; ++i) {
            const float weight = PathBranchWeight(list, i);
            if (!(weight > 0)) continue;
            const auto lobe = PathBranch(list, i);
            root.holdout += weight * lobe.holdout;
            if (lobe.holdout > 0) continue;
            radiance += PathXyz(lobe.emission) * weight;
            if (!emitter) {
                const float mass = PathProposalMass(lobe, weight);
                list.mass += mass;
                if (lobe.model == kPathPortal) {
                    list.has_portal_ = list.has_portal_ || mass > 0.f;
                    continue;
                }
                conventional = true;
                root.color += lobe.color * weight;
                if (guided) {
                    guideNormal += lobe.normal * weight;
                }
                list.ambient += PathIndirect(view, lobe) * weight;
            }
        }
        list.portal_only_ = list.has_portal_ && !conventional;
        if (guided && list.has_portal_ && conventional) {
            const float squared = dot(guideNormal, guideNormal);
            root.normal = squared > 0.f && PathIsFinite(squared)
                              ? guideNormal * rsqrtf(squared)
                              : root.geometric;
        }
        root.emission = vec4(radiance, root.emission.w);
        return root;
    }

    /**
     * @brief Retain a phase root without consuming a proposal variate.
     * @param medium Active shell identities and combined optical coefficients.
     * @return Single descriptor, flat list header or mean HG law in an overlap.
     */
    __device__ vec4 PathPhaseRoot(const PathMedium& medium) {
        if (medium.scattering_layers_ == 1u && medium.material_xor_ != ~0u) {
            const PathMaterial entry = PathLoadMaterial(medium.material_xor_);
            if (entry.transmissionIorThin.z == -2.f) {
                return entry.colorRoughness;
            }
        }
        const float total = dot(medium.scattering_, vec3(1.f / 3.f));
        const float g = total > 0.f ? clamp(medium.moment_ / total, -0.999f, 0.999f) : 0.f;
        return vec4(g, 0.f, 0.f, 0.f);
    }

    /**
     * @brief Select a phase proposal only when a continuation is needed.
     * @param root Phase descriptor or a contiguous leaf range.
     * @param rng Advances once for a mixture.
     * @return Selected descriptor, falling back to the last positive interval.
     */
    __device__ vec4 PathChoosePhase(vec4 root, uint& rng) {
        if (root.y != -2.f) {
            return root;
        }
        float residual = PathRandom(rng);
        vec4  phase(0.f);
        for (uint i = 0u; i < uint(root.z); ++i) {
            const PathMaterial leaf = PathLoadMaterial(uint(root.x) + i);
            const float weight = leaf.specularMetalness.w;
            if (!(weight > 0.f)) {
                continue;
            }
            phase = leaf.colorRoughness;
            residual -= weight;
            if (residual < 0.f) {
                break;
            }
        }
        return phase;
    }

    /**
     * @brief Evaluate the regularized Fournier-Forand power quotient.
     * @param d Positive scaled squared half-angle sine.
     * @param a Particle exponent in (0,1).
     * @return Quotient and derivative with respect to d.
     */
    __device__ vec2 PathFournierShape(float d, float a) {
        const float shift = d - 1.f;
        if (fabsf(shift) < 0.02f) {
            const float second = 0.5f * a * (a - 1.f);
            const float third  = second * (a - 2.f) / 3.f;
            return vec2(1.f - a - shift * (second + shift * third),
                        -second - 2.f * third * shift);
        }
        const float power = powf(d, a);
        return vec2((d - power) / shift,
                    (power - 1.f - a * (power / d) * shift) / (shift * shift));
    }

    /**
     * @brief Evaluate a single phase using unit propagation directions.
     * @param forward Incident ray direction.
     * @param direction Direction to the light or next path vertex.
     * @param phase HG or Draine coefficients, or a packed Fournier-Forand law.
     * @return Density per steradian for both light and continuation MIS.
     */
    __device__ float PathPhaseLeaf(vec3 forward, vec3 direction, vec4 phase) {
        if (phase.y < 0.f) {
            const float mu = dot(forward, direction);
            if (fabsf(mu) >= 1.f || phase.z == 0.f) {
                return 0.f;
            }
            const float t     = 0.5f * (1.f - mu);
            const vec2  shape = PathFournierShape(phase.x * t, phase.z);
            const float base  = 1.f - shape.x + (1.f - t) * phase.x * shape.y;
            const float tail  = 0.25f * phase.w * (3.f * mu * mu - 1.f);
            return fmaxf(0.f, base + tail) / (4.f * kPathPi);
        }
        const float h     = fabsf(phase.x);
        const vec3  delta = forward - (phase.x < 0.f ? -direction : direction);
        const float den   = (1.f - h) * (1.f - h) + h * dot(delta, delta);
        const float hg    = (1.f - h) * (1.f + h) / (4.f * kPathPi * den * sqrtf(den));
        if (phase.y == 0.f) {
            return hg;
        }
        const float mu = clamp(dot(forward, direction), -1.f, 1.f);
        return hg * (1.f + phase.y * mu * mu) / (1.f + phase.y * (1.f + 2.f * h * h) / 3.f);
    }

    /**
     * @brief Evaluate the complete angular mixture for either MIS strategy.
     * @param forward Incident propagation direction.
     * @param direction Direction to evaluate.
     * @param root Descriptor retained for this collision.
     * @return Scalar density per steradian. The flight already accounts for RGB scattering.
     */
    __device__ float PathPhase(vec3 forward, vec3 direction, vec4 root) {
        if (root.y != -2.f) {
            return PathPhaseLeaf(forward, direction, root);
        }
        float pdf = 0.f;
        for (uint i = 0u; i < uint(root.z); ++i) {
            const PathMaterial leaf = PathLoadMaterial(uint(root.x) + i);
            const float weight = leaf.specularMetalness.w;
            if (weight > 0.f) {
                pdf += weight * PathPhaseLeaf(forward, direction, leaf.colorRoughness);
            }
        }
        return pdf;
    }

    /**
     * @brief Invert the Fournier-Forand CDF in the sine of the half angle.
     * @param phase Precomputed scale, phase tag, particle exponent and tail coefficient.
     * @param u Polar variate in [0,1).
     * @return Cosine and sine of the full polar angle.
     */
    __device__ vec2 PathFournierPolar(vec4 phase, float u) {
        if (phase.z == 0.f) {
            return vec2(1.f, 0.f);
        }
        float lower = 0.f;
        float upper = 1.f;

        /*
         * Resolve the forward peak without subtracting two nearly equal
         * cosines. Keep the power evaluation in a bounded device loop.
         */
#pragma unroll 1
        for (uint step = 0u; step < 20u; ++step) {
            const float middle = 0.5f * (lower + upper);
            const float t      = middle * middle;
            const float mu     = 1.f - 2.f * t;
            const float shape  = PathFournierShape(phase.x * t, phase.z).x;
            const float cdf    = t + (1.f - t) * shape + 0.125f * phase.w * mu * (1.f - mu * mu);
            if (cdf < u) {
                lower = middle;
            } else {
                upper = middle;
            }
        }
        const float radius = 0.5f * (lower + upper);
        const float t      = radius * radius;
        return vec2(1.f - 2.f * t, 2.f * sqrtf(t * (1.f - t)));
    }

    /**
     * @brief Sample polar coordinates from the chosen phase density.
     * @param phase Single phase descriptor at the receiver.
     * @param u First polar proposal.
     * @param rng Supplies the acceptance test and any subsequent Draine proposals.
     * @return Cosine and sine with the sign of anisotropy preserved.
     */
    __device__ vec2 PathPhasePolar(vec4 phase, float u, uint& rng) {
        if (phase.y < 0.f) {
            return PathFournierPolar(phase, u);
        }
        if (phase.x == 0.f && phase.y == 1.f) {
            const float mu = clamp(2.f * sinhf(asinhf(4.f * u - 2.f) / 3.f), -1.f, 1.f);
            return vec2(mu, sqrtf(fmaxf(0.f, 1.f - mu * mu)));
        }
        const float h = fabsf(phase.x);
        /*
         * Bound divergent rejection work. The last proposal is retained
         * after consuming the same acceptance variate as earlier trials.
         */
#pragma unroll 1
        for (uint trial = 0u;; ++trial) {
            const float a  = (1.f - h) / (1.f - h + 2.f * h * u);
            const float t  = clamp(2.f * (1.f - u) * (1.f + h * u) * a * a, 0.f, 2.f);
            const float mu = phase.x < 0.f ? t - 1.f : 1.f - t;
            if (phase.y == 0.f || PathRandom(rng) < (1.f + phase.y * mu * mu) / (1.f + phase.y) ||
                trial == 95u) {
                return vec2(mu, sqrtf(t * (2.f - t)));
            }
            u = PathRandom(rng);
        }
    }

    /**
     * @brief Rotate the sampled polar angle into the incoming ray frame.
     * @param forward Unit incident propagation direction.
     * @param phase Proposal chosen for this continuation.
     * @param coordinates Polar and azimuthal variates in [0,1).
     * @param rng Advanced only for the general Draine distribution.
     * @return Unit continuation direction.
     */
    __device__ vec3 PathSamplePhase(vec3 forward, vec4 phase, vec2 coordinates, uint& rng) {
        const vec2  polar = PathPhasePolar(phase, coordinates.x, rng);
        const float phi   = 2.f * kPathPi * coordinates.y;
        const vec3  seed  = fabsf(forward.z) < 0.99f ? vec3(0, 0, 1) : vec3(1, 0, 0);
        const vec3  x     = normalize(cross(seed, forward));
        return normalize(x * (polar.y * cosf(phi)) + cross(forward, x) * (polar.y * sinf(phi)) +
                         forward * polar.x);
    }

    /**
     * @brief Evaluate the same mixture for light-sampled and BSDF-sampled directions.
     * @param list Receiver inputs and retained material values.
     * @param surface Single surface or closure aggregate.
     * @param view Unit vector towards the previous path vertex.
     * @param direction Unit vector towards the next path vertex.
     * @param pdf Receives the mixture density for this direction.
     * @return Sum of the weighted responses in each lobe's own frame.
     */
    __device__ vec3 PathResponse(PathBranches& list, const PathSurface& surface,
                                 vec3 view, vec3 direction, float& pdf) {
        if (surface.model == kPathVolume) {
            pdf = PathPhase(-view, direction, list.phase_);
            return vec3(pdf);
        }
        if (!list.count) return PathEvaluate(surface, view, direction, pdf);
        vec3 sum(0);
        pdf = 0.f;
        if (!(list.mass > 0)) return sum;
        for (uint i = 0; i < list.count; ++i) {
            const float weight = PathBranchWeight(list, i);
            if (!(weight > 0)) continue;
            auto lobe = PathBranch(list, i);
            const float chance = PathProposalMass(lobe, weight) / list.mass;
            PathRegularize(lobe, list);
            float localPdf = 0.f;
            sum += PathEvaluate(lobe, view, direction, localPdf) * weight;
            pdf += localPdf * chance;
        }
        return sum;
    }

    /**
     * @brief Select one lobe using the proposal mass gathered at the receiver.
     * @param list Receiver inputs, retained values and total proposal mass.
     * @param surface Receives the selected lobe, unchanged on a single surface.
     * @param u Random variable in [0,1) remapped to the selected interval.
     * @return Ratio of graph weight to selection probability, or zero for no lobe.
     */
    __device__ float PathChooseBranch(PathBranches& list, PathSurface& surface, float& u) {
        if (!list.count) return 1.f;
        float remaining = u * list.mass;
        float gain = 0.f;
        for (uint i = 0; i < list.count; ++i) {
            const float weight = PathBranchWeight(list, i);
            if (!(weight > 0)) continue;
            const auto lobe = PathBranch(list, i);
            const float mass = PathProposalMass(lobe, weight);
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

    /**
     * @brief Evaluate a light sample using the receiver's material and medium.
     * @param branches Receiver context reused across all direct light samples.
     * @param surface Current shading surface or closure aggregate.
     * @param view Direction towards the previous vertex.
     * @param light Analytic light to evaluate.
     * @param absorption Extinction in the current medium.
     * @param shadow Receives a visibility ray for a nonzero response.
     * @param rng Random state advanced for area sampling.
     * @return Direct contribution before testing visibility.
     */
    __device__ vec3 PathDirect(
        PathBranches& branches,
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
        uint     lobeOffset,
        vec3     primaryScatter,
        uint&    rng,
        vec3&    albedo,
        vec3&    normalSum) {
        vec3  radiance           = vec3(0);
        vec3  throughput         = vec3(1);
        PathMedium volume{};
        uint flights = 0u;
        vec3  absorption         = vec3(0);
        float coverage           = 0;
        float scatteringPdf      = 0;
        float minimumPdf                 = kPathRayLimit;
        bool  hasEnvironment     = kPathEnvironment;
        bool  uniformEnvironment = hasEnvironment && sceneWords[8] == 1u && sceneWords[9] == 1u;
        uint previousLightChoices = 0u;
        uint emitterCount = uint(view.gradient[2].w);
        uint  previousEnvironmentChoices = 0;
        const vec4 step = view.filmStep;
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
         * Initialize the camera once. Transparent and portal crossings
         * retain the low event bits and leave the ordinary bounce unchanged.
         */
        uvec4 events(1u, 0u, 0u, 0u);
        bool guidePending = (dispatch.sampling.z & 0x80000000u) != 0u;
        bool emissionOnly = false;
        for (uint bounce = 0; bounce <= maxBounces || emissionOnly;) {
            /*
             * The last shaded vertex already sampled the sky and mesh lights.
             * The optional final segment ends after integrating the sources,
             * regardless of whether the traversal finds a surface.
             */
            TraceHit hit = PathIntersect(
                ray, rng, events.x, volume, throughput, kPathScattering, emissionOnly,
                absorption, radiance, flights, pixelSeed, sample, vec4(0.f));
            if (emissionOnly) {
                break;
            }
            if (hit.primitiveIndex == kPathMiss) {
                if (bounce == 0) {
                    if (kPathSky) {
                        return vec4(
                            radiance + throughput * PathRadiance(
                                1u, view.sky, vec2(view.curvature[2].w, view.curvature[3].w),
                                PathXyz(ray.direction), view.up.w), 1);
                    }
                    return vec4(radiance + throughput * PathXyz(view.background) * view.background.w,
                                view.background.w);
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
            throughput *= PathTransmittance(absorption, hit.distance);
            PathBranches branches;
            footprint += hit.distance * spread;
            const bool inVolume = hit.primitiveIndex == kPathVolume;
            occlusionSequence = uvec2(pixelSeed ^ (bounce * 0x9e3779b9u), sample);
            bevelAllowed = minimumPdf >= 8.f;
            PathSurface surface;
            if (inVolume) {
                /*
                 * An interior vertex shares the light proposal and MIS path.
                 * It has no surface color, normal, holdout or ambient term.
                 */
                surface = PathSurface{};
                surface.position = PathXyz(ray.origin) + PathXyz(ray.direction) * hit.distance;
                surface.model = kPathVolume;
                branches.count = 0u;
                branches.has_portal_ = false;
                branches.portal_only_ = false;
                branches.ambient = vec3(0.f);
                branches.phase_ = PathPhaseRoot(volume);
            } else {
                surface = PathResolve(branches, ray, hit, events, view, minimumPdf, false, footprint);
            }
            if (bounce == 0u) {
                coverage = 1.0f - surface.holdout;
                if (coverage == 0.0f) break;
            }
            /*
             * Record a single guide even when several portals preserve camera depth.
             */
            if (guidePending && bounce == 0u && !branches.portal_only_) {
                albedo += vec3(clamp(surface.color.x, 0.0f, 1.0f),
                               clamp(surface.color.y, 0.0f, 1.0f),
                               clamp(surface.color.z, 0.0f, 1.0f));
                normalSum += surface.normal;
                guidePending = false;
            }
            /**
             * A mesh can be visible even if its projected area is zero
             * at every receiver. Such hits have no competing proposal.
             */
            if (surface.emission.x != 0.f || surface.emission.y != 0.f || surface.emission.z != 0.f) {
                float weight = 1.0f;
                float cosine = fabsf(dot(surface.geometric, PathXyz(ray.direction)));
                if (emitterCount > 0u && surface.emission.w > 0.f && scatteringPdf > 0.f &&
                    previousLightChoices > 0u && cosine > 1e-8f) {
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
            vec4     slab   = vec4(0.f);
            vec3     direct = vec3(0);
            const bool afterPortal = (events.x >> kPathPortalShift) != 0u;
            if (lightChoices > 0 && !branches.portal_only_) {
                uint light = 0;
                if (lightChoices > 1) {
                    /*
                     * Repeated camera-depth visits need independent light choices.
                     */
                    float selector;
                    if (afterPortal) {
                        selector = PathRandom(rng);
                    } else {
                        const uint shift = PathPermute(pixelSeed ^ ((bounce + 1u) * 0xa511e9b3u) ^
                                                       ((sample >> 4u) * 0x68bc21ebu));
                        const uint bits = __brev(sample ^ (sample >> 1u) ^ (sample >> 2u));
                        selector = float((shift ^ bits) >> 8u) * 0x1p-24f;
                    }
                    light = min(uint(selector * float(lightChoices)), lightChoices - 1u);
                }
                if (light < lightCount) {
                    const PathLight source = PathLoadLight(light);
                    /*
                     * A rectangular light also stores a signed component in
                     * position.w. Only the distant emitter has a constant ray.
                     */
                    if (step.w > 0.f && !inVolume && view.rightOrtho.w > 0.f &&
                        source.position.w < 0.f && !(kPathRectLight && source.decay.y != 0.f) &&
                        (source.position.x == 0.f || source.position.y == 0.f ||
                         source.position.z == 0.f)) {
                        slab = vec4(surface.geometric, step.w);
                    }
                    direct =
                        throughput *
                        PathDirect(
                            branches, surface, viewDirection, source, absorption, shadow, rng) *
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
            /*
             * The last vertex still selects among all weighted proposals if
             * any portal can continue. An ordinary selection at that depth
             * may only integrate volume emission on its outgoing segment.
             */
            emissionOnly = bounce == maxBounces && step.z > 0.f;
            const bool scatterAllowed = bounce < maxBounces || emissionOnly;
            const bool portalAllowed  = (events.x & kPathTransparentMask) < kPathTransparentLimit;
            bool       crossedPortal  = false;
            bool       continues      = (scatterAllowed || (branches.has_portal_ && portalAllowed)) &&
                                        (!branches.count || branches.mass > 0.f);
            if (continues && inVolume) {
                /*
                 * The phase exactly matches its sampling density. The flight
                 * weight already contains sigma_s and the segment throughput.
                 */
                const vec3 forward = PathXyz(ray.direction);
                vec2 coordinates(primaryScatter.y, primaryScatter.z);
                if (bounce != 0u || afterPortal) {
                    coordinates.x = PathRandom(rng);
                    coordinates.y = PathRandom(rng);
                }
                const vec4 proposal = PathChoosePhase(branches.phase_, rng);
                const vec3 next = PathSamplePhase(forward, proposal, coordinates, rng);
                scatteringPdf = PathPhase(forward, next, branches.phase_);
                minimumPdf = fminf(minimumPdf, scatteringPdf);
                events.x = (events.x & ~511u) | 128u;
                events.w += 65536u;
                ray = PathSpawnRay(surface, next, kPathRayLimit);
            } else if (continues) {
                bool dielectric = kPathTransmission && surface.transmission > 0 &&
                                  PathRandom(rng) < surface.transmission;
                vec3 variates = primaryScatter;
                if ((bounce > 0 || afterPortal) && surface.model != kPathPortal) {
                    variates.x =
                        bounce == 1 && !afterPortal
                            ? float(
                                  (PathPermute(pixelSeed ^ 0x94d049bbu) + sample * 0x6a09e667u) >>
                                  8u) *
                                  5.960464477539063e-8f
                            : PathRandom(rng);
                    variates.y = PathRandom(rng);
                    variates.z = PathRandom(rng);
                } else if (branches.count && branches.has_portal_) {
                    /*
                     * Stratify the first portal mixture by absolute sample.
                     * The shared pixel shift preserves continuity across tiles
                     * without advancing the stream for directional sampling.
                     */
                    const uint gray = sample ^ (sample >> 1u);
                    variates.x = float((__brev(gray) ^ lobeOffset) >> 8u) * 0x1p-24f;
                }
                const float gain = PathChooseBranch(branches, surface, variates.x);
                scatteringPdf = 0.f;
                if (surface.model == kPathPortal) {
                    /*
                     * Keep the incident medium and event class. The new
                     * segment cannot compete with any prior light proposal.
                     */
                    continues = portalAllowed &&
                                (branches.count || PathProposalMass(surface, 1.f) > 0.f);
                    if (continues) {
                        continues = PathPortalRay(surface, ray);
                    }
                    if (continues) {
                        throughput *= surface.color * gain;
                        events.x += kPathTransparentStep + (1u << kPathPortalShift);
                        previousLightChoices       = 0u;
                        previousEnvironmentChoices = 0u;
                        minimumPdf                 = kPathRayLimit;
                        crossedPortal              = true;
                        emissionOnly               = false;
                    }
                } else if (scatterAllowed) {
                    if (branches.count) {
                        dielectric = kPathTransmission && surface.transmission > 0.f &&
                                     PathRandom(rng) < surface.transmission;
                    }
                    bool diffuse = false;
                    PathScatter scatter = dielectric
                        ? PathSampleDielectric(surface, viewDirection, variates, rng)
                        : PathScatter{PathSampleReflection(surface, viewDirection, variates, diffuse),
                                      vec3(1), false};
                    vec3 next = scatter.direction;
                    continues = dot(next, next) > 0;
                    if (continues && scatter.delta) {
                        throughput *= scatter.weight * gain;
                    } else if (continues) {
                        float pdf;
                        vec3 response = PathResponse(branches, surface, viewDirection, next, pdf);
                        continues = pdf > 0;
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
                        const bool transmission = surface.model == 5u ||
                            (dielectric && dot(surface.geometric, next) < 0.0f);
                        events.x = (events.x & ~511u) | (diffuse ? 4u : 8u) |
                                   (scatter.delta ? 16u : 0u) | (transmission ? 64u : 32u);
                        if (transmission) {
                            ++events.w;
                        } else if (diffuse) {
                            ++events.y;
                        } else {
                            ++events.z;
                        }
                        ray = PathSpawnRay(surface, normalize(next), kPathRayLimit);
                    }
                } else {
                    continues = false;
                }
            }
            if (continues) {
                const float peak = max(throughput.x, max(throughput.y, throughput.z));
                continues = peak > 0 && PathIsFinite(peak);
                if (continues && !crossedPortal && !emissionOnly && bounce >= 3) {
                    const float survive = sqrtf(min(peak, 1.0f));
                    continues = PathRandom(rng) < survive;
                    throughput /= survive;
                }
            }
            if (direct.x != 0 || direct.y != 0 || direct.z != 0) {
                uint shadowFlags = 2u;
                PathMedium lightMedium = volume;
                uint blocker = PathIntersect(
                    shadow, rng, shadowFlags, lightMedium, direct, false, false, vec3(0), radiance,
                    flights, pixelSeed, sample, slab)
                                   .primitiveIndex;
                if (blocker == kPathMiss || blocker == lightTriangle) radiance += direct;
            }
            if (!continues) {
                break;
            }
            if (!crossedPortal) {
                ++bounce;
            }
        }
        return vec4(radiance, coverage);
    }
};

#undef kPathTransmission
#undef kPathEnvironment
#undef kPathSky
#undef kPathRectLight
#undef kPathScattering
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
    CudaPathTransport transport{sceneWords, nodes, primitives, dispatch, uvec2(0u), vec2(-1.f), true};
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
            lobeOffset,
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
