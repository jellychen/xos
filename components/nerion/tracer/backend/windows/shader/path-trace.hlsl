/*
 * Direct3D path integration kernel. Keep resource slots synchronized with this backend's tracer.
 * Originally translated by Naga. This source is maintained independently.
 */
/*
 * Keep unbounded ray intervals representable when the compiler assumes
 * finite arithmetic. Use this limit for transmittance and traversal.
 */
static const float kPathRayLimit = 3.402823466e38f;

struct TraceNode {
    float4 low;
    float4 high;
};

struct TraceRay_ {
    float4 origin;
    float4 direction;
};

struct TraceHit {
    float distance_;
    float u;
    float v;
    uint primitiveIndex;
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
};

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
    float4 base_lobes_;
    float2 coat_;
    uint tangent_plane_;
    float ao_intensity_;
};

struct PathLight {
    float4 position;
    float4 energy;
    float4 cone;
    float4 decay;
};

struct PathSurface {
    float3 position;
    int _pad1_0;
    float3 normal;
    int _pad2_0;
    float3 geometric;
    int _pad3_0;
    float3 color;
    int _pad4_0;
    float3 specular;
    float roughness;
    float metalness;
    uint model;
    int _pad8_0;
    int _pad8_1;
    float3 absorption;
    float transmission;
    float ior;
    bool thinWalled;
    bool front;
    int _pad13_0;
    int _pad13_1;
    float3 glossScale;
    int _pad14_0;
    float4 emission;
    float3 tangent_;
    float3 coat_normal_;
    float anisotropy_;
    float diffuse_roughness_;
    float coat_;
    float coat_roughness_;
    float ambient_occlusion_;
};

struct PathScatter {
    float3 direction;
    int _pad1_0;
    float3 weight;
    bool delta;
};

struct TracePrimitive {
    float4 a;
    float4 b;
    float4 c;
};

struct PathDispatch {
    uint4 frame;
    uint4 tile;
    uint4 sampling;
};

PathScatter ConstructPathScatter(float3 arg0, float3 arg1, bool arg2) {
    PathScatter ret = (PathScatter)0;
    ret.direction = arg0;
    ret.weight = arg1;
    ret.delta = arg2;
    return ret;
}

TraceRay_ ConstructTraceRay_(float4 arg0, float4 arg1) {
    TraceRay_ ret = (TraceRay_)0;
    ret.origin = arg0;
    ret.direction = arg1;
    return ret;
}

ByteAddressBuffer unnamed : register(t2);
ByteAddressBuffer unnamed_1 : register(t3);
ByteAddressBuffer unnamed_2 : register(t0);
cbuffer dispatch : register(b4) { PathDispatch dispatch; }
static uint3 gl_GlobalInvocationID_1 = (uint3)0;
RWByteAddressBuffer unnamed_3 : register(u1);

static const float kPathPi = 3.141592653589793f;

/*
 * Use a deterministic tangent for diffuse samples and missing mesh frames.
 */
float3 PathTangent(float3 normal) {
    float3 axis = abs(normal.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
    return normalize(cross(axis, normal));
}

/*
 * Sampling and density evaluation must use the same lobe probabilities.
 */
float3 PathLobeWeights(PathSurface surface) {
    if (surface.model != 2u) {
        return float3(1, 0, 0);
    }
    float3 luma = float3(0.2126f, 0.7152f, 0.0722f);
    float3 f0 = lerp(surface.specular, surface.color, surface.metalness);
    float3 weights = float3(
        dot((1 - surface.metalness) * surface.color, luma),
        2 * dot(f0, luma),
        surface.coat_ * 0.15f);
    float total = weights.x + weights.y + weights.z;
    return total > 0 ? weights / total : float3(1, 0, 0);
}

/*
 * Stretch only the substrate's tangent axis. The clear layer has its own
 * unperturbed frame, even when the substrate uses a normal or height map.
 */
float2 PathGgxAxes(PathSurface surface, bool coat) {
    float roughness = coat ? surface.coat_roughness_ : surface.roughness;
    float alpha = roughness * roughness;
    float strength = coat ? 0 : surface.anisotropy_;
    return float2(lerp(alpha, 1.0f, strength * strength), alpha);
}

float3 PathVisibleMicrofacet(PathSurface surface, float3 view, float2 disk, bool coat) {
    float3 normal = coat ? surface.coat_normal_ : surface.normal;
    float3 tangent = !coat && surface.anisotropy_ > 0 ? surface.tangent_ : PathTangent(normal);
    float3 bitangent = cross(normal, tangent);
    float2 axes = PathGgxAxes(surface, coat);
    float3 stretched = normalize(float3(
        axes.x * dot(view, tangent), axes.y * dot(view, bitangent), dot(view, normal)));
    float radial2 = dot(stretched.xy, stretched.xy);
    float3 across = radial2 > 0 ? float3(-stretched.y, stretched.x, 0) * rsqrt(radial2)
                               : float3(1, 0, 0);
    float3 up = cross(stretched, across);
    disk.y = lerp(sqrt(max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
    float3 projected = disk.x * across + disk.y * up +
                       sqrt(max(0.0f, 1 - dot(disk, disk))) * stretched;
    float3 facet = normalize(float3(axes * projected.xy, max(0.0f, projected.z)));
    return tangent * facet.x + bitangent * facet.y + normal * facet.z;
}

float2 PathSampleDisk(float2 variates) {
    float azimuth = 2 * kPathPi * variates.x;
    return float2(cos(azimuth), sin(azimuth)) * sqrt(variates.y);
}

float3 PathSampleReflection(PathSurface surface, float3 view, float3 variates) {
    float2 disk = PathSampleDisk(variates.yz);
    float3 weights = PathLobeWeights(surface);
    if (variates.x < weights.x) {
        float3 tangent = PathTangent(surface.normal);
        return tangent * disk.x + cross(surface.normal, tangent) * disk.y +
               surface.normal * sqrt(1 - variates.z);
    }
    bool coat = variates.x >= weights.x + weights.y;
    return reflect(-view, PathVisibleMicrofacet(surface, view, disk, coat));
}

float PathFresnel(float cosine, float eta, bool thinWalled) {
    cosine = saturate(cosine);
    float sin2 = (1 - cosine * cosine) / (eta * eta);
    if (sin2 >= 1) {
        return 1;
    }
    float transmitted = sqrt(1 - sin2);
    float s = (cosine - eta * transmitted) / (cosine + eta * transmitted);
    float p = (eta * cosine - transmitted) / (eta * cosine + transmitted);
    float fraction = 0.5f * (s * s + p * p);
    return thinWalled ? 2 * fraction / (1 + fraction) : fraction;
}

bool PathRoughDielectric(PathSurface surface) {
    return surface.ior > 1 && (surface.roughness > 0.015f || surface.anisotropy_ > 0);
}

float3 PathDielectricTint(PathSurface surface) {
    return surface.thinWalled ? surface.color : sqrt(surface.color);
}

float PathRelativeIor(PathSurface surface) {
    return surface.front || surface.thinWalled ? surface.ior : 1 / surface.ior;
}

/*
 * Delta paths carry the Fresnel-cancelled weight directly. For rough interfaces
 * the integrator combines reflection and transmission at the sampled direction.
 */
PathScatter PathSampleDielectric(PathSurface surface, float3 view, float3 variates) {
    float eta = PathRelativeIor(surface);
    if (eta == 1) {
        return ConstructPathScatter(-view, PathDielectricTint(surface), true);
    }
    bool rough = PathRoughDielectric(surface);
    float3 facet = surface.normal;
    if (rough) {
        facet = PathVisibleMicrofacet(surface, view, PathSampleDisk(variates.yz), false);
    }
    float cosine = dot(view, facet);
    if (!(cosine > 0)) {
        return (PathScatter)0;
    }
    float probability = PathFresnel(cosine, eta, surface.thinWalled);
    bool reflected = variates.x < probability;
    float3 outgoing = reflect(-view, facet);
    if (!reflected) {
        outgoing = surface.thinWalled ? reflect(outgoing, surface.normal)
                                      : refract(-view, facet, 1 / eta);
    }
    float side = reflected ? 1.0f : -1.0f;
    if (!(side * dot(surface.normal, outgoing) > 0 &&
          side * dot(surface.geometric, outgoing) > 0)) {
        return (PathScatter)0;
    }
    float ratio = surface.thinWalled ? 1 : eta;
    float3 weight = reflected ? float3(1, 1, 1) : PathDielectricTint(surface) / (ratio * ratio);
    return ConstructPathScatter(outgoing, weight, !rough);
}

float PathLoadCdfu1_(inout uint index)
{
    uint _e134 = asuint(unnamed_2.Load(5*4+0));
    uint _e135 = index;
    uint _e139 = asuint(unnamed_2.Load((_e134 + _e135)*4+0));
    return asfloat(_e139);
}

uint PathPermuteu1_(inout uint value_1)
{
    uint mixed = (uint)0;

    uint _e133 = value_1;
    uint _e134 = value_1;
    uint _e140 = value_1;
    mixed = (((_e133 >> asuint(((_e134 >> asuint(28u)) + 4u))) ^ _e140) * 277803737u);
    uint _e143 = mixed;
    uint _e146 = mixed;
    return ((_e143 >> asuint(22u)) ^ _e146);
}

float PathRandomu1_(inout uint state)
{
    uint param_18 = (uint)0;

    uint _e133 = state;
    state = ((_e133 * 747796405u) + 2891336453u);
    uint _e136 = state;
    param_18 = _e136;
    const uint _e137 = PathPermuteu1_(param_18);
    return (float((_e137 >> asuint(8u))) * 5.9604645e-8);
}

float3 PathSampleEnvironmentu1b1_(inout uint rng, inout bool uniformEnvironment)
{
    uint param_19 = (uint)0;
    float phi = (float)0;
    uint param_20 = (uint)0;
    float y = (float)0;
    uint param_21 = (uint)0;
    float radius = (float)0;
    float total = (float)0;
    uint param_22 = (uint)0;
    float selector_2 = (float)0;
    uint param_23 = (uint)0;
    uint first_1 = (uint)0;
    uint last = (uint)0;
    uint mid = (uint)0;
    uint param_24 = (uint)0;
    float phi_1 = (float)0;
    uint param_25 = (uint)0;
    float y_1 = (float)0;
    uint param_26 = (uint)0;
    float radius_1 = (float)0;

    bool _e152 = uniformEnvironment;
    if (_e152) {
        uint _e153 = rng;
        param_19 = _e153;
        const float _e154 = PathRandomu1_(param_19);
        uint _e155 = param_19;
        rng = _e155;
        uint _e156 = rng;
        param_20 = _e156;
        const float _e157 = PathRandomu1_(param_20);
        uint _e158 = param_20;
        rng = _e158;
        phi = (6.2831855 * _e157);
        uint _e160 = rng;
        param_21 = _e160;
        const float _e161 = PathRandomu1_(param_21);
        uint _e162 = param_21;
        rng = _e162;
        y = ((2.0 * _e161) - 1.0);
        float _e165 = y;
        float _e166 = y;
        radius = sqrt(max(0.0, (1.0 - (_e165 * _e166))));
        float _e171 = radius;
        float _e172 = phi;
        float _e175 = y;
        float _e176 = radius;
        float _e177 = phi;
        return float3((_e171 * cos(_e172)), _e175, (_e176 * sin(_e177)));
    }
    param_22 = 32767u;
    const float _e181 = PathLoadCdfu1_(param_22);
    total = _e181;
    uint _e182 = rng;
    param_23 = _e182;
    const float _e183 = PathRandomu1_(param_23);
    uint _e184 = param_23;
    rng = _e184;
    float _e185 = total;
    float _e187 = total;
    selector_2 = min((_e183 * _e185), asfloat((asuint(_e187) - 1u)));
    first_1 = 0u;
    last = 32768u;
    while(true) {
        uint _e192 = first_1;
        uint _e193 = last;
        if ((_e192 < _e193)) {
            uint _e195 = first_1;
            uint _e196 = last;
            uint _e197 = first_1;
            mid = (_e195 + ((_e196 - _e197) / 2u));
            uint _e201 = mid;
            param_24 = _e201;
            const float _e202 = PathLoadCdfu1_(param_24);
            float _e203 = selector_2;
            if ((_e202 <= _e203)) {
                uint _e205 = mid;
                first_1 = (_e205 + 1u);
            } else {
                uint _e207 = mid;
                last = _e207;
            }
            continue;
        } else {
            break;
        }
    }
    uint _e208 = first_1;
    uint _e211 = rng;
    param_25 = _e211;
    const float _e212 = PathRandomu1_(param_25);
    uint _e213 = param_25;
    rng = _e213;
    phi_1 = ((float((_e208 % 256u)) + _e212) * 0.024543693);
    uint _e216 = first_1;
    uint _e219 = rng;
    param_26 = _e219;
    const float _e220 = PathRandomu1_(param_26);
    uint _e221 = param_26;
    rng = _e221;
    y_1 = (((2.0 * (float((_e216 / 256u)) + _e220)) / 128.0) - 1.0);
    float _e226 = y_1;
    float _e227 = y_1;
    radius_1 = sqrt(max(0.0, (1.0 - (_e226 * _e227))));
    float _e232 = radius_1;
    float _e233 = phi_1;
    float _e236 = y_1;
    float _e237 = radius_1;
    float _e238 = phi_1;
    return float3((_e232 * cos(_e233)), _e236, (_e237 * sin(_e238)));
}

TraceRay_ PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_(inout PathSurface surface_7, inout float3 direction, inout float limit)
{
    float3 magnitudes = (float3)0;
    float bias = (float)0;
    float sign_1 = (float)0;

    float3 _e138 = surface_7.position;
    magnitudes = abs(_e138);
    float _e141 = magnitudes[0u];
    float _e143 = magnitudes[1u];
    float _e145 = magnitudes[2u];
    bias = max(1e-6, (max(_e141, max(_e143, _e145)) * 7.1525574e-7));
    float3 _e151 = surface_7.geometric;
    float3 _e152 = direction;
    sign_1 = ((dot(_e151, _e152) < 0.0) ? -1.0 : 1.0);
    float3 _e157 = surface_7.position;
    float _e158 = sign_1;
    float _e159 = bias;
    float3 _e162 = surface_7.geometric;
    float3 _e164 = (_e157 + (_e162 * (_e158 * _e159)));
    float3 _e169 = direction;
    float _e170 = limit;
    float _e171 = bias;
    const TraceRay_ traceray = ConstructTraceRay_(float4(_e164.x, _e164.y, _e164.z, 0.0), float4(_e169.x, _e169.y, _e169.z, (_e170 - _e171)));
    return traceray;
}

bool PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_(inout PathSurface surface_8, inout float3 direction_1)
{
    bool phi_3467_ = (bool)0;
    bool phi_3473_ = (bool)0;
    bool phi_3481_ = (bool)0;

    uint _e135 = dispatch.sampling[3u];
    bool _e137 = ((_e135 & 2u) != 0u);
    phi_3467_ = _e137;
    if (_e137) {
        float _e139 = surface_8.transmission;
        phi_3467_ = (_e139 > 0.0);
    }
    bool _e142 = phi_3467_;
    phi_3473_ = _e142;
    if (_e142) {
        bool _e144 = surface_8.thinWalled;
        phi_3473_ = !(_e144);
    }
    bool _e147 = phi_3473_;
    phi_3481_ = _e147;
    if (_e147) {
        float3 _e149 = surface_8.geometric;
        float3 _e150 = direction_1;
        phi_3481_ = (dot(_e149, _e150) < 0.0);
    }
    bool _e154 = phi_3481_;
    return _e154;
}

/*
 * All GGX evaluations return the normal distribution, correlated visibility
 * and density of the reflected direction sampled from visible microfacets.
 */
float3 PathGgx(float roughness, float nv, float nl, float3 normal, float3 facet) {
    float alpha = roughness * roughness;
    float a2 = alpha * alpha;
    float3 radial = cross(normal, facet);
    float denominator = a2 + (1 - a2) * dot(radial, radial);
    float distribution = a2 / (kPathPi * denominator * denominator);
    float viewMask = sqrt(nv * nv * (1 - a2) + a2);
    float lightMask = sqrt(nl * nl * (1 - a2) + a2);
    return float3(distribution, 0.5f / (nl * viewMask + nv * lightMask),
                  distribution / (2 * (nv + viewMask)));
}

float3 PathBaseGgx(
    PathSurface surface, float3 view, float3 light, float3 facet, float nv, float nl) {
    if (surface.anisotropy_ <= 0) {
        return PathGgx(surface.roughness, nv, nl, surface.normal, facet);
    }
    float2 axes = PathGgxAxes(surface, false);
    float3 tangent = surface.tangent_;
    float3 bitangent = cross(surface.normal, tangent);
    float3 h = float3(dot(facet, tangent) / axes.x, dot(facet, bitangent) / axes.y,
                      dot(facet, surface.normal));
    float denominator = dot(h, h);
    float distribution = 1 / (kPathPi * axes.x * axes.y * denominator * denominator);
    float sv = length(float3(axes.x * dot(view, tangent), axes.y * dot(view, bitangent), nv));
    float sl = length(float3(axes.x * dot(light, tangent), axes.y * dot(light, bitangent), nl));
    return float3(distribution, 0.5f / (nl * sv + nv * sl), distribution / (2 * (nv + sv)));
}

/*
 * Both the direct light estimator and path continuation use the same energy
 * compensation for rough diffuse reflection. Evaluate both albedos together.
 */
float3 PathRoughDiffuse(PathSurface surface, float nv, float nl, float alignment) {
    float roughness = surface.diffuse_roughness_;
    if (roughness <= 1e-7f) {
        return surface.color / kPathPi;
    }
    float scale = 1 / (1 + (0.5f - 2 / (3 * kPathPi)) * roughness);
    float average = scale * (1 + (2.0f / 3 - 28 / (15 * kPathPi)) * roughness);
    float2 m = 1 - float2(nv, nl);
    float2 fit = m * (0.05710853f + m * (0.49188187f + m * (-0.33218144f + m * 0.071442995f)));
    float2 loss = max(1e-7f, 1 - scale * (1 + roughness * fit));
    float3 color = saturate(surface.color);
    float3 trapped = color * color * average / max(1e-7f, 1 - color * (1 - average));
    float projected = alignment - nl * nv;
    if (projected > 0) {
        projected /= max(1e-7f, max(nv, nl));
    }
    float3 singleBounce = color * scale * (1 + roughness * projected);
    float3 multiple = trapped * loss.y * (loss.x / max(1e-7f, 1 - average));
    return (singleBounce + multiple) / kPathPi;
}

float3 PathEvaluateDielectric(
    PathSurface surface, float3 view, float3 outgoing, out float pdf) {
    pdf = 0;
    float3 normal = surface.normal;
    float nv = dot(normal, view);
    float nl = dot(normal, outgoing);
    if (nv <= 0 || nl * dot(surface.geometric, outgoing) <= 0) {
        return 0;
    }
    float eta = PathRelativeIor(surface);
    bool reflected = nl > 0;
    bool refracted = !reflected && !surface.thinWalled;
    float3 visible = reflected ? outgoing : reflect(outgoing, normal);
    float3 sum = view + (refracted ? eta * outgoing : visible);
    float norm2 = dot(sum, sum);
    if (!(norm2 > 0)) {
        return 0;
    }
    float3 facet = (dot(sum, normal) < 0 ? -sum : sum) * rsqrt(norm2);
    float vh = dot(view, facet);
    float lh = dot(refracted ? outgoing : visible, facet);
    if (vh <= 0 || (refracted ? lh >= 0 : lh <= 0)) {
        return 0;
    }
    float3 terms = PathBaseGgx(surface, view, visible, facet, nv, abs(nl));
    float fresnel = PathFresnel(vh, eta, surface.thinWalled);
    float response = terms.x * terms.y * abs(nl);
    if (reflected) {
        pdf = fresnel * terms.z;
        return fresnel * response;
    }
    if (fresnel == 1) {
        return 0;
    }

    /*
     * Convert the half-vector density to a transmitted solid angle. Thin
     * sheets use a mirrored direction and keep the reflection Jacobian.
     */
    pdf = (1 - fresnel) * terms.z;
    if (refracted) {
        float denominator = lh + vh / eta;
        float conversion = 4 * vh * (-lh / max(denominator * denominator, 1e-20f));
        pdf *= conversion;
        response *= conversion / (eta * eta);
    }
    return (1 - fresnel) * PathDielectricTint(surface) * response;
}

float PathFifthPower(float value) {
    float squared = value * value;
    return squared * squared * value;
}

float3 PathEvaluateReflection(
    PathSurface surface, float3 view, float3 outgoing, out float pdf) {
    pdf = 0;
    float nv = dot(surface.normal, view);
    float nl = dot(surface.normal, outgoing);
    if (nv <= 0 || (nl <= 0 && surface.coat_ == 0) || dot(surface.geometric, outgoing) <= 0) {
        return 0;
    }
    if (surface.model != 2u) {
        pdf = nl / kPathPi;
        return surface.color * pdf;
    }
    float3 facet = normalize(view + outgoing);
    float schlick = PathFifthPower(1 - saturate(dot(view, facet)));
    float coatFresnel = surface.coat_ * (0.04f + 0.96f * schlick);
    float3 weights = PathLobeWeights(surface);
    float3 result = 0;
    if (nl > 0) {
        float3 f0 = lerp(surface.specular, surface.color, surface.metalness);
        float3 fresnel = f0 + (1 - f0) * schlick;
        float3 terms = PathBaseGgx(surface, view, outgoing, facet, nv, nl);
        float grazing = (1 - saturate(nv)) * (1 - surface.roughness * surface.roughness);
        float3 layer = (1 - surface.specular) * (1 - PathFifthPower(grazing));
        float3 diffuse = (1 - surface.metalness) * layer *
                         PathRoughDiffuse(surface, nv, nl, dot(view, outgoing));
        float3 gloss = surface.glossScale * fresnel * terms.x * terms.y;
        pdf = weights.x * nl / kPathPi + weights.y * terms.z;
        result = (diffuse + gloss) * ((1 - coatFresnel) * nl);
    }
    if (surface.coat_ > 0) {
        float coatNv = dot(surface.coat_normal_, view);
        float coatNl = dot(surface.coat_normal_, outgoing);
        if (coatNv > 0 && coatNl > 0) {
            float3 coat = PathGgx(
                surface.coat_roughness_, coatNv, coatNl, surface.coat_normal_, facet);
            pdf += weights.z * coat.z;
            result += coatFresnel * coat.x * coat.y * coatNl;
        }
    }
    return result;
}

float3 PathEvaluate(PathSurface surface, float3 view, float3 outgoing, out float pdf) {
    float transmission = surface.transmission;
    float3 response = 0;
    pdf = 0;
    if (transmission < 1) {
        response = PathEvaluateReflection(surface, view, outgoing, pdf) * (1 - transmission);
        pdf *= 1 - transmission;
    }
    if (transmission > 0 && PathRoughDielectric(surface)) {
        float dielectricPdf;
        response += transmission * PathEvaluateDielectric(surface, view, outgoing, dielectricPdf);
        pdf += transmission * dielectricPdf;
    }
    return response;
}

/*
 * The DirectX scene header holds word offsets. Material and attribute indices
 * within a section count float4 records. Keep bitwise addresses out of floating
 * point arithmetic so that subnormal payloads survive fast-math compilation.
 */
uint4 PathReadWords(uint index) {
    return unnamed_2.Load4(index * 4u);
}

float4 PathReadVector(uint index) {
    return asfloat(PathReadWords(index));
}

uint PathAttributeAddress(uint index) {
    return 4u * unnamed_2.Load(4u) + 16u * index;
}

float4 PathLoadAttribute(uint index) {
    return asfloat(unnamed_2.Load4(PathAttributeAddress(index)));
}

float4 PathInterpolate(uint plane, uint3 ids, float3 weights) {
    return PathLoadAttribute(plane + ids.x) * weights.x +
           PathLoadAttribute(plane + ids.y) * weights.y +
           PathLoadAttribute(plane + ids.z) * weights.z;
}

bool PathIsFinite(float value) {
    return (asuint(value) & 0x7fffffffu) < 0x7f800000u;
}

float PathCoordinate(float value, uint wrap) {
    if (!PathIsFinite(value)) {
        return 0;
    }
    return wrap == 0u ? saturate(value) : fmod(value, wrap == 1u ? 1.0f : 2.0f);
}

uint PathWrapTexel(int index, uint size, uint wrap) {
    if (wrap == 0u) {
        return uint(clamp(index, 0, int(size) - 1));
    }

    /*
     * Avoid remainder on negative integers in shader model 5. The mirrored
     * period includes both edge texels before reversing direction.
     */
    uint period = wrap == 1u ? size : 2u * size;
    uint wrapped = index < 0 ? period - 1u - (uint(-1 - index) % period)
                             : uint(index) % period;
    return wrapped < size ? wrapped : period - 1u - wrapped;
}

struct PathImage {
    uint2 size_;
    uint flags_;
    uint address_;
    float3 u_;
    float3 v_;
};

PathImage PathLoadImage(uint block, uint3 ids, float3 weights, out float2 uv) {
    float4 header = PathLoadAttribute(block);
    uint4 transform = unnamed_2.Load4(PathAttributeAddress(block + 1u));
    PathImage image;
    image.size_ = uint2(header.xy);
    image.flags_ = uint(header.w);
    image.u_ = asfloat(transform.xyz);
    image.v_ = PathLoadAttribute(block + 2u).xyz;

    /*
     * Extended descriptors point to an independent image plane. Legacy
     * descriptors have a zero word and store pixels after the UV rows.
     */
    image.address_ = PathAttributeAddress(transform.w != 0u ? transform.w : block + 3u);
    uv = PathInterpolate(uint(header.z), ids, weights).xy;
    return image;
}

float4 PathTexelColor(PathImage image, int2 pixel) {
    uint x = PathWrapTexel(pixel.x, image.size_.x, image.flags_ & 3u);
    uint y = PathWrapTexel(pixel.y, image.size_.y, (image.flags_ >> 2u) & 3u);
    uint rgba = unnamed_2.Load(image.address_ + 4u * (y * image.size_.x + x));
    float4 value = float4(uint4(rgba, rgba >> 8u, rgba >> 16u, rgba >> 24u) & 255u) / 255.0f;
    if ((image.flags_ & 32u) != 0u) {
        float3 decoded = pow((value.rgb + 0.055f) / 1.055f, 2.4f);
        value.rgb = value.rgb <= 0.04045f ? value.rgb / 12.92f : decoded;
    }
    return value;
}

float4 PathSampleImage(PathImage image, float2 uv) {
    float2 bounded = float2(
        PathCoordinate(dot(image.u_, float3(uv, 1)), image.flags_ & 3u),
        PathCoordinate(dot(image.v_, float3(uv, 1)), (image.flags_ >> 2u) & 3u));
    float2 texel = bounded * float2(image.size_) - 0.5f;
    if ((image.flags_ & 16u) == 0u) {
        return PathTexelColor(image, int2(floor(texel + 0.5f)));
    }
    int2 origin = int2(floor(texel));
    float2 blend = frac(texel);
    float4 top = lerp(PathTexelColor(image, origin), PathTexelColor(image, origin + int2(1, 0)),
                      blend.x);
    float4 bottom = lerp(PathTexelColor(image, origin + int2(0, 1)),
                         PathTexelColor(image, origin + int2(1, 1)), blend.x);
    return lerp(top, bottom, blend.y);
}

float4 PathBaseMap(uint block, uint3 ids, float3 weights) {
    if (block == 0u) {
        return 1;
    }
    float2 uv;
    PathImage image = PathLoadImage(block, ids, weights, uv);
    return PathSampleImage(image, uv);
}

float4 PathVertexColor(uint3 ids, float3 weights, uint colorBase, uint block) {
    float4 tint = PathBaseMap(block, ids, weights);
    if (colorBase != 0u) {
        tint *= PathInterpolate(colorBase, ids, weights);
    }
    return tint;
}

float4 PathEmission(uint extra, uint3 ids, float3 weights) {
    float4 emission = PathLoadAttribute(extra + 2u);
    float3 map = PathBaseMap(uint(emission.w), ids, weights).rgb;
    return float4(emission.rgb * map, PathLoadAttribute(extra + 1u).w);
}

/*
 * Dispatch reserves bit zero for accumulation. In the remaining scene mask,
 * bits 7 through 10 select the seven-vector layout for every draw, including
 * plain and emissive materials. Bit 10 adds two map groups to each auxiliary.
 */
static const uint kPathStandardMaps = 1u << 10u;
static const uint kPathWideMaterials = (1u << 7u) | (1u << 8u) | (1u << 9u) | kPathStandardMaps;

uint PathFeatures() {
    return dispatch.sampling.w >> 1u;
}

PathMaterial PathLoadMaterial(uint index) {
    bool wide = (PathFeatures() & kPathWideMaterials) != 0u;
    uint start = unnamed_2.Load(12u) + (wide ? 28u : 20u) * index;
    PathMaterial material = (PathMaterial)0;
    material.colorRoughness = PathReadVector(start);
    material.specularMetalness = PathReadVector(start + 4u);
    material.coverageFlagsModel = PathReadVector(start + 8u);
    material.transmissionIorThin = PathReadVector(start + 12u);
    material.absorption = PathReadVector(start + 16u);
    if (wide) {
        material.base_lobes_ = PathReadVector(start + 20u);
        uint4 coat = PathReadWords(start + 24u);
        material.coat_ = asfloat(coat.xy);
        material.tangent_plane_ = coat.z;
        material.ao_intensity_ = asfloat(coat.w);
    } else if (material.transmissionIorThin.x == 0) {
        material.coat_ = material.absorption.xy;
    }
    return material;
}

PathFace PathLoadFace(uint index) {
    uint start = unnamed_2.Load(8u) + 8u * index;
    PathFace face;
    face.verticesAndMaterial = PathReadWords(start);
    face.geometricBits = PathReadWords(start + 4u);
    return face;
}

float3 PathTransmittancevf3f1_(inout float3 absorption, inout float distance_)
{
    float3 local_13 = (float3)0;

    float3 _e134 = absorption;
    if (!(any((_e134 > float3(0.0, 0.0, 0.0))))) {
        return float3(1.0, 1.0, 1.0);
    }
    float _e138 = distance_;
    if ((_e138 < kPathRayLimit)) {
        float3 _e141 = absorption;
        float _e143 = distance_;
        local_13 = exp((-(_e141) * _e143));
    } else {
        float3 _e146 = absorption;
        local_13 = ((_e146 == float3(0.0, 0.0, 0.0)) ? float3(1.0, 1.0, 1.0) : float3(0.0, 0.0, 0.0));
    }
    float3 _e149 = local_13;
    return _e149;
}

float3 PathDirectstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3structPathLightvf4vf4vf4vf41vf3structTraceRayvf4vf41u1_(inout PathSurface surface_12, inout float3 view_6, inout PathLight light_2, inout float3 absorption_1, inout TraceRay_ shadow, inout uint rng_1)
{
    bool rectangle = (bool)0;
    float3 direction_2 = (float3)0;
    float distance_1 = (float)0;
    float3 energy = (float3)0;
    float3 point_1 = (float3)0;
    float3 halfWidth = (float3)0;
    float3 halfHeight = (float3)0;
    float u_1 = (float)0;
    uint param_113 = (uint)0;
    float v_1 = (float)0;
    uint param_114 = (uint)0;
    float3 offset = (float3)0;
    float param_115 = (float)0;
    float projected_1 = (float)0;
    float radius_2 = (float)0;
    float squared = (float)0;
    float edge = (float)0;
    float angle = (float)0;
    float decay = (float)0;
    float falloff = (float)0;
    float local_14 = (float)0;
    float coordinate = (float)0;
    float3 response_2 = (float3)0;
    float pdf_3 = (float)0;
    PathSurface param_116 = (PathSurface)0;
    float3 param_117 = (float3)0;
    float3 param_118 = (float3)0;
    float param_119 = (float)0;
    float3 medium = (float3)0;
    PathSurface param_120 = (PathSurface)0;
    float3 param_121 = (float3)0;
    float3 local_15 = (float3)0;
    float3 local_16 = (float3)0;
    float3 value_4 = (float3)0;
    float3 param_122 = (float3)0;
    float param_123 = (float)0;
    PathSurface param_124 = (PathSurface)0;
    float3 param_125 = (float3)0;
    float param_126 = (float)0;
    bool phi_3588_ = (bool)0;
    bool phi_3606_ = (bool)0;
    bool phi_3663_ = (bool)0;

    shadow = ConstructTraceRay_(float4(0.0, 0.0, 0.0, 0.0), float4(0.0, 0.0, 0.0, 0.0));
    uint _e178 = dispatch.sampling[3u];
    bool _e180 = ((_e178 & 16u) != 0u);
    phi_3588_ = _e180;
    if (_e180) {
        float _e183 = light_2.decay[1u];
        phi_3588_ = (_e183 != 0.0);
    }
    bool _e186 = phi_3588_;
    rectangle = _e186;
    float4 _e188 = light_2.position;
    direction_2 = _e188.xyz;
    distance_1 = kPathRayLimit;
    float4 _e192 = light_2.energy;
    energy = _e192.xyz;
    bool _e194 = rectangle;
    phi_3606_ = _e194;
    if (!(_e194)) {
        float _e198 = light_2.position[3u];
        phi_3606_ = (_e198 >= 0.0);
    }
    bool _e201 = phi_3606_;
    if (_e201) {
        float3 _e202 = direction_2;
        point_1 = _e202;
        halfWidth = float3(0.0, 0.0, 0.0);
        halfHeight = float3(0.0, 0.0, 0.0);
        bool _e203 = rectangle;
        if (_e203) {
            float _e206 = light_2.position[3u];
            float _e209 = light_2.energy[3u];
            float _e212 = light_2.cone[3u];
            halfWidth = float3(_e206, _e209, _e212);
            float4 _e215 = light_2.cone;
            halfHeight = _e215.xyz;
            uint _e217 = rng_1;
            param_113 = _e217;
            const float _e218 = PathRandomu1_(param_113);
            uint _e219 = param_113;
            rng_1 = _e219;
            u_1 = ((_e218 * 2.0) - 1.0);
            uint _e222 = rng_1;
            param_114 = _e222;
            const float _e223 = PathRandomu1_(param_114);
            uint _e224 = param_114;
            rng_1 = _e224;
            v_1 = ((_e223 * 2.0) - 1.0);
            float _e227 = u_1;
            float3 _e228 = halfWidth;
            float _e230 = v_1;
            float3 _e231 = halfHeight;
            float3 _e234 = point_1;
            point_1 = (_e234 + ((_e228 * _e227) + (_e231 * _e230)));
        }
        float3 _e236 = point_1;
        float3 _e238 = surface_12.position;
        offset = (_e236 - _e238);
        float3 _e240 = offset;
        distance_1 = length(_e240);
        float _e242 = distance_1;
        bool _e243 = (_e242 > 1e-6);
        phi_3663_ = _e243;
        if (_e243) {
            float _e244 = distance_1;
            param_115 = _e244;
            const bool _e245 = PathIsFinite(param_115);
            phi_3663_ = _e245;
        }
        bool _e247 = phi_3663_;
        if (!(_e247)) {
            return float3(0.0, 0.0, 0.0);
        }
        float3 _e249 = offset;
        float _e250 = distance_1;
        direction_2 = (_e249 / (_e250).xxx);
        bool _e253 = rectangle;
        if (_e253) {
            float3 _e254 = direction_2;
            float3 _e255 = halfWidth;
            float3 _e256 = halfHeight;
            projected_1 = dot(_e254, cross(_e255, _e256));
            float _e259 = projected_1;
            if (!((_e259 > 0.0))) {
                return float3(0.0, 0.0, 0.0);
            }
            float _e262 = projected_1;
            float _e264 = distance_1;
            float _e265 = distance_1;
            float3 _e268 = energy;
            energy = (_e268 * ((4.0 * _e262) / (_e264 * _e265)));
        } else {
            float _e272 = light_2.position[3u];
            if ((_e272 > 0.0)) {
                float _e274 = distance_1;
                float _e277 = light_2.position[3u];
                if ((_e274 >= _e277)) {
                    return float3(0.0, 0.0, 0.0);
                }
                float _e279 = distance_1;
                float _e282 = light_2.position[3u];
                radius_2 = (_e279 / _e282);
                float _e284 = radius_2;
                float _e285 = radius_2;
                squared = (_e284 * _e285);
                float _e287 = squared;
                float _e288 = squared;
                edge = (1.0 - (_e287 * _e288));
                float _e291 = edge;
                float _e292 = edge;
                float3 _e294 = energy;
                energy = (_e294 * (_e291 * _e292));
            }
            float _e298 = light_2.cone[3u];
            if ((_e298 > 0.0)) {
                float3 _e300 = direction_2;
                float4 _e303 = light_2.cone;
                angle = dot(-(_e300), _e303.xyz);
                float _e306 = angle;
                float _e309 = light_2.cone[3u];
                if (!((_e306 >= _e309))) {
                    return float3(0.0, 0.0, 0.0);
                }
                float _e314 = light_2.energy[3u];
                float _e317 = light_2.cone[3u];
                if ((_e314 > _e317)) {
                    float _e321 = light_2.cone[3u];
                    float _e324 = light_2.energy[3u];
                    float _e325 = angle;
                    float3 _e327 = energy;
                    energy = (_e327 * smoothstep(_e321, _e324, _e325));
                }
            }
            float _e331 = light_2.decay[0u];
            decay = max(0.0, _e331);
            float _e333 = decay;
            if ((_e333 == 2.0)) {
                float _e335 = distance_1;
                float _e336 = distance_1;
                local_14 = (_e335 * _e336);
            } else {
                float _e338 = distance_1;
                float _e339 = decay;
                local_14 = pow(_e338, _e339);
            }
            float _e341 = local_14;
            falloff = _e341;
            float _e342 = falloff;
            float3 _e344 = energy;
            energy = (_e344 / (max(0.01, _e342)).xxx);
        }
    }
    uint _e348 = surface_12.model;
    bool _e350 = rectangle;
    if (((_e348 == 3u) && !(_e350))) {
        float3 _e354 = surface_12.normal;
        float3 _e355 = direction_2;
        coordinate = clamp((0.5 + (0.5 * dot(_e354, _e355))), 0.0, 1.0);
        float3 _e361 = surface_12.color;
        float _e362 = coordinate;
        response_2 = (_e361 * ((0.7 + (0.3 * smoothstep(0.699999, 0.700001, _e362))) / 3.1415927));
    } else {
        PathSurface _e368 = surface_12;
        param_116 = _e368;
        float3 _e369 = view_6;
        param_117 = _e369;
        float3 _e370 = direction_2;
        param_118 = _e370;
        const float3 _e371 = PathEvaluate(param_116, param_117, param_118, param_119);
        float _e372 = param_119;
        pdf_3 = _e372;
        response_2 = _e371;
    }
    PathSurface _e373 = surface_12;
    param_120 = _e373;
    float3 _e374 = direction_2;
    param_121 = _e374;
    const bool _e375 = PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_(param_120, param_121);
    if (_e375) {
        bool _e377 = surface_12.front;
        if (_e377) {
            float3 _e379 = surface_12.absorption;
            local_16 = _e379;
        } else {
            local_16 = float3(0.0, 0.0, 0.0);
        }
        float3 _e380 = local_16;
        local_15 = _e380;
    } else {
        float3 _e381 = absorption_1;
        local_15 = _e381;
    }
    float3 _e382 = local_15;
    medium = _e382;
    float3 _e383 = response_2;
    float3 _e384 = energy;
    float3 _e386 = medium;
    param_122 = _e386;
    float _e387 = distance_1;
    param_123 = _e387;
    const float3 _e388 = PathTransmittancevf3f1_(param_122, param_123);
    value_4 = ((_e383 * _e384) * _e388);
    float3 _e390 = value_4;
    if (any((_e390 != float3(0.0, 0.0, 0.0)))) {
        PathSurface _e393 = surface_12;
        param_124 = _e393;
        float3 _e394 = direction_2;
        param_125 = _e394;
        float _e395 = distance_1;
        param_126 = _e395;
        const TraceRay_ _e396 = PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_(param_124, param_125, param_126);
        shadow = _e396;
    }
    float3 _e397 = value_4;
    return _e397;
}

PathLight ConstructPathLight(float4 arg0, float4 arg1, float4 arg2, float4 arg3) {
    PathLight ret = (PathLight)0;
    ret.position = arg0;
    ret.energy = arg1;
    ret.cone = arg2;
    ret.decay = arg3;
    return ret;
}

PathLight PathLoadLightu1_(inout uint index_8)
{
    uint start_2 = (uint)0;
    uint param_127 = (uint)0;
    uint param_128 = (uint)0;
    uint param_129 = (uint)0;
    uint param_130 = (uint)0;

    uint _e139 = asuint(unnamed_2.Load(4*4+0));
    uint _e140 = index_8;
    start_2 = (_e139 + (16u * _e140));
    uint _e143 = start_2;
    param_127 = _e143;
    const float4 _e144 = PathReadVector(param_127);
    uint _e145 = start_2;
    param_128 = (_e145 + 4u);
    const float4 _e147 = PathReadVector(param_128);
    uint _e148 = start_2;
    param_129 = (_e148 + 8u);
    const float4 _e150 = PathReadVector(param_129);
    uint _e151 = start_2;
    param_130 = (_e151 + 12u);
    const float4 _e153 = PathReadVector(param_130);
    const PathLight pathlight = ConstructPathLight(_e144, _e147, _e150, _e153);
    return pathlight;
}

float3 PathAmbientstructPathViewvf4vf4vf4vf4vf4vf4vf4vf43vf45vf4vf41vf3_(inout PathView view_7, inout float3 normal_3)
{
    float3 light_3 = (float3)0;
    uint index_9 = (uint)0;
    float x_1 = (float)0;
    float y_3 = (float)0;
    float z = (float)0;

    float4 _e139 = view_7.ambient;
    light_3 = _e139.xyz;
    float _e143 = view_7.ambient[3u];
    if ((_e143 >= 1.0)) {
        index_9 = 0u;
        bool loop_init = true;
        while(true) {
            if (!loop_init) {
                uint _e158 = index_9;
                index_9 = (_e158 + asuint(1));
            }
            loop_init = false;
            uint _e145 = index_9;
            if ((_e145 < 3u)) {
                uint _e147 = index_9;
                float4 _e150 = view_7.gradient[min(uint(_e147), 2u)];
                uint _e152 = index_9;
                float _e154 = normal_3[min(uint(_e152), 2u)];
                float3 _e156 = light_3;
                light_3 = (_e156 + (_e150.xyz * _e154));
                continue;
            } else {
                break;
            }
        }
    }
    float _e163 = view_7.ambient[3u];
    if ((_e163 >= 2.0)) {
        float _e166 = normal_3[0u];
        x_1 = _e166;
        float _e168 = normal_3[1u];
        y_3 = _e168;
        float _e170 = normal_3[2u];
        z = _e170;
        float4 _e173 = view_7.curvature[0];
        float _e175 = x_1;
        float _e176 = y_3;
        float4 _e181 = view_7.curvature[1];
        float _e183 = y_3;
        float _e184 = z;
        float4 _e190 = view_7.curvature[2];
        float _e192 = z;
        float _e193 = z;
        float4 _e199 = view_7.curvature[3];
        float _e201 = x_1;
        float _e202 = z;
        float4 _e208 = view_7.curvature[4];
        float _e210 = x_1;
        float _e211 = x_1;
        float _e213 = y_3;
        float _e214 = y_3;
        float3 _e219 = light_3;
        light_3 = (_e219 + (((((_e173.xyz * (_e175 * _e176)) + (_e181.xyz * (_e183 * _e184))) + (_e190.xyz * (_e192 * _e193))) + (_e199.xyz * (_e201 * _e202))) + (_e208.xyz * ((_e210 * _e211) - (_e213 * _e214)))));
    }
    float3 _e221 = light_3;
    return max(_e221, (0.0).xxx);
}

float PathGgxEnergyu1_(inout uint index_10)
{
    uint _e134 = asuint(unnamed_2.Load(0*4+0));
    uint _e136 = index_10;
    uint _e140 = asuint(unnamed_2.Load(((_e134 + 68u) + _e136)*4+0));
    return asfloat(_e140);
}

float3 PathMetalScalestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41f1_(inout PathSurface surface_13, inout float cosine_3)
{
    float x_2 = (float)0;
    float y_4 = (float)0;
    uint a_1 = (uint)0;
    uint b_1 = (uint)0;
    uint top = (uint)0;
    uint bottom = (uint)0;
    float energy_1 = (float)0;
    uint param_131 = (uint)0;
    uint param_132 = (uint)0;
    uint param_133 = (uint)0;
    uint param_134 = (uint)0;
    float average = (float)0;
    uint param_135 = (uint)0;
    uint param_136 = (uint)0;
    float3 f0_1 = (float3)0;
    float3 fresnel_2 = (float3)0;
    float3 multiple = (float3)0;

    float _e151 = surface_13.roughness;
    x_2 = clamp(((16.0 * _e151) - 0.5), 0.0, 15.0);
    float _e155 = cosine_3;
    y_4 = clamp(((16.0 * _e155) - 0.5), 0.0, 15.0);
    float _e159 = x_2;
    a_1 = uint(_e159);
    uint _e161 = a_1;
    b_1 = min((_e161 + 1u), 15u);
    float _e164 = y_4;
    top = (uint(_e164) * 16u);
    uint _e167 = top;
    bottom = min((_e167 + 16u), 240u);
    uint _e170 = top;
    uint _e171 = a_1;
    param_131 = (_e170 + _e171);
    const float _e173 = PathGgxEnergyu1_(param_131);
    uint _e174 = top;
    uint _e175 = b_1;
    param_132 = (_e174 + _e175);
    const float _e177 = PathGgxEnergyu1_(param_132);
    float _e178 = x_2;
    uint _e179 = a_1;
    uint _e183 = bottom;
    uint _e184 = a_1;
    param_133 = (_e183 + _e184);
    const float _e186 = PathGgxEnergyu1_(param_133);
    uint _e187 = bottom;
    uint _e188 = b_1;
    param_134 = (_e187 + _e188);
    const float _e190 = PathGgxEnergyu1_(param_134);
    float _e191 = x_2;
    uint _e192 = a_1;
    float _e196 = y_4;
    float _e197 = y_4;
    energy_1 = lerp(lerp(_e173, _e177, (_e178 - float(_e179))), lerp(_e186, _e190, (_e191 - float(_e192))), (_e196 - floor(_e197)));
    uint _e201 = a_1;
    param_135 = (256u + _e201);
    const float _e203 = PathGgxEnergyu1_(param_135);
    uint _e204 = b_1;
    param_136 = (256u + _e204);
    const float _e206 = PathGgxEnergyu1_(param_136);
    float _e207 = x_2;
    uint _e208 = a_1;
    average = lerp(_e203, _e206, (_e207 - float(_e208)));
    float3 _e213 = surface_13.color;
    f0_1 = min(_e213, (1.0).xxx);
    float3 _e216 = f0_1;
    float3 _e217 = f0_1;
    fresnel_2 = (_e216 + (((1.0).xxx - _e217) / (21.0).xxx));
    float3 _e223 = fresnel_2;
    float _e224 = average;
    float3 _e226 = fresnel_2;
    float _e227 = average;
    multiple = ((_e223 * _e224) / ((1.0).xxx - (_e226 * (1.0 - _e227))));
    float _e234 = surface_13.metalness;
    float3 _e235 = multiple;
    float _e237 = energy_1;
    return (float3(1.0, 1.0, 1.0) + ((_e235 * _e234) * ((1.0 / _e237) - 1.0)));
}

float3 PathNormalizeOr(float3 value, float3 fallback) {
    float norm2 = dot(value, value);
    return norm2 > 0 && PathIsFinite(norm2) ? value * rsqrt(norm2) : fallback;
}

float3 PathFacingNormal(float3 normal, float3 geometric, float3 incoming) {
    return dot(normal, geometric) > 0 && dot(normal, incoming) < 0 ? normal : geometric;
}

/*
 * Authored tangents belong to UV channel zero. For other channels the
 * attribute packer clears frame.x so the selected UVs determine handedness.
 */
float3 PathTangentNormal(
    uint3 ids, float3 weights, float3 normal, float3 mapped, float4 frame, uint uvPlane) {
    float4 authored = 0;
    if (frame.x > 0) {
        authored = PathInterpolate(uint(frame.x), ids, weights);
    }
    float3 tangent = authored.xyz;
    float handedness = authored.w;
    if (dot(tangent, tangent) < 1e-12f || handedness == 0) {
        float2 a = PathLoadAttribute(uvPlane + ids.x).xy;
        float2 b = PathLoadAttribute(uvPlane + ids.y).xy - a;
        float2 c = PathLoadAttribute(uvPlane + ids.z).xy - a;
        float determinant = b.x * c.y - c.x * b.y;
        if (abs(determinant) <= 1e-12f) {
            return normal;
        }
        uint positions = uint(frame.y);
        float3 origin = PathLoadAttribute(positions + ids.x).xyz;
        float3 edge1 = PathLoadAttribute(positions + ids.y).xyz - origin;
        float3 edge2 = PathLoadAttribute(positions + ids.z).xyz - origin;
        tangent = (c.y * edge1 - b.y * edge2) / determinant;
        float3 across = (b.x * edge2 - c.x * edge1) / determinant;
        handedness = dot(cross(normal, tangent), across);
    }
    tangent = PathNormalizeOr(tangent - normal * dot(tangent, normal), float3(0, 0, 0));
    float3 bitangent = cross(normal, tangent) * (handedness < 0 ? -1.0f : 1.0f);
    return PathNormalizeOr(tangent * mapped.x + bitangent * mapped.y + normal * mapped.z, normal);
}

float3 PathMappedNormal(
    uint extra, float4 maps, uint3 ids, float3 weights, float3 normal, bool front) {
    uint block = uint(maps.x);
    float4 frame = PathLoadAttribute(extra + 1u);
    float2 uv;
    PathImage image = PathLoadImage(block, ids, weights, uv);
    float3 value = PathSampleImage(image, uv).rgb;
    float3 mapped = 2 * value - 1;
    if (frame.z > 0) {
        float3 world = PathLoadAttribute(extra + 3u).xyz * mapped.x +
                       PathLoadAttribute(extra + 4u).xyz * mapped.y +
                       PathLoadAttribute(extra + 5u).xyz * mapped.z;
        return PathNormalizeOr(front ? world : -world, normal);
    }
    if (frame.z < 0) {
        /*
         * Difference in the authored UV channel before its scale and rotation.
         * Each tap uses the same addressing, filtering and color conversion.
         */
        float2 delta = 1.0f / float2(image.size_);
        float horizontal = PathSampleImage(image, uv + float2(delta.x, 0)).r;
        float vertical = PathSampleImage(image, uv + float2(0, delta.y)).r;
        mapped = float3((value.r - float2(horizontal, vertical)) * maps.z, 1);
    } else {
        mapped.xy *= maps.zw;
    }
    return PathTangentNormal(ids, weights, normal, mapped, frame, uint(PathLoadAttribute(block).z));
}

/*
 * Iterate only the optional standard masks. A single sampling site keeps
 * the filter and sRGB decode from being inlined eight times in cs_5_0.
 */
void PathApplyMasks(
    uint extra, uint3 ids, float3 weights, inout PathMaterial material, inout PathSurface surface) {
    uint4 base = uint4(PathLoadAttribute(extra + 6u));
    uint4 layers = uint4(PathLoadAttribute(extra + 7u));
    [loop]
    for (uint slot = 0u; slot < 8u; ++slot) {
        uint address = (slot < 4u ? base : layers)[slot & 3u];
        if (address == 0u) {
            continue;
        }
        float3 mask = PathBaseMap(address, ids, weights).rgb;
        switch (slot) {
        case 0u:
            surface.roughness *= mask.g;
            surface.metalness *= mask.b;
            break;
        case 1u:
            surface.ambient_occlusion_ = saturate(lerp(1.0f, mask.r, material.ao_intensity_));
            break;
        case 2u: {
            surface.anisotropy_ *= mask.b;
            float2 direction = 2 * mask.rg - 1;
            float angle = material.base_lobes_.z;
            float2 rotation = float2(cos(angle), sin(angle));

            /*
             * Compose rotations in the tangent plane. A neutral RG vector
             * keeps the uniform orientation and avoids normalizing zero.
             */
            if (dot(direction, direction) > 0) {
                direction = normalize(direction);
                rotation = rotation.x * direction + rotation.y * float2(-direction.y, direction.x);
            }
            material.base_lobes_.zw = rotation;
            break;
        }
        case 3u: surface.diffuse_roughness_ *= mask.r; break;
        case 4u: surface.coat_ *= mask.r; break;
        case 5u: surface.coat_roughness_ *= mask.g; break;
        case 6u: surface.transmission *= mask.r; break;
        case 7u: surface.thinWalled = surface.thinWalled || !(mask.g > 0); break;
        }
    }

    /*
     * The packer premultiplies scalar transmission by the nonmetal fraction
     * only when neither multiplier depends on a texture.
     */
    if (base.x != 0u || layers.z != 0u) {
        surface.transmission = (1 - saturate(surface.metalness)) * saturate(surface.transmission);
    }
}

float3 PathBarycentric(TraceHit hit) {
    return float3(1 - hit.u - hit.v, hit.u, hit.v);
}

PathSurface PathReadSurface(TraceRay_ ray, TraceHit hit) {
    PathFace face = PathLoadFace(hit.primitiveIndex);
    PathMaterial material = PathLoadMaterial(face.verticesAndMaterial.w);
    uint3 ids = face.verticesAndMaterial.xyz;
    float3 weights = PathBarycentric(hit);
    float3 incoming = ray.direction.xyz;
    float3 geometric = asfloat(face.geometricBits.xyz);
    PathSurface surface = (PathSurface)0;
    surface.position = ray.origin.xyz + hit.distance_ * incoming;
    surface.front = dot(incoming, geometric) < 0;
    surface.geometric = surface.front ? geometric : -geometric;
    surface.normal = surface.geometric;
    if ((uint(material.coverageFlagsModel.z) & 4u) == 0u) {
        float3 smoothNormal = PathNormalizeOr(PathInterpolate(0u, ids, weights).xyz, geometric);
        surface.normal = surface.front ? smoothNormal : -smoothNormal;
    }
    surface.coat_normal_ = PathFacingNormal(surface.normal, surface.geometric, incoming);
    float4 tint = PathVertexColor(
        ids, weights, face.geometricBits.w, uint(material.transmissionIorThin.w));
    surface.color = max(0.0f, material.colorRoughness.rgb * tint.rgb);
    surface.roughness = material.colorRoughness.w;
    surface.specular = material.specularMetalness.rgb;
    surface.metalness = material.specularMetalness.w;
    surface.model = uint(material.coverageFlagsModel.w);
    surface.transmission = material.transmissionIorThin.x;
    surface.ior = material.transmissionIorThin.y;
    surface.thinWalled = material.transmissionIorThin.z != 0;
    surface.glossScale = 1;
    surface.ambient_occlusion_ = 1;
    surface.diffuse_roughness_ = material.base_lobes_.x;
    surface.anisotropy_ = material.base_lobes_.y;
    surface.coat_ = material.coat_.x;
    surface.coat_roughness_ = material.coat_.y;

    uint extra = uint(material.absorption.w);
    if (extra != 0u) {
        float4 maps = PathLoadAttribute(extra);
        if (maps.x != 0) {
            surface.normal = PathMappedNormal(extra, maps, ids, weights, surface.normal, surface.front);
        }
        if (maps.y != 0) {
            surface.specular *= PathBaseMap(uint(maps.y), ids, weights).r;
        }
        surface.emission = PathEmission(extra, ids, weights);
        if ((PathFeatures() & kPathStandardMaps) != 0u) {
            PathApplyMasks(extra, ids, weights, material, surface);
        }
    }
    surface.normal = PathFacingNormal(surface.normal, surface.geometric, incoming);
    surface.roughness = clamp(surface.roughness, 0.015f, 1.0f);
    surface.metalness = saturate(surface.metalness);
    surface.diffuse_roughness_ = saturate(surface.diffuse_roughness_);
    surface.anisotropy_ = saturate(surface.anisotropy_);
    surface.coat_ = saturate(surface.coat_);
    surface.coat_roughness_ = clamp(surface.coat_roughness_, 0.015f, 1.0f);
    if (surface.transmission > 0 && !surface.thinWalled) {
        surface.absorption = material.absorption.xyz;
    }
    if (surface.anisotropy_ > 0) {
        float3 authored = 0;
        if (material.tangent_plane_ != 0u) {
            authored = PathInterpolate(material.tangent_plane_, ids, weights).xyz;
        }
        float3 normal = surface.normal;
        float3 tangent = PathNormalizeOr(
            authored - normal * dot(authored, normal), PathTangent(normal));
        surface.tangent_ = normalize(material.base_lobes_.z * tangent +
                                     material.base_lobes_.w * cross(normal, tangent));
    }
    return surface;
}

float PathMisWeightf1f1_(inout float sampled, inout float alternative)
{
    float ratio_1 = (float)0;

    float _e134 = alternative;
    if (!((_e134 > 0.0))) {
        return 1.0;
    }
    float _e137 = alternative;
    float _e138 = sampled;
    ratio_1 = (_e137 / _e138);
    float _e140 = ratio_1;
    float _e141 = ratio_1;
    return (1.0 / (1.0 + (_e140 * _e141)));
}

float PathEnvironmentPdfvf3b1_(inout float3 direction_3, inout bool uniformEnvironment_1)
{
    float azimuth_2 = (float)0;
    float phi_2 = (float)0;
    float local_20 = (float)0;
    uint column = (uint)0;
    uint row = (uint)0;
    uint index_11 = (uint)0;
    float previous = (float)0;
    float local_21 = (float)0;
    uint param_179 = (uint)0;
    uint param_180 = (uint)0;
    uint param_181 = (uint)0;

    bool _e144 = uniformEnvironment_1;
    if (_e144) {
        return 0.07957747;
    }
    float _e146 = direction_3[2u];
    float _e148 = direction_3[0u];
    azimuth_2 = atan2(_e146, _e148);
    float _e150 = azimuth_2;
    if ((_e150 < 0.0)) {
        float _e152 = azimuth_2;
        local_20 = (_e152 + 6.2831855);
    } else {
        float _e154 = azimuth_2;
        local_20 = _e154;
    }
    float _e155 = local_20;
    phi_2 = _e155;
    float _e156 = phi_2;
    column = asuint(clamp(int((_e156 * 40.743664)), 0, 255));
    float _e162 = direction_3[1u];
    row = asuint(clamp(int(((_e162 + 1.0) * 64.0)), 0, 127));
    uint _e168 = row;
    uint _e170 = column;
    index_11 = ((256u * _e168) + _e170);
    uint _e172 = index_11;
    if ((_e172 == 0u)) {
        local_21 = 0.0;
    } else {
        uint _e174 = index_11;
        param_179 = (_e174 - 1u);
        const float _e176 = PathLoadCdfu1_(param_179);
        local_21 = _e176;
    }
    float _e177 = local_21;
    previous = _e177;
    uint _e178 = index_11;
    param_180 = _e178;
    const float _e179 = PathLoadCdfu1_(param_180);
    float _e180 = previous;
    param_181 = 32767u;
    const float _e182 = PathLoadCdfu1_(param_181);
    return (((_e179 - _e180) / _e182) * 2607.5945);
}

float3 PathAtlasTexelu1vi2b1_(inout uint atlas, inout int2 coordinate_1, inout bool rgbm)
{
    int2 extent = (int2)0;
    uint2 point_2 = (uint2)0;
    uint pixel_1 = (uint)0;
    uint start_4 = (uint)0;
    float4 value_5 = (float4)0;
    float4 local_22 = (float4)0;
    float3 local_23 = (float3)0;

    uint _e141 = atlas;
    uint _e146 = asuint(unnamed_2.Load((8u + (_e141 * 2u))*4+0));
    uint _e148 = atlas;
    uint _e153 = asuint(unnamed_2.Load((9u + (_e148 * 2u))*4+0));
    extent = int2(asint(_e146), asint(_e153));
    int2 _e156 = coordinate_1;
    int2 _e157 = extent;
    point_2 = asuint(clamp(_e156, int2(0, 0), (_e157 - (1).xx)));
    uint _e163 = point_2[1u];
    int _e165 = extent[0u];
    uint _e169 = point_2[0u];
    pixel_1 = ((_e163 * asuint(_e165)) + _e169);
    uint _e171 = atlas;
    uint _e175 = asuint(unnamed_2.Load((6u + _e171)*4+0));
    start_4 = _e175;
    bool _e176 = rgbm;
    if (_e176) {
        uint _e177 = start_4;
        uint _e178 = pixel_1;
        uint _e182 = asuint(unnamed_2.Load((_e177 + _e178)*4+0));
        local_22 = (float4(_e182 & 0xFF, _e182 >> 8 & 0xFF, _e182 >> 16 & 0xFF, _e182 >> 24) / 255.0);
    } else {
        uint _e184 = start_4;
        uint _e185 = pixel_1;
        uint _e190 = asuint(unnamed_2.Load((_e184 + (2u * _e185))*4+0));
        float2 _e191 = float2(f16tof32(_e190), f16tof32((_e190) >> 16));
        uint _e192 = start_4;
        uint _e193 = pixel_1;
        uint _e199 = asuint(unnamed_2.Load(((_e192 + (2u * _e193)) + 1u)*4+0));
        float2 _e200 = float2(f16tof32(_e199), f16tof32((_e199) >> 16));
        local_22 = float4(_e191.x, _e191.y, _e200.x, _e200.y);
    }
    float4 _e206 = local_22;
    value_5 = _e206;
    bool _e207 = rgbm;
    if (_e207) {
        float4 _e208 = value_5;
        float _e211 = value_5[3u];
        local_23 = (_e208.xyz * (16.0 * _e211));
    } else {
        float4 _e214 = value_5;
        local_23 = _e214.xyz;
    }
    float3 _e216 = local_23;
    return _e216;
}

float3 PathAtlasBandu1u1vf2i1i1b1_(inout uint atlas_1, inout uint face_1, inout float2 uv_2, inout int base_3, inout int level, inout bool rgbm_1)
{
    int extent_1 = (int)0;
    int stride = (int)0;
    int left = (int)0;
    int local_24 = (int)0;
    int top_1 = (int)0;
    int local_25 = (int)0;
    float2 point_3 = (float2)0;
    int2 lower = (int2)0;
    float2 fraction = (float2)0;
    uint param_182 = (uint)0;
    int2 param_183 = (int2)0;
    bool param_184 = (bool)0;
    uint param_185 = (uint)0;
    int2 param_186 = (int2)0;
    bool param_187 = (bool)0;
    uint param_188 = (uint)0;
    int2 param_189 = (int2)0;
    bool param_190 = (bool)0;
    uint param_191 = (uint)0;
    int2 param_192 = (int2)0;
    bool param_193 = (bool)0;

    int _e158 = base_3;
    int _e159 = level;
    extent_1 = max((_e158 >> asuint(_e159)), 1);
    int _e163 = extent_1;
    stride = (_e163 + 2);
    int _e165 = level;
    if ((_e165 < 2)) {
        local_24 = 0;
    } else {
        int _e167 = base_3;
        local_24 = (3 * ((_e167 / 2) + 2));
    }
    int _e171 = local_24;
    left = _e171;
    int _e172 = level;
    if ((_e172 == 0)) {
        local_25 = 0;
    } else {
        int _e174 = base_3;
        local_25 = (2 * (_e174 + 2));
    }
    int _e177 = local_25;
    top_1 = _e177;
    int _e178 = level;
    if ((_e178 > 1)) {
        int _e180 = base_3;
        int _e182 = extent_1;
        int _e185 = level;
        int _e190 = top_1;
        top_1 = (_e190 + (2 * (((_e180 / 2) - (2 * _e182)) + (2 * (_e185 - 2)))));
    }
    int _e192 = left;
    uint _e193 = face_1;
    int _e196 = stride;
    int _e200 = top_1;
    uint _e201 = face_1;
    int _e204 = stride;
    float2 _e211 = uv_2;
    int _e212 = extent_1;
    point_3 = ((float2(float((_e192 + (asint((_e193 % 3u)) * _e196))), float((_e200 + (asint((_e201 / 3u)) * _e204)))) + (0.5).xx) + (_e211 * float(_e212)));
    float2 _e216 = point_3;
    lower = int2(floor(_e216));
    float2 _e219 = point_3;
    int2 _e220 = lower;
    fraction = (_e219 - float2(_e220));
    uint _e223 = atlas_1;
    param_182 = _e223;
    int2 _e224 = lower;
    param_183 = _e224;
    bool _e225 = rgbm_1;
    param_184 = _e225;
    const float3 _e226 = PathAtlasTexelu1vi2b1_(param_182, param_183, param_184);
    int2 _e227 = lower;
    uint _e229 = atlas_1;
    param_185 = _e229;
    param_186 = (_e227 + int2(1, 0));
    bool _e230 = rgbm_1;
    param_187 = _e230;
    const float3 _e231 = PathAtlasTexelu1vi2b1_(param_185, param_186, param_187);
    float _e233 = fraction[0u];
    int2 _e236 = lower;
    uint _e238 = atlas_1;
    param_188 = _e238;
    param_189 = (_e236 + int2(0, 1));
    bool _e239 = rgbm_1;
    param_190 = _e239;
    const float3 _e240 = PathAtlasTexelu1vi2b1_(param_188, param_189, param_190);
    int2 _e241 = lower;
    uint _e243 = atlas_1;
    param_191 = _e243;
    param_192 = (_e241 + int2(1, 1));
    bool _e244 = rgbm_1;
    param_193 = _e244;
    const float3 _e245 = PathAtlasTexelu1vi2b1_(param_191, param_192, param_193);
    float _e247 = fraction[0u];
    float _e251 = fraction[1u];
    return lerp(lerp(_e226, _e231, (_e233).xxx), lerp(_e240, _e245, (_e247).xxx), (_e251).xxx);
}

float3 PathRadiance(float2 tilt, inout uint atlas_2, inout float4 metadata, inout float3 direction_4, inout float blur)
{
    bool rgbm_2 = (bool)0;
    int base_4 = (int)0;
    uint param_194 = (uint)0;
    int2 param_195 = (int2)0;
    bool param_196 = (bool)0;
    float3 ray_1 = (float3)0;
    float3 absolute = (float3)0;
    uint face_2 = (uint)0;
    float2 uv_3 = (float2)0;
    float local_26 = (float)0;
    float local_27 = (float)0;
    float local_28 = (float)0;
    int last_1 = (int)0;
    int local_29 = (int)0;
    float lod = (float)0;
    int level_1 = (int)0;
    float3 low = (float3)0;
    uint param_197 = (uint)0;
    uint param_198 = (uint)0;
    float2 param_199 = (float2)0;
    int param_200 = (int)0;
    int param_201 = (int)0;
    bool param_202 = (bool)0;
    float fraction_1 = (float)0;
    float3 local_30 = (float3)0;
    uint param_203 = (uint)0;
    uint param_204 = (uint)0;
    float2 param_205 = (float2)0;
    int param_206 = (int)0;
    int param_207 = (int)0;
    bool param_208 = (bool)0;
    bool phi_4154_ = (bool)0;

    float _e167 = metadata[3u];
    rgbm_2 = (_e167 == 2.0);
    uint _e169 = atlas_2;
    uint _e174 = asuint(unnamed_2.Load((8u + (_e169 * 2u))*4+0));
    base_4 = ((asint(_e174) / 3) - 2);
    int _e178 = base_4;
    if ((_e178 <= 0)) {
        uint _e180 = atlas_2;
        param_194 = _e180;
        param_195 = int2(0, 0);
        bool _e181 = rgbm_2;
        param_196 = _e181;
        const float3 _e182 = PathAtlasTexelu1vi2b1_(param_194, param_195, param_196);
        float _e184 = metadata[2u];
        return (_e182 * _e184);
    }
    /*
     * Rotate directions before choosing the cube face, including the two
     * tilt components stored in the unused quadratic probe channels.
     */
    float3 lookupAxis = float3(tilt.x, metadata.y, tilt.y);
    float3 turn = 2.0f * cross(lookupAxis, direction_4);
    ray_1 = direction_4 + metadata.x * turn + cross(lookupAxis, turn);
    float3 _e211 = ray_1;
    absolute = abs(_e211);
    float _e214 = absolute[0u];
    float _e216 = absolute[1u];
    bool _e217 = (_e214 >= _e216);
    phi_4154_ = _e217;
    if (_e217) {
        float _e219 = absolute[0u];
        float _e221 = absolute[2u];
        phi_4154_ = (_e219 >= _e221);
    }
    bool _e224 = phi_4154_;
    if (_e224) {
        float _e226 = ray_1[0u];
        face_2 = ((_e226 >= 0.0) ? 0u : 1u);
        float _e230 = ray_1[0u];
        if ((_e230 >= 0.0)) {
            float _e233 = ray_1[2u];
            local_26 = -(_e233);
        } else {
            float _e236 = ray_1[2u];
            local_26 = _e236;
        }
        float _e237 = local_26;
        float _e239 = ray_1[1u];
        float _e243 = absolute[0u];
        uv_3 = ((float2(_e237, -(_e239)) * (0.5 / _e243)) + (0.5).xx);
    } else {
        float _e249 = absolute[1u];
        float _e251 = absolute[2u];
        if ((_e249 >= _e251)) {
            float _e254 = ray_1[1u];
            face_2 = ((_e254 >= 0.0) ? 2u : 3u);
            float _e258 = ray_1[0u];
            float _e260 = ray_1[1u];
            if ((_e260 >= 0.0)) {
                float _e263 = ray_1[2u];
                local_27 = _e263;
            } else {
                float _e265 = ray_1[2u];
                local_27 = -(_e265);
            }
            float _e267 = local_27;
            float _e270 = absolute[1u];
            uv_3 = ((float2(_e258, _e267) * (0.5 / _e270)) + (0.5).xx);
        } else {
            float _e276 = ray_1[2u];
            face_2 = ((_e276 >= 0.0) ? 4u : 5u);
            float _e280 = ray_1[2u];
            if ((_e280 >= 0.0)) {
                float _e283 = ray_1[0u];
                local_28 = _e283;
            } else {
                float _e285 = ray_1[0u];
                local_28 = -(_e285);
            }
            float _e287 = local_28;
            float _e289 = ray_1[1u];
            float _e293 = absolute[2u];
            uv_3 = ((float2(_e287, -(_e289)) * (0.5 / _e293)) + (0.5).xx);
        }
    }
    uint _e298 = atlas_2;
    uint _e303 = asuint(unnamed_2.Load((9u + (_e298 * 2u))*4+0));
    int _e305 = base_4;
    if ((asint(_e303) == (2 * (_e305 + 2)))) {
        local_29 = 0;
    } else {
        int _e309 = base_4;
        local_29 = max(0, (asint(firstbithigh(_e309)) - 3));
    }
    int _e313 = local_29;
    last_1 = _e313;
    float _e314 = blur;
    int _e316 = last_1;
    lod = (clamp(_e314, 0.0, 1.0) * float(_e316));
    float _e319 = lod;
    level_1 = int(_e319);
    uint _e321 = atlas_2;
    param_197 = _e321;
    uint _e322 = face_2;
    param_198 = _e322;
    float2 _e323 = uv_3;
    param_199 = _e323;
    int _e324 = base_4;
    param_200 = _e324;
    int _e325 = level_1;
    param_201 = _e325;
    bool _e326 = rgbm_2;
    param_202 = _e326;
    const float3 _e327 = PathAtlasBandu1u1vf2i1i1b1_(param_197, param_198, param_199, param_200, param_201, param_202);
    low = _e327;
    float _e328 = lod;
    int _e329 = level_1;
    fraction_1 = (_e328 - float(_e329));
    float _e332 = fraction_1;
    if ((_e332 > 0.0)) {
        float3 _e334 = low;
        int _e335 = level_1;
        uint _e337 = atlas_2;
        param_203 = _e337;
        uint _e338 = face_2;
        param_204 = _e338;
        float2 _e339 = uv_3;
        param_205 = _e339;
        int _e340 = base_4;
        param_206 = _e340;
        param_207 = (_e335 + 1);
        bool _e341 = rgbm_2;
        param_208 = _e341;
        const float3 _e342 = PathAtlasBandu1u1vf2i1i1b1_(param_203, param_204, param_205, param_206, param_207, param_208);
        float _e343 = fraction_1;
        local_30 = lerp(_e334, _e342, (_e343).xxx);
    } else {
        float3 _e346 = low;
        local_30 = _e346;
    }
    float3 _e347 = local_30;
    float _e349 = metadata[2u];
    return (_e347 * _e349);
}

bool IntersectsBoundsstructTraceNodevf4vf41structTraceRayvf4vf41vf3f1_(inout TraceNode node, inout TraceRay_ ray_2, inout float3 inverse, inout float limit_1)
{
    float nearDistance = (float)0;
    float farDistance = (float)0;
    int axis_3 = (int)0;
    float origin = (float)0;
    float direction_5 = (float)0;
    float lower_1 = (float)0;
    float upper = (float)0;
    float reciprocal = (float)0;
    float a_3 = (float)0;
    float local_31 = (float)0;
    float b_3 = (float)0;
    float local_32 = (float)0;
    bool phi_360_ = (bool)0;

    float _e149 = ray_2.origin[3u];
    nearDistance = _e149;
    float _e150 = limit_1;
    farDistance = _e150;
    axis_3 = 0;
    bool loop_init_1 = true;
    while(true) {
        if (!loop_init_1) {
            int _e223 = axis_3;
            axis_3 = (_e223 + 1);
        }
        loop_init_1 = false;
        int _e151 = axis_3;
        if ((_e151 < 3)) {
            int _e153 = axis_3;
            float _e156 = ray_2.origin[min(uint(_e153), 3u)];
            origin = _e156;
            int _e157 = axis_3;
            float _e160 = ray_2.direction[min(uint(_e157), 3u)];
            direction_5 = _e160;
            float _e161 = direction_5;
            if ((_e161 == 0.0)) {
                float _e163 = origin;
                int _e164 = axis_3;
                float _e167 = node.low[min(uint(_e164), 3u)];
                bool _e168 = (_e163 < _e167);
                phi_360_ = _e168;
                if (!(_e168)) {
                    float _e170 = origin;
                    int _e171 = axis_3;
                    float _e174 = node.high[min(uint(_e171), 3u)];
                    phi_360_ = (_e170 > _e174);
                }
                bool _e177 = phi_360_;
                if (_e177) {
                    return false;
                }
            } else {
                int _e178 = axis_3;
                float _e181 = node.low[min(uint(_e178), 3u)];
                float _e182 = origin;
                lower_1 = (_e181 - _e182);
                int _e184 = axis_3;
                float _e187 = node.high[min(uint(_e184), 3u)];
                float _e188 = origin;
                upper = (_e187 - _e188);
                int _e190 = axis_3;
                float _e192 = inverse[min(uint(_e190), 2u)];
                reciprocal = _e192;
                float _e193 = reciprocal;
                if ((abs(_e193) <= 3e38)) {
                    float _e196 = lower_1;
                    float _e197 = reciprocal;
                    local_31 = (_e196 * _e197);
                } else {
                    float _e199 = lower_1;
                    float _e200 = direction_5;
                    local_31 = (_e199 / _e200);
                }
                float _e202 = local_31;
                a_3 = _e202;
                float _e203 = reciprocal;
                if ((abs(_e203) <= 3e38)) {
                    float _e206 = upper;
                    float _e207 = reciprocal;
                    local_32 = (_e206 * _e207);
                } else {
                    float _e209 = upper;
                    float _e210 = direction_5;
                    local_32 = (_e209 / _e210);
                }
                float _e212 = local_32;
                b_3 = _e212;
                float _e213 = nearDistance;
                float _e214 = a_3;
                float _e215 = b_3;
                nearDistance = max(_e213, min(_e214, _e215));
                float _e218 = farDistance;
                float _e219 = a_3;
                float _e220 = b_3;
                farDistance = min(_e218, max(_e219, _e220));
            }
            continue;
        } else {
            break;
        }
    }
    float _e225 = nearDistance;
    float _e226 = farDistance;
    return (_e225 <= _e226);
}

TraceNode ConstructTraceNode(float4 arg0, float4 arg1) {
    TraceNode ret = (TraceNode)0;
    ret.low = arg0;
    ret.high = arg1;
    return ret;
}

TracePrimitive ConstructTracePrimitive(float4 arg0, float4 arg1, float4 arg2) {
    TracePrimitive ret = (TracePrimitive)0;
    ret.a = arg0;
    ret.b = arg1;
    ret.c = arg2;
    return ret;
}

TraceHit QueryCloseststructTraceRayvf4vf41u1_(inout TraceRay_ ray_3, inout uint size_3)
{
    TraceHit hit_2 = (TraceHit)0;
    float3 inverse_1 = (float3)0;
    uint index_12 = (uint)0;
    TraceNode node_1 = (TraceNode)0;
    TraceNode param_209 = (TraceNode)0;
    TraceRay_ param_210 = (TraceRay_)0;
    float3 param_211 = (float3)0;
    float param_212 = (float)0;
    uint id = (uint)0;
    TracePrimitive primitive = (TracePrimitive)0;
    float3 a_4 = (float3)0;
    float3 ab = (float3)0;
    float3 ac = (float3)0;
    float3 p_2 = (float3)0;
    float determinant_ = (float)0;
    float3 delta = (float3)0;
    float3 q = (float3)0;
    float u_2 = (float)0;
    float v_2 = (float)0;
    float t_1 = (float)0;
    bool phi_588_ = (bool)0;
    bool phi_595_ = (bool)0;
    bool phi_602_ = (bool)0;

    float _e155 = ray_3.direction[3u];
    hit_2.distance_ = _e155;
    hit_2.u = 0.0;
    hit_2.v = 0.0;
    hit_2.primitiveIndex = 4294967295u;
    float4 _e161 = ray_3.direction;
    inverse_1 = ((1.0).xxx / _e161.xyz);
    index_12 = 0u;
    while(true) {
        uint _e165 = index_12;
        uint _e166 = size_3;
        if ((_e165 < _e166)) {
            uint _e168 = index_12;
            TraceNode _e171 = ConstructTraceNode(asfloat(unnamed.Load4(_e168*32+0+0)), asfloat(unnamed.Load4(_e168*32+0+16)));
            node_1.low = _e171.low;
            node_1.high = _e171.high;
            TraceNode _e176 = node_1;
            param_209 = _e176;
            TraceRay_ _e177 = ray_3;
            param_210 = _e177;
            float3 _e178 = inverse_1;
            param_211 = _e178;
            float _e180 = hit_2.distance_;
            param_212 = _e180;
            const bool _e181 = IntersectsBoundsstructTraceNodevf4vf41structTraceRayvf4vf41vf3f1_(param_209, param_210, param_211, param_212);
            if (!(_e181)) {
                float _e185 = node_1.low[3u];
                index_12 = asuint(_e185);
                continue;
            }
            float _e189 = node_1.high[3u];
            id = asuint(_e189);
            uint _e191 = index_12;
            index_12 = (_e191 + asuint(1));
            uint _e194 = id;
            if ((_e194 == 4294967295u)) {
                continue;
            }
            uint _e196 = id;
            TracePrimitive _e199 = ConstructTracePrimitive(asfloat(unnamed_1.Load4(_e196*48+0+0)), asfloat(unnamed_1.Load4(_e196*48+0+16)), asfloat(unnamed_1.Load4(_e196*48+0+32)));
            primitive.a = _e199.a;
            primitive.b = _e199.b;
            primitive.c = _e199.c;
            float4 _e207 = primitive.a;
            a_4 = _e207.xyz;
            float4 _e210 = primitive.b;
            float3 _e212 = a_4;
            ab = (_e210.xyz - _e212);
            float4 _e215 = primitive.c;
            float3 _e217 = a_4;
            ac = (_e215.xyz - _e217);
            float4 _e220 = ray_3.direction;
            float3 _e222 = ac;
            p_2 = cross(_e220.xyz, _e222);
            float3 _e224 = ab;
            float3 _e225 = p_2;
            determinant_ = dot(_e224, _e225);
            float _e227 = determinant_;
            if ((_e227 == 0.0)) {
                continue;
            }
            float4 _e230 = ray_3.origin;
            float3 _e232 = a_4;
            delta = (_e230.xyz - _e232);
            float3 _e234 = delta;
            float3 _e235 = ab;
            q = cross(_e234, _e235);
            float3 _e237 = delta;
            float3 _e238 = p_2;
            float _e240 = determinant_;
            u_2 = (dot(_e237, _e238) / _e240);
            float4 _e243 = ray_3.direction;
            float3 _e245 = q;
            float _e247 = determinant_;
            v_2 = (dot(_e243.xyz, _e245) / _e247);
            float3 _e249 = ac;
            float3 _e250 = q;
            float _e252 = determinant_;
            t_1 = (dot(_e249, _e250) / _e252);
            float _e254 = u_2;
            float _e256 = v_2;
            bool _e258 = ((_e254 >= 0.0) && (_e256 >= 0.0));
            phi_588_ = _e258;
            if (_e258) {
                float _e259 = u_2;
                float _e260 = v_2;
                phi_588_ = ((_e259 + _e260) <= 1.0);
            }
            bool _e264 = phi_588_;
            phi_595_ = _e264;
            if (_e264) {
                float _e265 = t_1;
                float _e268 = ray_3.origin[3u];
                phi_595_ = (_e265 >= _e268);
            }
            bool _e271 = phi_595_;
            phi_602_ = _e271;
            if (_e271) {
                float _e272 = t_1;
                float _e274 = hit_2.distance_;
                phi_602_ = (_e272 < _e274);
            }
            bool _e277 = phi_602_;
            if (_e277) {
                float _e278 = t_1;
                hit_2.distance_ = _e278;
                float _e280 = u_2;
                hit_2.u = _e280;
                float _e282 = v_2;
                hit_2.v = _e282;
                uint _e284 = id;
                hit_2.primitiveIndex = _e284;
            }
            continue;
        } else {
            break;
        }
    }
    TraceHit _e286 = hit_2;
    const TraceHit tracehit = _e286;
    return tracehit;
}

TraceHit ConstructTraceHit(float arg0, float arg1, float arg2, uint arg3) {
    TraceHit ret = (TraceHit)0;
    ret.distance_ = arg0;
    ret.u = arg1;
    ret.v = arg2;
    ret.primitiveIndex = arg3;
    return ret;
}

TraceHit PathIntersectstructTraceRayvf4vf41u1_(inout TraceRay_ ray_4, inout uint rng_2)
{
    TraceHit hit_3 = (TraceHit)0;
    TraceRay_ param_213 = (TraceRay_)0;
    uint param_214 = (uint)0;
    PathFace face_3 = (PathFace)0;
    uint param_215 = (uint)0;
    PathMaterial material_1 = (PathMaterial)0;
    uint param_216 = (uint)0;
    uint flags_2 = (uint)0;
    uint side = (uint)0;
    bool front_2 = (bool)0;
    float cutoff = (float)0;
    bool blend = (bool)0;
    float alpha_2 = (float)0;
    TraceHit param_217 = (TraceHit)0;
    uint3 param_218 = (uint3)0;
    float3 param_219 = (float3)0;
    uint param_220 = (uint)0;
    uint param_221 = (uint)0;
    uint param_222 = (uint)0;
    uint nearBits = (uint)0;
    bool phi_1557_ = (bool)0;
    bool phi_1620_ = (bool)0;
    bool phi_1621_ = (bool)0;
    bool phi_1622_ = (bool)0;

    while(true) {
        float _e155 = ray_4.origin[3u];
        float _e158 = ray_4.direction[3u];
        if ((_e155 < _e158)) {
            TraceRay_ _e160 = ray_4;
            param_213 = _e160;
            uint _e163 = dispatch.tile[3u];
            param_214 = _e163;
            const TraceHit _e164 = QueryCloseststructTraceRayvf4vf41u1_(param_213, param_214);
            hit_3 = _e164;
            uint _e166 = hit_3.primitiveIndex;
            if ((_e166 == 4294967295u)) {
                TraceHit _e168 = hit_3;
                const TraceHit tracehit_1 = _e168;
                return tracehit_1;
            }
            uint _e170 = hit_3.primitiveIndex;
            param_215 = _e170;
            const PathFace _e171 = PathLoadFace(param_215);
            face_3 = _e171;
            uint _e174 = face_3.verticesAndMaterial[3u];
            param_216 = _e174;
            const PathMaterial _e175 = PathLoadMaterial(param_216);
            material_1 = _e175;
            float _e178 = material_1.coverageFlagsModel[2u];
            flags_2 = uint(_e178);
            uint _e180 = flags_2;
            side = (_e180 & 3u);
            float4 _e183 = ray_4.direction;
            uint4 _e186 = face_3.geometricBits;
            front_2 = (dot(_e183.xyz, asfloat(_e186).xyz) < 0.0);
            uint _e191 = side;
            bool _e193 = front_2;
            bool _e194 = ((_e191 != 0u) || _e193);
            phi_1557_ = _e194;
            if (_e194) {
                uint _e195 = side;
                bool _e197 = front_2;
                phi_1557_ = ((_e195 != 1u) || !(_e197));
            }
            bool _e201 = phi_1557_;
            if (_e201) {
                float _e204 = material_1.coverageFlagsModel[0u];
                cutoff = _e204;
                uint _e205 = flags_2;
                blend = ((_e205 & 8u) != 0u);
                bool _e208 = blend;
                float _e210 = cutoff;
                if ((!(_e208) && (_e210 <= 0.0))) {
                    TraceHit _e213 = hit_3;
                    const TraceHit tracehit_2 = _e213;
                    return tracehit_2;
                }
                float _e216 = material_1.coverageFlagsModel[1u];
                TraceHit _e217 = hit_3;
                param_217 = _e217;
                const float3 _e218 = PathBarycentric(param_217);
                float _e221 = material_1.transmissionIorThin[3u];
                uint4 _e224 = face_3.verticesAndMaterial;
                param_218 = _e224.xyz;
                param_219 = _e218;
                uint _e228 = face_3.geometricBits[3u];
                param_220 = _e228;
                param_221 = uint(_e221);
                const float4 _e229 = PathVertexColor(param_218, param_219, param_220, param_221);
                alpha_2 = (_e216 * _e229.w);
                float _e232 = alpha_2;
                float _e233 = cutoff;
                bool _e234 = (_e232 >= _e233);
                phi_1622_ = _e234;
                if (_e234) {
                    bool _e235 = blend;
                    float _e237 = alpha_2;
                    bool _e239 = (!(_e235) || (_e237 >= 1.0));
                    phi_1621_ = _e239;
                    if (!(_e239)) {
                        float _e241 = alpha_2;
                        bool _e242 = (_e241 > 0.0);
                        phi_1620_ = _e242;
                        if (_e242) {
                            uint _e243 = rng_2;
                            param_222 = _e243;
                            const float _e244 = PathRandomu1_(param_222);
                            uint _e245 = param_222;
                            rng_2 = _e245;
                            float _e246 = alpha_2;
                            phi_1620_ = (_e244 < _e246);
                        }
                        bool _e249 = phi_1620_;
                        phi_1621_ = _e249;
                    }
                    bool _e251 = phi_1621_;
                    phi_1622_ = _e251;
                }
                bool _e253 = phi_1622_;
                if (_e253) {
                    TraceHit _e254 = hit_3;
                    const TraceHit tracehit_3 = _e254;
                    return tracehit_3;
                }
            }
            float _e257 = ray_4.origin[3u];
            float _e259 = hit_3.distance_;
            nearBits = (asuint(max(_e257, _e259)) & 2147483647u);
            uint _e263 = nearBits;
            ray_4.origin[3u] = asfloat(max((_e263 + 1u), 8388608u));
            continue;
        } else {
            break;
        }
    }
    float _e271 = ray_4.direction[3u];
    const TraceHit tracehit_4 = ConstructTraceHit(_e271, 0.0, 0.0, 4294967295u);
    return tracehit_4;
}

float4 IntegrateDirectXPath(inout TraceRay_ ray_5, inout uint maxBounces, inout uint lightCount, inout PathView view_8, inout uint pixelSeed, inout uint absoluteSample, inout float3 primaryScatter, inout uint rng_3, inout float3 albedo, inout float3 normalSum)
{
    float3 radiance = (float3)0;
    float3 throughput = (float3)0;
    float3 absorption_2 = (float3)0;
    float etaScale = (float)0;
    float coverage = (float)0;
    float scatteringPdf = (float)0;
    float minimumPdf = (float)0;
    bool hasEnvironment = (bool)0;
    bool uniformEnvironment_2 = (bool)0;
    uint previousLightChoices = (uint)0;
    uint emitterCount = (uint)0;
    uint local_33 = (uint)0;
    uint previousEnvironmentChoices = (uint)0;
    uint bounce = (uint)0;
    TraceHit hit_4 = (TraceHit)0;
    TraceRay_ param_223 = (TraceRay_)0;
    uint param_224 = (uint)0;
    uint param_225 = (uint)0;
    float4 param_226 = (float4)0;
    float3 param_227 = (float3)0;
    float param_228 = (float)0;
    float weight_1 = (float)0;
    float local_34 = (float)0;
    float3 param_229 = (float3)0;
    bool param_230 = (bool)0;
    float param_231 = (float)0;
    float param_232 = (float)0;
    float3 param_233 = (float3)0;
    float param_234 = (float)0;
    uint param_235 = (uint)0;
    float4 param_236 = (float4)0;
    float3 param_237 = (float3)0;
    float param_238 = (float)0;
    float3 param_239 = (float3)0;
    float param_240 = (float)0;
    PathSurface surface_14 = (PathSurface)0;
    TraceRay_ param_241 = (TraceRay_)0;
    TraceHit param_242 = (TraceHit)0;
    float weight_2 = (float)0;
    float cosine_4 = (float)0;
    float pdf_4 = (float)0;
    float param_243 = (float)0;
    float param_244 = (float)0;
    PathSurface param_245 = (PathSurface)0;
    float param_246 = (float)0;
    float roughnessFloor = (float)0;
    bool sampleEnvironment = (bool)0;
    uint lightChoices = (uint)0;
    uint lightTriangle = (uint)0;
    float3 viewDirection = (float3)0;
    PathView param_247 = (PathView)0;
    float3 param_248 = (float3)0;
    float3 direct = (float3)0;
    uint light_4 = (uint)0;
    uint shift = (uint)0;
    uint param_249 = (uint)0;
    uint lightSequence = (uint)0;
    float selector_3 = (float)0;
    uint param_250 = (uint)0;
    TraceRay_ shadow_1 = (TraceRay_)0;
    PathSurface param_251 = (PathSurface)0;
    float3 param_252 = (float3)0;
    PathLight param_253 = (PathLight)0;
    float3 param_254 = (float3)0;
    TraceRay_ param_255 = (TraceRay_)0;
    uint param_256 = (uint)0;
    uint start_5 = (uint)0;
    uint lo_1 = (uint)0;
    uint hi = (uint)0;
    float selector_4 = (float)0;
    uint param_257 = (uint)0;
    uint mid_1 = (uint)0;
    uint param_258 = (uint)0;
    float4 entry = (float4)0;
    uint param_259 = (uint)0;
    uint pos = (uint)0;
    PathFace source = (PathFace)0;
    uint param_260 = (uint)0;
    PathMaterial lamp = (PathMaterial)0;
    uint param_261 = (uint)0;
    uint3 ids_2 = (uint3)0;
    float u_3 = (float)0;
    uint param_262 = (uint)0;
    float v_3 = (float)0;
    uint param_263 = (uint)0;
    float3 bary = (float3)0;
    float3 delta_1 = (float3)0;
    uint param_264 = (uint)0;
    uint param_265 = (uint)0;
    uint param_266 = (uint)0;
    float distanceToLight = (float)0;
    float param_267 = (float)0;
    float3 direction_6 = (float3)0;
    float cosine_5 = (float)0;
    uint flags_3 = (uint)0;
    uint side_1 = (uint)0;
    float4 emitted = (float4)0;
    uint param_268 = (uint)0;
    uint3 param_269 = (uint3)0;
    float3 param_270 = (float3)0;
    float alpha_3 = (float)0;
    uint3 param_271 = (uint3)0;
    float3 param_272 = (float3)0;
    uint param_273 = (uint)0;
    uint param_274 = (uint)0;
    float opacity = (float)0;
    float local_35 = (float)0;
    float local_36 = (float)0;
    float pdf_5 = (float)0;
    float3 response_3 = (float3)0;
    float bsdfPdf = (float)0;
    PathSurface param_275 = (PathSurface)0;
    float3 param_276 = (float3)0;
    float3 param_277 = (float3)0;
    float param_278 = (float)0;
    float weight_3 = (float)0;
    float local_37 = (float)0;
    float param_279 = (float)0;
    float param_280 = (float)0;
    float3 medium_1 = (float3)0;
    PathSurface param_281 = (PathSurface)0;
    float3 param_282 = (float3)0;
    float3 local_38 = (float3)0;
    float3 local_39 = (float3)0;
    float3 param_283 = (float3)0;
    float param_284 = (float)0;
    PathSurface param_285 = (PathSurface)0;
    float3 param_286 = (float3)0;
    float param_287 = (float)0;
    float3 direction_7 = (float3)0;
    uint param_288 = (uint)0;
    bool param_289 = (bool)0;
    float pdf_6 = (float)0;
    float3 param_290 = (float3)0;
    bool param_291 = (bool)0;
    float3 response_4 = (float3)0;
    float brdfPdf = (float)0;
    PathSurface param_292 = (PathSurface)0;
    float3 param_293 = (float3)0;
    float3 param_294 = (float3)0;
    float param_295 = (float)0;
    float weight_4 = (float)0;
    float local_40 = (float)0;
    float param_296 = (float)0;
    float param_297 = (float)0;
    float3 medium_2 = (float3)0;
    PathSurface param_298 = (PathSurface)0;
    float3 param_299 = (float3)0;
    float3 local_41 = (float3)0;
    float3 local_42 = (float3)0;
    float3 param_300 = (float3)0;
    float param_301 = (float)0;
    uint param_302 = (uint)0;
    float4 param_303 = (float4)0;
    float3 param_304 = (float3)0;
    float param_305 = (float)0;
    PathSurface param_306 = (PathSurface)0;
    float3 param_307 = (float3)0;
    float param_308 = (float)0;
    bool continues = (bool)0;
    bool dielectric = (bool)0;
    uint param_309 = (uint)0;
    float3 variates_2 = (float3)0;
    float local_43 = (float)0;
    uint param_310 = (uint)0;
    uint param_311 = (uint)0;
    uint param_312 = (uint)0;
    uint param_313 = (uint)0;
    PathScatter scatter = (PathScatter)0;
    PathScatter local_44 = (PathScatter)0;
    PathSurface param_314 = (PathSurface)0;
    float3 param_315 = (float3)0;
    float3 param_316 = (float3)0;
    PathSurface param_317 = (PathSurface)0;
    float3 param_318 = (float3)0;
    float3 param_319 = (float3)0;
    float3 next = (float3)0;
    float3 response_5 = (float3)0;
    float pdf_7 = (float)0;
    PathSurface param_320 = (PathSurface)0;
    float3 param_321 = (float3)0;
    float3 param_322 = (float3)0;
    float param_323 = (float)0;
    PathSurface param_324 = (PathSurface)0;
    float3 param_325 = (float3)0;
    float3 local_45 = (float3)0;
    float ior2_ = (float)0;
    float local_46 = (float)0;
    float peak = (float)0;
    float param_326 = (float)0;
    float survive = (float)0;
    uint param_327 = (uint)0;
    PathSurface param_328 = (PathSurface)0;
    float3 param_329 = (float3)0;
    float param_330 = (float)0;
    uint blocker = (uint)0;
    TraceRay_ param_331 = (TraceRay_)0;
    uint param_332 = (uint)0;
    bool phi_4560_ = (bool)0;
    bool phi_4566_ = (bool)0;
    bool phi_4717_ = (bool)0;
    bool phi_4806_ = (bool)0;
    bool phi_4833_ = (bool)0;
    bool phi_4959_ = (bool)0;
    bool phi_5102_ = (bool)0;
    bool phi_5134_ = (bool)0;
    bool phi_5142_ = (bool)0;
    bool phi_5399_ = (bool)0;
    bool phi_5409_ = (bool)0;
    bool phi_5530_ = (bool)0;
    bool phi_5579_ = (bool)0;

    radiance = float3(0.0, 0.0, 0.0);
    throughput = float3(1.0, 1.0, 1.0);
    absorption_2 = float3(0.0, 0.0, 0.0);
    etaScale = 1.0;
    coverage = 0.0;
    scatteringPdf = 0.0;
    float _e340 = view_8.gradient[0][3u];
    minimumPdf = _e340;
    uint _e343 = dispatch.sampling[3u];
    hasEnvironment = ((_e343 & 4u) != 0u);
    bool _e346 = hasEnvironment;
    phi_4560_ = _e346;
    if (_e346) {
        uint _e349 = asuint(unnamed_2.Load(8*4+0));
        phi_4560_ = (_e349 == 1u);
    }
    bool _e352 = phi_4560_;
    phi_4566_ = _e352;
    if (_e352) {
        uint _e355 = asuint(unnamed_2.Load(9*4+0));
        phi_4566_ = (_e355 == 1u);
    }
    bool _e358 = phi_4566_;
    uniformEnvironment_2 = _e358;
    previousLightChoices = 0u;
    uint _e361 = dispatch.sampling[3u];
    if (((_e361 & 128u) != 0u)) {
        float _e367 = view_8.gradient[2][3u];
        local_33 = uint(_e367);
    } else {
        local_33 = 0u;
    }
    uint _e369 = local_33;
    emitterCount = _e369;
    previousEnvironmentChoices = 0u;
    bounce = 0u;
    bool loop_init_2 = true;
    while(true) {
        if (!loop_init_2) {
            uint _e1131 = bounce;
            bounce = (_e1131 + asuint(1));
        }
        loop_init_2 = false;
        uint _e370 = bounce;
        uint _e371 = maxBounces;
        if ((_e370 <= _e371)) {
            TraceRay_ _e373 = ray_5;
            param_223 = _e373;
            uint _e374 = rng_3;
            param_224 = _e374;
            const TraceHit _e375 = PathIntersectstructTraceRayvf4vf41u1_(param_223, param_224);
            uint _e376 = param_224;
            rng_3 = _e376;
            hit_4 = _e375;
            uint _e378 = hit_4.primitiveIndex;
            if ((_e378 == 4294967295u)) {
                uint _e380 = bounce;
                if ((_e380 == 0u)) {
                    uint _e384 = dispatch.sampling[3u];
                    if (((_e384 & 8u) != 0u)) {
                        param_225 = 1u;
                        float4 _e388 = view_8.sky;
                        param_226 = _e388;
                        float4 _e390 = ray_5.direction;
                        param_227 = _e390.xyz;
                        float _e394 = view_8.up[3u];
                        param_228 = _e394;
                        const float3 _e395 = PathRadiance(float2(view_8.curvature[2].w, view_8.curvature[3].w), param_225, param_226, param_227, param_228);
                        return float4(_e395.x, _e395.y, _e395.z, 1.0);
                    }
                    float4 _e401 = view_8.background;
                    float _e405 = view_8.background[3u];
                    float3 _e406 = (_e401.xyz * _e405);
                    float _e409 = view_8.background[3u];
                    return float4(_e406.x, _e406.y, _e406.z, _e409);
                }
                bool _e414 = hasEnvironment;
                if (_e414) {
                    float _e415 = scatteringPdf;
                    uint _e417 = previousEnvironmentChoices;
                    if (((_e415 > 0.0) && (_e417 > 0u))) {
                        float4 _e421 = ray_5.direction;
                        param_229 = _e421.xyz;
                        bool _e423 = uniformEnvironment_2;
                        param_230 = _e423;
                        const float _e424 = PathEnvironmentPdfvf3b1_(param_229, param_230);
                        uint _e425 = previousEnvironmentChoices;
                        float _e428 = scatteringPdf;
                        param_231 = _e428;
                        param_232 = (_e424 / float(_e425));
                        const float _e429 = PathMisWeightf1f1_(param_231, param_232);
                        local_34 = _e429;
                    } else {
                        local_34 = 1.0;
                    }
                    float _e430 = local_34;
                    weight_1 = _e430;
                    float3 _e431 = throughput;
                    float3 _e432 = absorption_2;
                    param_233 = _e432;
                    float _e435 = ray_5.direction[3u];
                    param_234 = _e435;
                    const float3 _e436 = PathTransmittancevf3f1_(param_233, param_234);
                    param_235 = 0u;
                    float4 _e439 = view_8.environment;
                    param_236 = _e439;
                    float4 _e441 = ray_5.direction;
                    param_237 = _e441.xyz;
                    param_238 = 0.0;
                    const float3 _e443 = PathRadiance(float2(view_8.curvature[0].w, view_8.curvature[1].w), param_235, param_236, param_237, param_238);
                    float _e445 = weight_1;
                    float3 _e447 = radiance;
                    radiance = (_e447 + (((_e431 * _e436) * _e443) * _e445));
                }
                break;
            }
            coverage = 1.0;
            float3 _e449 = absorption_2;
            param_239 = _e449;
            float _e451 = hit_4.distance_;
            param_240 = _e451;
            const float3 _e452 = PathTransmittancevf3f1_(param_239, param_240);
            float3 _e453 = throughput;
            throughput = (_e453 * _e452);
            TraceRay_ _e455 = ray_5;
            param_241 = _e455;
            TraceHit _e456 = hit_4;
            param_242 = _e456;
            const PathSurface _e457 = PathReadSurface(param_241, param_242);
            surface_14 = _e457;
            /*
             * Preserve subpixel coverage by adding only accepted primary hits.
             */
            if (bounce == 0u && (dispatch.sampling.z & 0x80000000u) != 0u) {
                albedo += saturate(surface_14.color);
                normalSum += surface_14.normal;
            }
            uint _e458 = emitterCount;
            bool _e459 = (_e458 > 0u);
            phi_4717_ = _e459;
            if (_e459) {
                float _e462 = surface_14.emission[3u];
                phi_4717_ = (_e462 > 0.0);
            }
            bool _e465 = phi_4717_;
            if (_e465) {
                weight_2 = 1.0;
                float3 _e467 = surface_14.geometric;
                float4 _e469 = ray_5.direction;
                cosine_4 = abs(dot(_e467, _e469.xyz));
                float _e473 = scatteringPdf;
                uint _e475 = previousLightChoices;
                float _e478 = cosine_4;
                if ((((_e473 > 0.0) && (_e475 > 0u)) && (_e478 > 1e-8))) {
                    float _e483 = surface_14.emission[3u];
                    float _e485 = hit_4.distance_;
                    float _e488 = hit_4.distance_;
                    float _e490 = cosine_4;
                    pdf_4 = (((_e483 * _e485) * _e488) / _e490);
                    float _e492 = pdf_4;
                    uint _e493 = previousLightChoices;
                    float _e496 = scatteringPdf;
                    param_243 = _e496;
                    param_244 = (_e492 / float(_e493));
                    const float _e497 = PathMisWeightf1f1_(param_243, param_244);
                    weight_2 = _e497;
                }
                float3 _e498 = throughput;
                float4 _e500 = surface_14.emission;
                float _e503 = weight_2;
                float3 _e505 = radiance;
                radiance = (_e505 + ((_e498 * _e500.xyz) * _e503));
            }
            uint _e508 = surface_14.model;
            if ((_e508 == 0u)) {
                float3 _e510 = throughput;
                float3 _e512 = surface_14.color;
                float3 _e514 = radiance;
                radiance = (_e514 + (_e510 * _e512));
                break;
            }
            float _e517 = surface_14.metalness;
            if ((_e517 > 0.0)) {
                float3 _e520 = surface_14.normal;
                float4 _e522 = ray_5.direction;
                PathSurface _e526 = surface_14;
                param_245 = _e526;
                param_246 = -(dot(_e520, _e522.xyz));
                const float3 _e527 = PathMetalScalestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41f1_(param_245, param_246);
                surface_14.glossScale = _e527;
            }
            uint _e530 = surface_14.model;
            bool _e531 = (_e530 == 2u);
            phi_4806_ = _e531;
            if (_e531) {
                float _e532 = minimumPdf;
                float _e536 = view_8.gradient[0][3u];
                phi_4806_ = (_e532 < _e536);
            }
            bool _e539 = phi_4806_;
            if (_e539) {
                float _e540 = minimumPdf;
                float _e544 = view_8.gradient[0][3u];
                roughnessFloor = sqrt((0.5 * sqrt((1.0 - (_e540 / _e544)))));
                float _e551 = surface_14.roughness;
                float _e552 = roughnessFloor;
                surface_14.roughness = max(_e551, _e552);
                surface_14.coat_roughness_ = max(surface_14.coat_roughness_, _e552);
            }
            bool _e555 = hasEnvironment;
            phi_4833_ = _e555;
            if (_e555) {
                bool _e556 = uniformEnvironment_2;
                uint _e558 = bounce;
                uint _e559 = maxBounces;
                phi_4833_ = (!(_e556) || (_e558 == _e559));
            }
            bool _e563 = phi_4833_;
            sampleEnvironment = _e563;
            uint _e564 = lightCount;
            bool _e565 = sampleEnvironment;
            uint _e568 = emitterCount;
            lightChoices = ((_e564 + (_e565 ? 1u : 0u)) + ((_e568 > 0u) ? 1u : 0u));
            uint _e572 = lightChoices;
            previousLightChoices = _e572;
            lightTriangle = 4294967295u;
            bool _e573 = sampleEnvironment;
            uint _e574 = lightChoices;
            previousEnvironmentChoices = (_e573 ? _e574 : 0u);
            float4 _e577 = ray_5.direction;
            viewDirection = -(_e577.xyz);
            float3 _e580 = throughput;
            float3 _e582 = surface_14.color;
            PathView _e584 = view_8;
            param_247 = _e584;
            float3 _e586 = surface_14.normal;
            param_248 = _e586;
            const float3 _e587 = PathAmbientstructPathViewvf4vf4vf4vf4vf4vf4vf4vf43vf45vf4vf41vf3_(param_247, param_248);
            float _e590 = surface_14.metalness;
            float _e593 = surface_14.transmission;
            float3 _e598 = radiance;
            float ambientWeight = surface_14.ambient_occlusion_ * (1 - _e593) * (1 - _e590);
            radiance = _e598 + _e580 * _e582 * _e587 * (ambientWeight / kPathPi);
            direct = float3(0.0, 0.0, 0.0);
            uint _e600 = lightChoices;
            if ((_e600 > 0u)) {
                light_4 = 0u;
                uint _e602 = lightChoices;
                if ((_e602 > 1u)) {
                    uint _e604 = pixelSeed;
                    uint _e605 = bounce;
                    uint _e609 = absoluteSample;
                    param_249 = ((_e604 ^ ((_e605 + 1u) * 2769414579u)) ^ ((_e609 >> asuint(4u)) * 1757159915u));
                    const uint _e614 = PathPermuteu1_(param_249);
                    shift = _e614;
                    uint _e615 = absoluteSample;
                    uint _e616 = absoluteSample;
                    uint _e620 = absoluteSample;
                    lightSequence = reversebits(((_e615 ^ (_e616 >> asuint(1u))) ^ (_e620 >> asuint(2u))));
                    uint _e625 = shift;
                    uint _e626 = lightSequence;
                    selector_3 = (float(((_e625 ^ _e626) >> asuint(8u))) * 5.9604645e-8);
                    float _e632 = selector_3;
                    uint _e633 = lightChoices;
                    uint _e637 = lightChoices;
                    light_4 = min(uint((_e632 * float(_e633))), (_e637 - 1u));
                }
                uint _e640 = light_4;
                uint _e641 = lightCount;
                if ((_e640 < _e641)) {
                    float3 _e643 = throughput;
                    uint _e644 = light_4;
                    param_250 = _e644;
                    const PathLight _e645 = PathLoadLightu1_(param_250);
                    PathSurface _e646 = surface_14;
                    param_251 = _e646;
                    float3 _e647 = viewDirection;
                    param_252 = _e647;
                    param_253 = _e645;
                    float3 _e648 = absorption_2;
                    param_254 = _e648;
                    uint _e649 = rng_3;
                    param_256 = _e649;
                    const float3 _e650 = PathDirectstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3structPathLightvf4vf4vf4vf41vf3structTraceRayvf4vf41u1_(param_251, param_252, param_253, param_254, param_255, param_256);
                    TraceRay_ _e651 = param_255;
                    shadow_1 = _e651;
                    uint _e652 = param_256;
                    rng_3 = _e652;
                    uint _e654 = lightChoices;
                    direct = ((_e643 * _e650) * float(_e654));
                } else {
                    uint _e657 = emitterCount;
                    bool _e658 = (_e657 > 0u);
                    phi_4959_ = _e658;
                    if (_e658) {
                        uint _e659 = light_4;
                        uint _e661 = lightChoices;
                        phi_4959_ = ((_e659 + 1u) == _e661);
                    }
                    bool _e664 = phi_4959_;
                    if (_e664) {
                        float _e668 = view_8.gradient[1][3u];
                        start_5 = uint(_e668);
                        lo_1 = 0u;
                        uint _e670 = emitterCount;
                        hi = (_e670 - 1u);
                        uint _e672 = rng_3;
                        param_257 = _e672;
                        const float _e673 = PathRandomu1_(param_257);
                        uint _e674 = param_257;
                        rng_3 = _e674;
                        selector_4 = _e673;
                        while(true) {
                            uint _e675 = lo_1;
                            uint _e676 = hi;
                            if ((_e675 < _e676)) {
                                uint _e678 = lo_1;
                                uint _e679 = hi;
                                mid_1 = ((_e678 + _e679) / 2u);
                                uint _e682 = start_5;
                                uint _e683 = mid_1;
                                param_258 = (_e682 + _e683);
                                const float4 _e685 = PathLoadAttribute(param_258);
                                float _e687 = selector_4;
                                if ((_e685.x > _e687)) {
                                    uint _e689 = mid_1;
                                    hi = _e689;
                                } else {
                                    uint _e690 = mid_1;
                                    lo_1 = (_e690 + 1u);
                                }
                                continue;
                            } else {
                                break;
                            }
                        }
                        uint _e692 = start_5;
                        uint _e693 = lo_1;
                        param_259 = (_e692 + _e693);
                        const float4 _e695 = PathLoadAttribute(param_259);
                        entry = _e695;
                        float _e697 = entry[1u];
                        lightTriangle = uint(_e697);
                        float _e700 = entry[2u];
                        pos = uint(_e700);
                        uint _e702 = lightTriangle;
                        param_260 = _e702;
                        const PathFace _e703 = PathLoadFace(param_260);
                        source = _e703;
                        uint _e706 = source.verticesAndMaterial[3u];
                        param_261 = _e706;
                        const PathMaterial _e707 = PathLoadMaterial(param_261);
                        lamp = _e707;
                        uint4 _e709 = source.verticesAndMaterial;
                        ids_2 = _e709.xyz;
                        uint _e711 = rng_3;
                        param_262 = _e711;
                        const float _e712 = PathRandomu1_(param_262);
                        uint _e713 = param_262;
                        rng_3 = _e713;
                        u_3 = _e712;
                        uint _e714 = rng_3;
                        param_263 = _e714;
                        const float _e715 = PathRandomu1_(param_263);
                        uint _e716 = param_263;
                        rng_3 = _e716;
                        v_3 = _e715;
                        float _e717 = u_3;
                        float _e718 = v_3;
                        if (((_e717 + _e718) > 1.0)) {
                            float _e721 = u_3;
                            u_3 = (1.0 - _e721);
                            float _e723 = v_3;
                            v_3 = (1.0 - _e723);
                        }
                        float _e725 = u_3;
                        float _e727 = v_3;
                        float _e729 = u_3;
                        float _e730 = v_3;
                        bary = float3(((1.0 - _e725) - _e727), _e729, _e730);
                        uint _e732 = pos;
                        uint _e734 = ids_2[0u];
                        param_264 = (_e732 + _e734);
                        const float4 _e736 = PathLoadAttribute(param_264);
                        float _e739 = bary[0u];
                        uint _e741 = pos;
                        uint _e743 = ids_2[1u];
                        param_265 = (_e741 + _e743);
                        const float4 _e745 = PathLoadAttribute(param_265);
                        float _e748 = bary[1u];
                        uint _e751 = pos;
                        uint _e753 = ids_2[2u];
                        param_266 = (_e751 + _e753);
                        const float4 _e755 = PathLoadAttribute(param_266);
                        float _e758 = bary[2u];
                        float3 _e762 = surface_14.position;
                        delta_1 = ((((_e736.xyz * _e739) + (_e745.xyz * _e748)) + (_e755.xyz * _e758)) - _e762);
                        float3 _e764 = delta_1;
                        distanceToLight = length(_e764);
                        float _e766 = distanceToLight;
                        bool _e767 = (_e766 > 1e-6);
                        phi_5102_ = _e767;
                        if (_e767) {
                            float _e768 = distanceToLight;
                            param_267 = _e768;
                            const bool _e769 = PathIsFinite(param_267);
                            phi_5102_ = _e769;
                        }
                        bool _e771 = phi_5102_;
                        if (_e771) {
                            float3 _e772 = delta_1;
                            float _e773 = distanceToLight;
                            direction_6 = (_e772 / (_e773).xxx);
                            uint4 _e777 = source.geometricBits;
                            float3 _e780 = direction_6;
                            cosine_5 = dot(asfloat(_e777).xyz, _e780);
                            float _e784 = lamp.coverageFlagsModel[2u];
                            flags_3 = uint(_e784);
                            uint _e786 = flags_3;
                            side_1 = (_e786 & 3u);
                            float _e788 = cosine_5;
                            bool _e790 = (abs(_e788) > 1e-8);
                            phi_5134_ = _e790;
                            if (_e790) {
                                uint _e791 = side_1;
                                float _e793 = cosine_5;
                                phi_5134_ = ((_e791 != 0u) || (_e793 < 0.0));
                            }
                            bool _e797 = phi_5134_;
                            phi_5142_ = _e797;
                            if (_e797) {
                                uint _e798 = side_1;
                                float _e800 = cosine_5;
                                phi_5142_ = ((_e798 != 1u) || (_e800 > 0.0));
                            }
                            bool _e804 = phi_5142_;
                            if (_e804) {
                                float _e807 = lamp.absorption[3u];
                                param_268 = uint(_e807);
                                uint3 _e809 = ids_2;
                                param_269 = _e809;
                                float3 _e810 = bary;
                                param_270 = _e810;
                                const float4 _e811 = PathEmission(param_268, param_269, param_270);
                                emitted = _e811;
                                float _e814 = lamp.coverageFlagsModel[1u];
                                float _e817 = lamp.transmissionIorThin[3u];
                                uint3 _e819 = ids_2;
                                param_271 = _e819;
                                float3 _e820 = bary;
                                param_272 = _e820;
                                uint _e823 = source.geometricBits[3u];
                                param_273 = _e823;
                                param_274 = uint(_e817);
                                const float4 _e824 = PathVertexColor(param_271, param_272, param_273, param_274);
                                alpha_3 = (_e814 * _e824.w);
                                float _e827 = alpha_3;
                                float _e830 = lamp.coverageFlagsModel[0u];
                                if ((_e827 < _e830)) {
                                    local_35 = 0.0;
                                } else {
                                    uint _e832 = flags_3;
                                    if (((_e832 & 8u) != 0u)) {
                                        float _e835 = alpha_3;
                                        local_36 = clamp(_e835, 0.0, 1.0);
                                    } else {
                                        local_36 = 1.0;
                                    }
                                    float _e837 = local_36;
                                    local_35 = _e837;
                                }
                                float _e838 = local_35;
                                opacity = _e838;
                                float _e840 = emitted[3u];
                                float _e841 = distanceToLight;
                                float _e843 = distanceToLight;
                                float _e845 = cosine_5;
                                pdf_5 = (((_e840 * _e841) * _e843) / abs(_e845));
                                float _e848 = pdf_5;
                                if ((_e848 > 0.0)) {
                                    PathSurface _e850 = surface_14;
                                    param_275 = _e850;
                                    float3 _e851 = viewDirection;
                                    param_276 = _e851;
                                    float3 _e852 = direction_6;
                                    param_277 = _e852;
                                    const float3 _e853 = PathEvaluate(param_275, param_276, param_277, param_278);
                                    float _e854 = param_278;
                                    bsdfPdf = _e854;
                                    response_3 = _e853;
                                    uint _e855 = bounce;
                                    uint _e856 = maxBounces;
                                    if ((_e855 < _e856)) {
                                        float _e858 = pdf_5;
                                        uint _e859 = lightChoices;
                                        param_279 = (_e858 / float(_e859));
                                        float _e862 = bsdfPdf;
                                        param_280 = _e862;
                                        const float _e863 = PathMisWeightf1f1_(param_279, param_280);
                                        local_37 = _e863;
                                    } else {
                                        local_37 = 1.0;
                                    }
                                    float _e864 = local_37;
                                    weight_3 = _e864;
                                    PathSurface _e865 = surface_14;
                                    param_281 = _e865;
                                    float3 _e866 = direction_6;
                                    param_282 = _e866;
                                    const bool _e867 = PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_(param_281, param_282);
                                    if (_e867) {
                                        bool _e869 = surface_14.front;
                                        if (_e869) {
                                            float3 _e871 = surface_14.absorption;
                                            local_39 = _e871;
                                        } else {
                                            local_39 = float3(0.0, 0.0, 0.0);
                                        }
                                        float3 _e872 = local_39;
                                        local_38 = _e872;
                                    } else {
                                        float3 _e873 = absorption_2;
                                        local_38 = _e873;
                                    }
                                    float3 _e874 = local_38;
                                    medium_1 = _e874;
                                    float3 _e875 = throughput;
                                    float3 _e876 = response_3;
                                    float3 _e878 = medium_1;
                                    param_283 = _e878;
                                    float _e879 = distanceToLight;
                                    param_284 = _e879;
                                    const float3 _e880 = PathTransmittancevf3f1_(param_283, param_284);
                                    float4 _e882 = emitted;
                                    float _e885 = opacity;
                                    float _e886 = weight_3;
                                    uint _e888 = lightChoices;
                                    float _e891 = pdf_5;
                                    direct = ((((_e875 * _e876) * _e880) * _e882.xyz) * (((_e885 * _e886) * float(_e888)) / _e891));
                                    PathSurface _e894 = surface_14;
                                    param_285 = _e894;
                                    float3 _e895 = direction_6;
                                    param_286 = _e895;
                                    float _e896 = distanceToLight;
                                    param_287 = _e896;
                                    const TraceRay_ _e897 = PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_(param_285, param_286, param_287);
                                    shadow_1 = _e897;
                                }
                            }
                        }
                    } else {
                        uint _e898 = rng_3;
                        param_288 = _e898;
                        bool _e899 = uniformEnvironment_2;
                        param_289 = _e899;
                        const float3 _e900 = PathSampleEnvironmentu1b1_(param_288, param_289);
                        uint _e901 = param_288;
                        rng_3 = _e901;
                        direction_7 = _e900;
                        float3 _e902 = direction_7;
                        param_290 = _e902;
                        bool _e903 = uniformEnvironment_2;
                        param_291 = _e903;
                        const float _e904 = PathEnvironmentPdfvf3b1_(param_290, param_291);
                        pdf_6 = _e904;
                        float _e905 = pdf_6;
                        if ((_e905 > 0.0)) {
                            PathSurface _e907 = surface_14;
                            param_292 = _e907;
                            float3 _e908 = viewDirection;
                            param_293 = _e908;
                            float3 _e909 = direction_7;
                            param_294 = _e909;
                            const float3 _e910 = PathEvaluate(param_292, param_293, param_294, param_295);
                            float _e911 = param_295;
                            brdfPdf = _e911;
                            response_4 = _e910;
                            uint _e912 = bounce;
                            uint _e913 = maxBounces;
                            if ((_e912 < _e913)) {
                                float _e915 = pdf_6;
                                uint _e916 = lightChoices;
                                param_296 = (_e915 / float(_e916));
                                float _e919 = brdfPdf;
                                param_297 = _e919;
                                const float _e920 = PathMisWeightf1f1_(param_296, param_297);
                                local_40 = _e920;
                            } else {
                                local_40 = 1.0;
                            }
                            float _e921 = local_40;
                            weight_4 = _e921;
                            PathSurface _e922 = surface_14;
                            param_298 = _e922;
                            float3 _e923 = direction_7;
                            param_299 = _e923;
                            const bool _e924 = PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_(param_298, param_299);
                            if (_e924) {
                                bool _e926 = surface_14.front;
                                if (_e926) {
                                    float3 _e928 = surface_14.absorption;
                                    local_42 = _e928;
                                } else {
                                    local_42 = float3(0.0, 0.0, 0.0);
                                }
                                float3 _e929 = local_42;
                                local_41 = _e929;
                            } else {
                                float3 _e930 = absorption_2;
                                local_41 = _e930;
                            }
                            float3 _e931 = local_41;
                            medium_2 = _e931;
                            float3 _e932 = throughput;
                            float3 _e933 = response_4;
                            float3 _e936 = medium_2;
                            param_300 = _e936;
                            param_301 = kPathRayLimit;
                            const float3 _e937 = PathTransmittancevf3f1_(param_300, param_301);
                            param_302 = 0u;
                            float4 _e940 = view_8.environment;
                            param_303 = _e940;
                            float3 _e941 = direction_7;
                            param_304 = _e941;
                            param_305 = 0.0;
                            const float3 _e942 = PathRadiance(float2(view_8.curvature[0].w, view_8.curvature[1].w), param_302, param_303, param_304, param_305);
                            float _e944 = weight_4;
                            uint _e945 = lightChoices;
                            float _e948 = pdf_6;
                            direct = ((((_e932 * _e933) * _e937) * _e942) * ((_e944 * float(_e945)) / _e948));
                            PathSurface _e952 = surface_14;
                            param_306 = _e952;
                            float3 _e953 = direction_7;
                            param_307 = _e953;
                            param_308 = kPathRayLimit;
                            const TraceRay_ _e954 = PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_(param_306, param_307, param_308);
                            shadow_1 = _e954;
                        }
                    }
                }
            }
            uint _e955 = bounce;
            uint _e956 = maxBounces;
            continues = (_e955 < _e956);
            bool _e958 = continues;
            if (_e958) {
                uint _e961 = dispatch.sampling[3u];
                bool _e963 = ((_e961 & 2u) != 0u);
                phi_5399_ = _e963;
                if (_e963) {
                    float _e965 = surface_14.transmission;
                    phi_5399_ = (_e965 > 0.0);
                }
                bool _e968 = phi_5399_;
                phi_5409_ = _e968;
                if (_e968) {
                    uint _e969 = rng_3;
                    param_309 = _e969;
                    const float _e970 = PathRandomu1_(param_309);
                    uint _e971 = param_309;
                    rng_3 = _e971;
                    float _e973 = surface_14.transmission;
                    phi_5409_ = (_e970 < _e973);
                }
                bool _e976 = phi_5409_;
                dielectric = _e976;
                float3 _e977 = primaryScatter;
                variates_2 = _e977;
                uint _e978 = bounce;
                if ((_e978 > 0u)) {
                    uint _e980 = bounce;
                    if ((_e980 == 1u)) {
                        uint _e982 = pixelSeed;
                        param_310 = (_e982 ^ 2496678331u);
                        const uint _e984 = PathPermuteu1_(param_310);
                        uint _e985 = absoluteSample;
                        local_43 = (float(((_e984 + (_e985 * 1779033703u)) >> asuint(8u))) * 5.9604645e-8);
                    } else {
                        uint _e992 = rng_3;
                        param_311 = _e992;
                        const float _e993 = PathRandomu1_(param_311);
                        uint _e994 = param_311;
                        rng_3 = _e994;
                        local_43 = _e993;
                    }
                    float _e995 = local_43;
                    variates_2[0u] = _e995;
                    uint _e997 = rng_3;
                    param_312 = _e997;
                    const float _e998 = PathRandomu1_(param_312);
                    uint _e999 = param_312;
                    rng_3 = _e999;
                    variates_2[1u] = _e998;
                    uint _e1001 = rng_3;
                    param_313 = _e1001;
                    const float _e1002 = PathRandomu1_(param_313);
                    uint _e1003 = param_313;
                    rng_3 = _e1003;
                    variates_2[2u] = _e1002;
                }
                bool _e1005 = dielectric;
                if (_e1005) {
                    PathSurface _e1006 = surface_14;
                    param_314 = _e1006;
                    float3 _e1007 = viewDirection;
                    param_315 = _e1007;
                    float3 _e1008 = variates_2;
                    param_316 = _e1008;
                    const PathScatter _e1009 = PathSampleDielectric(param_314, param_315, param_316);
                    local_44 = _e1009;
                } else {
                    PathSurface _e1010 = surface_14;
                    param_317 = _e1010;
                    float3 _e1011 = viewDirection;
                    param_318 = _e1011;
                    float3 _e1012 = variates_2;
                    param_319 = _e1012;
                    const float3 _e1013 = PathSampleReflection(param_317, param_318, param_319);
                    local_44 = ConstructPathScatter(_e1013, float3(1.0, 1.0, 1.0), false);
                }
                PathScatter _e1015 = local_44;
                scatter = _e1015;
                float3 _e1017 = scatter.direction;
                next = _e1017;
                float3 _e1018 = next;
                float3 _e1019 = next;
                continues = (dot(_e1018, _e1019) > 0.0);
                scatteringPdf = 0.0;
                bool _e1022 = continues;
                bool _e1024 = scatter.delta;
                if ((_e1022 && _e1024)) {
                    float3 _e1027 = scatter.weight;
                    float3 _e1028 = throughput;
                    throughput = (_e1028 * _e1027);
                } else {
                    bool _e1030 = continues;
                    if (_e1030) {
                        PathSurface _e1031 = surface_14;
                        param_320 = _e1031;
                        float3 _e1032 = viewDirection;
                        param_321 = _e1032;
                        float3 _e1033 = next;
                        param_322 = _e1033;
                        const float3 _e1034 = PathEvaluate(param_320, param_321, param_322, param_323);
                        float _e1035 = param_323;
                        pdf_7 = _e1035;
                        response_5 = _e1034;
                        float _e1036 = pdf_7;
                        continues = (_e1036 > 0.0);
                        bool _e1038 = continues;
                        if (_e1038) {
                            float3 _e1039 = response_5;
                            float _e1040 = pdf_7;
                            float3 _e1043 = throughput;
                            throughput = (_e1043 * (_e1039 / (_e1040).xxx));
                            float _e1045 = pdf_7;
                            scatteringPdf = _e1045;
                            float _e1046 = minimumPdf;
                            float _e1047 = pdf_7;
                            minimumPdf = min(_e1046, _e1047);
                        }
                    }
                }
                bool _e1049 = continues;
                bool _e1050 = dielectric;
                bool _e1051 = (_e1049 && _e1050);
                phi_5530_ = _e1051;
                if (_e1051) {
                    PathSurface _e1052 = surface_14;
                    param_324 = _e1052;
                    float3 _e1053 = next;
                    param_325 = _e1053;
                    const bool _e1054 = PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_(param_324, param_325);
                    phi_5530_ = _e1054;
                }
                bool _e1056 = phi_5530_;
                if (_e1056) {
                    bool _e1058 = surface_14.front;
                    if (_e1058) {
                        float3 _e1060 = surface_14.absorption;
                        local_45 = _e1060;
                    } else {
                        local_45 = float3(0.0, 0.0, 0.0);
                    }
                    float3 _e1061 = local_45;
                    absorption_2 = _e1061;
                    float _e1063 = surface_14.ior;
                    float _e1065 = surface_14.ior;
                    ior2_ = (_e1063 * _e1065);
                    bool _e1068 = surface_14.front;
                    if (_e1068) {
                        float _e1069 = ior2_;
                        local_46 = _e1069;
                    } else {
                        float _e1070 = ior2_;
                        local_46 = (1.0 / _e1070);
                    }
                    float _e1072 = local_46;
                    float _e1073 = etaScale;
                    etaScale = (_e1073 * _e1072);
                }
                bool _e1075 = continues;
                if (_e1075) {
                    float _e1077 = throughput[0u];
                    float _e1079 = throughput[1u];
                    float _e1081 = throughput[2u];
                    peak = max(_e1077, max(_e1079, _e1081));
                    float _e1084 = peak;
                    bool _e1085 = (_e1084 > 0.0);
                    phi_5579_ = _e1085;
                    if (_e1085) {
                        float _e1086 = peak;
                        param_326 = _e1086;
                        const bool _e1087 = PathIsFinite(param_326);
                        phi_5579_ = _e1087;
                    }
                    bool _e1089 = phi_5579_;
                    continues = _e1089;
                    bool _e1090 = continues;
                    uint _e1091 = bounce;
                    if ((_e1090 && (_e1091 >= 3u))) {
                        float _e1094 = peak;
                        float _e1095 = etaScale;
                        survive = clamp((_e1094 * _e1095), 0.05, 0.95);
                        uint _e1098 = rng_3;
                        param_327 = _e1098;
                        const float _e1099 = PathRandomu1_(param_327);
                        uint _e1100 = param_327;
                        rng_3 = _e1100;
                        float _e1101 = survive;
                        continues = (_e1099 < _e1101);
                        float _e1103 = survive;
                        float3 _e1104 = throughput;
                        throughput = (_e1104 / (_e1103).xxx);
                    }
                    float3 _e1107 = next;
                    PathSurface _e1110 = surface_14;
                    param_328 = _e1110;
                    param_329 = normalize(_e1107);
                    param_330 = kPathRayLimit;
                    const TraceRay_ _e1111 = PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_(param_328, param_329, param_330);
                    ray_5 = _e1111;
                }
            }
            float3 _e1112 = direct;
            if (any((_e1112 != float3(0.0, 0.0, 0.0)))) {
                TraceRay_ _e1115 = shadow_1;
                param_331 = _e1115;
                uint _e1116 = rng_3;
                param_332 = _e1116;
                const TraceHit _e1117 = PathIntersectstructTraceRayvf4vf41u1_(param_331, param_332);
                uint _e1118 = param_332;
                rng_3 = _e1118;
                blocker = _e1117.primitiveIndex;
                uint _e1120 = blocker;
                uint _e1122 = blocker;
                uint _e1123 = lightTriangle;
                if (((_e1120 == 4294967295u) || (_e1122 == _e1123))) {
                    float3 _e1126 = direct;
                    float3 _e1127 = radiance;
                    radiance = (_e1127 + _e1126);
                }
            }
            bool _e1129 = continues;
            if (!(_e1129)) {
                break;
            }
            continue;
        } else {
            break;
        }
    }
    float3 _e1134 = radiance;
    float _e1135 = coverage;
    return float4(_e1134.x, _e1134.y, _e1134.z, _e1135);
}

TraceRay_ PathCameraRaystructPathViewvf4vf4vf4vf4vf4vf4vf4vf43vf45vf4vf41vu2u1u1vu2_(inout PathView view_9, inout uint2 dimensions, inout uint pixel_2, inout uint absoluteSample_1, inout uint2 scramble)
{
    uint row_1 = (uint)0;
    uint cx = (uint)0;
    uint cy = (uint)0;
    float x_3 = (float)0;
    float y_5 = (float)0;
    float3 offset_1 = (float3)0;
    float3 direction_8 = (float3)0;
    float cosine_6 = (float)0;

    uint _e144 = absoluteSample_1;
    row_1 = _e144;
    uint _e145 = row_1;
    uint _e148 = row_1;
    row_1 = (_e148 ^ (_e145 >> asuint(16u)));
    uint _e150 = row_1;
    uint _e154 = row_1;
    row_1 = (_e154 ^ ((_e150 >> asuint(8u)) & 16711935u));
    uint _e156 = row_1;
    uint _e160 = row_1;
    row_1 = (_e160 ^ ((_e156 >> asuint(4u)) & 252645135u));
    uint _e162 = row_1;
    uint _e166 = row_1;
    row_1 = (_e166 ^ ((_e162 >> asuint(2u)) & 858993459u));
    uint _e168 = row_1;
    uint _e172 = row_1;
    row_1 = (_e172 ^ ((_e168 >> asuint(1u)) & 1431655765u));
    uint _e174 = absoluteSample_1;
    uint _e177 = scramble[0u];
    cx = reversebits(((_e174 * 2654435769u) + _e177));
    uint _e180 = row_1;
    uint _e183 = scramble[1u];
    cy = reversebits(((_e180 * 2246822507u) + _e183));
    uint _e186 = pixel_2;
    uint _e188 = dimensions[0u];
    uint _e191 = cx;
    uint _e198 = dimensions[0u];
    x_3 = ((float((_e186 % _e188)) + (float((_e191 >> asuint(8u))) * 5.9604645e-8)) / float(_e198));
    uint _e201 = pixel_2;
    uint _e203 = dimensions[0u];
    uint _e206 = cy;
    uint _e213 = dimensions[1u];
    y_5 = ((float((_e201 / _e203)) + (float((_e206 >> asuint(8u))) * 5.9604645e-8)) / float(_e213));
    float4 _e217 = view_9.rightOrtho;
    float _e221 = view_9.bounds[0u];
    float _e224 = view_9.bounds[1u];
    float _e225 = x_3;
    float4 _e229 = view_9.up;
    float _e233 = view_9.bounds[3u];
    float _e236 = view_9.bounds[2u];
    float _e237 = y_5;
    offset_1 = ((_e217.xyz * lerp(_e221, _e224, _e225)) + (_e229.xyz * lerp(_e233, _e236, _e237)));
    float _e243 = view_9.rightOrtho[3u];
    if ((_e243 != 0.0)) {
        float4 _e246 = view_9.eyeNear;
        float3 _e248 = offset_1;
        float3 _e249 = (_e246.xyz + _e248);
        float _e252 = view_9.eyeNear[3u];
        float4 _e258 = view_9.forwardFar;
        const TraceRay_ traceray_1 = ConstructTraceRay_(float4(_e249.x, _e249.y, _e249.z, _e252), _e258);
        return traceray_1;
    }
    float4 _e261 = view_9.forwardFar;
    float _e265 = view_9.eyeNear[3u];
    float3 _e267 = offset_1;
    direction_8 = normalize(((_e261.xyz * _e265) + _e267));
    float3 _e270 = direction_8;
    float4 _e272 = view_9.forwardFar;
    cosine_6 = dot(_e270, _e272.xyz);
    float4 _e276 = view_9.eyeNear;
    float3 _e277 = _e276.xyz;
    float _e280 = view_9.eyeNear[3u];
    float _e281 = cosine_6;
    float3 _e287 = direction_8;
    float _e290 = view_9.forwardFar[3u];
    float _e291 = cosine_6;
    const TraceRay_ traceray_2 = ConstructTraceRay_(float4(_e277.x, _e277.y, _e277.z, (_e280 / _e281)), float4(_e287.x, _e287.y, _e287.z, (_e290 / _e291)));
    return traceray_2;
}

PathView PathLoadView()
{
    uint start_6 = (uint)0;
    PathView view_10 = (PathView)0;
    uint param_333 = (uint)0;
    uint param_334 = (uint)0;
    uint param_335 = (uint)0;
    uint param_336 = (uint)0;
    uint param_337 = (uint)0;
    uint param_338 = (uint)0;
    uint param_339 = (uint)0;
    uint i = (uint)0;
    uint param_340 = (uint)0;
    uint i_1 = (uint)0;
    uint param_341 = (uint)0;
    uint param_342 = (uint)0;
    uint param_343 = (uint)0;

    uint _e148 = asuint(unnamed_2.Load(0*4+0));
    start_6 = _e148;
    uint _e149 = start_6;
    param_333 = _e149;
    const float4 _e150 = PathReadVector(param_333);
    view_10.eyeNear = _e150;
    uint _e152 = start_6;
    param_334 = (_e152 + 4u);
    const float4 _e154 = PathReadVector(param_334);
    view_10.forwardFar = _e154;
    uint _e156 = start_6;
    param_335 = (_e156 + 8u);
    const float4 _e158 = PathReadVector(param_335);
    view_10.rightOrtho = _e158;
    uint _e160 = start_6;
    param_336 = (_e160 + 12u);
    const float4 _e162 = PathReadVector(param_336);
    view_10.up = _e162;
    uint _e164 = start_6;
    param_337 = (_e164 + 16u);
    const float4 _e166 = PathReadVector(param_337);
    view_10.bounds = _e166;
    uint _e168 = start_6;
    param_338 = (_e168 + 20u);
    const float4 _e170 = PathReadVector(param_338);
    view_10.background = _e170;
    uint _e172 = start_6;
    param_339 = (_e172 + 24u);
    const float4 _e174 = PathReadVector(param_339);
    view_10.ambient = _e174;
    i = 0u;
    bool loop_init_3 = true;
    while(true) {
        if (!loop_init_3) {
            uint _e187 = i;
            i = (_e187 + asuint(1));
        }
        loop_init_3 = false;
        uint _e176 = i;
        if ((_e176 < 3u)) {
            uint _e178 = i;
            uint _e179 = start_6;
            uint _e181 = i;
            param_340 = ((_e179 + 28u) + (4u * _e181));
            const float4 _e184 = PathReadVector(param_340);
            view_10.gradient[min(uint(_e178), 2u)] = _e184;
            continue;
        } else {
            break;
        }
    }
    i_1 = 0u;
    bool loop_init_4 = true;
    while(true) {
        if (!loop_init_4) {
            uint _e201 = i_1;
            i_1 = (_e201 + asuint(1));
        }
        loop_init_4 = false;
        uint _e190 = i_1;
        if ((_e190 < 5u)) {
            uint _e192 = i_1;
            uint _e193 = start_6;
            uint _e195 = i_1;
            param_341 = ((_e193 + 40u) + (4u * _e195));
            const float4 _e198 = PathReadVector(param_341);
            view_10.curvature[min(uint(_e192), 4u)] = _e198;
            continue;
        } else {
            break;
        }
    }
    uint _e204 = start_6;
    param_342 = (_e204 + 60u);
    const float4 _e206 = PathReadVector(param_342);
    view_10.environment = _e206;
    uint _e208 = start_6;
    param_343 = (_e208 + 64u);
    const float4 _e210 = PathReadVector(param_343);
    view_10.sky = _e210;
    PathView _e212 = view_10;
    const PathView pathview = _e212;
    return pathview;
}

void main_1()
{
    uint index_13 = (uint)0;
    uint pixel_3 = (uint)0;
    PathView view_11 = (PathView)0;
    float4 sum_1 = (float4)0;
    float4 local_47 = (float4)0;
    uint pixelSeed_1 = (uint)0;
    uint2 scramble_1 = (uint2)0;
    uint param_344 = (uint)0;
    uint param_345 = (uint)0;
    uint azimuthOffset = (uint)0;
    uint param_346 = (uint)0;
    uint radiusOffset = (uint)0;
    uint param_347 = (uint)0;
    uint lobeOffset = (uint)0;
    uint param_348 = (uint)0;
    uint sampleIndex = (uint)0;
    uint absoluteSample_2 = (uint)0;
    uint rng_4 = (uint)0;
    uint azimuth_3 = (uint)0;
    uint radius_3 = (uint)0;
    uint lobe = (uint)0;
    float3 primaryScatter_1 = (float3)0;
    TraceRay_ ray_6 = (TraceRay_)0;
    PathView param_349 = (PathView)0;
    uint2 param_350 = (uint2)0;
    uint param_351 = (uint)0;
    uint param_352 = (uint)0;
    uint2 param_353 = (uint2)0;
    TraceRay_ param_354 = (TraceRay_)0;
    uint param_355 = (uint)0;
    uint param_356 = (uint)0;
    PathView param_357 = (PathView)0;
    uint param_358 = (uint)0;
    uint param_359 = (uint)0;
    float3 param_360 = (float3)0;
    uint param_361 = (uint)0;

    uint _e168 = gl_GlobalInvocationID_1[0u];
    index_13 = _e168;
    uint _e169 = index_13;
    uint _e172 = dispatch.tile[2u];
    if ((_e169 >= _e172)) {
        return;
    }
    uint _e176 = dispatch.tile[0u];
    uint _e177 = index_13;
    uint _e180 = dispatch.tile[1u];
    uint _e183 = index_13;
    uint _e186 = dispatch.tile[1u];
    uint _e190 = dispatch.frame[0u];
    pixel_3 = ((_e176 + (_e177 % _e180)) + ((_e183 / _e186) * _e190));
    const PathView _e193 = PathLoadView();
    view_11 = _e193;
    uint _e196 = dispatch.sampling[3u];
    if (((_e196 & 1u) != 0u)) {
        local_47 = float4(0.0, 0.0, 0.0, 0.0);
    } else {
        uint _e199 = index_13;
        float4 _e202 = asfloat(unnamed_3.Load4(_e199*16+0));
        local_47 = _e202;
    }
    float4 _e203 = local_47;
    sum_1 = _e203;
    bool guided = (dispatch.sampling.z & 0x80000000u) != 0u;
    float3 albedo = 0;
    float3 normalSum = 0;
    if (guided && (_e196 & 1u) == 0u) {
        albedo = asfloat(unnamed_3.Load4((index_13 + dispatch.tile.z) * 16u)).xyz;
        normalSum = asfloat(unnamed_3.Load4((index_13 + 2u * dispatch.tile.z) * 16u)).xyz;
    }
    uint _e206 = dispatch.frame[2u];
    uint _e207 = pixel_3;
    pixelSeed_1 = (_e206 ^ (_e207 * 2654435769u));
    uint _e210 = pixelSeed_1;
    param_344 = (_e210 ^ 1757159915u);
    const uint _e212 = PathPermuteu1_(param_344);
    uint _e213 = pixelSeed_1;
    param_345 = (_e213 ^ 3266489909u);
    const uint _e215 = PathPermuteu1_(param_345);
    scramble_1 = uint2(_e212, _e215);
    uint _e217 = pixelSeed_1;
    param_346 = (_e217 ^ 1993882357u);
    const uint _e219 = PathPermuteu1_(param_346);
    azimuthOffset = _e219;
    uint _e220 = pixelSeed_1;
    param_347 = (_e220 ^ 458671337u);
    const uint _e222 = PathPermuteu1_(param_347);
    radiusOffset = _e222;
    uint _e223 = pixelSeed_1;
    param_348 = (_e223 ^ 3875765969u);
    const uint _e225 = PathPermuteu1_(param_348);
    lobeOffset = _e225;
    sampleIndex = 0u;
    bool loop_init_5 = true;
    while(true) {
        if (!loop_init_5) {
            uint _e290 = sampleIndex;
            sampleIndex = (_e290 + asuint(1));
        }
        loop_init_5 = false;
        uint _e226 = sampleIndex;
        uint _e229 = dispatch.sampling[1u];
        if ((_e226 < _e229)) {
            uint _e233 = dispatch.sampling[0u];
            uint _e234 = sampleIndex;
            absoluteSample_2 = (_e233 + _e234);
            uint _e236 = pixelSeed_1;
            uint _e237 = absoluteSample_2;
            rng_4 = (_e236 ^ (_e237 * 2246822507u));
            uint _e240 = azimuthOffset;
            uint _e241 = absoluteSample_2;
            azimuth_3 = (_e240 + (_e241 * 3242174889u));
            uint _e244 = radiusOffset;
            uint _e245 = absoluteSample_2;
            radius_3 = (_e244 + (_e245 * 2447445413u));
            uint _e248 = lobeOffset;
            uint _e249 = absoluteSample_2;
            lobe = (_e248 + (_e249 * 2654435769u));
            uint _e252 = lobe;
            uint _e256 = azimuth_3;
            uint _e260 = radius_3;
            primaryScatter_1 = (float3(float((_e252 >> asuint(8u))), float((_e256 >> asuint(8u))), float((_e260 >> asuint(8u)))) * 5.9604645e-8);
            PathView _e266 = view_11;
            param_349 = _e266;
            uint4 _e268 = dispatch.frame;
            param_350 = _e268.xy;
            uint _e270 = pixel_3;
            param_351 = _e270;
            uint _e271 = absoluteSample_2;
            param_352 = _e271;
            uint2 _e272 = scramble_1;
            param_353 = _e272;
            const TraceRay_ _e273 = PathCameraRaystructPathViewvf4vf4vf4vf4vf4vf4vf4vf43vf45vf4vf41vu2u1u1vu2_(param_349, param_350, param_351, param_352, param_353);
            ray_6 = _e273;
            TraceRay_ _e274 = ray_6;
            param_354 = _e274;
            uint _e277 = dispatch.frame[3u];
            param_355 = _e277;
            uint _e280 = dispatch.sampling[2u];
            param_356 = _e280 & 0x7fffffffu;
            PathView _e281 = view_11;
            param_357 = _e281;
            uint _e282 = pixelSeed_1;
            param_358 = _e282;
            uint _e283 = absoluteSample_2;
            param_359 = _e283;
            float3 _e284 = primaryScatter_1;
            param_360 = _e284;
            uint _e285 = rng_4;
            param_361 = _e285;
            const float4 _e286 = IntegrateDirectXPath(param_354, param_355, param_356, param_357, param_358, param_359, param_360, param_361, albedo, normalSum);
            uint _e287 = param_361;
            rng_4 = _e287;
            float4 _e288 = sum_1;
            sum_1 = (_e288 + _e286);
            continue;
        } else {
            break;
        }
    }
    uint _e293 = index_13;
    float4 _e294 = sum_1;
    unnamed_3.Store4(_e293*16+0, asuint(_e294));
    if (guided) {
        unnamed_3.Store4((_e293 + dispatch.tile.z) * 16u, asuint(float4(albedo, 0)));
        unnamed_3.Store4((_e293 + 2u * dispatch.tile.z) * 16u, asuint(float4(normalSum, 0)));
    }
    return;
}

[numthreads(64, 1, 1)]
void main(uint3 gl_GlobalInvocationID : SV_DispatchThreadID)
{
    gl_GlobalInvocationID_1 = gl_GlobalInvocationID;
    main_1();
}
