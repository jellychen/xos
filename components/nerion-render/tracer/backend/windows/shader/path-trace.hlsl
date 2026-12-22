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
    bool tintInterface;
    bool front;
    int _pad13_0;
    int _pad13_1;
    float3 glossScale;
    int _pad14_0;
    float4 emission;
    float4 tangentWidth;
    float4 relief;
    uint scattering;
    float4 dielectric;
    float4 edge;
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

#if defined(NXR_RENDER_INLINE_DXR)
RaytracingAccelerationStructure sceneHierarchy : register(t2);
#else
ByteAddressBuffer unnamed : register(t2);
#endif
ByteAddressBuffer unnamed_1 : register(t3);
ByteAddressBuffer unnamed_2 : register(t0);
cbuffer dispatch : register(b4) { PathDispatch dispatch; }
static uint3 gl_GlobalInvocationID_1 = (uint3)0;
RWByteAddressBuffer unnamed_3 : register(u1);

float2 PathAlpha(PathSurface hit) {
    float factor = hit.tangentWidth.w;
    float alpha = hit.roughness * hit.roughness;
    if (factor > 0) {
        return saturate(float2(alpha * factor, alpha / factor));
    }
    return float2(lerp(alpha, 1.0, factor * factor), alpha);
}

float3 PathSampleHalfVector(PathSurface hit, float3 view, float3 u, float3 v, float2 sampleDisk) {
    float3 normal = hit.normal;
    if (hit.tangentWidth.w != 0.0) {
        u = hit.tangentWidth.xyz;
        v = cross(normal, u);
    }
    float2 radius = PathAlpha(hit);
    float3 localView = normalize(float3(float2(dot(u, view), dot(v, view)) * radius, dot(normal, view)));
    float radial = dot(localView.xy, localView.xy);
    float3 a = radial > 0.0 ? float3(-localView.y, localView.x, 0.0) * rsqrt(radial) : float3(1, 0, 0);
    float3 b = cross(localView, a);
    sampleDisk.y = lerp(sqrt(saturate(1.0 - sampleDisk.x * sampleDisk.x)),
                       sampleDisk.y, 0.5 + 0.5 * localView.z);
    float3 h = a * sampleDisk.x + b * sampleDisk.y +
               localView * sqrt(saturate(1.0 - dot(sampleDisk, sampleDisk)));
    float3 unit = normalize(float3(h.xy * radius, max(h.z, 0.0)));
    return unit.x * u + unit.y * v + unit.z * normal;
}

/*
 * Opaque layers reuse the volume slots for coat strength and roughness.
 * Normalize all three proposal densities together for environment MIS.
 */
/**
 * @brief Resolve s and p reflectances for the complex IOR stored on a metal.
 * @param metal Prepared conductor.
 * @param cosTheta Microfacet incidence cosine.
 * @return Unpolarized reflection coefficient.
 */
float3 PathConductorPower(PathSurface metal, float cosTheta)
{
    float3 n = metal.specular;
    float3 k = metal.edge.xyz;
    float c2 = cosTheta * cosTheta;
    float s2 = 1.0 - c2;
    float3 d = n*n - k*k - s2;
    float3 h = 2.0 * n * k;
    float3 lengthSq = sqrt(d*d + h*h);
    float3 q = cosTheta * sqrt(max(0.0, 2.0 * (lengthSq+d)));
    float3 a = lengthSq + c2;
    float3 b = lengthSq*c2 + s2*s2;
    float3 perpendicular = (a-q) / max(a+q, 1e-30);
    return perpendicular * b / max(b+s2*q, 1e-30);
}

float3 PathLobeWeights(PathSurface surface)
{
    if (surface.model != 2u) {
        return float3(1, 0, 0);
    }
    float3 luma = float3(0.2126, 0.7152, 0.0722);
    float diffuseWeight = dot((1 - surface.metalness) * surface.color, luma);
    float glossWeight = 2 * dot(lerp(surface.specular, surface.color, surface.metalness), luma);
    float coatWeight = surface.transmission == 0 ? 0.15 * surface.absorption.x : 0;
    float total = diffuseWeight + glossWeight + coatWeight;
    return total > 0 ? float3(diffuseWeight, glossWeight, coatWeight) / total : float3(1, 0, 0);
}

float3 PathSampleReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3_(inout PathSurface surface_2, inout float3 view_1, inout float3 variates, out bool sampledDiffuse)
{
    float selector = (float)0;
    float azimuth = (float)0;
    float elevation = (float)0;
    float2 disk_1 = (float2)0;
    float3 n_1 = (float3)0;
    float3 axis = (float3)0;
    float3 tangent_1 = (float3)0;
    float3 bitangent_1 = (float3)0;
    PathSurface param = (PathSurface)0;
    PathSurface param_1 = (PathSurface)0;
    float3 param_2 = (float3)0;
    float3 param_3 = (float3)0;
    float3 param_4 = (float3)0;
    float2 param_5 = (float2)0;

    float _e149 = variates[0u];
    selector = _e149;
    float _e151 = variates[1u];
    azimuth = (6.2831855 * _e151);
    float _e154 = variates[2u];
    elevation = _e154;
    float _e155 = azimuth;
    float _e157 = azimuth;
    float _e160 = elevation;
    disk_1 = (float2(cos(_e155), sin(_e157)) * sqrt(_e160));
    float3 _e164 = surface_2.normal;
    if (surface_2.model == 8u || surface_2.model == 9u) {
        sampledDiffuse = surface_2.model == 8u;
        float3 center = sampledDiffuse ? surface_2.normal : reflect(-view_1, surface_2.normal);
        float3 seed = abs(center.z) < 0.99f ? float3(0, 0, 1) : float3(1, 0, 0);
        float3 x = normalize(cross(seed, center));
        float height = elevation * surface_2.specular.z;
        float radius = sqrt(height * (2.0f - height));
        float3 ray = center * (1.0f - height) +
                  (x * cos(azimuth) + cross(center, x) * sin(azimuth)) * radius;
        return dot(ray, surface_2.normal) > 0 && dot(ray, surface_2.geometric) > 0 ? ray : float3(0, 0, 0);
    }
    const bool isSheet = surface_2.model == 5u;
    n_1 = isSheet ? -_e164 : _e164;
    float _e166 = n_1[2u];
    axis = (((abs(_e166) < 0.99)).xxx ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0));
    float3 _e171 = axis;
    float3 _e172 = n_1;
    tangent_1 = normalize(cross(_e171, _e172));
    float3 _e175 = n_1;
    float3 _e176 = tangent_1;
    bitangent_1 = cross(_e175, _e176);
    PathSurface _e179 = surface_2;
    param = _e179;
    float3 weights = PathLobeWeights(param);
    sampledDiffuse = selector < weights.x;
    if (sampledDiffuse) {
        float3 _e182 = tangent_1;
        float _e184 = disk_1[0u];
        float3 _e186 = bitangent_1;
        float _e188 = disk_1[1u];
        float3 _e191 = n_1;
        float _e192 = elevation;
        const float3 wo = _e182 * _e184 + _e186 * _e188 + _e191 * sqrt(1.0 - _e192);
        if (isSheet && dot(wo, surface_2.geometric) >= 0) return 0;
        return wo;
    }
    float3 _e197 = view_1;
    PathSurface _e199 = surface_2;
    param_1 = _e199;
    if (weights.z > 0 && selector >= weights.x + weights.y) {
        param_1.roughness = surface_2.absorption.y;
        param_1.tangentWidth.w = 0;
    }
    float3 _e200 = view_1;
    param_2 = _e200;
    float3 _e201 = tangent_1;
    param_3 = _e201;
    float3 _e202 = bitangent_1;
    param_4 = _e202;
    float2 _e203 = disk_1;
    param_5 = _e203;
    const float3 _e204 = PathSampleHalfVector(param_1, param_2, param_3, param_4, param_5);
    return reflect(-(_e197), _e204);
}

float PathFresnelf1f1b1_(inout float cosine, inout float eta, inout bool thinWalled)
{
    float sin2_ = (float)0;
    float transmitted = (float)0;
    float s = (float)0;
    float p = (float)0;
    float value = (float)0;
    float local_2 = (float)0;

    float _e140 = cosine;
    cosine = clamp(_e140, 0.0, 1.0);
    float _e142 = cosine;
    float _e143 = cosine;
    float _e146 = eta;
    float _e147 = eta;
    sin2_ = ((1.0 - (_e142 * _e143)) / (_e146 * _e147));
    float _e150 = sin2_;
    if ((_e150 >= 1.0)) {
        return 1.0;
    }
    float _e152 = sin2_;
    transmitted = sqrt((1.0 - _e152));
    float _e155 = cosine;
    float _e156 = eta;
    float _e157 = transmitted;
    float _e160 = cosine;
    float _e161 = eta;
    float _e162 = transmitted;
    s = ((_e155 - (_e156 * _e157)) / (_e160 + (_e161 * _e162)));
    float _e166 = eta;
    float _e167 = cosine;
    float _e169 = transmitted;
    float _e171 = eta;
    float _e172 = cosine;
    float _e174 = transmitted;
    p = (((_e166 * _e167) - _e169) / ((_e171 * _e172) + _e174));
    float _e177 = s;
    float _e178 = s;
    float _e180 = p;
    float _e181 = p;
    value = (0.5 * ((_e177 * _e178) + (_e180 * _e181)));
    bool _e185 = thinWalled;
    if (_e185) {
        float _e186 = value;
        float _e188 = value;
        local_2 = ((2.0 * _e186) / (1.0 + _e188));
    } else {
        float _e191 = value;
        local_2 = _e191;
    }
    float _e192 = local_2;
    return _e192;
}

float PathRandomu1_(inout uint state);

/*
 * Integrate the visible Gaussian slopes with a Gaussian and a positive
 * Rayleigh proposal. Rejected negative slopes consume a local random stream.
 */
float3 PathGaussianHalf(float3 n, float3 view, float a, float3 u) {
    float c = saturate(dot(n,view));
    float3 tangent = view - c*n;
    float span = length(tangent);
    float3 pole = abs(n.z)<0.99 ? float3(0,0,1) : float3(1,0,0);
    tangent = span > 1e-6 ? tangent/span : normalize(cross(pole,n));
    float weight = span*a;
    float total = c+weight*0.28209479177;
    uint state = uint(u.y*16777216.0) ^ (uint(u.z*16777216.0)<<8);
    [loop]
    for (uint i=0; i<16; ++i) {
        float pick = u.x*total;
        float s, b;
        sincos(6.28318530718*u.y,s,b);
        float2 slopes = float2(b,s)*sqrt(-log(max(1-u.z,1e-8)));
        if (pick >= c && total > c) {
            slopes.x = sqrt(-log(max((pick-c)/(total-c),1e-8)));
        } else if (pick > c+weight*slopes.x) {
            u.x = PathRandomu1_(state);
            u.y = PathRandomu1_(state);
            u.z = PathRandomu1_(state);
            continue;
        }
        return normalize(n + a*(tangent*slopes.x+cross(n,tangent)*slopes.y));
    }
    return 0;
}

float PathBeckmannMasking(float variance, float cosine) {
    float v = variance*max(1.0/(cosine*cosine)-1.0,0.0);
    if (v < 0.39) return 0;
    float t = rsqrt(v);
    return (1+t*(0.396*t-1.259))/(t*(3.535+2.181*t));
}

bool PathRoughDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(inout PathSurface surface_3)
{
    bool phi_2880_ = (bool)0;

    float _e133 = surface_3.ior;
    if (surface_3.model >= 6u) {
        float a = surface_3.roughness*surface_3.roughness;
        float ratio = surface_3.front ? surface_3.ior : rcp(surface_3.ior);
        return abs(ratio-1.0)>=1e-4 && a*a>2e-10;
    }
    bool _e134 = (_e133 > 1.0);
    phi_2880_ = _e134;
    if (_e134) {
        float _e136 = surface_3.roughness;
        phi_2880_ = (_e136 > 0.015 || surface_3.tangentWidth.w != 0.0);
    }
    bool _e139 = phi_2880_;
    return _e139;
}

float3 PathDielectricTintstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(inout PathSurface surface_4)
{
    float3 local_3 = (float3)0;

    bool _e134 = surface_4.thinWalled || surface_4.tintInterface;
    if (_e134) {
        float3 _e136 = surface_4.color;
        local_3 = _e136;
    } else {
        float3 _e138 = surface_4.color;
        local_3 = sqrt(_e138);
    }
    float3 _e140 = local_3;
    return _e140;
}

float PathRelativeIorstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(inout PathSurface surface_5)
{
    float local_4 = (float)0;

    bool _e134 = surface_5.front;
    bool _e136 = surface_5.thinWalled;
    if ((_e134 || _e136)) {
        float _e139 = surface_5.ior;
        local_4 = _e139;
    } else {
        float _e141 = surface_5.ior;
        local_4 = (1.0 / _e141);
    }
    float _e143 = local_4;
    return _e143;
}

PathScatter PathSampleDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3_(inout PathSurface surface_6, inout float3 view_2, inout float3 variates_1)
{
    float selector_1 = (float)0;
    float azimuth_1 = (float)0;
    float elevation_1 = (float)0;
    float eta_1 = (float)0;
    PathSurface param_6 = (PathSurface)0;
    PathSurface param_7 = (PathSurface)0;
    bool rough = (bool)0;
    PathSurface param_8 = (PathSurface)0;
    float3 normal = (float3)0;
    float3 halfVector = (float3)0;
    float3 axis_1 = (float3)0;
    float3 tangent_2 = (float3)0;
    PathSurface param_9 = (PathSurface)0;
    float3 param_10 = (float3)0;
    float3 param_11 = (float3)0;
    float3 param_12 = (float3)0;
    float2 param_13 = (float2)0;
    float cosine_1 = (float)0;
    bool reflected = (bool)0;
    float param_14 = (float)0;
    float param_15 = (float)0;
    bool param_16 = (bool)0;
    float3 outgoing = (float3)0;
    float3 local_5 = (float3)0;
    float sign_ = (float)0;
    float ratio = (float)0;
    float3 weight = (float3)0;
    float3 local_6 = (float3)0;
    PathSurface param_17 = (PathSurface)0;
    bool phi_3401_ = (bool)0;

    float _e164 = variates_1[0u];
    selector_1 = _e164;
    float _e166 = variates_1[1u];
    azimuth_1 = (6.2831855 * _e166);
    float _e169 = variates_1[2u];
    elevation_1 = _e169;
    PathSurface _e170 = surface_6;
    param_6 = _e170;
    const float _e171 = PathRelativeIorstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(param_6);
    eta_1 = _e171;
    float _e172 = eta_1;
    if (_e172 == 1.0 || (surface_6.model >= 6u && abs(_e172-1.0)<1e-4)) {
        float3 _e174 = view_2;
        PathSurface _e176 = surface_6;
        param_7 = _e176;
        const float3 _e177 = PathDielectricTintstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(param_7);
        const PathScatter pathscatter = ConstructPathScatter(-(_e174), _e177, true);
        return pathscatter;
    }
    PathSurface _e179 = surface_6;
    param_8 = _e179;
    const bool _e180 = PathRoughDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(param_8);
    rough = _e180;
    float3 _e182 = surface_6.normal;
    normal = _e182;
    float3 _e183 = normal;
    halfVector = _e183;
    bool _e184 = rough;
    if (rough && surface_6.model == 7u) {
        halfVector = PathGaussianHalf(normal,view_2,surface_6.roughness*surface_6.roughness,variates_1);
    } else if (_e184) {
        float _e186 = normal[2u];
        axis_1 = (((abs(_e186) < 0.99)).xxx ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0));
        float3 _e191 = axis_1;
        float3 _e192 = normal;
        tangent_2 = normalize(cross(_e191, _e192));
        float3 _e195 = normal;
        float3 _e196 = tangent_2;
        float _e198 = azimuth_1;
        float _e200 = azimuth_1;
        float _e203 = elevation_1;
        PathSurface _e206 = surface_6;
        param_9 = _e206;
        float3 _e207 = view_2;
        param_10 = _e207;
        float3 _e208 = tangent_2;
        param_11 = _e208;
        param_12 = cross(_e195, _e196);
        param_13 = (float2(cos(_e198), sin(_e200)) * sqrt(_e203));
        const float3 _e209 = PathSampleHalfVector(param_9, param_10, param_11, param_12, param_13);
        halfVector = _e209;
    }
    float3 _e210 = view_2;
    float3 _e211 = halfVector;
    cosine_1 = dot(_e210, _e211);
    float _e213 = cosine_1;
    if (!((_e213 > 0.0))) {
        const PathScatter pathscatter_1 = ConstructPathScatter(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0), false);
        return pathscatter_1;
    }
    if (surface_6.model >= 6u) {
        float3 ray = refract(-view_2,halfVector,rcp(eta_1));
        if (dot(normal,ray)>=0 || dot(surface_6.geometric,ray)>=0) {
            return ConstructPathScatter(float3(0,0,0),float3(0,0,0),false);
        }
        return ConstructPathScatter(ray,surface_6.color,!rough);
    }
    float _e216 = selector_1;
    float _e217 = cosine_1;
    param_14 = _e217;
    float _e218 = eta_1;
    param_15 = _e218;
    bool _e220 = surface_6.thinWalled;
    param_16 = _e220;
    const float _e221 = PathFresnelf1f1b1_(param_14, param_15, param_16);
    reflected = (_e216 < _e221);
    float3 _e223 = view_2;
    float3 _e225 = halfVector;
    outgoing = reflect(-(_e223), _e225);
    bool _e227 = reflected;
    if (!(_e227)) {
        bool _e230 = surface_6.thinWalled;
        if (_e230) {
            float3 _e231 = outgoing;
            float3 _e232 = normal;
            local_5 = reflect(_e231, _e232);
        } else {
            float3 _e234 = view_2;
            float3 _e236 = halfVector;
            float _e237 = eta_1;
            local_5 = refract(-(_e234), _e236, (1.0 / _e237));
        }
        float3 _e240 = local_5;
        outgoing = _e240;
    }
    bool _e241 = reflected;
    sign_ = (_e241 ? 1.0 : -1.0);
    float _e243 = sign_;
    float3 _e244 = normal;
    float3 _e245 = outgoing;
    bool _e248 = ((_e243 * dot(_e244, _e245)) > 0.0);
    phi_3401_ = _e248;
    if (_e248) {
        float _e249 = sign_;
        float3 _e251 = surface_6.geometric;
        float3 _e252 = outgoing;
        phi_3401_ = ((_e249 * dot(_e251, _e252)) > 0.0);
    }
    bool _e257 = phi_3401_;
    if (!(_e257)) {
        const PathScatter pathscatter_2 = ConstructPathScatter(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0), false);
        return pathscatter_2;
    }
    bool _e260 = surface_6.thinWalled;
    float _e261 = eta_1;
    bool glass = (surface_6.scattering & 3u) == 3u;
    ratio = (_e260 || glass) ? 1.0 : _e261;
    bool _e263 = reflected;
    if (_e263) {
        local_6 = surface_6.tintInterface ? surface_6.color : (1.0).xxx;
    } else {
        PathSurface _e264 = surface_6;
        param_17 = _e264;
        const float3 _e265 = PathDielectricTintstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(param_17);
        float _e266 = ratio;
        float _e267 = ratio;
        local_6 = (_e265 / ((_e266 * _e267)).xxx);
    }
    float3 _e271 = local_6;
    weight = _e271;
    float3 _e272 = outgoing;
    float3 _e273 = weight;
    bool _e274 = rough;
    const PathScatter pathscatter_3 = ConstructPathScatter(_e272, glass ? _e273 * surface_6.glossScale : _e273, !(_e274));
    return pathscatter_3;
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

// Return the distribution, correlated visibility and reflection density.
float3 PathIsotropic(float roughness, float nv, float nl, float3 n, float3 h) {
    float a = roughness * roughness;
    float a2 = a * a;
    float3 perpendicular = cross(n, h);
    float d = lerp(dot(perpendicular, perpendicular), 1.0, a2);
    float D = a2 / (3.14159265 * d * d);
    float gv = sqrt(lerp(nv * nv, 1.0, a2));
    float gl = sqrt(lerp(nl * nl, 1.0, a2));
    return float3(D, 0.5 / (nl * gv + nv * gl), D * 0.5 / (nv + gv));
}

float3 PathBaseDistribution(PathSurface hit, float3 eye, float3 light, float3 h, float nv, float nl) {
    if (hit.tangentWidth.w == 0) {
        return PathIsotropic(hit.roughness, nv, nl, hit.normal, h);
    }
    float2 radii = PathAlpha(hit);
    float3x3 basis = float3x3(hit.tangentWidth.xyz, cross(hit.normal, hit.tangentWidth.xyz), hit.normal);
    float3 k = mul(basis, h) / float3(radii, 1.0);
    float w = dot(k, k);
    float D = rcp(3.14159265 * radii.x * radii.y * w * w);
    float gv = length(mul(basis, eye) * float3(radii, 1.0));
    float gl = length(mul(basis, light) * float3(radii, 1.0));
    return float3(D, 0.5 / (nv * gl + nl * gv), D * 0.5 / (nv + gv));
}

float3 PathEvaluateDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_(inout PathSurface surface_9, inout float3 view_3, inout float3 outgoing_1, inout float pdf)
{
    float3 normal_2 = (float3)0;
    float nv_1 = (float)0;
    float nl_1 = (float)0;
    float eta_2 = (float)0;
    PathSurface param_27 = (PathSurface)0;
    bool reflected_1 = (bool)0;
    float3 visible = (float3)0;
    float3 local_7 = (float3)0;
    bool refracted = (bool)0;
    float3 sum = (float3)0;
    float3 local_8 = (float3)0;
    float norm2_ = (float)0;
    float3 halfVector_2 = (float3)0;
    float3 local_9 = (float3)0;
    float vh = (float)0;
    float lh = (float)0;
    bool local_10 = (bool)0;
    float cosine_2 = (float)0;
    float3 terms = (float3)0;
    float fresnel = (float)0;
    float param_33 = (float)0;
    float param_34 = (float)0;
    bool param_35 = (bool)0;
    float response = (float)0;
    float conversion = (float)0;
    float radianceScale = (float)0;
    float denominator_1 = (float)0;
    PathSurface param_36 = (PathSurface)0;
    bool phi_2987_ = (bool)0;
    bool phi_3017_ = (bool)0;
    bool phi_3087_ = (bool)0;

    pdf = 0.0;
    float3 _e169 = surface_9.normal;
    normal_2 = _e169;
    float3 _e170 = normal_2;
    float3 _e171 = view_3;
    nv_1 = dot(_e170, _e171);
    float3 _e173 = normal_2;
    float3 _e174 = outgoing_1;
    nl_1 = dot(_e173, _e174);
    float _e176 = nv_1;
    bool _e177 = (_e176 <= 0.0);
    phi_2987_ = _e177;
    if (!(_e177)) {
        float _e179 = nl_1;
        float3 _e181 = surface_9.geometric;
        float3 _e182 = outgoing_1;
        phi_2987_ = surface_9.model >= 6u ? nl_1 >= 0.0 : _e179 * dot(_e181, _e182) <= 0.0;
    }
    bool _e187 = phi_2987_;
    if (_e187) {
        return float3(0.0, 0.0, 0.0);
    }
    PathSurface _e188 = surface_9;
    param_27 = _e188;
    const float _e189 = PathRelativeIorstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(param_27);
    eta_2 = _e189;
    float _e190 = nl_1;
    reflected_1 = (_e190 > 0.0);
    bool _e192 = reflected_1;
    if (_e192) {
        float3 _e193 = outgoing_1;
        local_7 = _e193;
    } else {
        float3 _e194 = outgoing_1;
        float3 _e195 = normal_2;
        local_7 = reflect(_e194, _e195);
    }
    float3 _e197 = local_7;
    visible = _e197;
    bool _e198 = reflected_1;
    bool _e199 = !(_e198);
    phi_3017_ = _e199;
    if (_e199) {
        bool _e201 = surface_9.thinWalled;
        phi_3017_ = !(_e201);
    }
    bool _e204 = phi_3017_;
    refracted = _e204;
    bool _e205 = refracted;
    if (_e205) {
        float3 _e206 = view_3;
        float _e207 = eta_2;
        float3 _e208 = outgoing_1;
        local_8 = (_e206 + (_e208 * _e207));
    } else {
        float3 _e211 = view_3;
        float3 _e212 = visible;
        local_8 = (_e211 + _e212);
    }
    float3 _e214 = local_8;
    sum = _e214;
    float3 _e215 = sum;
    float3 _e216 = sum;
    norm2_ = dot(_e215, _e216);
    float _e218 = norm2_;
    if (!((_e218 > 0.0))) {
        return float3(0.0, 0.0, 0.0);
    }
    float3 _e221 = sum;
    float3 _e222 = normal_2;
    if ((dot(_e221, _e222) < 0.0)) {
        float3 _e225 = sum;
        local_9 = -(_e225);
    } else {
        float3 _e227 = sum;
        local_9 = _e227;
    }
    float3 _e228 = local_9;
    float _e229 = norm2_;
    halfVector_2 = (_e228 / (sqrt(_e229)).xxx);
    float3 _e233 = view_3;
    float3 _e234 = halfVector_2;
    vh = dot(_e233, _e234);
    bool _e236 = refracted;
    float3 _e237 = outgoing_1;
    float3 _e238 = visible;
    float3 _e241 = halfVector_2;
    lh = dot(((_e236).xxx ? _e237 : _e238), _e241);
    float _e243 = vh;
    bool _e244 = (_e243 <= 0.0);
    phi_3087_ = _e244;
    if (!(_e244)) {
        bool _e246 = refracted;
        if (_e246) {
            float _e247 = lh;
            local_10 = (_e247 >= 0.0);
        } else {
            float _e249 = lh;
            local_10 = (_e249 <= 0.0);
        }
        bool _e251 = local_10;
        phi_3087_ = _e251;
    }
    bool _e253 = phi_3087_;
    if (_e253 && surface_9.model < 6u) {
        return float3(0.0, 0.0, 0.0);
    }
    if (surface_9.model >= 6u) {
        if (nl_1>=0 || 1.0-vh*vh>=eta_2*eta_2) return 0;
        float change = abs(vh * lh) * eta_2 * eta_2 / norm2_;
        if (surface_9.model == 7u) {
            float a = surface_9.roughness*surface_9.roughness;
            float3 radial = cross(normal_2,halfVector_2);
            float sin2 = dot(radial,radial);
            float cos2 = max(1.0-sin2,1e-12);
            float dist = exp(-sin2/(a*a*cos2))/(3.14159265359*a*a*cos2*cos2);
            float masking = 1+PathBeckmannMasking(a*a,nv_1);
            float common = dist*change/nv_1;
            pdf = common/masking;
            return surface_9.color*(common/(masking+PathBeckmannMasking(a*a,-nl_1)));
        }
        float3 ggx = PathBaseDistribution(surface_9,view_3,visible,halfVector_2,nv_1,-nl_1);
        pdf = 4*change*ggx.z;
        return surface_9.color*(-4*change*ggx.x*ggx.y*nl_1);
    }
    float _e254 = nl_1;
    cosine_2 = abs(_e254);
    terms = PathBaseDistribution(surface_9, view_3, visible, halfVector_2, nv_1, cosine_2);
    float _e263 = vh;
    param_33 = _e263;
    float _e264 = eta_2;
    param_34 = _e264;
    bool _e266 = surface_9.thinWalled;
    param_35 = _e266;
    const float _e267 = PathFresnelf1f1b1_(param_33, param_34, param_35);
    fresnel = _e267;
    float _e269 = terms[0u];
    float _e271 = terms[1u];
    float _e273 = cosine_2;
    response = ((_e269 * _e271) * _e273);
    bool glass = (surface_9.scattering & 3u) == 3u;
    float3 gain = glass ? surface_9.glossScale : (1.0).xxx;
    bool _e275 = reflected_1;
    if (_e275) {
        float _e276 = fresnel;
        float _e278 = terms[2u];
        pdf = (_e276 * _e278);
        float _e280 = fresnel;
        float _e281 = response;
        return gain * (surface_9.tintInterface ? surface_9.color : (1.0).xxx) * (_e280 * _e281);
    }
    float _e284 = fresnel;
    if ((_e284 == 1.0)) {
        return float3(0.0, 0.0, 0.0);
    }
    conversion = 1.0;
    radianceScale = 1.0;
    bool _e286 = refracted;
    if (_e286) {
        float _e287 = lh;
        float _e288 = vh;
        float _e289 = eta_2;
        denominator_1 = (_e287 + (_e288 / _e289));
        float _e292 = vh;
        float _e294 = lh;
        float _e296 = denominator_1;
        float _e297 = denominator_1;
        conversion = ((4.0 * _e292) * (-(_e294) / max((_e296 * _e297), 1e-20)));
        float _e302 = eta_2;
        float _e303 = eta_2;
        radianceScale = glass ? 1.0 : 1.0 / (_e302 * _e303);
    }
    float _e306 = fresnel;
    float _e309 = terms[2u];
    float _e311 = conversion;
    pdf = (((1.0 - _e306) * _e309) * _e311);
    float _e313 = fresnel;
    PathSurface _e315 = surface_9;
    param_36 = _e315;
    const float3 _e316 = PathDielectricTintstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(param_36);
    float _e318 = response;
    float _e319 = conversion;
    float _e321 = radianceScale;
    return gain * ((_e316 * (1.0 - _e313)) * ((_e318 * _e319) * _e321));
}

float3 PathEvaluateReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_(inout PathSurface surface_10, inout float3 view_4, inout float3 light, inout float pdf_1)
{
    float nv_2 = (float)0;
    float nl_2 = (float)0;
    float diffusePdf = (float)0;
    float3 halfVector_3 = (float3)0;
    float vh_1 = (float)0;
    float grazing = (float)0;
    float grazing2_ = (float)0;
    float3 f0_ = (float3)0;
    float3 fresnel_1 = (float3)0;
    float3 terms_1 = (float3)0;
    float grazingView = (float)0;
    float grazingView2_ = (float)0;
    float3 diffuse_1 = (float3)0;
    bool phi_2520_ = (bool)0;

    pdf_1 = 0.0;
    float3 _e156 = surface_10.normal;
    float3 _e157 = view_4;
    nv_2 = dot(_e156, _e157);
    float3 _e160 = surface_10.normal;
    float3 _e161 = light;
    nl_2 = dot(_e160, _e161);
    float _e163 = nv_2;
    float _e165 = nl_2;
    bool _e167 = ((_e163 <= 0.0) || (_e165 <= 0.0));
    phi_2520_ = _e167;
    if (!(_e167)) {
        float3 _e170 = surface_10.geometric;
        float3 _e171 = light;
        phi_2520_ = (dot(_e170, _e171) <= 0.0);
    }
    bool _e175 = phi_2520_;
    if (_e175) {
        return float3(0.0, 0.0, 0.0);
    }
    float _e176 = nl_2;
    diffusePdf = (_e176 / 3.1415927);
    float visibility = 1.0;
    if (surface_10.relief.w >= 0.0) {
        float c = dot(surface_10.relief.xyz, light);
        float projected = sqrt(lerp(c*c, 1.0, surface_10.relief.w));
        visibility = c > 1e-6 ? 2.0 * c / (c + projected) : 0.0;
    }
    uint _e179 = surface_10.model;
    if ((_e179 != 2u)) {
        float _e181 = diffusePdf;
        pdf_1 = _e181;
        float3 _e183 = surface_10.color;
        float _e184 = diffusePdf;
        return _e183 * (_e184 * visibility);
    }
    float3 _e186 = view_4;
    float3 _e187 = light;
    halfVector_3 = normalize((_e186 + _e187));
    float3 _e190 = view_4;
    float3 _e191 = halfVector_3;
    vh_1 = clamp(dot(_e190, _e191), 0.0, 1.0);
    float _e194 = vh_1;
    grazing = (1.0 - _e194);
    float _e196 = grazing;
    float _e197 = grazing;
    grazing2_ = (_e196 * _e197);
    float3 _e200 = surface_10.specular;
    float3 _e202 = surface_10.color;
    float _e204 = surface_10.metalness;
    f0_ = lerp(_e200, _e202, (_e204).xxx);
    float3 _e207 = f0_;
    float3 _e208 = f0_;
    float _e211 = grazing2_;
    float _e212 = grazing2_;
    float _e214 = grazing;
    fresnel_1 = (_e207 + (((1.0).xxx - _e208) * ((_e211 * _e212) * _e214)));
    terms_1 = PathBaseDistribution(surface_10, view_4, light, halfVector_3, nv_2, nl_2);
    float3 weights = PathLobeWeights(surface_10);
    pdf_1 = weights.x * diffusePdf + weights.y * terms_1.z;
    float _e237 = nv_2;
    float _e241 = surface_10.roughness;
    float _e243 = surface_10.roughness;
    grazingView = ((1.0 - min(_e237, 1.0)) * (1.0 - (_e241 * _e243)));
    float _e247 = grazingView;
    float _e248 = grazingView;
    grazingView2_ = (_e247 * _e248);
    float3 layer = (1.0 - surface_10.specular) * (1.0 - grazingView2_ * grazingView2_ * grazingView);
    float3 reflection = surface_10.glossScale * fresnel_1;
    uint kind = surface_10.scattering & 3u;
    if (kind == 1u) {
        reflection = surface_10.glossScale * surface_10.color;
    } else if ((surface_10.scattering >> 3u) == 65535u) {
        reflection = PathConductorPower(surface_10, vh_1) * surface_10.glossScale;
    } else if (kind == 2u) {
        float w = grazing2_ * grazing2_ * grazing;
        float3 metal = lerp(surface_10.color, 1.0, w) - surface_10.edge.xyz * (vh_1 * grazing * w);
        float eta = surface_10.edge.w;
        float3 spec = 0;
        if (eta > 1.0) {
            float cosine = vh_1;
            bool thin = false;
            float a = (eta - 1.0)/(eta + 1.0);
            float f = PathFresnelf1f1b1_(cosine,eta,thin);
            float t = saturate((f-a*a)/(1.0-a*a));
            spec = lerp(surface_10.specular,1.0,t) * surface_10.dielectric.xyz;
        }
        reflection = lerp(spec, metal * surface_10.glossScale, surface_10.metalness);
        layer = surface_10.dielectric.w;
    }
    float3 diffuse = visibility * (1.0-surface_10.metalness) * layer * surface_10.color / 3.1415927;
    float3 base = (diffuse + reflection * terms_1.x * terms_1.y) * nl_2;
    if (weights.z > 0) {
        float3 coat = PathIsotropic(surface_10.absorption.y, nv_2, nl_2, surface_10.normal, halfVector_3);
        float strength = surface_10.absorption.x * (0.04 + 0.96 * grazing2_ * grazing2_ * grazing);
        pdf_1 += weights.z * coat.z;
        base = base * (1 - strength) + strength * coat.x * coat.y * nl_2;
    }
    return base;
}

float3 PathEvaluate(inout PathSurface surface_11, inout float3 view_5, inout float3 outgoing_2, inout float pdf_2)
{
    PathSurface param_43 = (PathSurface)0;
    float3 param_44 = (float3)0;
    float3 param_45 = (float3)0;
    float param_46 = (float)0;
    float3 response_1 = (float3)0;
    PathSurface param_47 = (PathSurface)0;
    float3 param_48 = (float3)0;
    float3 param_49 = (float3)0;
    float param_50 = (float)0;
    PathSurface param_51 = (PathSurface)0;
    float dielectricPdf = (float)0;
    PathSurface param_52 = (PathSurface)0;
    float3 param_53 = (float3)0;
    float3 param_54 = (float3)0;
    float param_55 = (float)0;
    bool phi_3200_ = (bool)0;

    if (surface_11.model == 8u || surface_11.model == 9u) {
        pdf_2 = 0.0f;
        if (dot(surface_11.normal, view_5) <= 0 || dot(surface_11.normal, outgoing_2) <= 0 ||
            dot(surface_11.geometric, outgoing_2) <= 0) return float3(0, 0, 0);
        float3 cone = surface_11.specular;
        float3 center = surface_11.model == 8u ? surface_11.normal : reflect(-view_5, surface_11.normal);
        float angle = acos(clamp(dot(outgoing_2, center), 0.0f, 1.0f));
        if (angle >= min(cone.x + cone.y, 1.570796327f)) return float3(0, 0, 0);
        float gain = angle < cone.x ? 1.0f : 1.0f - (angle - cone.x) / cone.y;
        pdf_2 = 1.0f / (6.283185307f * cone.z);
        return surface_11.color * (gain * pdf_2);
    }
    if (surface_11.model == 5u) {
        float nl = saturate(-dot(surface_11.normal, outgoing_2));
        pdf_2 = dot(surface_11.geometric, outgoing_2) < 0 ? nl * 0.318309886 : 0;
        return surface_11.color * pdf_2;
    }

    uint _e152 = dispatch.sampling[3u];
    bool _e155 = !(((_e152 & 2u) != 0u));
    phi_3200_ = _e155;
    if (!(_e155)) {
        float _e158 = surface_11.transmission;
        phi_3200_ = (_e158 == 0.0);
    }
    bool _e161 = phi_3200_;
    if (_e161) {
        PathSurface _e162 = surface_11;
        param_43 = _e162;
        float3 _e163 = view_5;
        param_44 = _e163;
        float3 _e164 = outgoing_2;
        param_45 = _e164;
        const float3 _e165 = PathEvaluateReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_(param_43, param_44, param_45, param_46);
        float _e166 = param_46;
        pdf_2 = _e166;
        return _e165;
    }
    pdf_2 = 0.0;
    response_1 = float3(0.0, 0.0, 0.0);
    float _e168 = surface_11.transmission;
    if ((_e168 < 1.0)) {
        PathSurface _e170 = surface_11;
        param_47 = _e170;
        float3 _e171 = view_5;
        param_48 = _e171;
        float3 _e172 = outgoing_2;
        param_49 = _e172;
        const float3 _e173 = PathEvaluateReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_(param_47, param_48, param_49, param_50);
        float _e174 = param_50;
        pdf_2 = _e174;
        float _e176 = surface_11.transmission;
        response_1 = (_e173 * (1.0 - _e176));
        float _e180 = surface_11.transmission;
        float _e182 = pdf_2;
        pdf_2 = (_e182 * (1.0 - _e180));
    }
    PathSurface _e184 = surface_11;
    param_51 = _e184;
    const bool _e185 = PathRoughDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(param_51);
    if (_e185) {
        PathSurface _e186 = surface_11;
        param_52 = _e186;
        float3 _e187 = view_5;
        param_53 = _e187;
        float3 _e188 = outgoing_2;
        param_54 = _e188;
        const float3 _e189 = PathEvaluateDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_(param_52, param_53, param_54, param_55);
        float _e190 = param_55;
        dielectricPdf = _e190;
        float _e192 = surface_11.transmission;
        float3 _e194 = response_1;
        response_1 = (_e194 + (_e189 * _e192));
        float _e196 = dielectricPdf;
        float _e198 = surface_11.transmission;
        float _e200 = pdf_2;
        pdf_2 = (_e200 + (_e196 * _e198));
    }
    float3 _e202 = response_1;
    return _e202;
}

int PathTexeli1i1u1_(inout int index_1, inout int size, inout uint wrap)
{
    int period = (int)0;
    int local_11 = (int)0;
    int tap = (int)0;
    int local_12 = (int)0;

    uint _e138 = wrap;
    if ((_e138 == 0u)) {
        int _e140 = index_1;
        int _e141 = size;
        return clamp(_e140, 0, (_e141 - 1));
    }
    uint _e144 = wrap;
    if ((_e144 == 1u)) {
        int _e146 = size;
        local_11 = _e146;
    } else {
        int _e147 = size;
        local_11 = (2 * _e147);
    }
    int _e149 = local_11;
    period = _e149;
    int _e150 = index_1;
    int _e151 = period;
    tap = (_e150 - (int(floor((float(_e150) / float(_e151)))) * _e151));
    int _e159 = tap;
    if ((_e159 < 0)) {
        int _e161 = period;
        int _e162 = tap;
        tap = (_e162 + _e161);
    }
    int _e164 = tap;
    int _e165 = size;
    if ((_e164 < _e165)) {
        int _e167 = tap;
        local_12 = _e167;
    } else {
        int _e168 = period;
        int _e170 = tap;
        local_12 = ((_e168 - 1) - _e170);
    }
    int _e172 = local_12;
    return _e172;
}

float4 PathTexelColoru1vi2vi2u1_(inout uint base, inout int2 pixel, inout int2 size_1, inout uint flags)
{
    int x = (int)0;
    int param_56 = (int)0;
    int param_57 = (int)0;
    uint param_58 = (uint)0;
    int y_2 = (int)0;
    int param_59 = (int)0;
    int param_60 = (int)0;
    uint param_61 = (uint)0;
    uint index_2 = (uint)0;
    float4 color = (float4)0;
    float3 high = (float3)0;

    uint _e146 = flags;
    int _e149 = pixel[0u];
    param_56 = _e149;
    int _e151 = size_1[0u];
    param_57 = _e151;
    param_58 = (_e146 & 3u);
    const int _e152 = PathTexeli1i1u1_(param_56, param_57, param_58);
    x = _e152;
    uint _e153 = flags;
    int _e158 = pixel[1u];
    param_59 = _e158;
    int _e160 = size_1[1u];
    param_60 = _e160;
    param_61 = ((_e153 >> asuint(2u)) & 3u);
    const int _e161 = PathTexeli1i1u1_(param_59, param_60, param_61);
    y_2 = _e161;
    int _e162 = y_2;
    int _e164 = size_1[0u];
    int _e166 = x;
    index_2 = asuint(((_e162 * _e164) + _e166));
    uint _e171 = asuint(unnamed_2.Load(1*4+0));
    uint _e172 = base;
    if ((flags & 64u) != 0u) {
        uint address = 4u * _e171 + 16u * base + 8u * index_2;
        uint2 pair = unnamed_2.Load2(address);
        return float4(f16tof32(pair.x), f16tof32(pair.x >> 16),
                      f16tof32(pair.y), f16tof32(pair.y >> 16));
    }
    uint _e175 = index_2;
    uint _e179 = asuint(unnamed_2.Load(((_e171 + (4u * _e172)) + _e175)*4+0));
    color = (float4(_e179 & 0xFF, _e179 >> 8 & 0xFF, _e179 >> 16 & 0xFF, _e179 >> 24) / 255.0);
    uint _e181 = flags;
    if (((_e181 & 32u) != 0u)) {
        float4 _e184 = color;
        high = pow(((_e184.xyz + (0.055).xxx) / (1.055).xxx), float3(2.4, 2.4, 2.4));
        float3 _e191 = high;
        float4 _e192 = color;
        float4 _e196 = color;
        float3 _e199 = ((_e196.xyz <= float3(0.04045, 0.04045, 0.04045)) ? (_e192.xyz / (12.92).xxx) : _e191);
        float4 _e200 = color;
        color = float4(_e199.x, _e199.y, _e199.z, _e200.w);
    }
    float4 _e206 = color;
    return _e206;
}

bool PathIsFinitef1_(inout float value_2)
{
    float _e132 = value_2;
    return ((asuint(_e132) & 2147483647u) < 2139095040u);
}

float PathCoordinatef1u1_(inout float value_3, inout uint wrap_1)
{
    float param_62 = (float)0;
    float period_1 = (float)0;

    float _e135 = value_3;
    param_62 = _e135;
    const bool _e136 = PathIsFinitef1_(param_62);
    if (!(_e136)) {
        return 0.0;
    }
    uint _e138 = wrap_1;
    if ((_e138 == 0u)) {
        float _e140 = value_3;
        return clamp(_e140, 0.0, 1.0);
    }
    uint _e142 = wrap_1;
    period_1 = ((_e142 == 1u) ? 1.0 : 2.0);
    float _e145 = value_3;
    float _e146 = period_1;
    return (_e145 - (floor((_e145 / _e146)) * _e146));
}

uint4 PathReadWordsu1_(inout uint index_3)
{
    uint _e132 = index_3;
    uint _e135 = asuint(unnamed_2.Load(_e132*4+0));
    uint _e136 = index_3;
    uint _e140 = asuint(unnamed_2.Load((_e136 + 1u)*4+0));
    uint _e141 = index_3;
    uint _e145 = asuint(unnamed_2.Load((_e141 + 2u)*4+0));
    uint _e146 = index_3;
    uint _e150 = asuint(unnamed_2.Load((_e146 + 3u)*4+0));
    return uint4(_e135, _e140, _e145, _e150);
}

float4 PathReadVectoru1_(inout uint index_4)
{
    uint param_63 = (uint)0;

    uint _e133 = index_4;
    param_63 = _e133;
    const uint4 _e134 = PathReadWordsu1_(param_63);
    return asfloat(_e134);
}

float4 PathLoadAttributeu1_(inout uint index_5)
{
    uint param_64 = (uint)0;

    uint _e135 = asuint(unnamed_2.Load(1*4+0));
    uint _e136 = index_5;
    param_64 = (_e135 + (4u * _e136));
    const float4 _e139 = PathReadVectoru1_(param_64);
    return _e139;
}

float4 PathBaseMapu1vu3vf3_(inout uint block, inout uint3 indices_, inout float3 weights)
{
    float4 header = (float4)0;
    uint param_65 = (uint)0;
    int2 size_2 = (int2)0;
    uint uvBase = (uint)0;
    uint flags_1 = (uint)0;
    float2 uv = (float2)0;
    uint param_66 = (uint)0;
    uint param_67 = (uint)0;
    uint param_68 = (uint)0;
    float u = (float)0;
    uint param_69 = (uint)0;
    float v = (float)0;
    uint param_70 = (uint)0;
    float2 st = (float2)0;
    float param_71 = (float)0;
    uint param_72 = (uint)0;
    float param_73 = (float)0;
    uint param_74 = (uint)0;
    float2 point_ = (float2)0;
    uint base_1 = (uint)0;
    uint param_75 = (uint)0;
    int2 param_76 = (int2)0;
    int2 param_77 = (int2)0;
    uint param_78 = (uint)0;
    int2 lo = (int2)0;
    float2 t = (float2)0;
    float4 a = (float4)0;
    uint param_79 = (uint)0;
    int2 param_80 = (int2)0;
    int2 param_81 = (int2)0;
    uint param_82 = (uint)0;
    float4 b = (float4)0;
    uint param_83 = (uint)0;
    int2 param_84 = (int2)0;
    int2 param_85 = (int2)0;
    uint param_86 = (uint)0;
    float4 c = (float4)0;
    uint param_87 = (uint)0;
    int2 param_88 = (int2)0;
    int2 param_89 = (int2)0;
    uint param_90 = (uint)0;
    float4 d = (float4)0;
    uint param_91 = (uint)0;
    int2 param_92 = (int2)0;
    int2 param_93 = (int2)0;
    uint param_94 = (uint)0;

    uint _e180 = block;
    param_65 = _e180;
    const float4 _e181 = PathLoadAttributeu1_(param_65);
    header = _e181;
    float4 _e182 = header;
    size_2 = int2(_e182.xy);
    float _e186 = header[2u];
    uvBase = uint(_e186);
    float _e189 = header[3u];
    flags_1 = uint(_e189);
    uint _e191 = uvBase;
    uint _e193 = indices_[0u];
    param_66 = (_e191 + _e193);
    const float4 _e195 = PathLoadAttributeu1_(param_66);
    float _e198 = weights[0u];
    uint _e200 = uvBase;
    uint _e202 = indices_[1u];
    param_67 = (_e200 + _e202);
    const float4 _e204 = PathLoadAttributeu1_(param_67);
    float _e207 = weights[1u];
    uint _e210 = uvBase;
    uint _e212 = indices_[2u];
    param_68 = (_e210 + _e212);
    const float4 _e214 = PathLoadAttributeu1_(param_68);
    float _e217 = weights[2u];
    uv = (((_e195.xy * _e198) + (_e204.xy * _e207)) + (_e214.xy * _e217));
    uint _e220 = block;
    param_69 = (_e220 + 1u);
    const float4 _e222 = PathLoadAttributeu1_(param_69);
    float2 _e224 = uv;
    u = dot(_e222.xyz, float3(_e224.x, _e224.y, 1.0));
    uint _e229 = block;
    param_70 = (_e229 + 2u);
    const float4 _e231 = PathLoadAttributeu1_(param_70);
    float2 _e233 = uv;
    v = dot(_e231.xyz, float3(_e233.x, _e233.y, 1.0));
    uint _e238 = flags_1;
    float _e240 = u;
    param_71 = _e240;
    param_72 = (_e238 & 3u);
    const float _e241 = PathCoordinatef1u1_(param_71, param_72);
    uint _e242 = flags_1;
    float _e246 = v;
    param_73 = _e246;
    param_74 = ((_e242 >> asuint(2u)) & 3u);
    const float _e247 = PathCoordinatef1u1_(param_73, param_74);
    st = float2(_e241, _e247);
    float2 _e249 = st;
    int2 _e250 = size_2;
    point_ = ((_e249 * float2(_e250)) - (0.5).xx);
    uint _e255 = block;
    base_1 = (_e255 + 3u);
    uint _e257 = flags_1;
    if (((_e257 & 16u) == 0u)) {
        float2 _e260 = point_;
        uint _e265 = base_1;
        param_75 = _e265;
        param_76 = int2(floor((_e260 + (0.5).xx)));
        int2 _e266 = size_2;
        param_77 = _e266;
        uint _e267 = flags_1;
        param_78 = _e267;
        const float4 _e268 = PathTexelColoru1vi2vi2u1_(param_75, param_76, param_77, param_78);
        return _e268;
    }
    float2 _e269 = point_;
    lo = int2(floor(_e269));
    float2 _e272 = point_;
    t = frac(_e272);
    uint _e274 = base_1;
    param_79 = _e274;
    int2 _e275 = lo;
    param_80 = _e275;
    int2 _e276 = size_2;
    param_81 = _e276;
    uint _e277 = flags_1;
    param_82 = _e277;
    const float4 _e278 = PathTexelColoru1vi2vi2u1_(param_79, param_80, param_81, param_82);
    a = _e278;
    int2 _e279 = lo;
    uint _e281 = base_1;
    param_83 = _e281;
    param_84 = (_e279 + int2(1, 0));
    int2 _e282 = size_2;
    param_85 = _e282;
    uint _e283 = flags_1;
    param_86 = _e283;
    const float4 _e284 = PathTexelColoru1vi2vi2u1_(param_83, param_84, param_85, param_86);
    b = _e284;
    int2 _e285 = lo;
    uint _e287 = base_1;
    param_87 = _e287;
    param_88 = (_e285 + int2(0, 1));
    int2 _e288 = size_2;
    param_89 = _e288;
    uint _e289 = flags_1;
    param_90 = _e289;
    const float4 _e290 = PathTexelColoru1vi2vi2u1_(param_87, param_88, param_89, param_90);
    c = _e290;
    int2 _e291 = lo;
    uint _e293 = base_1;
    param_91 = _e293;
    param_92 = (_e291 + int2(1, 1));
    int2 _e294 = size_2;
    param_93 = _e294;
    uint _e295 = flags_1;
    param_94 = _e295;
    const float4 _e296 = PathTexelColoru1vi2vi2u1_(param_91, param_92, param_93, param_94);
    d = _e296;
    float4 _e297 = a;
    float4 _e298 = b;
    float _e300 = t[0u];
    float4 _e303 = c;
    float4 _e304 = d;
    float _e306 = t[0u];
    float _e310 = t[1u];
    return lerp(lerp(_e297, _e298, (_e300).xxxx), lerp(_e303, _e304, (_e306).xxxx), (_e310).xxxx);
}

float4 PathVertexColorvu3vf3u1u1_(inout uint3 indices_1, inout float3 weights_1, inout uint colorBase, inout uint block_1)
{
    float4 tint = (float4)0;
    uint param_95 = (uint)0;
    uint param_96 = (uint)0;
    uint param_97 = (uint)0;
    uint param_98 = (uint)0;
    uint3 param_99 = (uint3)0;
    float3 param_100 = (float3)0;

    tint = float4(1.0, 1.0, 1.0, 1.0);
    uint _e142 = colorBase;
    if ((_e142 != 0u)) {
        uint _e144 = colorBase;
        uint _e146 = indices_1[0u];
        param_95 = (_e144 + _e146);
        const float4 _e148 = PathLoadAttributeu1_(param_95);
        float _e150 = weights_1[0u];
        uint _e152 = colorBase;
        uint _e154 = indices_1[1u];
        param_96 = (_e152 + _e154);
        const float4 _e156 = PathLoadAttributeu1_(param_96);
        float _e158 = weights_1[1u];
        uint _e161 = colorBase;
        uint _e163 = indices_1[2u];
        param_97 = (_e161 + _e163);
        const float4 _e165 = PathLoadAttributeu1_(param_97);
        float _e167 = weights_1[2u];
        tint = (((_e148 * _e150) + (_e156 * _e158)) + (_e165 * _e167));
    }
    uint _e172 = dispatch.sampling[3u];
    uint _e175 = block_1;
    if ((((_e172 & 128u) != 0u) && (_e175 != 0u))) {
        uint _e178 = block_1;
        param_98 = _e178;
        uint3 _e179 = indices_1;
        param_99 = _e179;
        float3 _e180 = weights_1;
        param_100 = _e180;
        const float4 _e181 = PathBaseMapu1vu3vf3_(param_98, param_99, param_100);
        float4 _e182 = tint;
        tint = (_e182 * _e181);
    }
    float4 _e184 = tint;
    return _e184;
}

float4 PathEmissionu1vu3vf3_(inout uint extra, inout uint3 ids, inout float3 weights_2)
{
    float4 light_1 = (float4)0;
    uint param_101 = (uint)0;
    uint param_102 = (uint)0;
    uint3 param_103 = (uint3)0;
    float3 param_104 = (float3)0;
    uint param_105 = (uint)0;

    uint _e140 = extra;
    param_101 = (_e140 + 2u);
    const float4 _e142 = PathLoadAttributeu1_(param_101);
    light_1 = _e142;
    float _e144 = light_1[3u];
    if ((_e144 > 0.0)) {
        float _e147 = light_1[3u];
        param_102 = uint(_e147);
        uint3 _e149 = ids;
        param_103 = _e149;
        float3 _e150 = weights_2;
        param_104 = _e150;
        const float4 _e151 = PathBaseMapu1vu3vf3_(param_102, param_103, param_104);
        float4 _e153 = light_1;
        float3 _e155 = (_e153.xyz * _e151.xyz);
        float4 _e156 = light_1;
        light_1 = float4(_e155.x, _e155.y, _e155.z, _e156.w);
    }
    float4 _e162 = light_1;
    float3 _e163 = _e162.xyz;
    uint _e164 = extra;
    param_105 = (_e164 + 1u);
    const float4 _e166 = PathLoadAttributeu1_(param_105);
    return float4(_e163.x, _e163.y, _e163.z, _e166.w);
}

PathMaterial ConstructPathMaterial(float4 arg0, float4 arg1, float4 arg2, float4 arg3, float4 arg4) {
    PathMaterial ret = (PathMaterial)0;
    ret.colorRoughness = arg0;
    ret.specularMetalness = arg1;
    ret.coverageFlagsModel = arg2;
    ret.transmissionIorThin = arg3;
    ret.absorption = arg4;
    return ret;
}

PathMaterial PathLoadMaterialu1_(inout uint index_6)
{
    uint start = (uint)0;
    uint param_106 = (uint)0;
    uint param_107 = (uint)0;
    uint param_108 = (uint)0;
    uint param_109 = (uint)0;
    uint param_110 = (uint)0;

    uint _e140 = asuint(unnamed_2.Load(3*4+0));
    uint _e141 = index_6;
    start = (_e140 + (20u * _e141));
    uint _e144 = start;
    param_106 = _e144;
    const float4 _e145 = PathReadVectoru1_(param_106);
    uint _e146 = start;
    param_107 = (_e146 + 4u);
    const float4 _e148 = PathReadVectoru1_(param_107);
    uint _e149 = start;
    param_108 = (_e149 + 8u);
    const float4 _e151 = PathReadVectoru1_(param_108);
    uint _e152 = start;
    param_109 = (_e152 + 12u);
    const float4 _e154 = PathReadVectoru1_(param_109);
    uint _e155 = start;
    param_110 = (_e155 + 16u);
    const float4 _e157 = PathReadVectoru1_(param_110);
    const PathMaterial pathmaterial = ConstructPathMaterial(_e145, _e148, _e151, _e154, _e157);
    return pathmaterial;
}

PathFace ConstructPathFace(uint4 arg0, uint4 arg1) {
    PathFace ret = (PathFace)0;
    ret.verticesAndMaterial = arg0;
    ret.geometricBits = arg1;
    return ret;
}

PathFace PathLoadFaceu1_(inout uint index_7)
{
    uint start_1 = (uint)0;
    uint param_111 = (uint)0;
    uint param_112 = (uint)0;

    uint _e137 = asuint(unnamed_2.Load(2*4+0));
    uint _e138 = index_7;
    start_1 = (_e137 + (8u * _e138));
    uint _e141 = start_1;
    param_111 = _e141;
    const uint4 _e142 = PathReadWordsu1_(param_111);
    uint _e143 = start_1;
    param_112 = (_e143 + 4u);
    const uint4 _e145 = PathReadWordsu1_(param_112);
    const PathFace pathface = ConstructPathFace(_e142, _e145);
    return pathface;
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

/*
 * The material record contains the first leaf and a variable-length list
 * of scalar weight programs. The layout is identical for BVH and inline DXR.
 */
struct MaterialHit {
    float4x3 geometry;
    float4 camera;
    TraceRay_ ray;
    TraceHit hit;
    uint4 state;
    uint3 vertices;
    uint header;
    uint first;
    uint count;
    bool front;
    float cosine;
    float lowerBound;
    float mass;
    float3 ambient;
};

float3 EvaluateMaterial(MaterialHit context, PathSurface current, float3 view,
                        float3 direction, out float density);

float3 PathDirect(MaterialHit context, inout PathSurface surface_12, inout float3 view_6, inout PathLight light_2, inout float3 absorption_1, inout TraceRay_ shadow, inout uint rng_1)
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
            const bool _e245 = PathIsFinitef1_(param_115);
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
        const float3 _e371 = EvaluateMaterial(context, param_116, param_117, param_118, param_119);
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
    const float4 _e144 = PathReadVectoru1_(param_127);
    uint _e145 = start_2;
    param_128 = (_e145 + 4u);
    const float4 _e147 = PathReadVectoru1_(param_128);
    uint _e148 = start_2;
    param_129 = (_e148 + 8u);
    const float4 _e150 = PathReadVectoru1_(param_129);
    uint _e151 = start_2;
    param_130 = (_e151 + 12u);
    const float4 _e153 = PathReadVectoru1_(param_130);
    const PathLight pathlight = ConstructPathLight(_e144, _e147, _e150, _e153);
    return pathlight;
}

float3 PathAmbient(inout PathView view_7, inout float3 normal_3)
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

// Load the entire horizontal pair with one raw-buffer operation.
float PathEnergyRow(uint first, uint size, float r) {
    float x = saturate(r) * float(size - 1u);
    uint i = min(uint(x), size - 2u);
    uint address = (unnamed_2.Load(0) + 72u + first + i) * 4u;
    float2 taps = asfloat(unnamed_2.Load2(address));
    return lerp(taps.x, taps.y, x - float(i));
}

float PathEnergyPlane(uint first, uint side, float2 uv) {
    float y = saturate(uv.y) * float(side - 1u);
    uint j = min(uint(y), side - 2u);
    uint start = first + side * j;
    return lerp(PathEnergyRow(start, side, uv.x), PathEnergyRow(start+side, side, uv.x), y - float(j));
}

float PathEnergyVolume(uint first, float2 uv, float z) {
    float p = saturate(z) * 15.0;
    uint k = min(uint(p), 14u);
    uint start = first + k * 256u;
    return lerp(PathEnergyPlane(start, 16u, uv), PathEnergyPlane(start+256u, 16u, uv), p - float(k));
}

float3 PathRecovery(float3 mean, float e, float avg) {
    float3 f = saturate(mean);
    return 1.0 + (1.0/max(e,1e-6)-1.0) * (f * avg) / (1.0 - f * (1.0 - avg));
}

void PathPrepareGgx(inout PathSurface s, float mu) {
    uint kind = s.scattering & 3u;
    if (kind == 0u && s.metalness == 0.0) return;
    bool multi = (s.scattering & 4u) == 0u;
    float2 uv = float2(s.roughness, mu);
    if (s.tangentWidth.w > 0) {
        float2 slope = PathAlpha(s);
        uv.x = sqrt(sqrt(slope.x * slope.y));
    }
    float a = (s.ior - 1.0)/(s.ior + 1.0);
    if (kind == 3u) {
        if (multi) {
            float z = sqrt(abs(a));
            float e = PathEnergyVolume(s.front ? 1056u : 9504u, uv, z);
            float avg = PathEnergyPlane(s.front ? 5152u : 13600u, 16u, float2(uv.x,z));
            s.glossScale = PathRecovery(s.color,e,avg);
        }
        return;
    }
    float energy = multi ? PathEnergyPlane(0u,32u,uv) : 1.0;
    float average = multi ? PathEnergyRow(1024u,32u,uv.x) : 1.0;
    if (kind == 1u) {
        s.glossScale = PathRecovery(s.color,energy,average);
        return;
    }
    if ((s.scattering >> 3u) == 65535u) {
        s.edge = float4(s.absorption, 0);
        s.absorption = 0.0;
        if (multi) {
            const float edge = 6.0/7.0;
            const float p5 = edge*edge*edge*edge*edge;
            float3 f82 = PathConductorPower(s, 1.0/7.0);
            float3 correction = (f82-lerp(s.color,1.0,p5)) / (18.0*edge*p5);
            float3 mean = saturate(lerp(s.color,1.0,1.0/21.0) + correction);
            s.glossScale = PathRecovery(mean,energy,average);
        }
        return;
    }
    if (s.metalness > 0.0) {
        float3 c = saturate(s.color);
        if (kind == 2u) {
            const float g = 6.0 / 7.0;
            const float w = g*g*g*g*g;
            s.edge.xyz = lerp(c,1.0,w) * (7.0/(g*w)) * (1.0-saturate(s.specular));
        }
        float3 gain = PathRecovery(c + (1.0-c)/21.0 - s.edge.xyz/126.0,energy,average);
        s.glossScale = kind == 0u ? lerp(1.0,gain,s.metalness) : gain;
    }
    if (kind != 2u) return;
    float power = a * a * (float(s.scattering >> 3u) / 32767.0);
    s.specular = saturate(s.specular * power);
    if (power <= 0.0 || s.metalness >= 1.0) return;
    float f0 = min(power,0.99);
    float root = sqrt(f0);
    float eta = (1.0+root)/(1.0-root);
    s.edge.w = eta;
    float mean = (eta-1.0)/(4.08567+1.00071*eta);
    float blend = saturate((mean-f0)/(1.0-f0));
    s.dielectric.xyz = PathRecovery(lerp(s.specular,1.0,blend), energy, average);
    float factor = PathEnergyVolume(5408u,uv,sqrt(root));
    float3 rho = lerp(s.specular,1.0,factor) * energy * s.dielectric.xyz;
    s.dielectric.w = saturate(1.0-max(rho.x,max(rho.y,rho.z)));
}

// The packed triangle attributes share the path vertex address space.
float4 LoadNormalRow(uint address) {
    return PathLoadAttributeu1_(address);
}

float4 PathAnisotropy(uint extra, uint3 ids, float3 weights, float3 normal) {
    uint address = uint(LoadNormalRow(extra + 3).w);
    if (!address) {
        return 0;
    }
    float4 record = LoadNormalRow(address);
    float width = record.y;
    float rotation = record.z;
    uint image = uint(record.w);
    if (image) {
        float4 color = PathBaseMapu1vu3vf3_(image, ids, weights);
        float2 xy = 2 * color.rg - 1;
        if (dot(xy, xy) > 0) {
            rotation += atan2(xy.y, xy.x);
        }
        width *= saturate(color.b);
    }
    uint3 rows = uint(record.x) + ids;
    float3 axis = weights.x * LoadNormalRow(rows.x).xyz +
                  weights.y * LoadNormalRow(rows.y).xyz +
                  weights.z * LoadNormalRow(rows.z).xyz;
    axis -= normal * dot(axis, normal);
    if (dot(axis, axis) <= 1e-20) {
        float3 pole = abs(normal.z) < 0.99 ? float3(0,0,1) : float3(1,0,0);
        axis = cross(pole, normal);
    }
    axis = normalize(axis);
    float s, c;
    sincos(rotation, s, c);
    return float4(axis * c + cross(normal, axis) * s, width);
}

float3 PathMappedNormal(uint extra, uint3 ids, float3 bary, float3 normal, bool front) {
    float4 maps = LoadNormalRow(extra);
    float4 frame = LoadNormalRow(extra + 1u);
    uint image = uint(maps.x);
    float4 encoded = PathBaseMapu1vu3vf3_(image, ids, bary);
    float3 mapped = encoded.rgb * 2.0 - 1.0;
    float side = front ? 1.0 : -1.0;
    if (frame.z == 1.0) {
        float3 object = mapped.x * LoadNormalRow(extra + 3u).xyz +
                        mapped.y * LoadNormalRow(extra + 4u).xyz +
                        mapped.z * LoadNormalRow(extra + 5u).xyz;
        return dot(object, object) > 0.0 ? normalize(object) * side : normal;
    }

    // Reconstruct tangents only for meshes without authored directions.
    float4 tangent = 0.0;
    uint base = uint(frame.x);
    if (base != 0u && frame.z != 3.0) {
        tangent = LoadNormalRow(base + ids.x) * bary.x + LoadNormalRow(base + ids.y) * bary.y +
                  LoadNormalRow(base + ids.z) * bary.z;
    }
    float orientation = frame.z == 2.0 ? side : 1.0;
    float3 axis = normal * orientation;
    if (dot(tangent.xyz, tangent.xyz) < 1e-12 || tangent.w == 0.0) {
        uint uv = uint(LoadNormalRow(image).z);
        uint start = uint(frame.y);
        float2 coord = LoadNormalRow(uv + ids.x).xy;
        float2 u = LoadNormalRow(uv + ids.y).xy - coord;
        float2 v = LoadNormalRow(uv + ids.z).xy - coord;
        float3 p = LoadNormalRow(start + ids.x).xyz;
        float3 a = LoadNormalRow(start + ids.y).xyz - p;
        float3 b = LoadNormalRow(start + ids.z).xyz - p;
        if (frame.z == 3.0) {
            float2 slope = (encoded.xy * 65280.0 + encoded.zw * 255.0 - 32768.0) * maps.w;
            float3 rx = cross(b, normal);
            float3 ry = cross(normal, a);
            float area = dot(a, rx);
            if (abs(area) <= 1e-20) return normal;
            float3 change = dot(slope, u) * rx + dot(slope, v) * ry;
            float3 tilted = normalize(normal - change * (side / area));
            return normalize(lerp(normal, tilted, maps.z));
        }
        float det = u.x * v.y - v.x * u.y;
        if (abs(det) <= 1e-12) return normal;
        tangent.xyz = (v.y * a - u.y * b) / det;
        float3 second = (u.x * b - v.x * a) / det;
        tangent.w = dot(cross(axis, tangent.xyz), second) < 0.0 ? -1.0 : 1.0;
    }
    float3 projected = tangent.xyz - axis * dot(axis, tangent.xyz);
    if (dot(projected, projected) <= 0.0) return normal;
    float3 t = normalize(projected);
    float3 b = sign(tangent.w) * cross(axis, t);
    if (frame.z == 2.0) mapped.z = lerp(1.0, mapped.z, saturate(maps.z));
    float3 result = t * (mapped.x * maps.z) + b * (mapped.y * maps.w) + axis * mapped.z;
    return dot(result, result) > 0.0 ? normalize(result) * orientation : normal;
}

float3 PathBarycentric(inout TraceHit hit)
{
    float _e133 = hit.u;
    float _e136 = hit.v;
    float _e139 = hit.u;
    float _e141 = hit.v;
    return float3(((1.0 - _e133) - _e136), _e139, _e141);
}

PathSurface ConstructPathSurface(float3 arg0, float3 arg1, float3 arg2, float3 arg3, float3 arg4, float arg5, float arg6, uint arg7, float3 arg8, float arg9, float arg10, bool arg11, bool tinted, bool arg12, float3 arg13, float4 arg14, float4 relief, uint flags) {
    PathSurface ret = (PathSurface)0;
    ret.position = arg0;
    ret.normal = arg1;
    ret.geometric = arg2;
    ret.color = arg3;
    ret.specular = arg4;
    ret.roughness = arg5;
    ret.metalness = arg6;
    ret.model = arg7;
    ret.absorption = arg8;
    ret.transmission = arg9;
    ret.ior = arg10;
    ret.thinWalled = arg11;
    ret.tintInterface = tinted;
    ret.front = arg12;
    ret.glossScale = arg13;
    ret.emission = arg14;
    ret.tangentWidth = 0;
    ret.relief = relief;
    ret.scattering = flags >> 5u;
    ret.edge = float4(0,0,0,1);
    ret.dielectric = 1.0;
    return ret;
}

/**
 * @brief Compute a dielectric or facing factor from the orientation of this hit.
 */
float PathViewFactor(float law, float c, bool outside) {
    if (law < 0.0f) {
        float power = -1.0f - law;
        return power > 0.0f ? 1.0f - pow(c, power) : 0.0f;
    }
    float eta = outside ? law : rcp(law);
    float transmitted = eta * eta - 1.0f + c * c;
    if (transmitted <= 0.0f) {
        return 1.0f;
    }
    float2 incident = float2(c, c * eta * eta);
    float t = sqrt(transmitted);
    float2 result = (incident - t) / (incident + t);
    return dot(result, result) * 0.5f;
}

/**
 * @brief Read executable material records from the scene buffer.
 * @param cursor First row of the shader program.
 * @param count Number of instructions for the selected socket.
 * @param range Length of the current propagation segment.
 * @param cosine Absolute incident cosine.
 * @param exterior Whether the ray is on the front face.
 * @param rayState Packed Light Path masks and accepted event depths.
 * @return RGB or scalar material input.
 */
float3 PathChannelProgram(uint cursor, uint count, float range, float cosine, bool exterior, uint4 rayState, float4 camera, float4x3 geometry,
                          uint3 vertices, float3 bary) {
    float bank[16];
    float value = 0;
    [loop]
    for (uint n = 0; n < min(count, 512u); n++) {
        float4 ins = PathLoadAttributeu1_(cursor);
        cursor++;
        uint control = (uint)ins.x;
        float p = ins.y;
        float q = ins.z;
        float r = ins.w;
        if (control & 64u) p = bank[(uint)ins.y];
        if (control & 128u) q = bank[(uint)ins.z];
        if (control & 256u) r = bank[(uint)ins.w];
        uint code = control & 63u;
        switch (code) {
        case 1:
        case 2:
        case 3:
            value = p;
            if (range < kPathRayLimit) {
                float rr = range * range;
                if (code == 2u) value *= range;
                if (code == 3u) value *= rr;
                if (q > 0.0f) value *= rr / (rr + q);
            }
            break;
        case 4: value = p + q; break;
        case 5: value = p - q; break;
        case 6: value = p * q; break;
        case 7: value = q ? p / q : 0.0f; break;
        case 8: value = min(p,q); break;
        case 9: value = max(p,q); break;
        case 10: value = abs(p); break;
        case 11: value = sqrt(max(p,0.0f)); break;
        case 12: value = p < q ? 1.0f : 0.0f; break;
        case 13: value = p > q ? 1.0f : 0.0f; break;
        case 51: value = PathViewFactor(p, q, exterior); break;
        case 14: value = PathViewFactor(p, cosine, exterior); break;
        case 15: value = p * q + r; break;
        case 16: {
            if (q == 0.0f) value = 1.0f;
            else if (p == 0.0f || (p < 0.0f && q != trunc(q))) value = 0.0f;
            else {
                float magnitude = pow(abs(p), q);
                value = p < 0 && fmod(q, 2.0f) != 0.0f ? -magnitude : magnitude;
            }
            break;
        }
        case 17: value = p > 0 && q > 0 && q != 1 ? log(p) / log(q) : 0.0f; break;
        case 18: value = p > 0 ? rsqrt(p) : 0.0f; break;
        case 19: value = exp(p); break;
        case 20: value = sign(p); break;
        case 21: value = p == q || abs(p - q) <= max(r, 1.192092896e-7f) ? 1.0f : 0.0f; break;
        case 22:
        case 23: {
            float d = r - abs(p - q);
            float factor = d > 0.0f ? d / r : 0.0f;
            float offset = d * factor * factor / 6.0f;
            value = code == 22u ? min(p, q) - offset : max(p, q) + offset;
            break;
        }
        case 24: value = floor(p + 0.5f); break;
        case 25: value = floor(p); break;
        case 26: value = ceil(p); break;
        case 27: value = trunc(p); break;
        case 28: value = frac(p); break;
        case 29: value = q == 0 ? 0.0f : fmod(p, q); break;
        case 30: value = q == 0 ? 0.0f : p - q * floor(p / q); break;
        case 31: value = q == r ? r : p - floor((p - r) / (q - r)) * (q - r); break;
        case 32: value = q == 0 ? 0.0f : q * floor(p / q); break;
        case 33: {
            float period = 2.0f * q;
            value = q == 0.0f ? 0.0f : abs(frac((p - q) / period) * period - q);
            break;
        }
        case 34: value = sin(p); break;
        case 35: value = cos(p); break;
        case 36: value = tan(p); break;
        case 37: value = asin(clamp(p, -1.0f, 1.0f)); break;
        case 38: value = acos(clamp(p, -1.0f, 1.0f)); break;
        case 39: value = atan(p); break;
        case 40: value = p == 0 && q == 0 ? 0.0f : atan2(p, q); break;
        case 41: value = sinh(p); break;
        case 42: value = cosh(p); break;
        case 43: value = tanh(p); break;
        case 44: value = radians(p); break;
        case 45: value = degrees(p); break;
        case 46: return float3(p, q, r);
        case 50: {
            uint inputIndex = uint(p);
            if (inputIndex < 12u) {
                value = geometry[inputIndex / 3u][inputIndex % 3u];
            } else if (inputIndex == 12u) {
                value = float(!exterior);
            } else if (inputIndex < 15u) {
                value = bary[inputIndex - 13u];
            } else if (inputIndex == 15u) {
                value = 0;
                if (q == 0) break;
                uint3 corners = vertices + (uint)r;
                float3 a = PathLoadAttributeu1_(corners.x).xyz;
                float3 ab = PathLoadAttributeu1_(corners.y).xyz - a;
                float3 ac = PathLoadAttributeu1_(corners.z).xyz - a;
                float3 area = cross(ab,ac);
                float3 distances = bary*bary / max(float3(dot(ac-ab,ac-ab),dot(ac,ac),dot(ab,ab)),1e-30);
                value = 2 * sqrt(dot(area,area)*min(min(distances.x,distances.y),distances.z));
                if (q == 2) {
                    float3 n = geometry[2];
                    float3 seed = all(n == n.xxx) ? float3(-1,1,1) : float3(1,1,1);
                    float3 u = normalize(cross(seed,n));
                    float2 slopes = float2(dot(u,geometry[3]),dot(cross(n,u),geometry[3]));
                    float2 projected = sqrt(saturate(1 - slopes*slopes));
                    value /= max(0.5 * camera.w * (projected.x + projected.y),1.e-30);
                }
            } else {
                uint3 locations = vertices + (uint)q;
                float4 first = PathLoadAttributeu1_(locations.x);
                value = first.w;
                if (inputIndex != 20u) {
                    float4 second = PathLoadAttributeu1_(locations.y);
                    float4 thirdVertex = PathLoadAttributeu1_(locations.z);
                    float4 interpolated = bary.x * first + bary.y * second + bary.z * thirdVertex;
                    value = interpolated.w;
                    if (inputIndex >= 21u) {
                        value = interpolated[inputIndex - 21u];
                    } else if (inputIndex < 19u) {
                        float3 binormal = cross(interpolated.xyz, geometry[1]);
                        float3 tangent = dot(binormal,binormal) > 0.0 ?
                            cross(geometry[1],normalize(binormal)) : 0.0;
                        value = tangent[inputIndex - 16u];
                    }
                }
            }
            break;
        }
        case 49: {
            float radius = length(camera.xyz);
            uint selectAxis = min(uint(p), 2u);
            value = p < 3.0 ? camera[selectAxis] / max(radius, 1e-30f)
                            : (p == 3.0 ? camera.z : radius);
            break;
        }
        case 48: {
            uint image = uint(p);
            value = PathBaseMapu1vu3vf3_(image, vertices, bary).r;
            break;
        }
        case 47: {
            uint pin = uint(p);
            if (pin < 8u) value = float((rayState.x >> pin) & 1u);
            else if (pin == 8u) value = range;
            else if (pin == 9u) value = float(rayState.y + rayState.z + rayState.w +
                                               uint((rayState.x & 258u) != 0u));
            else if (pin == 10u) value = float(rayState.y);
            else if (pin == 11u) value = float(rayState.z);
            else if (pin == 12u) value = float(rayState.x >> 9u);
            else if (pin == 13u) value = float(rayState.w);
            else value = 0.0f;
            break;
        }
        default: return 0;
        }
        if (control & 512u) value = saturate(value);
        bank[control >> 10u] = value;
    }
    return value.xxx;
}

/**
 * @brief Evaluate the optional ray-dependent controls in the scene attribute buffer.
 * @param offset First of three material rows.
 * @param normal World-space shading normal.
 * @param direction Unit direction toward the previous path vertex.
 * @param outside True on the outward facing side.
 * @param travel Incoming segment length for this material sample.
 * @param rayState Path state for the incoming segment.
 * @return Linear tint or one when disconnected.
 */
float3 PathRayChannel(uint offset, float3 normal, float3 direction, bool outside, float travel, uint4 rayState, float4 camera, float4x3 geometry, uint3 indices, float3 weights) {
    uint index = offset;
    float4 param = PathLoadAttributeu1_(index);
    if (param.w == 0.0f) {
        return 1.0f;
    }
    index = offset + 1u;
    float4 low = PathLoadAttributeu1_(index);
    index = offset + 2u;
    float3 high = PathLoadAttributeu1_(index).rgb;
    if (param.w == -0.5f || param.w == -0.25f) {
        float value = param.z;
        if (param.w == -0.25f) {
            float3 tint = PathChannelProgram(offset + uint(param.x), uint(param.y), travel,
                                      abs(dot(normal, direction)), outside, rayState, camera, geometry, indices, weights);
            if (low.w == 0.0f) return tint;
            value = tint.r;
        } else if (travel < kPathRayLimit) {
            float radius2 = travel * travel;
            if (param.x == 1.0f) {
                value *= travel;
            } else if (param.x == 2.0f) {
                value *= radius2;
            }
            if (param.y > 0.0f) {
                value *= radius2 / (param.y + radius2);
            }
        }
        if (low.w == 0.0f) {
            return value.xxx;
        }
        return lerp(low.rgb, high, low.w > 0.0f ? saturate(value) : value);
    }
    float3 axis = low.w != 0.0f ? param.xyz : normal;
    float c = abs(dot(axis, direction));
    return lerp(low.rgb, high, PathViewFactor(param.w, c, outside));
}

PathSurface ReadMaterialLeaf(MaterialHit context, uint record)
{
    TraceRay_ ray = context.ray;
    TraceHit hit_1 = context.hit;
    uint4 rayState = context.state;
    PathFace face = (PathFace)0;
    uint param_156 = (uint)0;
    PathMaterial material = (PathMaterial)0;
    uint param_157 = (uint)0;
    uint3 indices_2 = (uint3)0;
    float3 weights_4 = (float3)0;
    TraceHit param_158 = (TraceHit)0;
    float3 geometric = (float3)0;
    bool front_1 = (bool)0;
    float3 local_18 = (float3)0;
    float3 normal_5 = (float3)0;
    float3 interpolated = (float3)0;
    uint param_159 = (uint)0;
    uint param_160 = (uint)0;
    uint param_161 = (uint)0;
    float norm2_2 = (float)0;
    float param_162 = (float)0;
    float3 candidate = (float3)0;
    float3 local_19 = (float3)0;
    float4 emission = (float4)0;
    float4 relief = float4(0, 0, 0, -1);
    uint extra_2 = (uint)0;
    float4 maps_1 = (float4)0;
    uint param_163 = (uint)0;
    uint param_169 = (uint)0;
    uint3 param_170 = (uint3)0;
    float3 param_171 = (float3)0;
    uint param_172 = (uint)0;
    uint3 param_173 = (uint3)0;
    float3 param_174 = (float3)0;
    uint3 param_175 = (uint3)0;
    float3 param_176 = (float3)0;
    uint param_177 = (uint)0;
    uint param_178 = (uint)0;
    bool phi_2083_ = (bool)0;
    bool phi_2111_ = (bool)0;

    uint _e172 = hit_1.primitiveIndex;
    param_156 = _e172;
    const PathFace _e173 = PathLoadFaceu1_(param_156);
    face = _e173;
    param_157 = record;
    const PathMaterial _e177 = PathLoadMaterialu1_(param_157);
    material = _e177;
    uint4 _e179 = face.verticesAndMaterial;
    indices_2 = _e179.xyz;
    TraceHit _e181 = hit_1;
    param_158 = _e181;
    const float3 _e182 = PathBarycentric(param_158);
    weights_4 = _e182;
    uint4 _e184 = face.geometricBits;
    geometric = asfloat(_e184).xyz;
    float4 _e188 = ray.direction;
    float3 _e190 = geometric;
    front_1 = (dot(_e188.xyz, _e190) < 0.0);
    bool _e193 = front_1;
    if (_e193) {
        float3 _e194 = geometric;
        local_18 = _e194;
    } else {
        float3 _e195 = geometric;
        local_18 = -(_e195);
    }
    float3 _e197 = local_18;
    geometric = _e197;
    float3 _e198 = geometric;
    normal_5 = _e198;
    float _e201 = material.coverageFlagsModel[2u];
    if (((uint(_e201) & 4u) == 0u)) {
        uint _e206 = indices_2[0u];
        param_159 = _e206;
        const float4 _e207 = PathLoadAttributeu1_(param_159);
        float _e210 = weights_4[0u];
        uint _e213 = indices_2[1u];
        param_160 = _e213;
        const float4 _e214 = PathLoadAttributeu1_(param_160);
        float _e217 = weights_4[1u];
        uint _e221 = indices_2[2u];
        param_161 = _e221;
        const float4 _e222 = PathLoadAttributeu1_(param_161);
        float _e225 = weights_4[2u];
        interpolated = (((_e207.xyz * _e210) + (_e214.xyz * _e217)) + (_e222.xyz * _e225));
        float3 _e228 = interpolated;
        float3 _e229 = interpolated;
        norm2_2 = dot(_e228, _e229);
        float _e231 = norm2_2;
        bool _e232 = (_e231 > 0.0);
        phi_2083_ = _e232;
        if (_e232) {
            float _e233 = norm2_2;
            param_162 = _e233;
            const bool _e234 = PathIsFinitef1_(param_162);
            phi_2083_ = _e234;
        }
        bool _e236 = phi_2083_;
        if (_e236) {
            bool _e237 = front_1;
            if (_e237) {
                float3 _e238 = interpolated;
                local_19 = _e238;
            } else {
                float3 _e239 = interpolated;
                local_19 = -(_e239);
            }
            float3 _e241 = local_19;
            float _e242 = norm2_2;
            candidate = (_e241 * rsqrt(_e242));
            float3 _e245 = candidate;
            float3 _e246 = geometric;
            bool _e248 = (dot(_e245, _e246) > 0.0);
            phi_2111_ = _e248;
            if (_e248) {
                float3 _e249 = candidate;
                float4 _e251 = ray.direction;
                phi_2111_ = (dot(_e249, _e251.xyz) < 0.0);
            }
            bool _e256 = phi_2111_;
            if (_e256) {
                float3 _e257 = candidate;
                normal_5 = _e257;
            }
        }
    }
    emission = float4(0.0, 0.0, 0.0, 0.0);
    float4x3 initialFrame = float4x3(ray.origin.xyz + hit_1.distance_ * ray.direction.xyz,
                                        normal_5, geometric, -ray.direction.xyz);
    float _e260 = material.absorption[3u];
    extra_2 = uint(_e260);
    uint _e264 = dispatch.sampling[3u];
    uint _e267 = extra_2;
    if ((((_e264 & 128u) != 0u) && (_e267 != 0u))) {
        uint _e270 = extra_2;
        param_163 = _e270;
        const float4 _e271 = PathLoadAttributeu1_(param_163);
        maps_1 = _e271;
        float _e273 = maps_1[0u];
        if ((_e273 != 0.0)) {
            float3 original = normal_5;
            normal_5 = PathMappedNormal(extra_2, indices_2, weights_4, original, front_1);
            if (!(dot(normal_5, geometric) > 0 && dot(normal_5, ray.direction.xyz) < 0)) {
                normal_5 = geometric;
            }
            float cosine = dot(original, normal_5);
            if (LoadNormalRow(extra_2 + 1u).z >= 2.0 && cosine < 1.0) {
                relief = float4(original, saturate((1.0 / max(cosine * cosine, 1e-20) - 1.0) * 0.125));
            }
        }
        float2 gains = 1.0;
        float _e296 = maps_1[1u];
        if (_e296 < 0.0) {
            uint packedMap = uint(-_e296);
            gains = PathBaseMapu1vu3vf3_(packedMap, indices_2, weights_4).gb;
        } else if (_e296 > 0.0) {
            float _e299 = maps_1[1u];
            param_169 = uint(_e299);
            uint3 _e301 = indices_2;
            param_170 = _e301;
            float3 _e302 = weights_4;
            param_171 = _e302;
            const float4 _e303 = PathBaseMapu1vu3vf3_(param_169, param_170, param_171);
            float4 _e306 = material.specularMetalness;
            float3 _e308 = (_e306.xyz * _e303.x);
            float4 _e310 = material.specularMetalness;
            material.specularMetalness = float4(_e308.x, _e308.y, _e308.z, _e310.w);
        }
        uint _e316 = extra_2;
        param_172 = _e316;
        uint3 _e317 = indices_2;
        param_173 = _e317;
        float3 _e318 = weights_4;
        param_174 = _e318;
        const float4 _e319 = PathEmissionu1vu3vf3_(param_172, param_173, param_174);
        emission = _e319;
        if ((uint(material.coverageFlagsModel.z) & 16u) != 0u) {
            float3 viewDir = -ray.direction.xyz;
            float raySpan = max(hit_1.distance_ - ray.origin.w, 0.0f);
            material.colorRoughness.rgb *= PathRayChannel(extra_2 + 6u, normal_5, viewDir, front_1, raySpan, rayState, context.camera, initialFrame, indices_2, weights_4);
            emission.rgb *= PathRayChannel(extra_2 + 9u, normal_5, viewDir, front_1, raySpan, rayState, context.camera, initialFrame, indices_2, weights_4);
            gains.x *= PathRayChannel(extra_2 + 12u, normal_5, viewDir, front_1, raySpan, rayState, context.camera, initialFrame, indices_2, weights_4).x;
            gains.y *= PathRayChannel(extra_2 + 15u, normal_5, viewDir, front_1, raySpan, rayState, context.camera, initialFrame, indices_2, weights_4).x;
        }
        float model = material.coverageFlagsModel.w;
        material.colorRoughness.w = clamp(material.colorRoughness.w * gains.x, model >= 6 ? 0.0f : 0.015f, 1.0f);
        if (model == 6 || model == 7) {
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
    float4 _e321 = ray.origin;
    float _e324 = hit_1.distance_;
    float4 _e326 = ray.direction;
    float3 _e330 = normal_5;
    float3 _e331 = geometric;
    float4 _e333 = material.colorRoughness;
    float _e337 = material.transmissionIorThin[3u];
    uint3 _e339 = indices_2;
    param_175 = _e339;
    float3 _e340 = weights_4;
    param_176 = _e340;
    uint _e343 = face.geometricBits[3u];
    param_177 = _e343;
    param_178 = uint(_e337);
    const float4 _e344 = PathVertexColorvu3vf3u1u1_(param_175, param_176, param_177, param_178);
    float4 _e350 = material.specularMetalness;
    float _e354 = material.colorRoughness[3u];
    float _e357 = material.specularMetalness[3u];
    float _e360 = material.coverageFlagsModel[3u];
    float4 _e363 = material.absorption;
    float _e367 = material.transmissionIorThin[0u];
    float _e370 = material.transmissionIorThin[1u];
    float _e373 = material.transmissionIorThin[2u];
    bool _e375 = front_1;
    float4 _e376 = emission;
    PathSurface pathsurface = ConstructPathSurface((_e321.xyz + (_e326.xyz * _e324)), _e330, _e331, max((_e333.xyz * _e344.xyz), (0.0).xxx), _e350.xyz, _e354, _e357, uint(_e360), _e363.xyz, _e367, _e370, (_e373 > 0.0), (_e373 < 0.0), _e375, float3(1.0, 1.0, 1.0), _e376, relief, uint(material.coverageFlagsModel.z));
    if ((_e264 & 128u) != 0 && extra_2 != 0u) {
        pathsurface.tangentWidth = PathAnisotropy(extra_2, indices_2, weights_4, normal_5);
    }
    return pathsurface;
}

/*
 * Read the code from immutable storage and apply Mix Shader clamping
 * at the instruction selected by the graph compiler.
 */
float MaterialWeight(MaterialHit context, uint leaf) {
    uint address = context.header + 6u + leaf;
    float4 code = PathLoadAttributeu1_(address);
    if (code.z == 0.0) return code.x;
    float segment = max(context.hit.distance_ - context.ray.origin.w, 0.0);
    float3 bary = PathBarycentric(context.hit);
    return PathChannelProgram(context.header + uint(code.y), uint(code.z), segment,
                              context.cosine, context.front, context.state, context.camera, context.geometry,
                              context.vertices, bary).x;
}

float MaterialMass(PathSurface leaf) {
    float mean = (leaf.color.x + leaf.color.y + leaf.color.z) / 3.0;
    return (leaf.scattering & 3u) == 2u ? max(0.05, mean) : mean;
}

void PrepareMaterialLobe(MaterialHit context, inout PathSurface leaf) {
    if (leaf.model != 2u) return;
    PathPrepareGgx(leaf, -dot(leaf.normal, context.ray.direction.xyz));
    if (context.lowerBound > 0.0) {
        leaf.roughness = max(leaf.roughness, context.lowerBound);
        if (leaf.transmission == 0.0 && leaf.absorption.x > 0.0) {
            leaf.absorption.y = max(leaf.absorption.y, context.lowerBound);
        }
    }
}

float3 MaterialAmbient(PathSurface leaf, PathView view) {
    float3 axis = leaf.model == 5u ? -leaf.normal : leaf.normal;
    float3 irradiance = PathAmbient(view, axis);
    return leaf.color * irradiance * ((1.0 - leaf.metalness) * (1.0 - leaf.transmission) / 3.1415927);
}

PathSurface ReadMaterialHit(TraceRay_ ray, TraceHit hit, uint4 rayState, PathView view,
                            float minimumPdf, bool lightOnly, float footprint, out MaterialHit context) {
    context = (MaterialHit)0;
    context.ray = ray;
    context.hit = hit;
    context.state = rayState;
    float3 delta = ray.origin.xyz - view.eyeNear.xyz + hit.distance_ * ray.direction.xyz;
    context.camera = float4(dot(delta, view.rightOrtho.xyz), dot(delta, view.up.xyz),
                            dot(delta, view.forwardFar.xyz),footprint);
    PathFace face = PathLoadFaceu1_(hit.primitiveIndex);
    context.vertices = face.verticesAndMaterial.xyz;
    uint root = face.verticesAndMaterial.w;
    if (minimumPdf < view.gradient[0].w) {
        context.lowerBound = sqrt(0.5 * sqrt(1.0 - minimumPdf / view.gradient[0].w));
    }
    PathSurface result = ReadMaterialLeaf(context, root);
    if (result.model != 4u) {
        if (!lightOnly) {
            PrepareMaterialLobe(context, result);
            context.ambient = MaterialAmbient(result, view);
        }
        return result;
    }
    PathMaterial data = PathLoadMaterialu1_(root);
    context.header = uint(data.absorption.w);
    uint address = context.header + 3u;
    float4 list = PathLoadAttributeu1_(address);
    context.first = uint(list.x);
    context.count = uint(list.y);
    context.front = result.front;
    context.geometry = float4x3(result.position, result.normal, result.geometric, -ray.direction.xyz);
    context.cosine = abs(dot(result.normal, ray.direction.xyz));
    result.emission.rgb = 0;
    result.color = 0;
    [loop]
    for (uint i = 0; i < context.count; ++i) {
        float gain = MaterialWeight(context, i);
        if (!(gain > 0.0)) continue;
        PathSurface leaf = ReadMaterialLeaf(context, context.first + i);
        result.emission.rgb += gain * leaf.emission.rgb;
        if (!lightOnly) {
            result.color += gain * leaf.color;
            context.ambient += gain * MaterialAmbient(leaf, view);
            context.mass += gain * MaterialMass(leaf);
        }
    }
    return result;
}

/*
 * Evaluate every lobe for the same direction. Use the normalized
 * proposal weights for MIS and the original graph weights for energy.
 */
float3 EvaluateMaterial(MaterialHit context, PathSurface current, float3 view,
                        float3 direction, out float density) {
    density = 0;
    if (context.count == 0u) return PathEvaluate(current, view, direction, density);
    float3 sum = 0;
    if (!(context.mass > 0.0)) return sum;
    [loop]
    for (uint i = 0; i < context.count; ++i) {
        float gain = MaterialWeight(context, i);
        if (!(gain > 0.0)) continue;
        PathSurface leaf = ReadMaterialLeaf(context, context.first + i);
        float probability = gain * MaterialMass(leaf) / context.mass;
        PrepareMaterialLobe(context, leaf);
        float pdf = 0.0;
        sum += gain * PathEvaluate(leaf, view, direction, pdf);
        density += probability * pdf;
    }
    return sum;
}

float SampleMaterial(MaterialHit context, inout PathSurface surface, inout float selector) {
    if (context.count == 0u) return 1.0;
    float position = selector * context.mass;
    float correction = 0.0;
    [loop]
    for (uint i = 0; i < context.count; ++i) {
        float gain = MaterialWeight(context, i);
        if (!(gain > 0.0)) continue;
        PathSurface leaf = ReadMaterialLeaf(context, context.first + i);
        float mass = gain * MaterialMass(leaf);
        if (!(mass > 0)) continue;
        surface = leaf;
        correction = gain * context.mass / mass;
        selector = min(position / mass, 0.99999994);
        if (position < mass) break;
        position -= mass;
    }
    PrepareMaterialLobe(context, surface);
    return correction;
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
    /*
     * A uniform environment carries linear RGB in the view record.
     */
    if (metadata.w == 3.0f) {
        return metadata.xyz;
    }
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
#if defined(NXR_RENDER_INLINE_DXR)
    /*
     * BLAS triangles retain submission order. Any-hit coverage is resolved by the
     * enclosing path loop so each inline query returns the nearest geometric hit.
     */
    TraceHit hit = (TraceHit)0;
    hit.distance_ = ray_3.direction.w;
    hit.primitiveIndex = 0xffffffffu;
    if (size_3 != 0 && ray_3.origin.w < ray_3.direction.w) {
        RayDesc ray;
        ray.Origin = ray_3.origin.xyz;
        ray.Direction = ray_3.direction.xyz;
        ray.TMin = ray_3.origin.w;
        ray.TMax = ray_3.direction.w;
        RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
        query.TraceRayInline(sceneHierarchy, RAY_FLAG_NONE, 0xff, ray);
        while (query.Proceed()) {
            /*
             * Only opaque triangles are present. Traversal commits hits internally.
             */
        }
        if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT) {
            if (query.CommittedRayT() >= ray.TMax) {
                return hit;
            }
            float2 uv = query.CommittedTriangleBarycentrics();
            hit.distance_ = query.CommittedRayT();
            hit.u = uv.x;
            hit.v = uv.y;
            hit.primitiveIndex = query.CommittedPrimitiveIndex();
        }
    }
    return hit;
#else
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
#endif
}

TraceHit ConstructTraceHit(float arg0, float arg1, float arg2, uint arg3) {
    TraceHit ret = (TraceHit)0;
    ret.distance_ = arg0;
    ret.u = arg1;
    ret.v = arg2;
    ret.primitiveIndex = arg3;
    return ret;
}

TraceHit PathIntersectstructTraceRayvf4vf41u1_(inout TraceRay_ ray_4, inout uint rng_2, inout uint rayFlags)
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
            const PathFace _e171 = PathLoadFaceu1_(param_215);
            face_3 = _e171;
            uint _e174 = face_3.verticesAndMaterial[3u];
            param_216 = _e174;
            const PathMaterial _e175 = PathLoadMaterialu1_(param_216);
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
                const float4 _e229 = PathVertexColorvu3vf3u1u1_(param_218, param_219, param_220, param_221);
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
                rayFlags += 512u;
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

/*
 * Load an emitter relative to the scatter point before interpolation.
 */
float3 PathLampPoint(uint address, float3 origin) {
    return PathLoadAttributeu1_(address).xyz - origin;
}

/*
 * XYZ contains planar barycentrics and W converts the emitter selection
 * density to a density per steradian. Zero W uses the area Jacobian.
 */
float4 PathLampProjection(float3 a, float3 b, float3 c, float2 random, bool sampleLight) {
    float3 ab = b-a, ac = c-a, bc = c-b;
    float3 plane = cross(ab,ac);
    float extent = max(dot(ab,ab), max(dot(ac,ac),dot(bc,bc))) * dot(plane,plane);
    float h = dot(plane,a);
    float2 uv = random - 0.5 * min(random.x,random.y);
    float4 planar = float4(1-uv.x-uv.y,uv,0);
    if (!(h*h < extent && h*h > 1e-14*extent)) return planar;
    float3 x = normalize(a), y = normalize(b), z = normalize(c);
    float volume = abs(dot(x,cross(y,z)));
    if (volume <= 1e-7) return planar;
    float omega = 2*atan2(volume, 1+dot(x,y)+dot(y,z)+dot(x,z));
    if (omega <= 1e-5) return planar;
    float density = 0.5*length(plane)/omega;
    if (!sampleLight) return float4(0,0,0,density);

    /*
     * Split the spherical triangle by area and then sample cosine along
     * the remaining arc. Convert the direction to three planar weights.
     */
    float3 axis = z-x*dot(z,x);
    float sine, cosine;
    sincos(0.5*omega*random.x, sine, cosine);
    float u = sine*(1+dot(x,y));
    float v = cosine*volume - sine*dot(y,axis);
    float s = u*u*dot(axis,axis);
    float3 q = ((v*v-s)*x + (2*u*v)*axis) / max(1e-30,v*v+s);
    float d = clamp(dot(q,y),-1.0,1.0);
    float3 edge = q-y*d;
    float t = lerp(1,d,random.y);
    float3 ray = y*t + edge*sqrt(saturate(1-t*t) / max(1e-30,dot(edge,edge)));
    float3 weights = abs(float3(dot(ray,cross(b,c)), dot(ray,cross(c,a)), dot(ray,cross(a,b))));
    return float4(weights / max(1e-30,weights.x+weights.y+weights.z), density);
}

float4 IntegrateVulkanPathstructTraceRayvf4vf41u1u1structPathViewvf4vf4vf4vf4vf4vf4vf4vf43vf45vf4vf41u1u1vf3u1_(inout TraceRay_ ray_5, inout uint maxBounces, inout uint lightCount, inout PathView view_8, inout uint pixelSeed, inout uint absoluteSample, inout float3 primaryScatter, inout uint rng_3, inout float3 albedo, inout float3 normalSum)
{
    float3 radiance = (float3)0;
    float3 throughput = (float3)0;
    float3 absorption_2 = (float3)0;
    float coverage = (float)0;
    float scatteringPdf = (float)0;
    float minimumPdf = (float)0;
    bool hasEnvironment = (bool)0;
    bool uniformEnvironment_2 = (bool)0;
    uint previousLightChoices = (uint)0;
    uint emitterCount = (uint)0;
    uint local_33 = (uint)0;
    uint previousEnvironmentChoices = (uint)0;
    /*
     * Preserve the transparent count above the nine ray bits in X.
     * Diffuse, glossy and transmission counters use Y, Z and W.
     */
    uint stepIndex = unnamed_2.Load(0) + 68u;
    float2 spacing = PathReadVectoru1_(stepIndex).xy;
    float footprint = abs(spacing.x);
    float spread = 0;
    if (spacing.x != 0 && view_8.rightOrtho.w <= 0) {
        footprint = 0;
        float3 heading = ray_5.direction.xyz;
        float3 projected = heading * (view_8.eyeNear.w / dot(heading, view_8.forwardFar.xyz));
        if (view_8.rightOrtho.w < 0) {
            projected += (ray_5.origin.xyz - view_8.eyeNear.xyz) * (view_8.eyeNear.w / view_8.curvature[4].w);
            heading = normalize(projected);
        }
        spread = 0.5 * (length(normalize(projected + view_8.rightOrtho.xyz * spacing.x) - heading) +
                        length(normalize(projected + view_8.up.xyz * spacing.y) - heading));
    }
    uint4 rayState = uint4(1u, 0u, 0u, 0u);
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
            const TraceHit _e375 = PathIntersectstructTraceRayvf4vf41u1_(param_223, param_224, rayState.x);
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
            MaterialHit context;
            footprint += spread * hit_4.distance_;
            const PathSurface _e457 = ReadMaterialHit(param_241, param_242, rayState, view_8, minimumPdf, false, footprint, context);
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
                    uint lampIndex = hit_4.primitiveIndex;
                    uint firstLight = uint(view_8.gradient[1].w);
                    uint positions = uint(PathLoadAttributeu1_(firstLight).z);
                    uint3 indices = PathLoadFaceu1_(lampIndex).verticesAndMaterial.xyz;
                    float gain = PathLampProjection(
                        PathLampPoint(positions + indices.x,ray_5.origin.xyz),
                        PathLampPoint(positions + indices.y,ray_5.origin.xyz),
                        PathLampPoint(positions + indices.z,ray_5.origin.xyz), float2(0,0),false).w;
                    pdf_4 = surface_14.emission.w * (gain > 0 ? gain :
                                                       hit_4.distance_*hit_4.distance_/cosine_4);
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
            radiance += throughput * context.ambient;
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
                    const float3 _e650 = PathDirect(context, param_251, param_252, param_253, param_254, param_255, param_256);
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
                                const float4 _e685 = PathLoadAttributeu1_(param_258);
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
                        const float4 _e695 = PathLoadAttributeu1_(param_259);
                        entry = _e695;
                        float _e697 = entry[1u];
                        lightTriangle = uint(_e697);
                        float _e700 = entry[2u];
                        pos = uint(_e700);
                        uint _e702 = lightTriangle;
                        param_260 = _e702;
                        const PathFace _e703 = PathLoadFaceu1_(param_260);
                        source = _e703;
                        uint _e706 = source.verticesAndMaterial[3u];
                        param_261 = _e706;
                        const PathMaterial _e707 = PathLoadMaterialu1_(param_261);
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
                        float3 a = PathLampPoint(pos + ids_2.x, surface_14.position);
                        float3 b = PathLampPoint(pos + ids_2.y, surface_14.position);
                        float3 c = PathLampPoint(pos + ids_2.z, surface_14.position);
                        float4 projected = PathLampProjection(a,b,c,float2(u_3,v_3),true);
                        bary = projected.xyz;
                        u_3 = bary.y;
                        v_3 = bary.z;
                        delta_1 = a*bary.x + b*bary.y + c*bary.z;
                        float3 _e764 = delta_1;
                        distanceToLight = length(_e764);
                        float _e766 = distanceToLight;
                        bool _e767 = (_e766 > 1e-6);
                        phi_5102_ = _e767;
                        if (_e767) {
                            float _e768 = distanceToLight;
                            param_267 = _e768;
                            const bool _e769 = PathIsFinitef1_(param_267);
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
                                const float4 _e811 = PathEmissionu1vu3vf3_(param_268, param_269, param_270);
                                emitted = _e811;
                                if ((flags_3 & 16u) != 0u || lamp.coverageFlagsModel.w == 4.0) {
                                    TraceRay_ probe;
                                    probe.origin = float4(surface_14.position, 0.0f);
                                    probe.direction = float4(direction_6, distanceToLight);
                                    TraceHit sampleHit;
                                    sampleHit.distance_ = distanceToLight;
                                    sampleHit.primitiveIndex = lightTriangle;
                                    sampleHit.u = u_3;
                                    sampleHit.v = v_3;
                                    uint4 endpoint = uint4((rayState.x & ~511u) | 256u, rayState.yzw);
                                    MaterialHit lightHit;
                                    emitted = ReadMaterialHit(probe, sampleHit, endpoint, view_8, minimumPdf, true, footprint, lightHit).emission;
                                }
                                float _e814 = lamp.coverageFlagsModel[1u];
                                float _e817 = lamp.transmissionIorThin[3u];
                                uint3 _e819 = ids_2;
                                param_271 = _e819;
                                float3 _e820 = bary;
                                param_272 = _e820;
                                uint _e823 = source.geometricBits[3u];
                                param_273 = _e823;
                                param_274 = uint(_e817);
                                const float4 _e824 = PathVertexColorvu3vf3u1u1_(param_271, param_272, param_273, param_274);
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
                                pdf_5 = emitted.w * (projected.w > 0 ? projected.w :
                                                        distanceToLight*distanceToLight/abs(cosine_5));
                                float _e848 = pdf_5;
                                if ((_e848 > 0.0)) {
                                    PathSurface _e850 = surface_14;
                                    param_275 = _e850;
                                    float3 _e851 = viewDirection;
                                    param_276 = _e851;
                                    float3 _e852 = direction_6;
                                    param_277 = _e852;
                                    const float3 _e853 = EvaluateMaterial(context, param_275, param_276, param_277, param_278);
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
                            const float3 _e910 = EvaluateMaterial(context, param_292, param_293, param_294, param_295);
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
            continues = (_e955 < _e956) && (context.count == 0u || context.mass > 0.0);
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
                float eventWeight = SampleMaterial(context, surface_14, variates_2.x);
                if (context.count > 0u && surface_14.transmission > 0.0) {
                    dielectric = PathRandomu1_(rng_3) < surface_14.transmission;
                }
                bool sampledDiffuse = false;
                bool _e1005 = dielectric;
                if (_e1005) {
                    PathSurface _e1006 = surface_14;
                    param_314 = _e1006;
                    float3 _e1007 = viewDirection;
                    param_315 = _e1007;
                    float3 _e1008 = variates_2;
                    param_316 = _e1008;
                    const PathScatter _e1009 = PathSampleDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3_(param_314, param_315, param_316);
                    local_44 = _e1009;
                } else {
                    PathSurface _e1010 = surface_14;
                    param_317 = _e1010;
                    float3 _e1011 = viewDirection;
                    param_318 = _e1011;
                    float3 _e1012 = variates_2;
                    param_319 = _e1012;
                    const float3 _e1013 = PathSampleReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3_(param_317, param_318, param_319, sampledDiffuse);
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
                    throughput = (_e1028 * _e1027) * eventWeight;
                } else {
                    bool _e1030 = continues;
                    if (_e1030) {
                        PathSurface _e1031 = surface_14;
                        param_320 = _e1031;
                        float3 _e1032 = viewDirection;
                        param_321 = _e1032;
                        float3 _e1033 = next;
                        param_322 = _e1033;
                        const float3 _e1034 = EvaluateMaterial(context, param_320, param_321, param_322, param_323);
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
                        const bool _e1087 = PathIsFinitef1_(param_326);
                        phi_5579_ = _e1087;
                    }
                    bool _e1089 = phi_5579_;
                    continues = _e1089;
                    bool _e1090 = continues;
                    uint _e1091 = bounce;
                    if ((_e1090 && (_e1091 >= 3u))) {
                        float _e1094 = peak;
                        survive = sqrt(min(_e1094, 1.0));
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
                    bool transmitted = surface_14.model == 5u || (dielectric && dot(surface_14.geometric, next) < 0);
                    rayState.x = (rayState.x & ~511u) | (sampledDiffuse ? 4u : 8u) |
                                 (scatter.delta ? 16u : 0u) | (transmitted ? 64u : 32u);
                    if (transmitted) ++rayState.w;
                    else if (sampledDiffuse) ++rayState.y;
                    else ++rayState.z;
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
                uint visibilityFlags = 2u;
                const TraceHit _e1117 = PathIntersectstructTraceRayvf4vf41u1_(param_331, param_332, visibilityFlags);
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

/*
 * All offsets in the raw scene buffer are bytes. The film starts after the
 * twelve section words with 16 bytes of metadata followed by float pairs.
 */
uint2 FilmSequence(uint key, uint dim, uint span)
{
    uint p = (((key ^ dim) * 61u) ^ (key >> 16u)) & 255u;
    p = (((p ^ (p >> 4u) ^ (key >> 8u)) * 63u) ^ (key >> 23u)) & 255u;
    p = ((p ^ (p >> 1u)) * ((key >> 27u) | 1u) * 59u) & 255u;
    p = ((p ^ (p >> 2u)) * 195u) & 255u;
    p = ((p ^ (p >> 2u)) * 223u) & 255u;
    uint seed = (key ^ dim ^ 61u) * 9u;
    return uint2((p ^ (p >> 5u)) * span, (seed ^ (seed >> 4u)) * 0x27d4eb2du);
}

float2 FilmPoint(uint2 sequence, uint index, uint span, uint plane)
{
    uint bits = reversebits(index);
    bits ^= bits * 0x3d20adeau;
    bits = (bits + sequence.y) * ((sequence.y >> 16u) | 1u);
    bits ^= bits * 0x05526c56u;
    bits ^= bits * 0x53a22864u;
    uint mask = span - 1u;
    uint shuffled = (index & ~mask) | (reversebits(bits) & mask);
    uint entry = (sequence.x + shuffled) & (span * 256u - 1u);
    return asfloat(unnamed_2.Load2(64u + 8u * (entry + plane * span * 256u)));
}

TraceRay_ PathCameraRay(PathView view_9, uint2 coord, uint index, uint span, uint2 filterKey, uint2 lensKey)
{
    float2 jitter = 511.5 / 1022.0;
    uint2 bits = uint2(0u, 0u);
    if (span == 0u) {
        uint row = index;
        row ^= row >> 16u;
        row ^= (row >> 8u) & 0x00ff00ffu;
        row ^= (row >> 4u) & 0x0f0f0f0fu;
        row ^= (row >> 2u) & 0x33333333u;
        row ^= (row >> 1u) & 0x55555555u;
        bits = reversebits(uint2(index * 0x9e3779b9u, row * 0x85ebca6bu) + filterKey);
        jitter = float2(bits >> 8u) * 5.960464477539063e-8;
    } else {
        if (index != 0u) {
            jitter = FilmPoint(filterKey, index, span, 0u);
        }
        jitter.y = 1.0 - jitter.y;
    }
    float2 corner = float2(coord);
    float2 uv = clamp(corner + jitter, asfloat(asuint(corner) + 1u),
                      asfloat(asuint(corner + 1.0) - 1u)) / float2(dispatch.frame.xy);
    float3 offset_1 = view_9.rightOrtho.xyz * lerp(view_9.bounds.x, view_9.bounds.y, uv.x) +
                      view_9.up.xyz * lerp(view_9.bounds.w, view_9.bounds.z, uv.y);
    if (view_9.rightOrtho.w > 0) {
        return ConstructTraceRay_(float4(view_9.eyeNear.xyz + offset_1, view_9.eyeNear.w), view_9.forwardFar);
    }
    float3 eye = view_9.eyeNear.xyz;
    float3 nearPoint = view_9.forwardFar.xyz * view_9.eyeNear.w + offset_1;
    if (view_9.rightOrtho.w < 0) {
        float2 square;
        if (span == 0u) {
            uint u = bits.x ^ 0xb5297a4du;
            uint v = bits.y ^ 0x1b56c4e9u;
            square = float2(PathPermuteu1_(u) >> 8u, PathPermuteu1_(v) >> 8u) / 8388608.0 - 1;
        } else {
            square = FilmPoint(lensKey, index, span, 1u) * 2.0 - 1.0;
        }
        bool alongX = abs(square.x) >= abs(square.y);
        float2 axes = alongX ? square : square.yx;
        float slope = axes.x == 0 ? 0 : axes.y / axes.x;
        float radius = -view_9.rightOrtho.w * axes.x;
        float angle = (alongX ? slope : 2 - slope) * 0.7853981634;
        float3 lens = radius * (view_9.rightOrtho.xyz * cos(angle) + view_9.up.xyz * sin(angle));
        eye += lens;
        nearPoint -= lens * (view_9.eyeNear.w / view_9.curvature[4].w);
    }
    float3 direction_8 = normalize(nearPoint);
    float cosine_6 = dot(direction_8, view_9.forwardFar.xyz);
    return ConstructTraceRay_(float4(eye, view_9.eyeNear.w / cosine_6), float4(direction_8, view_9.forwardFar.w / cosine_6));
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
    const float4 _e150 = PathReadVectoru1_(param_333);
    view_10.eyeNear = _e150;
    uint _e152 = start_6;
    param_334 = (_e152 + 4u);
    const float4 _e154 = PathReadVectoru1_(param_334);
    view_10.forwardFar = _e154;
    uint _e156 = start_6;
    param_335 = (_e156 + 8u);
    const float4 _e158 = PathReadVectoru1_(param_335);
    view_10.rightOrtho = _e158;
    uint _e160 = start_6;
    param_336 = (_e160 + 12u);
    const float4 _e162 = PathReadVectoru1_(param_336);
    view_10.up = _e162;
    uint _e164 = start_6;
    param_337 = (_e164 + 16u);
    const float4 _e166 = PathReadVectoru1_(param_337);
    view_10.bounds = _e166;
    uint _e168 = start_6;
    param_338 = (_e168 + 20u);
    const float4 _e170 = PathReadVectoru1_(param_338);
    view_10.background = _e170;
    uint _e172 = start_6;
    param_339 = (_e172 + 24u);
    const float4 _e174 = PathReadVectoru1_(param_339);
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
            const float4 _e184 = PathReadVectoru1_(param_340);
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
            const float4 _e198 = PathReadVectoru1_(param_341);
            view_10.curvature[min(uint(_e192), 4u)] = _e198;
            continue;
        } else {
            break;
        }
    }
    uint _e204 = start_6;
    param_342 = (_e204 + 60u);
    const float4 _e206 = PathReadVectoru1_(param_342);
    view_10.environment = _e206;
    uint _e208 = start_6;
    param_343 = (_e208 + 64u);
    const float4 _e210 = PathReadVectoru1_(param_343);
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
    uint2 coord = uint2(pixel_3 % dispatch.frame.x, pixel_3 / dispatch.frame.x);
    uint2 xy = uint2(coord.x, dispatch.frame.y - 1u - coord.y);
    uint2 pair = ((xy >> 1u) ^ xy.yx) * 1103515245u;
    uint filmKey = (1103515245u * (pair.x ^ (pair.y >> 3u))) ^ dispatch.frame.z;
    uint span = uint(asfloat(unnamed_2.Load(48u)));
    uint2 filterKey;
    uint2 lensKey = uint2(0u, 0u);
    if (span == 0u) {
        uint u = pixelSeed_1 ^ 0x68bc21ebu;
        uint v = pixelSeed_1 ^ 0xc2b2ae35u;
        filterKey = uint2(PathPermuteu1_(u), PathPermuteu1_(v));
    } else {
        filterKey = FilmSequence(filmKey, 0u, span);
        if (view_11.rightOrtho.w < 0) {
            lensKey = FilmSequence(filmKey, 1u, span);
        }
    }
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
            ray_6 = PathCameraRay(view_11, coord, absoluteSample_2, span, filterKey, lensKey);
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
            const float4 _e286 = IntegrateVulkanPathstructTraceRayvf4vf41u1u1structPathViewvf4vf4vf4vf4vf4vf4vf4vf43vf45vf4vf41u1u1vf3u1_(param_354, param_355, param_356, param_357, param_358, param_359, param_360, param_361, albedo, normalSum);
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
