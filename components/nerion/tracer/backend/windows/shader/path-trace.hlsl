/*
 * Direct3D path integration kernel. Keep resource slots synchronized with this backend's tracer.
 * Originally translated by Naga. This source is maintained independently.
 */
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
    bool front;
    int _pad13_0;
    int _pad13_1;
    float3 glossScale;
    int _end_pad_0;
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

ByteAddressBuffer unnamed : register(t2);
ByteAddressBuffer unnamed_1_ : register(t3);
ByteAddressBuffer unnamed_2_ : register(t0);
cbuffer dispatch : register(b4) { PathDispatch dispatch; }
static uint3 gl_GlobalInvocationID_1_ = (uint3)0;
RWByteAddressBuffer unnamed_3_ : register(u1);

bool PathIsFinite_u0028_f1_u003b(inout float value)
{
    float _e120_ = value;
    return ((asuint(_e120_) & 2147483647u) < 2139095040u);
}

float3 PathVisibleMicrofacet_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_vf3_u003b_vf2_u003b(inout PathSurface surface, inout float3 view, inout float3 tangent, inout float3 bitangent, inout float2 disk)
{
    float3 n = (float3)0;
    float alpha = (float)0;
    float3 stretched = (float3)0;
    float radial2_ = (float)0;
    float3 first = (float3)0;
    float3 local = (float3)0;
    float3 second = (float3)0;
    float3 projected = (float3)0;
    float3 microfacet = (float3)0;

    float3 _e134_ = surface.normal;
    n = _e134_;
    float _e136_ = surface.roughness;
    float _e138_ = surface.roughness;
    alpha = (_e136_ * _e138_);
    float _e140_ = alpha;
    float3 _e141_ = view;
    float3 _e142_ = tangent;
    float _e145_ = alpha;
    float3 _e146_ = view;
    float3 _e147_ = bitangent;
    float3 _e150_ = view;
    float3 _e151_ = n;
    stretched = normalize(float3((_e140_ * dot(_e141_, _e142_)), (_e145_ * dot(_e146_, _e147_)), dot(_e150_, _e151_)));
    float3 _e155_ = stretched;
    float3 _e157_ = stretched;
    radial2_ = dot(_e155_.xy, _e157_.xy);
    float _e160_ = radial2_;
    if ((_e160_ > 0.0)) {
        float _e163_ = stretched.y;
        float _e166_ = stretched.x;
        float _e168_ = radial2_;
        local = (float3(-(_e163_), _e166_, 0.0) * rsqrt(_e168_));
    } else {
        local = float3(1.0, 0.0, 0.0);
    }
    float3 _e171_ = local;
    first = _e171_;
    float3 _e172_ = stretched;
    float3 _e173_ = first;
    second = cross(_e172_, _e173_);
    float _e176_ = disk.x;
    float _e178_ = disk.x;
    float _e184_ = disk.y;
    float _e186_ = stretched.z;
    disk.y = lerp(sqrt(max(0.0, (1.0 - (_e176_ * _e178_)))), _e184_, (0.5 * (1.0 + _e186_)));
    float _e192_ = disk.x;
    float3 _e193_ = first;
    float _e196_ = disk.y;
    float3 _e197_ = second;
    float2 _e200_ = disk;
    float2 _e201_ = disk;
    float3 _e206_ = stretched;
    projected = (((_e193_ * _e192_) + (_e197_ * _e196_)) + (_e206_ * sqrt(max(0.0, (1.0 - dot(_e200_, _e201_))))));
    float _e209_ = alpha;
    float3 _e210_ = projected;
    float2 _e212_ = (_e210_.xy * _e209_);
    float _e214_ = projected.z;
    microfacet = normalize(float3(_e212_.x, _e212_.y, max(0.0, _e214_)));
    float3 _e220_ = tangent;
    float _e222_ = microfacet.x;
    float3 _e224_ = bitangent;
    float _e226_ = microfacet.y;
    float3 _e229_ = n;
    float _e231_ = microfacet.z;
    return (((_e220_ * _e222_) + (_e224_ * _e226_)) + (_e229_ * _e231_));
}

float PathDiffuseProbability_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(inout PathSurface surface_1_)
{
    float3 luminance = (float3)0;
    float diffuse = (float)0;
    float gloss = (float)0;
    float local_1_ = (float)0;

    uint _e125_ = surface_1_.model;
    if ((_e125_ != 2u)) {
        return 1.0;
    }
    luminance = float3(0.2126, 0.7152, 0.0722);
    float _e128_ = surface_1_.metalness;
    float3 _e131_ = surface_1_.color;
    float3 _e133_ = luminance;
    diffuse = dot((_e131_ * (1.0 - _e128_)), _e133_);
    float3 _e136_1 = surface_1_.specular;
    float3 _e138_1 = surface_1_.color;
    float _e140_1 = surface_1_.metalness;
    float3 _e143_ = luminance;
    gloss = (2.0 * dot(lerp(_e136_1, _e138_1, (_e140_1).xxx), _e143_));
    float _e146_1 = diffuse;
    float _e147_1 = gloss;
    if (((_e146_1 + _e147_1) > 0.0)) {
        float _e150_1 = diffuse;
        float _e151_1 = diffuse;
        float _e152_ = gloss;
        local_1_ = (_e150_1 / (_e151_1 + _e152_));
    } else {
        local_1_ = 1.0;
    }
    float _e155_1 = local_1_;
    return _e155_1;
}

float3 PathSampleReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b(inout PathSurface surface_2_, inout float3 view_1_, inout float3 variates)
{
    float selector = (float)0;
    float azimuth = (float)0;
    float elevation = (float)0;
    float2 disk_1_ = (float2)0;
    float3 n_1_ = (float3)0;
    float3 axis = (float3)0;
    float3 tangent_1_ = (float3)0;
    float3 bitangent_1_ = (float3)0;
    PathSurface param = (PathSurface)0;
    PathSurface param_1_ = (PathSurface)0;
    float3 param_2_ = (float3)0;
    float3 param_3_ = (float3)0;
    float3 param_4_ = (float3)0;
    float2 param_5_ = (float2)0;

    float _e137_ = variates.x;
    selector = _e137_;
    float _e139_ = variates.y;
    azimuth = (6.2831855 * _e139_);
    float _e142_1 = variates.z;
    elevation = _e142_1;
    float _e143_1 = azimuth;
    float _e145_1 = azimuth;
    float _e148_ = elevation;
    disk_1_ = (float2(cos(_e143_1), sin(_e145_1)) * sqrt(_e148_));
    float3 _e152_1 = surface_2_.normal;
    n_1_ = _e152_1;
    float _e154_ = n_1_.z;
    axis = (((abs(_e154_) < 0.99)).xxx ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0));
    float3 _e159_ = axis;
    float3 _e160_1 = n_1_;
    tangent_1_ = normalize(cross(_e159_, _e160_1));
    float3 _e163_1 = n_1_;
    float3 _e164_ = tangent_1_;
    bitangent_1_ = cross(_e163_1, _e164_);
    float _e166_1 = selector;
    PathSurface _e167_ = surface_2_;
    param = _e167_;
    const float _e59 = PathDiffuseProbability_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param);
    if ((_e166_1 < _e59)) {
        float3 _e170_ = tangent_1_;
        float _e172_1 = disk_1_.x;
        float3 _e174_ = bitangent_1_;
        float _e176_1 = disk_1_.y;
        float3 _e179_ = n_1_;
        float _e180_ = elevation;
        return (((_e170_ * _e172_1) + (_e174_ * _e176_1)) + (_e179_ * sqrt((1.0 - _e180_))));
    }
    float3 _e185_ = view_1_;
    PathSurface _e187_ = surface_2_;
    param_1_ = _e187_;
    float3 _e188_ = view_1_;
    param_2_ = _e188_;
    float3 _e189_ = tangent_1_;
    param_3_ = _e189_;
    float3 _e190_ = bitangent_1_;
    param_4_ = _e190_;
    float2 _e191_ = disk_1_;
    param_5_ = _e191_;
    const float3 _e83 = PathVisibleMicrofacet_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_vf3_u003b_vf2_u003b(param_1_, param_2_, param_3_, param_4_, param_5_);
    return reflect(-(_e185_), _e83);
}

float PathFresnel_u0028_f1_u003b_f1_u003b_b1_u003b(inout float cosine, inout float eta, inout bool thinWalled)
{
    float sin2_ = (float)0;
    float transmitted = (float)0;
    float s = (float)0;
    float p = (float)0;
    float value_1_ = (float)0;
    float local_2_ = (float)0;

    float _e128_1 = cosine;
    cosine = clamp(_e128_1, 0.0, 1.0);
    float _e130_ = cosine;
    float _e131_1 = cosine;
    float _e134_1 = eta;
    float _e135_ = eta;
    sin2_ = ((1.0 - (_e130_ * _e131_1)) / (_e134_1 * _e135_));
    float _e138_2 = sin2_;
    if ((_e138_2 >= 1.0)) {
        return 1.0;
    }
    float _e140_2 = sin2_;
    transmitted = sqrt((1.0 - _e140_2));
    float _e143_2 = cosine;
    float _e144_ = eta;
    float _e145_2 = transmitted;
    float _e148_1 = cosine;
    float _e149_ = eta;
    float _e150_2 = transmitted;
    s = ((_e143_2 - (_e144_ * _e145_2)) / (_e148_1 + (_e149_ * _e150_2)));
    float _e154_1 = eta;
    float _e155_2 = cosine;
    float _e157_1 = transmitted;
    float _e159_1 = eta;
    float _e160_2 = cosine;
    float _e162_ = transmitted;
    p = (((_e154_1 * _e155_2) - _e157_1) / ((_e159_1 * _e160_2) + _e162_));
    float _e165_ = s;
    float _e166_2 = s;
    float _e168_1 = p;
    float _e169_ = p;
    value_1_ = (0.5 * ((_e165_ * _e166_2) + (_e168_1 * _e169_)));
    bool _e173_1 = thinWalled;
    if (_e173_1) {
        float _e174_1 = value_1_;
        float _e176_2 = value_1_;
        local_2_ = ((2.0 * _e174_1) / (1.0 + _e176_2));
    } else {
        float _e179_1 = value_1_;
        local_2_ = _e179_1;
    }
    float _e180_1 = local_2_;
    return _e180_1;
}

bool PathRoughDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(inout PathSurface surface_3_)
{
    bool phi_2050_ = (bool)0;

    float _e121_ = surface_3_.ior;
    bool _e122_ = (_e121_ > 1.0);
    phi_2050_ = _e122_;
    if (_e122_) {
        float _e124_ = surface_3_.roughness;
        phi_2050_ = (_e124_ > 0.015);
    }
    bool _e127_ = phi_2050_;
    return _e127_;
}

float3 PathDielectricTint_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(inout PathSurface surface_4_)
{
    float3 local_3_ = (float3)0;

    bool _e122_1 = surface_4_.thinWalled;
    if (_e122_1) {
        float3 _e124_1 = surface_4_.color;
        local_3_ = _e124_1;
    } else {
        float3 _e126_ = surface_4_.color;
        local_3_ = sqrt(_e126_);
    }
    float3 _e128_2 = local_3_;
    return _e128_2;
}

float PathRelativeIor_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(inout PathSurface surface_5_)
{
    float local_4_ = (float)0;

    bool _e122_2 = surface_5_.front;
    bool _e124_2 = surface_5_.thinWalled;
    if ((_e122_2 || _e124_2)) {
        float _e127_1 = surface_5_.ior;
        local_4_ = _e127_1;
    } else {
        float _e129_ = surface_5_.ior;
        local_4_ = (1.0 / _e129_);
    }
    float _e131_2 = local_4_;
    return _e131_2;
}

PathScatter ConstructPathScatter(float3 arg0, float3 arg1, bool arg2) {
    PathScatter ret = (PathScatter)0;
    ret.direction = arg0;
    ret.weight = arg1;
    ret.delta = arg2;
    return ret;
}

PathScatter PathSampleDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b(inout PathSurface surface_6_, inout float3 view_2_, inout float3 variates_1_)
{
    float selector_1_ = (float)0;
    float azimuth_1_ = (float)0;
    float elevation_1_ = (float)0;
    float eta_1_ = (float)0;
    PathSurface param_6_ = (PathSurface)0;
    PathSurface param_7_ = (PathSurface)0;
    bool rough = (bool)0;
    PathSurface param_8_ = (PathSurface)0;
    float3 normal = (float3)0;
    float3 halfVector = (float3)0;
    float3 axis_1_ = (float3)0;
    float3 tangent_2_ = (float3)0;
    PathSurface param_9_ = (PathSurface)0;
    float3 param_10_ = (float3)0;
    float3 param_11_ = (float3)0;
    float3 param_12_ = (float3)0;
    float2 param_13_ = (float2)0;
    float cosine_1_ = (float)0;
    bool reflected = (bool)0;
    float param_14_ = (float)0;
    float param_15_ = (float)0;
    bool param_16_ = (bool)0;
    float3 outgoing = (float3)0;
    float3 local_5_ = (float3)0;
    float sign_ = (float)0;
    float ratio = (float)0;
    float3 weight = (float3)0;
    float3 local_6_ = (float3)0;
    PathSurface param_17_ = (PathSurface)0;
    bool phi_2571_ = (bool)0;

    float _e152_2 = variates_1_.x;
    selector_1_ = _e152_2;
    float _e154_2 = variates_1_.y;
    azimuth_1_ = (6.2831855 * _e154_2);
    float _e157_2 = variates_1_.z;
    elevation_1_ = _e157_2;
    PathSurface _e158_ = surface_6_;
    param_6_ = _e158_;
    const float _e42 = PathRelativeIor_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param_6_);
    eta_1_ = _e42;
    float _e160_3 = eta_1_;
    if ((_e160_3 == 1.0)) {
        float3 _e162_1 = view_2_;
        PathSurface _e164_1 = surface_6_;
        param_7_ = _e164_1;
        const float3 _e48 = PathDielectricTint_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param_7_);
        const PathScatter pathscatter = ConstructPathScatter(-(_e162_1), _e48, true);
        return pathscatter;
    }
    PathSurface _e167_1 = surface_6_;
    param_8_ = _e167_1;
    const bool _e53 = PathRoughDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param_8_);
    rough = _e53;
    float3 _e170_1 = surface_6_.normal;
    normal = _e170_1;
    float3 _e171_1 = normal;
    halfVector = _e171_1;
    bool _e172_2 = rough;
    if (_e172_2) {
        float _e174_2 = normal.z;
        axis_1_ = (((abs(_e174_2) < 0.99)).xxx ? float3(0.0, 0.0, 1.0) : float3(1.0, 0.0, 0.0));
        float3 _e179_2 = axis_1_;
        float3 _e180_2 = normal;
        tangent_2_ = normalize(cross(_e179_2, _e180_2));
        float3 _e183_ = normal;
        float3 _e184_1 = tangent_2_;
        float _e186_1 = azimuth_1_;
        float _e188_1 = azimuth_1_;
        float _e191_1 = elevation_1_;
        PathSurface _e194_ = surface_6_;
        param_9_ = _e194_;
        float3 _e195_ = view_2_;
        param_10_ = _e195_;
        float3 _e196_1 = tangent_2_;
        param_11_ = _e196_1;
        param_12_ = cross(_e183_, _e184_1);
        param_13_ = (float2(cos(_e186_1), sin(_e188_1)) * sqrt(_e191_1));
        const float3 _e91 = PathVisibleMicrofacet_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_vf3_u003b_vf2_u003b(param_9_, param_10_, param_11_, param_12_, param_13_);
        halfVector = _e91;
    }
    float3 _e198_ = view_2_;
    float3 _e199_ = halfVector;
    cosine_1_ = dot(_e198_, _e199_);
    float _e201_1 = cosine_1_;
    if (!((_e201_1 > 0.0))) {
        const PathScatter pathscatter_1 = ConstructPathScatter(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0), false);
        return pathscatter_1;
    }
    float _e204_ = selector_1_;
    float _e205_ = cosine_1_;
    param_14_ = _e205_;
    float _e206_1 = eta_1_;
    param_15_ = _e206_1;
    bool _e208_ = surface_6_.thinWalled;
    param_16_ = _e208_;
    const float _e114 = PathFresnel_u0028_f1_u003b_f1_u003b_b1_u003b(param_14_, param_15_, param_16_);
    reflected = (_e204_ < _e114);
    float3 _e211_ = view_2_;
    float3 _e213_ = halfVector;
    outgoing = reflect(-(_e211_), _e213_);
    bool _e215_ = reflected;
    if (!(_e215_)) {
        bool _e218_ = surface_6_.thinWalled;
        if (_e218_) {
            float3 _e219_ = outgoing;
            float3 _e220_1 = normal;
            local_5_ = reflect(_e219_, _e220_1);
        } else {
            float3 _e222_1 = view_2_;
            float3 _e224_1 = halfVector;
            float _e225_ = eta_1_;
            local_5_ = refract(-(_e222_1), _e224_1, (1.0 / _e225_));
        }
        float3 _e228_ = local_5_;
        outgoing = _e228_;
    }
    bool _e229_1 = reflected;
    sign_ = (_e229_1 ? 1.0 : -1.0);
    float _e231_1 = sign_;
    float3 _e232_ = normal;
    float3 _e233_ = outgoing;
    bool _e236_ = ((_e231_1 * dot(_e232_, _e233_)) > 0.0);
    phi_2571_ = _e236_;
    if (_e236_) {
        float _e237_ = sign_;
        float3 _e239_ = surface_6_.geometric;
        float3 _e240_ = outgoing;
        phi_2571_ = ((_e237_ * dot(_e239_, _e240_)) > 0.0);
    }
    bool _e245_ = phi_2571_;
    if (!(_e245_)) {
        const PathScatter pathscatter_2 = ConstructPathScatter(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0), false);
        return pathscatter_2;
    }
    bool _e248_ = surface_6_.thinWalled;
    float _e249_ = eta_1_;
    ratio = (_e248_ ? 1.0 : _e249_);
    bool _e251_ = reflected;
    if (_e251_) {
        local_6_ = float3(1.0, 1.0, 1.0);
    } else {
        PathSurface _e252_ = surface_6_;
        param_17_ = _e252_;
        const float3 _e177 = PathDielectricTint_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param_17_);
        float _e254_ = ratio;
        float _e255_ = ratio;
        local_6_ = (_e177 / ((_e254_ * _e255_)).xxx);
    }
    float3 _e259_ = local_6_;
    weight = _e259_;
    float3 _e260_ = outgoing;
    float3 _e261_ = weight;
    bool _e262_ = rough;
    const PathScatter pathscatter_3 = ConstructPathScatter(_e260_, _e261_, !(_e262_));
    return pathscatter_3;
}

uint PathPermute_u0028_u1_u003b(inout uint value_2_)
{
    uint mixed = (uint)0;

    uint _e121_1 = value_2_;
    uint _e122_3 = value_2_;
    uint _e128_3 = value_2_;
    mixed = (((_e121_1 >> asuint(((_e122_3 >> asuint(28u)) + 4u))) ^ _e128_3) * 277803737u);
    uint _e131_3 = mixed;
    uint _e134_2 = mixed;
    return ((_e131_3 >> asuint(22u)) ^ _e134_2);
}

float PathRandom_u0028_u1_u003b(inout uint state)
{
    uint param_18_ = (uint)0;

    uint _e121_2 = state;
    state = ((_e121_2 * 747796405u) + 2891336453u);
    uint _e124_3 = state;
    param_18_ = _e124_3;
    const uint _e8 = PathPermute_u0028_u1_u003b(param_18_);
    return (float((_e8 >> asuint(8u))) * 5.9604645e-8);
}

TraceRay_ ConstructTraceRay_(float4 arg0, float4 arg1) {
    TraceRay_ ret = (TraceRay_)0;
    ret.origin = arg0;
    ret.direction = arg1;
    return ret;
}

TraceRay_ PathSpawnRay_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_f1_u003b(inout PathSurface surface_7_, inout float3 direction, inout float limit)
{
    float3 magnitudes = (float3)0;
    float bias = (float)0;
    float sign_1_ = (float)0;

    float3 _e126_1 = surface_7_.position;
    magnitudes = abs(_e126_1);
    float _e129_1 = magnitudes.x;
    float _e131_4 = magnitudes.y;
    float _e133_1 = magnitudes.z;
    bias = max(1e-6, (max(_e129_1, max(_e131_4, _e133_1)) * 7.1525574e-7));
    float3 _e139_1 = surface_7_.geometric;
    float3 _e140_3 = direction;
    sign_1_ = ((dot(_e139_1, _e140_3) < 0.0) ? -1.0 : 1.0);
    float3 _e145_3 = surface_7_.position;
    float _e146_2 = sign_1_;
    float _e147_2 = bias;
    float3 _e150_3 = surface_7_.geometric;
    float3 _e152_3 = (_e145_3 + (_e150_3 * (_e146_2 * _e147_2)));
    float3 _e157_3 = direction;
    float _e158_1 = limit;
    float _e159_2 = bias;
    const TraceRay_ traceray = ConstructTraceRay_(float4(_e152_3.x, _e152_3.y, _e152_3.z, 0.0), float4(_e157_3.x, _e157_3.y, _e157_3.z, (_e158_1 - _e159_2)));
    return traceray;
}

bool PathCrossesVolume_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b(inout PathSurface surface_8_, inout float3 direction_1_)
{
    bool phi_2636_ = (bool)0;
    bool phi_2642_ = (bool)0;
    bool phi_2650_ = (bool)0;

    uint _e123_ = dispatch.sampling.w;
    bool _e125_1 = ((_e123_ & 2u) != 0u);
    phi_2636_ = _e125_1;
    if (_e125_1) {
        float _e127_2 = surface_8_.transmission;
        phi_2636_ = (_e127_2 > 0.0);
    }
    bool _e130_1 = phi_2636_;
    phi_2642_ = _e130_1;
    if (_e130_1) {
        bool _e132_ = surface_8_.thinWalled;
        phi_2642_ = !(_e132_);
    }
    bool _e135_1 = phi_2642_;
    phi_2650_ = _e135_1;
    if (_e135_1) {
        float3 _e137_1 = surface_8_.geometric;
        float3 _e138_3 = direction_1_;
        phi_2650_ = (dot(_e137_1, _e138_3) < 0.0);
    }
    bool _e142_2 = phi_2650_;
    return _e142_2;
}

float3 PathGgx_u0028_f1_u003b_f1_u003b_f1_u003b_vf3_u003b_vf3_u003b(inout float roughness, inout float nv, inout float nl, inout float3 normal_1_, inout float3 halfVector_1_)
{
    float alpha_1_ = (float)0;
    float alpha2_ = (float)0;
    float3 tangent_3_ = (float3)0;
    float denominator = (float)0;
    float distribution = (float)0;
    float viewMask = (float)0;
    float lightMask = (float)0;
    float visibility = (float)0;

    float _e132_1 = roughness;
    float _e133_2 = roughness;
    alpha_1_ = (_e132_1 * _e133_2);
    float _e135_2 = alpha_1_;
    float _e136_2 = alpha_1_;
    alpha2_ = (_e135_2 * _e136_2);
    float3 _e138_4 = normal_1_;
    float3 _e139_2 = halfVector_1_;
    tangent_3_ = cross(_e138_4, _e139_2);
    float _e141_1 = alpha2_;
    float _e142_3 = alpha2_;
    float3 _e144_1 = tangent_3_;
    float3 _e145_4 = tangent_3_;
    denominator = (_e141_1 + ((1.0 - _e142_3) * dot(_e144_1, _e145_4)));
    float _e149_1 = alpha2_;
    float _e150_4 = denominator;
    float _e152_4 = denominator;
    distribution = (_e149_1 / ((3.1415927 * _e150_4) * _e152_4));
    float _e155_3 = nv;
    float _e156_ = nv;
    float _e158_2 = alpha2_;
    float _e161_ = alpha2_;
    viewMask = sqrt((((_e155_3 * _e156_) * (1.0 - _e158_2)) + _e161_));
    float _e164_2 = nl;
    float _e165_1 = nl;
    float _e167_2 = alpha2_;
    float _e170_2 = alpha2_;
    lightMask = sqrt((((_e164_2 * _e165_1) * (1.0 - _e167_2)) + _e170_2));
    float _e173_2 = nl;
    float _e174_3 = viewMask;
    float _e176_3 = nv;
    float _e177_ = lightMask;
    visibility = (0.5 / ((_e173_2 * _e174_3) + (_e176_3 * _e177_)));
    float _e181_ = distribution;
    float _e182_ = visibility;
    float _e183_1 = distribution;
    float _e184_2 = nv;
    float _e185_1 = viewMask;
    return float3(_e181_, _e182_, (_e183_1 / (2.0 * (_e184_2 + _e185_1))));
}

float3 PathEvaluateDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(inout PathSurface surface_9_, inout float3 view_3_, inout float3 outgoing_1_, inout float pdf)
{
    float3 normal_2_ = (float3)0;
    float nv_1_ = (float)0;
    float nl_1_ = (float)0;
    float eta_2_ = (float)0;
    PathSurface param_19_ = (PathSurface)0;
    bool reflected_1_ = (bool)0;
    float3 visible = (float3)0;
    float3 local_7_ = (float3)0;
    bool refracted = (bool)0;
    float3 sum = (float3)0;
    float3 local_8_ = (float3)0;
    float norm2_ = (float)0;
    float3 halfVector_2_ = (float3)0;
    float3 local_9_ = (float3)0;
    float vh = (float)0;
    float lh = (float)0;
    bool local_10_ = (bool)0;
    float cosine_2_ = (float)0;
    float3 terms = (float3)0;
    float param_20_ = (float)0;
    float param_21_ = (float)0;
    float param_22_ = (float)0;
    float3 param_23_ = (float3)0;
    float3 param_24_ = (float3)0;
    float fresnel = (float)0;
    float param_25_ = (float)0;
    float param_26_ = (float)0;
    bool param_27_ = (bool)0;
    float response = (float)0;
    float conversion = (float)0;
    float radianceScale = (float)0;
    float denominator_1_ = (float)0;
    PathSurface param_28_ = (PathSurface)0;
    bool phi_2157_ = (bool)0;
    bool phi_2187_ = (bool)0;
    bool phi_2257_ = (bool)0;

    pdf = 0.0;
    float3 _e157_4 = surface_9_.normal;
    normal_2_ = _e157_4;
    float3 _e158_3 = normal_2_;
    float3 _e159_3 = view_3_;
    nv_1_ = dot(_e158_3, _e159_3);
    float3 _e161_1 = normal_2_;
    float3 _e162_2 = outgoing_1_;
    nl_1_ = dot(_e161_1, _e162_2);
    float _e164_3 = nv_1_;
    bool _e165_2 = (_e164_3 <= 0.0);
    phi_2157_ = _e165_2;
    if (!(_e165_2)) {
        float _e167_3 = nl_1_;
        float3 _e169_1 = surface_9_.geometric;
        float3 _e170_3 = outgoing_1_;
        phi_2157_ = ((_e167_3 * dot(_e169_1, _e170_3)) <= 0.0);
    }
    bool _e175_ = phi_2157_;
    if (_e175_) {
        return float3(0.0, 0.0, 0.0);
    }
    PathSurface _e176_4 = surface_9_;
    param_19_ = _e176_4;
    const float _e67 = PathRelativeIor_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param_19_);
    eta_2_ = _e67;
    float _e178_1 = nl_1_;
    reflected_1_ = (_e178_1 > 0.0);
    bool _e180_3 = reflected_1_;
    if (_e180_3) {
        float3 _e181_1 = outgoing_1_;
        local_7_ = _e181_1;
    } else {
        float3 _e182_1 = outgoing_1_;
        float3 _e183_2 = normal_2_;
        local_7_ = reflect(_e182_1, _e183_2);
    }
    float3 _e185_2 = local_7_;
    visible = _e185_2;
    bool _e186_2 = reflected_1_;
    bool _e187_1 = !(_e186_2);
    phi_2187_ = _e187_1;
    if (_e187_1) {
        bool _e189_1 = surface_9_.thinWalled;
        phi_2187_ = !(_e189_1);
    }
    bool _e192_1 = phi_2187_;
    refracted = _e192_1;
    bool _e193_1 = refracted;
    if (_e193_1) {
        float3 _e194_1 = view_3_;
        float _e195_1 = eta_2_;
        float3 _e196_2 = outgoing_1_;
        local_8_ = (_e194_1 + (_e196_2 * _e195_1));
    } else {
        float3 _e199_1 = view_3_;
        float3 _e200_1 = visible;
        local_8_ = (_e199_1 + _e200_1);
    }
    float3 _e202_ = local_8_;
    sum = _e202_;
    float3 _e203_ = sum;
    float3 _e204_1 = sum;
    norm2_ = dot(_e203_, _e204_1);
    float _e206_2 = norm2_;
    if (!((_e206_2 > 0.0))) {
        return float3(0.0, 0.0, 0.0);
    }
    float3 _e209_1 = sum;
    float3 _e210_1 = normal_2_;
    if ((dot(_e209_1, _e210_1) < 0.0)) {
        float3 _e213_1 = sum;
        local_9_ = -(_e213_1);
    } else {
        float3 _e215_1 = sum;
        local_9_ = _e215_1;
    }
    float3 _e216_ = local_9_;
    float _e217_ = norm2_;
    halfVector_2_ = (_e216_ / (sqrt(_e217_)).xxx);
    float3 _e221_ = view_3_;
    float3 _e222_2 = halfVector_2_;
    vh = dot(_e221_, _e222_2);
    bool _e224_2 = refracted;
    float3 _e225_1 = outgoing_1_;
    float3 _e226_1 = visible;
    float3 _e229_2 = halfVector_2_;
    lh = dot(((_e224_2).xxx ? _e225_1 : _e226_1), _e229_2);
    float _e231_2 = vh;
    bool _e232_1 = (_e231_2 <= 0.0);
    phi_2257_ = _e232_1;
    if (!(_e232_1)) {
        bool _e234_ = refracted;
        if (_e234_) {
            float _e235_ = lh;
            local_10_ = (_e235_ >= 0.0);
        } else {
            float _e237_1 = lh;
            local_10_ = (_e237_1 <= 0.0);
        }
        bool _e239_1 = local_10_;
        phi_2257_ = _e239_1;
    }
    bool _e241_ = phi_2257_;
    if (_e241_) {
        return float3(0.0, 0.0, 0.0);
    }
    float _e242_ = nl_1_;
    cosine_2_ = abs(_e242_);
    float _e245_1 = surface_9_.roughness;
    param_20_ = _e245_1;
    float _e246_ = nv_1_;
    param_21_ = _e246_;
    float _e247_ = cosine_2_;
    param_22_ = _e247_;
    float3 _e248_1 = normal_2_;
    param_23_ = _e248_1;
    float3 _e249_1 = halfVector_2_;
    param_24_ = _e249_1;
    const float3 _e152 = PathGgx_u0028_f1_u003b_f1_u003b_f1_u003b_vf3_u003b_vf3_u003b(param_20_, param_21_, param_22_, param_23_, param_24_);
    terms = _e152;
    float _e251_1 = vh;
    param_25_ = _e251_1;
    float _e252_1 = eta_2_;
    param_26_ = _e252_1;
    bool _e254_1 = surface_9_.thinWalled;
    param_27_ = _e254_1;
    const float _e157 = PathFresnel_u0028_f1_u003b_f1_u003b_b1_u003b(param_25_, param_26_, param_27_);
    fresnel = _e157;
    float _e257_ = terms.x;
    float _e259_1 = terms.y;
    float _e261_1 = cosine_2_;
    response = ((_e257_ * _e259_1) * _e261_1);
    bool _e263_ = reflected_1_;
    if (_e263_) {
        float _e264_ = fresnel;
        float _e266_ = terms.z;
        pdf = (_e264_ * _e266_);
        float _e268_ = fresnel;
        float _e269_ = response;
        return ((_e268_ * _e269_)).xxx;
    }
    float _e272_ = fresnel;
    if ((_e272_ == 1.0)) {
        return float3(0.0, 0.0, 0.0);
    }
    conversion = 1.0;
    radianceScale = 1.0;
    bool _e274_ = refracted;
    if (_e274_) {
        float _e275_ = lh;
        float _e276_ = vh;
        float _e277_ = eta_2_;
        denominator_1_ = (_e275_ + (_e276_ / _e277_));
        float _e280_ = vh;
        float _e282_ = lh;
        float _e284_ = denominator_1_;
        float _e285_ = denominator_1_;
        conversion = ((4.0 * _e280_) * (-(_e282_) / max((_e284_ * _e285_), 1e-20)));
        float _e290_ = eta_2_;
        float _e291_ = eta_2_;
        radianceScale = (1.0 / (_e290_ * _e291_));
    }
    float _e294_ = fresnel;
    float _e297_ = terms.z;
    float _e299_ = conversion;
    pdf = (((1.0 - _e294_) * _e297_) * _e299_);
    float _e301_ = fresnel;
    PathSurface _e303_ = surface_9_;
    param_28_ = _e303_;
    const float3 _e216 = PathDielectricTint_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param_28_);
    float _e306_ = response;
    float _e307_ = conversion;
    float _e309_ = radianceScale;
    return ((_e216 * (1.0 - _e301_)) * ((_e306_ * _e307_) * _e309_));
}

float3 PathEvaluateReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(inout PathSurface surface_10_, inout float3 view_4_, inout float3 light, inout float pdf_1_)
{
    float nv_2_ = (float)0;
    float nl_2_ = (float)0;
    float diffusePdf = (float)0;
    float3 halfVector_3_ = (float3)0;
    float vh_1_ = (float)0;
    float grazing = (float)0;
    float grazing2_ = (float)0;
    float3 f0_ = (float3)0;
    float3 fresnel_1_ = (float3)0;
    float3 terms_1_ = (float3)0;
    float param_29_ = (float)0;
    float param_30_ = (float)0;
    float param_31_ = (float)0;
    float3 param_32_ = (float3)0;
    float3 param_33_ = (float3)0;
    float probability = (float)0;
    PathSurface param_34_ = (PathSurface)0;
    float grazingView = (float)0;
    float grazingView2_ = (float)0;
    float3 diffuse_1_ = (float3)0;
    bool phi_1689_ = (bool)0;

    pdf_1_ = 0.0;
    float3 _e144_2 = surface_10_.normal;
    float3 _e145_5 = view_4_;
    nv_2_ = dot(_e144_2, _e145_5);
    float3 _e148_2 = surface_10_.normal;
    float3 _e149_2 = light;
    nl_2_ = dot(_e148_2, _e149_2);
    float _e151_2 = nv_2_;
    float _e153_ = nl_2_;
    bool _e155_4 = ((_e151_2 <= 0.0) || (_e153_ <= 0.0));
    phi_1689_ = _e155_4;
    if (!(_e155_4)) {
        float3 _e158_4 = surface_10_.geometric;
        float3 _e159_4 = light;
        phi_1689_ = (dot(_e158_4, _e159_4) <= 0.0);
    }
    bool _e163_2 = phi_1689_;
    if (_e163_2) {
        return float3(0.0, 0.0, 0.0);
    }
    float _e164_4 = nl_2_;
    diffusePdf = (_e164_4 / 3.1415927);
    uint _e167_4 = surface_10_.model;
    if ((_e167_4 != 2u)) {
        float _e169_2 = diffusePdf;
        pdf_1_ = _e169_2;
        float3 _e171_2 = surface_10_.color;
        float _e172_3 = diffusePdf;
        return (_e171_2 * _e172_3);
    }
    float3 _e174_4 = view_4_;
    float3 _e175_1 = light;
    halfVector_3_ = normalize((_e174_4 + _e175_1));
    float3 _e178_2 = view_4_;
    float3 _e179_3 = halfVector_3_;
    vh_1_ = clamp(dot(_e178_2, _e179_3), 0.0, 1.0);
    float _e182_2 = vh_1_;
    grazing = (1.0 - _e182_2);
    float _e184_3 = grazing;
    float _e185_3 = grazing;
    grazing2_ = (_e184_3 * _e185_3);
    float3 _e188_2 = surface_10_.specular;
    float3 _e190_1 = surface_10_.color;
    float _e192_2 = surface_10_.metalness;
    f0_ = lerp(_e188_2, _e190_1, (_e192_2).xxx);
    float3 _e195_2 = f0_;
    float3 _e196_3 = f0_;
    float _e199_2 = grazing2_;
    float _e200_2 = grazing2_;
    float _e202_1 = grazing;
    fresnel_1_ = (_e195_2 + (((1.0).xxx - _e196_3) * ((_e199_2 * _e200_2) * _e202_1)));
    float _e207_ = surface_10_.roughness;
    param_29_ = _e207_;
    float _e208_1 = nv_2_;
    param_30_ = _e208_1;
    float _e209_2 = nl_2_;
    param_31_ = _e209_2;
    float3 _e211_1 = surface_10_.normal;
    param_32_ = _e211_1;
    float3 _e212_1 = halfVector_3_;
    param_33_ = _e212_1;
    const float3 _e108 = PathGgx_u0028_f1_u003b_f1_u003b_f1_u003b_vf3_u003b_vf3_u003b(param_29_, param_30_, param_31_, param_32_, param_33_);
    terms_1_ = _e108;
    PathSurface _e214_1 = surface_10_;
    param_34_ = _e214_1;
    const float _e110 = PathDiffuseProbability_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param_34_);
    probability = _e110;
    float _e216_1 = probability;
    float _e217_1 = diffusePdf;
    float _e219_1 = probability;
    float _e222_3 = terms_1_.z;
    pdf_1_ = ((_e216_1 * _e217_1) + ((1.0 - _e219_1) * _e222_3));
    float _e225_2 = nv_2_;
    float _e229_3 = surface_10_.roughness;
    float _e231_3 = surface_10_.roughness;
    grazingView = ((1.0 - min(_e225_2, 1.0)) * (1.0 - (_e229_3 * _e231_3)));
    float _e235_1 = grazingView;
    float _e236_1 = grazingView;
    grazingView2_ = (_e235_1 * _e236_1);
    float _e239_2 = surface_10_.metalness;
    float3 _e242_1 = surface_10_.specular;
    float3 _e247_1 = surface_10_.color;
    float _e249_2 = grazingView2_;
    float _e250_ = grazingView2_;
    float _e252_2 = grazingView;
    diffuse_1_ = (((((1.0).xxx - _e242_1) * (1.0 - _e239_2)) * _e247_1) * ((1.0 - ((_e249_2 * _e250_) * _e252_2)) / 3.1415927));
    float3 _e257_1 = diffuse_1_;
    float3 _e259_2 = surface_10_.glossScale;
    float3 _e260_1 = fresnel_1_;
    float _e263_1 = terms_1_.x;
    float _e266_1 = terms_1_.y;
    float _e269_1 = nl_2_;
    return ((_e257_1 + (((_e259_2 * _e260_1) * _e263_1) * _e266_1)) * _e269_1);
}

float3 PathEvaluate_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(inout PathSurface surface_11_, inout float3 view_5_, inout float3 outgoing_2_, inout float pdf_2_)
{
    PathSurface param_35_ = (PathSurface)0;
    float3 param_36_ = (float3)0;
    float3 param_37_ = (float3)0;
    float param_38_ = (float)0;
    float3 response_1_ = (float3)0;
    PathSurface param_39_ = (PathSurface)0;
    float3 param_40_ = (float3)0;
    float3 param_41_ = (float3)0;
    float param_42_ = (float)0;
    PathSurface param_43_ = (PathSurface)0;
    float dielectricPdf = (float)0;
    PathSurface param_44_ = (PathSurface)0;
    float3 param_45_ = (float3)0;
    float3 param_46_ = (float3)0;
    float param_47_ = (float)0;
    bool phi_2370_ = (bool)0;

    uint _e140_4 = dispatch.sampling.w;
    bool _e143_3 = !(((_e140_4 & 2u) != 0u));
    phi_2370_ = _e143_3;
    if (!(_e143_3)) {
        float _e146_3 = surface_11_.transmission;
        phi_2370_ = (_e146_3 == 0.0);
    }
    bool _e149_3 = phi_2370_;
    if (_e149_3) {
        PathSurface _e150_5 = surface_11_;
        param_35_ = _e150_5;
        float3 _e151_3 = view_5_;
        param_36_ = _e151_3;
        float3 _e152_5 = outgoing_2_;
        param_37_ = _e152_5;
        const float3 _e38 = PathEvaluateReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(param_35_, param_36_, param_37_, param_38_);
        float _e154_3 = param_38_;
        pdf_2_ = _e154_3;
        return _e38;
    }
    pdf_2_ = 0.0;
    response_1_ = float3(0.0, 0.0, 0.0);
    float _e156_1 = surface_11_.transmission;
    if ((_e156_1 < 1.0)) {
        PathSurface _e158_5 = surface_11_;
        param_39_ = _e158_5;
        float3 _e159_5 = view_5_;
        param_40_ = _e159_5;
        float3 _e160_4 = outgoing_2_;
        param_41_ = _e160_4;
        const float3 _e52 = PathEvaluateReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(param_39_, param_40_, param_41_, param_42_);
        float _e162_3 = param_42_;
        pdf_2_ = _e162_3;
        float _e164_5 = surface_11_.transmission;
        response_1_ = (_e52 * (1.0 - _e164_5));
        float _e168_2 = surface_11_.transmission;
        float _e170_4 = pdf_2_;
        pdf_2_ = (_e170_4 * (1.0 - _e168_2));
    }
    PathSurface _e172_4 = surface_11_;
    param_43_ = _e172_4;
    const bool _e66 = PathRoughDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(param_43_);
    if (_e66) {
        PathSurface _e174_5 = surface_11_;
        param_44_ = _e174_5;
        float3 _e175_2 = view_5_;
        param_45_ = _e175_2;
        float3 _e176_5 = outgoing_2_;
        param_46_ = _e176_5;
        const float3 _e70 = PathEvaluateDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(param_44_, param_45_, param_46_, param_47_);
        float _e178_3 = param_47_;
        dielectricPdf = _e178_3;
        float _e180_4 = surface_11_.transmission;
        float3 _e182_3 = response_1_;
        response_1_ = (_e182_3 + (_e70 * _e180_4));
        float _e184_4 = dielectricPdf;
        float _e186_3 = surface_11_.transmission;
        float _e188_3 = pdf_2_;
        pdf_2_ = (_e188_3 + (_e184_4 * _e186_3));
    }
    float3 _e190_2 = response_1_;
    return _e190_2;
}

float PathLoadCdf_u0028_u1_u003b(inout uint index)
{
    uint _e122_4 = asuint(unnamed_2_.Load(20+0));
    uint _e123_1 = index;
    uint _e127_3 = asuint(unnamed_2_.Load((_e122_4 + _e123_1)*4+0));
    return asfloat(_e127_3);
}

uint naga_div(uint lhs, uint rhs) {
    return lhs / (rhs == 0u ? 1u : rhs);
}

uint naga_mod(uint lhs, uint rhs) {
    return lhs % (rhs == 0u ? 1u : rhs);
}

float3 PathSampleEnvironment_u0028_u1_u003b_b1_u003b(inout uint rng, inout bool uniformEnvironment)
{
    uint param_48_ = (uint)0;
    float phi = (float)0;
    uint param_49_ = (uint)0;
    float y = (float)0;
    uint param_50_ = (uint)0;
    float radius = (float)0;
    float total = (float)0;
    uint param_51_ = (uint)0;
    float selector_2_ = (float)0;
    uint param_52_ = (uint)0;
    uint first_1_ = (uint)0;
    uint last = (uint)0;
    uint mid = (uint)0;
    uint param_53_ = (uint)0;
    float phi_1_ = (float)0;
    uint param_54_ = (uint)0;
    float y_1_ = (float)0;
    uint param_55_ = (uint)0;
    float radius_1_ = (float)0;

    bool _e140_5 = uniformEnvironment;
    if (_e140_5) {
        uint _e141_2 = rng;
        param_48_ = _e141_2;
        const float _e23 = PathRandom_u0028_u1_u003b(param_48_);
        uint _e143_4 = param_48_;
        rng = _e143_4;
        uint _e144_3 = rng;
        param_49_ = _e144_3;
        const float _e26 = PathRandom_u0028_u1_u003b(param_49_);
        uint _e146_4 = param_49_;
        rng = _e146_4;
        phi = (6.2831855 * _e26);
        uint _e148_3 = rng;
        param_50_ = _e148_3;
        const float _e31 = PathRandom_u0028_u1_u003b(param_50_);
        uint _e150_6 = param_50_;
        rng = _e150_6;
        y = ((2.0 * _e31) - 1.0);
        float _e153_1 = y;
        float _e154_4 = y;
        radius = sqrt(max(0.0, (1.0 - (_e153_1 * _e154_4))));
        float _e159_6 = radius;
        float _e160_5 = phi;
        float _e163_3 = y;
        float _e164_6 = radius;
        float _e165_3 = phi;
        return float3((_e159_6 * cos(_e160_5)), _e163_3, (_e164_6 * sin(_e165_3)));
    }
    param_51_ = 32767u;
    const float _e56 = PathLoadCdf_u0028_u1_u003b(param_51_);
    total = _e56;
    uint _e170_5 = rng;
    param_52_ = _e170_5;
    const float _e58 = PathRandom_u0028_u1_u003b(param_52_);
    uint _e172_5 = param_52_;
    rng = _e172_5;
    float _e173_3 = total;
    float _e175_3 = total;
    selector_2_ = min((_e58 * _e173_3), asfloat((asuint(_e175_3) - 1u)));
    first_1_ = 0u;
    last = 32768u;
    uint2 loop_bound = uint2(4294967295u, 4294967295u);
    while(true) {
        if (all(loop_bound == uint2(0u, 0u))) { break; }
        loop_bound -= uint2(loop_bound.y == 0u, 1u);
        uint _e180_5 = first_1_;
        uint _e181_2 = last;
        if ((_e180_5 < _e181_2)) {
            uint _e183_3 = first_1_;
            uint _e184_5 = last;
            uint _e185_4 = first_1_;
            mid = (_e183_3 + naga_div((_e184_5 - _e185_4), 2u));
            uint _e189_2 = mid;
            param_53_ = _e189_2;
            const float _e81 = PathLoadCdf_u0028_u1_u003b(param_53_);
            float _e191_2 = selector_2_;
            if ((_e81 <= _e191_2)) {
                uint _e193_2 = mid;
                first_1_ = (_e193_2 + 1u);
            } else {
                uint _e195_3 = mid;
                last = _e195_3;
            }
            continue;
        } else {
            break;
        }
    }
    uint _e196_4 = first_1_;
    uint _e199_3 = rng;
    param_54_ = _e199_3;
    const float _e90 = PathRandom_u0028_u1_u003b(param_54_);
    uint _e201_2 = param_54_;
    rng = _e201_2;
    phi_1_ = ((float(naga_mod(_e196_4, 256u)) + _e90) * 0.024543693);
    uint _e204_2 = first_1_;
    uint _e207_1 = rng;
    param_55_ = _e207_1;
    const float _e100 = PathRandom_u0028_u1_u003b(param_55_);
    uint _e209_3 = param_55_;
    rng = _e209_3;
    y_1_ = (((2.0 * (float(naga_div(_e204_2, 256u)) + _e100)) / 128.0) - 1.0);
    float _e214_2 = y_1_;
    float _e215_2 = y_1_;
    radius_1_ = sqrt(max(0.0, (1.0 - (_e214_2 * _e215_2))));
    float _e220_2 = radius_1_;
    float _e221_1 = phi_1_;
    float _e224_3 = y_1_;
    float _e225_3 = radius_1_;
    float _e226_2 = phi_1_;
    return float3((_e220_2 * cos(_e221_1)), _e224_3, (_e225_3 * sin(_e226_2)));
}

float3 PathTransmittance_u0028_vf3_u003b_f1_u003b(inout float3 absorption, inout float distance_)
{
    float3 local_11_ = (float3)0;

    float3 _e122_5 = absorption;
    if (!(any((_e122_5 > float3(0.0, 0.0, 0.0))))) {
        return float3(1.0, 1.0, 1.0);
    }
    float _e126_2 = distance_;
    if ((_e126_2 < 3e38)) {
        float3 _e128_4 = absorption;
        float _e130_2 = distance_;
        local_11_ = exp((-(_e128_4) * _e130_2));
    } else {
        float3 _e133_3 = absorption;
        local_11_ = ((_e133_3 == float3(0.0, 0.0, 0.0)) ? float3(1.0, 1.0, 1.0) : float3(0.0, 0.0, 0.0));
    }
    float3 _e136_3 = local_11_;
    return _e136_3;
}

float3 PathDirect_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_struct_u002d_PathLight_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf41_u003b_vf3_u003b_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(inout PathSurface surface_12_, inout float3 view_6_, inout PathLight light_1_, inout float3 absorption_1_, inout TraceRay_ shadow, inout uint rng_1_)
{
    bool rectangle = (bool)0;
    float3 direction_2_ = (float3)0;
    float distance_1_ = (float)0;
    float3 energy = (float3)0;
    float3 point_ = (float3)0;
    float3 halfWidth = (float3)0;
    float3 halfHeight = (float3)0;
    float u = (float)0;
    uint param_56_ = (uint)0;
    float v = (float)0;
    uint param_57_ = (uint)0;
    float3 offset = (float3)0;
    float param_58_ = (float)0;
    float projected_1_ = (float)0;
    float radius_2_ = (float)0;
    float squared = (float)0;
    float edge = (float)0;
    float angle = (float)0;
    float decay = (float)0;
    float falloff = (float)0;
    float local_12_ = (float)0;
    float coordinate = (float)0;
    float3 response_2_ = (float3)0;
    float pdf_3_ = (float)0;
    PathSurface param_59_ = (PathSurface)0;
    float3 param_60_ = (float3)0;
    float3 param_61_ = (float3)0;
    float param_62_ = (float)0;
    float3 medium = (float3)0;
    PathSurface param_63_ = (PathSurface)0;
    float3 param_64_ = (float3)0;
    float3 local_13_ = (float3)0;
    float3 local_14_ = (float3)0;
    float3 value_3_ = (float3)0;
    float3 param_65_ = (float3)0;
    float param_66_ = (float)0;
    PathSurface param_67_ = (PathSurface)0;
    float3 param_68_ = (float3)0;
    float param_69_ = (float)0;
    bool phi_2758_ = (bool)0;
    bool phi_2775_ = (bool)0;
    bool phi_2832_ = (bool)0;

    shadow = ConstructTraceRay_(float4(0.0, 0.0, 0.0, 0.0), float4(0.0, 0.0, 0.0, 0.0));
    uint _e166_3 = dispatch.sampling.w;
    bool _e168_3 = ((_e166_3 & 16u) != 0u);
    phi_2758_ = _e168_3;
    if (_e168_3) {
        float _e171_3 = light_1_.decay.y;
        phi_2758_ = (_e171_3 != 0.0);
    }
    bool _e174_6 = phi_2758_;
    rectangle = _e174_6;
    float4 _e176_6 = light_1_.position;
    direction_2_ = _e176_6.xyz;
    distance_1_ = 3e38;
    float4 _e179_4 = light_1_.energy;
    energy = _e179_4.xyz;
    bool _e181_3 = rectangle;
    phi_2775_ = _e181_3;
    if (!(_e181_3)) {
        float _e185_5 = light_1_.position.w;
        phi_2775_ = (_e185_5 >= 0.0);
    }
    bool _e188_4 = phi_2775_;
    if (_e188_4) {
        float3 _e189_3 = direction_2_;
        point_ = _e189_3;
        halfWidth = float3(0.0, 0.0, 0.0);
        halfHeight = float3(0.0, 0.0, 0.0);
        bool _e190_3 = rectangle;
        if (_e190_3) {
            float _e193_3 = light_1_.position.w;
            float _e196_5 = light_1_.energy.w;
            float _e199_4 = light_1_.cone.w;
            halfWidth = float3(_e193_3, _e196_5, _e199_4);
            float4 _e202_2 = light_1_.cone;
            halfHeight = _e202_2.xyz;
            uint _e204_3 = rng_1_;
            param_56_ = _e204_3;
            const float _e112 = PathRandom_u0028_u1_u003b(param_56_);
            uint _e206_3 = param_56_;
            rng_1_ = _e206_3;
            u = ((_e112 * 2.0) - 1.0);
            uint _e209_4 = rng_1_;
            param_57_ = _e209_4;
            const float _e119 = PathRandom_u0028_u1_u003b(param_57_);
            uint _e211_2 = param_57_;
            rng_1_ = _e211_2;
            v = ((_e119 * 2.0) - 1.0);
            float _e214_3 = u;
            float3 _e215_3 = halfWidth;
            float _e217_2 = v;
            float3 _e218_1 = halfHeight;
            float3 _e221_2 = point_;
            point_ = (_e221_2 + ((_e215_3 * _e214_3) + (_e218_1 * _e217_2)));
        }
        float3 _e223_ = point_;
        float3 _e225_4 = surface_12_.position;
        offset = (_e223_ - _e225_4);
        float3 _e227_ = offset;
        distance_1_ = length(_e227_);
        float _e229_4 = distance_1_;
        bool _e230_ = (_e229_4 > 1e-6);
        phi_2832_ = _e230_;
        if (_e230_) {
            float _e231_4 = distance_1_;
            param_58_ = _e231_4;
            const bool _e144 = PathIsFinite_u0028_f1_u003b(param_58_);
            phi_2832_ = _e144;
        }
        bool _e234_1 = phi_2832_;
        if (!(_e234_1)) {
            return float3(0.0, 0.0, 0.0);
        }
        float3 _e236_2 = offset;
        float _e237_2 = distance_1_;
        direction_2_ = (_e236_2 / (_e237_2).xxx);
        bool _e240_1 = rectangle;
        if (_e240_1) {
            float3 _e241_1 = direction_2_;
            float3 _e242_2 = halfWidth;
            float3 _e243_ = halfHeight;
            projected_1_ = dot(_e241_1, cross(_e242_2, _e243_));
            float _e246_1 = projected_1_;
            if (!((_e246_1 > 0.0))) {
                return float3(0.0, 0.0, 0.0);
            }
            float _e249_3 = projected_1_;
            float _e251_2 = distance_1_;
            float _e252_3 = distance_1_;
            float3 _e255_1 = energy;
            energy = (_e255_1 * ((4.0 * _e249_3) / (_e251_2 * _e252_3)));
        } else {
            float _e259_3 = light_1_.position.w;
            if ((_e259_3 > 0.0)) {
                float _e261_2 = distance_1_;
                float _e264_1 = light_1_.position.w;
                if ((_e261_2 >= _e264_1)) {
                    return float3(0.0, 0.0, 0.0);
                }
                float _e266_2 = distance_1_;
                float _e269_2 = light_1_.position.w;
                radius_2_ = (_e266_2 / _e269_2);
                float _e271_ = radius_2_;
                float _e272_1 = radius_2_;
                squared = (_e271_ * _e272_1);
                float _e274_1 = squared;
                float _e275_1 = squared;
                edge = (1.0 - (_e274_1 * _e275_1));
                float _e278_ = edge;
                float _e279_ = edge;
                float3 _e281_ = energy;
                energy = (_e281_ * (_e278_ * _e279_));
            }
            float _e285_1 = light_1_.cone.w;
            if ((_e285_1 > 0.0)) {
                float3 _e287_ = direction_2_;
                float4 _e290_1 = light_1_.cone;
                angle = dot(-(_e287_), _e290_1.xyz);
                float _e293_ = angle;
                float _e296_ = light_1_.cone.w;
                if (!((_e293_ >= _e296_))) {
                    return float3(0.0, 0.0, 0.0);
                }
                float _e301_1 = light_1_.energy.w;
                float _e304_ = light_1_.cone.w;
                if ((_e301_1 > _e304_)) {
                    float _e308_ = light_1_.cone.w;
                    float _e311_ = light_1_.energy.w;
                    float _e312_ = angle;
                    float3 _e314_ = energy;
                    energy = (_e314_ * smoothstep(_e308_, _e311_, _e312_));
                }
            }
            float _e318_ = light_1_.decay.x;
            decay = max(0.0, _e318_);
            float _e320_ = decay;
            if ((_e320_ == 2.0)) {
                float _e322_ = distance_1_;
                float _e323_ = distance_1_;
                local_12_ = (_e322_ * _e323_);
            } else {
                float _e325_ = distance_1_;
                float _e326_ = decay;
                local_12_ = pow(_e325_, _e326_);
            }
            float _e328_ = local_12_;
            falloff = _e328_;
            float _e329_ = falloff;
            float3 _e331_ = energy;
            energy = (_e331_ / (max(0.01, _e329_)).xxx);
        }
    }
    uint _e335_ = surface_12_.model;
    bool _e337_ = rectangle;
    if (((_e335_ == 3u) && !(_e337_))) {
        float3 _e341_ = surface_12_.normal;
        float3 _e342_ = direction_2_;
        coordinate = clamp((0.5 + (0.5 * dot(_e341_, _e342_))), 0.0, 1.0);
        float3 _e348_ = surface_12_.color;
        float _e349_ = coordinate;
        response_2_ = (_e348_ * ((0.7 + (0.3 * smoothstep(0.699999, 0.700001, _e349_))) / 3.1415927));
    } else {
        PathSurface _e355_ = surface_12_;
        param_59_ = _e355_;
        float3 _e356_ = view_6_;
        param_60_ = _e356_;
        float3 _e357_ = direction_2_;
        param_61_ = _e357_;
        const float3 _e303 = PathEvaluate_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(param_59_, param_60_, param_61_, param_62_);
        float _e359_ = param_62_;
        pdf_3_ = _e359_;
        response_2_ = _e303;
    }
    PathSurface _e360_ = surface_12_;
    param_63_ = _e360_;
    float3 _e361_ = direction_2_;
    param_64_ = _e361_;
    const bool _e307 = PathCrossesVolume_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b(param_63_, param_64_);
    if (_e307) {
        bool _e364_ = surface_12_.front;
        if (_e364_) {
            float3 _e366_ = surface_12_.absorption;
            local_14_ = _e366_;
        } else {
            local_14_ = float3(0.0, 0.0, 0.0);
        }
        float3 _e367_ = local_14_;
        local_13_ = _e367_;
    } else {
        float3 _e368_ = absorption_1_;
        local_13_ = _e368_;
    }
    float3 _e369_ = local_13_;
    medium = _e369_;
    float3 _e370_ = response_2_;
    float3 _e371_ = energy;
    float3 _e373_ = medium;
    param_65_ = _e373_;
    float _e374_ = distance_1_;
    param_66_ = _e374_;
    const float3 _e323 = PathTransmittance_u0028_vf3_u003b_f1_u003b(param_65_, param_66_);
    value_3_ = ((_e370_ * _e371_) * _e323);
    float3 _e377_ = value_3_;
    if (any((_e377_ != float3(0.0, 0.0, 0.0)))) {
        PathSurface _e380_ = surface_12_;
        param_67_ = _e380_;
        float3 _e381_ = direction_2_;
        param_68_ = _e381_;
        float _e382_ = distance_1_;
        param_69_ = _e382_;
        const TraceRay_ _e336 = PathSpawnRay_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_f1_u003b(param_67_, param_68_, param_69_);
        shadow = _e336;
    }
    float3 _e384_ = value_3_;
    return _e384_;
}

uint4 PathReadWords_u0028_u1_u003b(inout uint index_1_)
{
    uint _e120_1 = index_1_;
    uint _e123_2 = asuint(unnamed_2_.Load(_e120_1*4+0));
    uint _e124_4 = index_1_;
    uint _e128_5 = asuint(unnamed_2_.Load((_e124_4 + 1u)*4+0));
    uint _e129_2 = index_1_;
    uint _e133_4 = asuint(unnamed_2_.Load((_e129_2 + 2u)*4+0));
    uint _e134_3 = index_1_;
    uint _e138_5 = asuint(unnamed_2_.Load((_e134_3 + 3u)*4+0));
    return uint4(_e123_2, _e128_5, _e133_4, _e138_5);
}

float4 PathReadVector_u0028_u1_u003b(inout uint index_2_)
{
    uint param_70_ = (uint)0;

    uint _e121_3 = index_2_;
    param_70_ = _e121_3;
    const uint4 _e3 = PathReadWords_u0028_u1_u003b(param_70_);
    return asfloat(_e3);
}

PathLight ConstructPathLight(float4 arg0, float4 arg1, float4 arg2, float4 arg3) {
    PathLight ret = (PathLight)0;
    ret.position = arg0;
    ret.energy = arg1;
    ret.cone = arg2;
    ret.decay = arg3;
    return ret;
}

PathLight PathLoadLight_u0028_u1_u003b(inout uint index_3_)
{
    uint start = (uint)0;
    uint param_71_ = (uint)0;
    uint param_72_ = (uint)0;
    uint param_73_ = (uint)0;
    uint param_74_ = (uint)0;

    uint _e127_4 = asuint(unnamed_2_.Load(16+0));
    uint _e128_6 = index_3_;
    start = (_e127_4 + (16u * _e128_6));
    uint _e131_5 = start;
    param_71_ = _e131_5;
    const float4 _e15 = PathReadVector_u0028_u1_u003b(param_71_);
    uint _e133_5 = start;
    param_72_ = (_e133_5 + 4u);
    const float4 _e19 = PathReadVector_u0028_u1_u003b(param_72_);
    uint _e136_4 = start;
    param_73_ = (_e136_4 + 8u);
    const float4 _e23 = PathReadVector_u0028_u1_u003b(param_73_);
    uint _e139_3 = start;
    param_74_ = (_e139_3 + 12u);
    const float4 _e27 = PathReadVector_u0028_u1_u003b(param_74_);
    const PathLight pathlight = ConstructPathLight(_e15, _e19, _e23, _e27);
    return pathlight;
}

float3 PathAmbient_u0028_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_vf3_u003b(inout PathView view_7_, inout float3 normal_3_)
{
    float3 light_2_ = (float3)0;
    uint index_4_ = (uint)0;
    float x = (float)0;
    float y_2_ = (float)0;
    float z = (float)0;

    float4 _e127_5 = view_7_.ambient;
    light_2_ = _e127_5.xyz;
    float _e131_6 = view_7_.ambient.w;
    if ((_e131_6 >= 1.0)) {
        index_4_ = 0u;
        uint2 loop_bound_1 = uint2(4294967295u, 4294967295u);
        bool loop_init = true;
        while(true) {
            if (all(loop_bound_1 == uint2(0u, 0u))) { break; }
            loop_bound_1 -= uint2(loop_bound_1.y == 0u, 1u);
            if (!loop_init) {
                uint _e146_5 = index_4_;
                index_4_ = (_e146_5 + asuint(int(1)));
            }
            loop_init = false;
            uint _e133_6 = index_4_;
            if ((_e133_6 < 3u)) {
                uint _e135_3 = index_4_;
                float4 _e138_6 = view_7_.gradient[min(uint(_e135_3), 2u)];
                uint _e140_6 = index_4_;
                float _e142_4 = normal_3_[min(uint(_e140_6), 2u)];
                float3 _e144_4 = light_2_;
                light_2_ = (_e144_4 + (_e138_6.xyz * _e142_4));
                continue;
            } else {
                break;
            }
        }
    }
    float _e151_4 = view_7_.ambient.w;
    if ((_e151_4 >= 2.0)) {
        float _e154_5 = normal_3_.x;
        x = _e154_5;
        float _e156_2 = normal_3_.y;
        y_2_ = _e156_2;
        float _e158_6 = normal_3_.z;
        z = _e158_6;
        float4 _e161_2 = view_7_.curvature[0];
        float _e163_4 = x;
        float _e164_7 = y_2_;
        float4 _e169_3 = view_7_.curvature[1];
        float _e171_4 = y_2_;
        float _e172_6 = z;
        float4 _e178_4 = view_7_.curvature[2];
        float _e180_6 = z;
        float _e181_4 = z;
        float4 _e187_2 = view_7_.curvature[3];
        float _e189_4 = x;
        float _e190_4 = z;
        float4 _e196_6 = view_7_.curvature[4];
        float _e198_1 = x;
        float _e199_5 = x;
        float _e201_3 = y_2_;
        float _e202_3 = y_2_;
        float3 _e207_2 = light_2_;
        light_2_ = (_e207_2 + (((((_e161_2.xyz * (_e163_4 * _e164_7)) + (_e169_3.xyz * (_e171_4 * _e172_6))) + (_e178_4.xyz * (_e180_6 * _e181_4))) + (_e187_2.xyz * (_e189_4 * _e190_4))) + (_e196_6.xyz * ((_e198_1 * _e199_5) - (_e201_3 * _e202_3)))));
    }
    float3 _e209_5 = light_2_;
    return max(_e209_5, (0.0).xxx);
}

float PathGgxEnergy_u0028_u1_u003b(inout uint index_5_)
{
    uint _e122_6 = asuint(unnamed_2_.Load(0+0));
    uint _e124_5 = index_5_;
    uint _e128_7 = asuint(unnamed_2_.Load(((_e122_6 + 68u) + _e124_5)*4+0));
    return asfloat(_e128_7);
}

uint naga_f2u32(float value) {
    return uint(clamp(value, 0.0, 4294967000.0));
}

float3 PathMetalScale_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_f1_u003b(inout PathSurface surface_13_, inout float cosine_3_)
{
    float x_1_ = (float)0;
    float y_3_ = (float)0;
    uint a = (uint)0;
    uint b = (uint)0;
    uint top = (uint)0;
    uint bottom = (uint)0;
    float energy_1_ = (float)0;
    uint param_75_ = (uint)0;
    uint param_76_ = (uint)0;
    uint param_77_ = (uint)0;
    uint param_78_ = (uint)0;
    float average = (float)0;
    uint param_79_ = (uint)0;
    uint param_80_ = (uint)0;
    float3 f0_1_ = (float3)0;
    float3 fresnel_2_ = (float3)0;
    float3 multiple = (float3)0;

    float _e139_4 = surface_13_.roughness;
    x_1_ = clamp(((16.0 * _e139_4) - 0.5), 0.0, 15.0);
    float _e143_5 = cosine_3_;
    y_3_ = clamp(((16.0 * _e143_5) - 0.5), 0.0, 15.0);
    float _e147_3 = x_1_;
    a = naga_f2u32(_e147_3);
    uint _e149_4 = a;
    b = min((_e149_4 + 1u), 15u);
    float _e152_6 = y_3_;
    top = (naga_f2u32(_e152_6) * 16u);
    uint _e155_5 = top;
    bottom = min((_e155_5 + 16u), 240u);
    uint _e158_7 = top;
    uint _e159_7 = a;
    param_75_ = (_e158_7 + _e159_7);
    const float _e55 = PathGgxEnergy_u0028_u1_u003b(param_75_);
    uint _e162_4 = top;
    uint _e163_5 = b;
    param_76_ = (_e162_4 + _e163_5);
    const float _e59 = PathGgxEnergy_u0028_u1_u003b(param_76_);
    float _e166_4 = x_1_;
    uint _e167_5 = a;
    uint _e171_5 = bottom;
    uint _e172_7 = a;
    param_77_ = (_e171_5 + _e172_7);
    const float _e65 = PathGgxEnergy_u0028_u1_u003b(param_77_);
    uint _e175_4 = bottom;
    uint _e176_7 = b;
    param_78_ = (_e175_4 + _e176_7);
    const float _e69 = PathGgxEnergy_u0028_u1_u003b(param_78_);
    float _e179_5 = x_1_;
    uint _e180_7 = a;
    float _e184_6 = y_3_;
    float _e185_6 = y_3_;
    energy_1_ = lerp(lerp(_e55, _e59, (_e166_4 - float(_e167_5))), lerp(_e65, _e69, (_e179_5 - float(_e180_7))), (_e184_6 - floor(_e185_6)));
    uint _e189_5 = a;
    param_79_ = (256u + _e189_5);
    const float _e86 = PathGgxEnergy_u0028_u1_u003b(param_79_);
    uint _e192_3 = b;
    param_80_ = (256u + _e192_3);
    const float _e90 = PathGgxEnergy_u0028_u1_u003b(param_80_);
    float _e195_4 = x_1_;
    uint _e196_7 = a;
    average = lerp(_e86, _e90, (_e195_4 - float(_e196_7)));
    float3 _e201_4 = surface_13_.color;
    f0_1_ = min(_e201_4, (1.0).xxx);
    float3 _e204_4 = f0_1_;
    float3 _e205_1 = f0_1_;
    fresnel_2_ = (_e204_4 + (((1.0).xxx - _e205_1) / (21.0).xxx));
    float3 _e211_3 = fresnel_2_;
    float _e212_2 = average;
    float3 _e214_4 = fresnel_2_;
    float _e215_4 = average;
    multiple = ((_e211_3 * _e212_2) / ((1.0).xxx - (_e214_4 * (1.0 - _e215_4))));
    float _e222_4 = surface_13_.metalness;
    float3 _e223_1 = multiple;
    float _e225_5 = energy_1_;
    return (float3(1.0, 1.0, 1.0) + ((_e223_1 * _e222_4) * ((1.0 / _e225_5) - 1.0)));
}

float4 PathLoadAttribute_u0028_u1_u003b(inout uint index_6_)
{
    uint param_81_ = (uint)0;

    uint _e123_3 = asuint(unnamed_2_.Load(4+0));
    uint _e124_6 = index_6_;
    param_81_ = (_e123_3 + (4u * _e124_6));
    const float4 _e10 = PathReadVector_u0028_u1_u003b(param_81_);
    return _e10;
}

float4 PathVertexColor_u0028_vu3_u003b_vf3_u003b_u1_u003b(inout uint3 indices_, inout float3 weights, inout uint colorBase)
{
    uint param_82_ = (uint)0;
    uint param_83_ = (uint)0;
    uint param_84_ = (uint)0;

    uint _e125_2 = colorBase;
    if ((_e125_2 == 0u)) {
        return float4(1.0, 1.0, 1.0, 1.0);
    }
    uint _e127_6 = colorBase;
    uint _e129_3 = indices_.x;
    param_82_ = (_e127_6 + _e129_3);
    const float4 _e18 = PathLoadAttribute_u0028_u1_u003b(param_82_);
    float _e133_7 = weights.x;
    uint _e135_4 = colorBase;
    uint _e137_2 = indices_.y;
    param_83_ = (_e135_4 + _e137_2);
    const float4 _e25 = PathLoadAttribute_u0028_u1_u003b(param_83_);
    float _e141_3 = weights.y;
    uint _e144_5 = colorBase;
    uint _e146_6 = indices_.z;
    param_84_ = (_e144_5 + _e146_6);
    const float4 _e32 = PathLoadAttribute_u0028_u1_u003b(param_84_);
    float _e150_7 = weights.z;
    return (((_e18 * _e133_7) + (_e25 * _e141_3)) + (_e32 * _e150_7));
}

float3 PathBarycentric_u0028_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b(inout TraceHit hit)
{
    float _e121_4 = hit.u;
    float _e124_7 = hit.v;
    float _e127_7 = hit.u;
    float _e129_4 = hit.v;
    return float3(((1.0 - _e121_4) - _e124_7), _e127_7, _e129_4);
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

PathMaterial PathLoadMaterial_u0028_u1_u003b(inout uint index_7_)
{
    uint start_1_ = (uint)0;
    uint param_85_ = (uint)0;
    uint param_86_ = (uint)0;
    uint param_87_ = (uint)0;
    uint param_88_ = (uint)0;
    uint param_89_ = (uint)0;

    uint _e128_8 = asuint(unnamed_2_.Load(12+0));
    uint _e129_5 = index_7_;
    start_1_ = (_e128_8 + (20u * _e129_5));
    uint _e132_2 = start_1_;
    param_85_ = _e132_2;
    const float4 _e16 = PathReadVector_u0028_u1_u003b(param_85_);
    uint _e134_4 = start_1_;
    param_86_ = (_e134_4 + 4u);
    const float4 _e20 = PathReadVector_u0028_u1_u003b(param_86_);
    uint _e137_3 = start_1_;
    param_87_ = (_e137_3 + 8u);
    const float4 _e24 = PathReadVector_u0028_u1_u003b(param_87_);
    uint _e140_7 = start_1_;
    param_88_ = (_e140_7 + 12u);
    const float4 _e28 = PathReadVector_u0028_u1_u003b(param_88_);
    uint _e143_6 = start_1_;
    param_89_ = (_e143_6 + 16u);
    const float4 _e32 = PathReadVector_u0028_u1_u003b(param_89_);
    const PathMaterial pathmaterial = ConstructPathMaterial(_e16, _e20, _e24, _e28, _e32);
    return pathmaterial;
}

PathFace ConstructPathFace(uint4 arg0, uint4 arg1) {
    PathFace ret = (PathFace)0;
    ret.verticesAndMaterial = arg0;
    ret.geometricBits = arg1;
    return ret;
}

PathFace PathLoadFace_u0028_u1_u003b(inout uint index_8_)
{
    uint start_2_ = (uint)0;
    uint param_90_ = (uint)0;
    uint param_91_ = (uint)0;

    uint _e125_3 = asuint(unnamed_2_.Load(8+0));
    uint _e126_3 = index_8_;
    start_2_ = (_e125_3 + (8u * _e126_3));
    uint _e129_6 = start_2_;
    param_90_ = _e129_6;
    const uint4 _e13 = PathReadWords_u0028_u1_u003b(param_90_);
    uint _e131_7 = start_2_;
    param_91_ = (_e131_7 + 4u);
    const uint4 _e17 = PathReadWords_u0028_u1_u003b(param_91_);
    const PathFace pathface = ConstructPathFace(_e13, _e17);
    return pathface;
}

PathSurface ConstructPathSurface(float3 arg0, float3 arg1, float3 arg2, float3 arg3, float3 arg4, float arg5, float arg6, uint arg7, float3 arg8, float arg9, float arg10, bool arg11, bool arg12, float3 arg13) {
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
    ret.front = arg12;
    ret.glossScale = arg13;
    return ret;
}

PathSurface PathReadSurface_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b(inout TraceRay_ ray, inout TraceHit hit_1_)
{
    PathFace face = (PathFace)0;
    uint param_92_ = (uint)0;
    PathMaterial material = (PathMaterial)0;
    uint param_93_ = (uint)0;
    uint3 indices_1_ = (uint3)0;
    float3 weights_1_ = (float3)0;
    TraceHit param_94_ = (TraceHit)0;
    float3 geometric = (float3)0;
    bool front = (bool)0;
    float3 local_15_ = (float3)0;
    float3 normal_4_ = (float3)0;
    float3 interpolated = (float3)0;
    uint param_95_ = (uint)0;
    uint param_96_ = (uint)0;
    uint param_97_ = (uint)0;
    float norm2_1_ = (float)0;
    float param_98_ = (float)0;
    float3 candidate = (float3)0;
    float3 local_16_ = (float3)0;
    uint3 param_99_ = (uint3)0;
    float3 param_100_ = (float3)0;
    uint param_101_ = (uint)0;
    bool phi_1335_ = (bool)0;
    bool phi_1363_ = (bool)0;

    uint _e144_6 = hit_1_.primitiveIndex;
    param_92_ = _e144_6;
    const PathFace _e28 = PathLoadFace_u0028_u1_u003b(param_92_);
    face = _e28;
    uint _e148_4 = face.verticesAndMaterial.w;
    param_93_ = _e148_4;
    const PathMaterial _e32 = PathLoadMaterial_u0028_u1_u003b(param_93_);
    material = _e32;
    uint4 _e151_5 = face.verticesAndMaterial;
    indices_1_ = _e151_5.xyz;
    TraceHit _e153_2 = hit_1_;
    param_94_ = _e153_2;
    const float3 _e37 = PathBarycentric_u0028_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b(param_94_);
    weights_1_ = _e37;
    uint4 _e156_3 = face.geometricBits;
    geometric = asfloat(_e156_3).xyz;
    float4 _e160_6 = ray.direction;
    float3 _e162_5 = geometric;
    front = (dot(_e160_6.xyz, _e162_5) < 0.0);
    bool _e165_4 = front;
    if (_e165_4) {
        float3 _e166_5 = geometric;
        local_15_ = _e166_5;
    } else {
        float3 _e167_6 = geometric;
        local_15_ = -(_e167_6);
    }
    float3 _e169_4 = local_15_;
    geometric = _e169_4;
    float3 _e170_6 = geometric;
    normal_4_ = _e170_6;
    float _e173_4 = material.coverageFlagsModel.z;
    if (((naga_f2u32(_e173_4) & 4u) == 0u)) {
        uint _e178_5 = indices_1_.x;
        param_95_ = _e178_5;
        const float4 _e65 = PathLoadAttribute_u0028_u1_u003b(param_95_);
        float _e182_4 = weights_1_.x;
        uint _e185_7 = indices_1_.y;
        param_96_ = _e185_7;
        const float4 _e70 = PathLoadAttribute_u0028_u1_u003b(param_96_);
        float _e189_6 = weights_1_.y;
        uint _e193_4 = indices_1_.z;
        param_97_ = _e193_4;
        const float4 _e75 = PathLoadAttribute_u0028_u1_u003b(param_97_);
        float _e197_1 = weights_1_.z;
        interpolated = (((_e65.xyz * _e182_4) + (_e70.xyz * _e189_6)) + (_e75.xyz * _e197_1));
        float3 _e200_3 = interpolated;
        float3 _e201_5 = interpolated;
        norm2_1_ = dot(_e200_3, _e201_5);
        float _e203_1 = norm2_1_;
        bool _e204_5 = (_e203_1 > 0.0);
        phi_1335_ = _e204_5;
        if (_e204_5) {
            float _e205_2 = norm2_1_;
            param_98_ = _e205_2;
            const bool _e93 = PathIsFinite_u0028_f1_u003b(param_98_);
            phi_1335_ = _e93;
        }
        bool _e208_2 = phi_1335_;
        if (_e208_2) {
            bool _e209_6 = front;
            if (_e209_6) {
                float3 _e210_2 = interpolated;
                local_16_ = _e210_2;
            } else {
                float3 _e211_4 = interpolated;
                local_16_ = -(_e211_4);
            }
            float3 _e213_2 = local_16_;
            float _e214_5 = norm2_1_;
            candidate = (_e213_2 * rsqrt(_e214_5));
            float3 _e217_3 = candidate;
            float3 _e218_2 = geometric;
            bool _e220_3 = (dot(_e217_3, _e218_2) > 0.0);
            phi_1363_ = _e220_3;
            if (_e220_3) {
                float3 _e221_3 = candidate;
                float4 _e223_2 = ray.direction;
                phi_1363_ = (dot(_e221_3, _e223_2.xyz) < 0.0);
            }
            bool _e228_1 = phi_1363_;
            if (_e228_1) {
                float3 _e229_5 = candidate;
                normal_4_ = _e229_5;
            }
        }
    }
    float4 _e231_5 = ray.origin;
    float _e234_2 = hit_1_.distance_;
    float4 _e236_3 = ray.direction;
    float3 _e240_2 = normal_4_;
    float3 _e241_2 = geometric;
    float4 _e243_1 = material.colorRoughness;
    uint3 _e245_2 = indices_1_;
    param_99_ = _e245_2;
    float3 _e246_2 = weights_1_;
    param_100_ = _e246_2;
    uint _e249_4 = face.geometricBits.w;
    param_101_ = _e249_4;
    const float4 _e132 = PathVertexColor_u0028_vu3_u003b_vf3_u003b_u1_u003b(param_99_, param_100_, param_101_);
    float4 _e256_ = material.specularMetalness;
    float _e260_2 = material.colorRoughness.w;
    float _e263_2 = material.specularMetalness.w;
    float _e266_3 = material.coverageFlagsModel.w;
    float4 _e269_3 = material.absorption;
    float _e273_ = material.transmissionIorThin.x;
    float _e276_1 = material.transmissionIorThin.y;
    float _e279_1 = material.transmissionIorThin.z;
    bool _e281_1 = front;
    const PathSurface pathsurface = ConstructPathSurface((_e231_5.xyz + (_e236_3.xyz * _e234_2)), _e240_2, _e241_2, max((_e243_1.xyz * _e132.xyz), (0.0).xxx), _e256_.xyz, _e260_2, _e263_2, naga_f2u32(_e266_3), _e269_3.xyz, _e273_, _e276_1, (_e279_1 != 0.0), _e281_1, float3(1.0, 1.0, 1.0));
    return pathsurface;
}

float PathMisWeight_u0028_f1_u003b_f1_u003b(inout float sampled, inout float alternative)
{
    float ratio_1_ = (float)0;

    float _e122_7 = alternative;
    if (!((_e122_7 > 0.0))) {
        return 1.0;
    }
    float _e125_4 = alternative;
    float _e126_4 = sampled;
    ratio_1_ = (_e125_4 / _e126_4);
    float _e128_9 = ratio_1_;
    float _e129_7 = ratio_1_;
    return (1.0 / (1.0 + (_e128_9 * _e129_7)));
}

int naga_f2i32(float value) {
    return int(clamp(value, -2147483600.0, 2147483500.0));
}

float PathEnvironmentPdf_u0028_vf3_u003b_b1_u003b(inout float3 direction_3_, inout bool uniformEnvironment_1_)
{
    float azimuth_2_ = (float)0;
    float phi_2_ = (float)0;
    float local_17_ = (float)0;
    uint column = (uint)0;
    uint row = (uint)0;
    uint index_9_ = (uint)0;
    float previous = (float)0;
    float local_18_ = (float)0;
    uint param_102_ = (uint)0;
    uint param_103_ = (uint)0;
    uint param_104_ = (uint)0;

    bool _e132_3 = uniformEnvironment_1_;
    if (_e132_3) {
        return 0.07957747;
    }
    float _e134_5 = direction_3_.z;
    float _e136_5 = direction_3_.x;
    azimuth_2_ = atan2(_e134_5, _e136_5);
    float _e138_7 = azimuth_2_;
    if ((_e138_7 < 0.0)) {
        float _e140_8 = azimuth_2_;
        local_17_ = (_e140_8 + 6.2831855);
    } else {
        float _e142_5 = azimuth_2_;
        local_17_ = _e142_5;
    }
    float _e143_7 = local_17_;
    phi_2_ = _e143_7;
    float _e144_7 = phi_2_;
    column = asuint(clamp(naga_f2i32((_e144_7 * 40.743664)), int(0), int(255)));
    float _e150_8 = direction_3_.y;
    row = asuint(clamp(naga_f2i32(((_e150_8 + 1.0) * 64.0)), int(0), int(127)));
    uint _e156_4 = row;
    uint _e158_8 = column;
    index_9_ = ((256u * _e156_4) + _e158_8);
    uint _e160_7 = index_9_;
    if ((_e160_7 == 0u)) {
        local_18_ = 0.0;
    } else {
        uint _e162_6 = index_9_;
        param_102_ = (_e162_6 - 1u);
        const float _e59 = PathLoadCdf_u0028_u1_u003b(param_102_);
        local_18_ = _e59;
    }
    float _e165_5 = local_18_;
    previous = _e165_5;
    uint _e166_6 = index_9_;
    param_103_ = _e166_6;
    const float _e62 = PathLoadCdf_u0028_u1_u003b(param_103_);
    float _e168_4 = previous;
    param_104_ = 32767u;
    const float _e65 = PathLoadCdf_u0028_u1_u003b(param_104_);
    return (((_e62 - _e168_4) / _e65) * 2607.5945);
}

float3 PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b(inout uint atlas, inout int2 coordinate_1_, inout bool rgbm)
{
    int2 extent = (int2)0;
    uint2 point_1_ = (uint2)0;
    uint pixel = (uint)0;
    uint start_3_ = (uint)0;
    float4 value_4_ = (float4)0;
    float4 local_19_ = (float4)0;
    float3 local_20_ = (float3)0;

    uint _e129_8 = atlas;
    uint _e134_6 = asuint(unnamed_2_.Load((8u + (_e129_8 * 2u))*4+0));
    uint _e136_6 = atlas;
    uint _e141_4 = asuint(unnamed_2_.Load((9u + (_e136_6 * 2u))*4+0));
    extent = int2(asint(_e134_6), asint(_e141_4));
    int2 _e144_8 = coordinate_1_;
    int2 _e145_6 = extent;
    point_1_ = asuint(clamp(_e144_8, int2(int(0), int(0)), asint(asuint(_e145_6) - asuint((int(1)).xx))));
    uint _e151_6 = point_1_.y;
    int _e153_3 = extent.x;
    uint _e157_5 = point_1_.x;
    pixel = ((_e151_6 * asuint(_e153_3)) + _e157_5);
    uint _e159_8 = atlas;
    uint _e163_6 = asuint(unnamed_2_.Load((6u + _e159_8)*4+0));
    start_3_ = _e163_6;
    bool _e164_8 = rgbm;
    if (_e164_8) {
        uint _e165_6 = start_3_;
        uint _e166_7 = pixel;
        uint _e170_7 = asuint(unnamed_2_.Load((_e165_6 + _e166_7)*4+0));
        local_19_ = (float4(_e170_7 & 0xFF, _e170_7 >> 8 & 0xFF, _e170_7 >> 16 & 0xFF, _e170_7 >> 24) / 255.0);
    } else {
        uint _e172_8 = start_3_;
        uint _e173_5 = pixel;
        uint _e178_6 = asuint(unnamed_2_.Load((_e172_8 + (2u * _e173_5))*4+0));
        float2 _e179_6 = float2(f16tof32(_e178_6), f16tof32((_e178_6) >> 16));
        uint _e180_8 = start_3_;
        uint _e181_5 = pixel;
        uint _e187_3 = asuint(unnamed_2_.Load(((_e180_8 + (2u * _e181_5)) + 1u)*4+0));
        float2 _e188_5 = float2(f16tof32(_e187_3), f16tof32((_e187_3) >> 16));
        local_19_ = float4(_e179_6.x, _e179_6.y, _e188_5.x, _e188_5.y);
    }
    float4 _e194_2 = local_19_;
    value_4_ = _e194_2;
    bool _e195_5 = rgbm;
    if (_e195_5) {
        float4 _e196_8 = value_4_;
        float _e199_6 = value_4_.w;
        local_20_ = (_e196_8.xyz * (16.0 * _e199_6));
    } else {
        float4 _e202_4 = value_4_;
        local_20_ = _e202_4.xyz;
    }
    float3 _e204_6 = local_20_;
    return _e204_6;
}

int naga_div(int lhs, int rhs) {
    return lhs / (((lhs == int(-2147483647 - 1) & rhs == -1) | (rhs == 0)) ? 1 : rhs);
}

int2 naga_f2i32(float2 value) {
    return int2(clamp(value, -2147483600.0, 2147483500.0));
}

float3 PathAtlasBand_u0028_u1_u003b_u1_u003b_vf2_u003b_i1_u003b_i1_u003b_b1_u003b(inout uint atlas_1_, inout uint face_1_, inout float2 uv, inout int base, inout int level, inout bool rgbm_1_)
{
    int extent_1_ = (int)0;
    int stride = (int)0;
    int left = (int)0;
    int local_21_ = (int)0;
    int top_1_ = (int)0;
    int local_22_ = (int)0;
    float2 point_2_ = (float2)0;
    int2 lower = (int2)0;
    float2 fraction = (float2)0;
    uint param_105_ = (uint)0;
    int2 param_106_ = (int2)0;
    bool param_107_ = (bool)0;
    uint param_108_ = (uint)0;
    int2 param_109_ = (int2)0;
    bool param_110_ = (bool)0;
    uint param_111_ = (uint)0;
    int2 param_112_ = (int2)0;
    bool param_113_ = (bool)0;
    uint param_114_ = (uint)0;
    int2 param_115_ = (int2)0;
    bool param_116_ = (bool)0;

    int _e146_7 = base;
    int _e147_4 = level;
    extent_1_ = max((_e146_7 >> asuint(_e147_4)), int(1));
    int _e151_7 = extent_1_;
    stride = asint(asuint(_e151_7) + asuint(int(2)));
    int _e153_4 = level;
    if ((_e153_4 < int(2))) {
        local_21_ = int(0);
    } else {
        int _e155_6 = base;
        local_21_ = asint(asuint(int(3)) * asuint(asint(asuint(naga_div(_e155_6, int(2))) + asuint(int(2)))));
    }
    int _e159_9 = local_21_;
    left = _e159_9;
    int _e160_8 = level;
    if ((_e160_8 == int(0))) {
        local_22_ = int(0);
    } else {
        int _e162_7 = base;
        local_22_ = asint(asuint(int(2)) * asuint(asint(asuint(_e162_7) + asuint(int(2)))));
    }
    int _e165_7 = local_22_;
    top_1_ = _e165_7;
    int _e166_8 = level;
    if ((_e166_8 > int(1))) {
        int _e168_5 = base;
        int _e170_8 = extent_1_;
        int _e173_6 = level;
        int _e178_7 = top_1_;
        top_1_ = asint(asuint(_e178_7) + asuint(asint(asuint(int(2)) * asuint(asint(asuint(asint(asuint(naga_div(_e168_5, int(2))) - asuint(asint(asuint(int(2)) * asuint(_e170_8))))) + asuint(asint(asuint(int(2)) * asuint(asint(asuint(_e173_6) - asuint(int(2)))))))))));
    }
    int _e180_9 = left;
    uint _e181_6 = face_1_;
    int _e184_7 = stride;
    int _e188_6 = top_1_;
    uint _e189_7 = face_1_;
    int _e192_4 = stride;
    float2 _e199_7 = uv;
    int _e200_4 = extent_1_;
    point_2_ = ((float2(float(asint(asuint(_e180_9) + asuint(asint(asuint(asint(naga_mod(_e181_6, 3u))) * asuint(_e184_7))))), float(asint(asuint(_e188_6) + asuint(asint(asuint(asint(naga_div(_e189_7, 3u))) * asuint(_e192_4)))))) + (0.5).xx) + (_e199_7 * float(_e200_4)));
    float2 _e204_7 = point_2_;
    lower = naga_f2i32(floor(_e204_7));
    float2 _e207_3 = point_2_;
    int2 _e208_3 = lower;
    fraction = (_e207_3 - float2(_e208_3));
    uint _e211_5 = atlas_1_;
    param_105_ = _e211_5;
    int2 _e212_3 = lower;
    param_106_ = _e212_3;
    bool _e213_3 = rgbm_1_;
    param_107_ = _e213_3;
    const float3 _e115 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b(param_105_, param_106_, param_107_);
    int2 _e215_5 = lower;
    uint _e217_4 = atlas_1_;
    param_108_ = _e217_4;
    param_109_ = asint(asuint(_e215_5) + asuint(int2(int(1), int(0))));
    bool _e218_3 = rgbm_1_;
    param_110_ = _e218_3;
    const float3 _e123 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b(param_108_, param_109_, param_110_);
    float _e221_4 = fraction.x;
    int2 _e224_4 = lower;
    uint _e226_3 = atlas_1_;
    param_111_ = _e226_3;
    param_112_ = asint(asuint(_e224_4) + asuint(int2(int(0), int(1))));
    bool _e227_1 = rgbm_1_;
    param_113_ = _e227_1;
    const float3 _e133 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b(param_111_, param_112_, param_113_);
    int2 _e229_6 = lower;
    uint _e231_6 = atlas_1_;
    param_114_ = _e231_6;
    param_115_ = asint(asuint(_e229_6) + asuint(int2(int(1), int(1))));
    bool _e232_2 = rgbm_1_;
    param_116_ = _e232_2;
    const float3 _e141 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b(param_114_, param_115_, param_116_);
    float _e235_2 = fraction.x;
    float _e239_3 = fraction.y;
    return lerp(lerp(_e115, _e123, (_e221_4).xxx), lerp(_e133, _e141, (_e235_2).xxx), (_e239_3).xxx);
}

float3 PathRadiance_u0028_u1_u003b_vf4_u003b_vf3_u003b_f1_u003b(inout uint atlas_2_, inout float4 metadata, inout float3 direction_4_, inout float blur)
{
    bool rgbm_2_ = (bool)0;
    int base_1_ = (int)0;
    uint param_117_ = (uint)0;
    int2 param_118_ = (int2)0;
    bool param_119_ = (bool)0;
    float3 ray_1_ = (float3)0;
    float3 absolute = (float3)0;
    uint face_2_ = (uint)0;
    float2 uv_1_ = (float2)0;
    float local_23_ = (float)0;
    float local_24_ = (float)0;
    float local_25_ = (float)0;
    int last_1_ = (int)0;
    int local_26_ = (int)0;
    float lod = (float)0;
    int level_1_ = (int)0;
    float3 low = (float3)0;
    uint param_120_ = (uint)0;
    uint param_121_ = (uint)0;
    float2 param_122_ = (float2)0;
    int param_123_ = (int)0;
    int param_124_ = (int)0;
    bool param_125_ = (bool)0;
    float fraction_1_ = (float)0;
    float3 local_27_ = (float3)0;
    uint param_126_ = (uint)0;
    uint param_127_ = (uint)0;
    float2 param_128_ = (float2)0;
    int param_129_ = (int)0;
    int param_130_ = (int)0;
    bool param_131_ = (bool)0;
    bool phi_3326_ = (bool)0;

    float _e155_7 = metadata.w;
    rgbm_2_ = (_e155_7 == 2.0);
    uint _e157_6 = atlas_2_;
    uint _e162_8 = asuint(unnamed_2_.Load((8u + (_e157_6 * 2u))*4+0));
    base_1_ = asint(asuint(naga_div(asint(_e162_8), int(3))) - asuint(int(2)));
    int _e166_9 = base_1_;
    if ((_e166_9 <= int(0))) {
        uint _e168_6 = atlas_2_;
        param_117_ = _e168_6;
        param_118_ = int2(int(0), int(0));
        bool _e169_5 = rgbm_2_;
        param_119_ = _e169_5;
        const float3 _e62 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b(param_117_, param_118_, param_119_);
        float _e172_9 = metadata.z;
        return (_e62 * _e172_9);
    }
    float _e175_5 = metadata.x;
    float _e177_1 = direction_4_.x;
    float _e180_10 = metadata.y;
    float _e182_5 = direction_4_.z;
    float _e186_4 = direction_4_.y;
    float _e188_7 = metadata.x;
    float _e190_5 = direction_4_.z;
    float _e193_5 = metadata.y;
    float _e195_6 = direction_4_.x;
    ray_1_ = float3(((_e175_5 * _e177_1) + (_e180_10 * _e182_5)), _e186_4, ((_e188_7 * _e190_5) - (_e193_5 * _e195_6)));
    float3 _e199_8 = ray_1_;
    absolute = abs(_e199_8);
    float _e202_5 = absolute.x;
    float _e204_8 = absolute.y;
    bool _e205_3 = (_e202_5 >= _e204_8);
    phi_3326_ = _e205_3;
    if (_e205_3) {
        float _e207_4 = absolute.x;
        float _e209_7 = absolute.z;
        phi_3326_ = (_e207_4 >= _e209_7);
    }
    bool _e212_4 = phi_3326_;
    if (_e212_4) {
        float _e214_6 = ray_1_.x;
        face_2_ = ((_e214_6 >= 0.0) ? 0u : 1u);
        float _e218_4 = ray_1_.x;
        if ((_e218_4 >= 0.0)) {
            float _e221_5 = ray_1_.z;
            local_23_ = -(_e221_5);
        } else {
            float _e224_5 = ray_1_.z;
            local_23_ = _e224_5;
        }
        float _e225_6 = local_23_;
        float _e227_2 = ray_1_.y;
        float _e231_7 = absolute.x;
        uv_1_ = ((float2(_e225_6, -(_e227_2)) * (0.5 / _e231_7)) + (0.5).xx);
    } else {
        float _e237_3 = absolute.y;
        float _e239_4 = absolute.z;
        if ((_e237_3 >= _e239_4)) {
            float _e242_3 = ray_1_.y;
            face_2_ = ((_e242_3 >= 0.0) ? 2u : 3u);
            float _e246_3 = ray_1_.x;
            float _e248_2 = ray_1_.y;
            if ((_e248_2 >= 0.0)) {
                float _e251_3 = ray_1_.z;
                local_24_ = _e251_3;
            } else {
                float _e253_ = ray_1_.z;
                local_24_ = -(_e253_);
            }
            float _e255_2 = local_24_;
            float _e258_ = absolute.y;
            uv_1_ = ((float2(_e246_3, _e255_2) * (0.5 / _e258_)) + (0.5).xx);
        } else {
            float _e264_2 = ray_1_.z;
            face_2_ = ((_e264_2 >= 0.0) ? 4u : 5u);
            float _e268_1 = ray_1_.z;
            if ((_e268_1 >= 0.0)) {
                float _e271_1 = ray_1_.x;
                local_25_ = _e271_1;
            } else {
                float _e273_1 = ray_1_.x;
                local_25_ = -(_e273_1);
            }
            float _e275_2 = local_25_;
            float _e277_1 = ray_1_.y;
            float _e281_2 = absolute.z;
            uv_1_ = ((float2(_e275_2, -(_e277_1)) * (0.5 / _e281_2)) + (0.5).xx);
        }
    }
    uint _e286_ = atlas_2_;
    uint _e291_1 = asuint(unnamed_2_.Load((9u + (_e286_ * 2u))*4+0));
    int _e293_1 = base_1_;
    if ((asint(_e291_1) == asint(asuint(int(2)) * asuint(asint(asuint(_e293_1) + asuint(int(2))))))) {
        local_26_ = int(0);
    } else {
        int _e297_1 = base_1_;
        local_26_ = max(int(0), asint(asuint(asint(firstbithigh(_e297_1))) - asuint(int(3))));
    }
    int _e301_2 = local_26_;
    last_1_ = _e301_2;
    float _e302_ = blur;
    int _e304_1 = last_1_;
    lod = (clamp(_e302_, 0.0, 1.0) * float(_e304_1));
    float _e307_1 = lod;
    level_1_ = naga_f2i32(_e307_1);
    uint _e309_1 = atlas_2_;
    param_120_ = _e309_1;
    uint _e310_ = face_2_;
    param_121_ = _e310_;
    float2 _e311_1 = uv_1_;
    param_122_ = _e311_1;
    int _e312_1 = base_1_;
    param_123_ = _e312_1;
    int _e313_ = level_1_;
    param_124_ = _e313_;
    bool _e314_1 = rgbm_2_;
    param_125_ = _e314_1;
    const float3 _e234 = PathAtlasBand_u0028_u1_u003b_u1_u003b_vf2_u003b_i1_u003b_i1_u003b_b1_u003b(param_120_, param_121_, param_122_, param_123_, param_124_, param_125_);
    low = _e234;
    float _e316_ = lod;
    int _e317_ = level_1_;
    fraction_1_ = (_e316_ - float(_e317_));
    float _e320_1 = fraction_1_;
    if ((_e320_1 > 0.0)) {
        float3 _e322_1 = low;
        int _e323_1 = level_1_;
        uint _e325_1 = atlas_2_;
        param_126_ = _e325_1;
        uint _e326_1 = face_2_;
        param_127_ = _e326_1;
        float2 _e327_ = uv_1_;
        param_128_ = _e327_;
        int _e328_1 = base_1_;
        param_129_ = _e328_1;
        param_130_ = asint(asuint(_e323_1) + asuint(int(1)));
        bool _e329_1 = rgbm_2_;
        param_131_ = _e329_1;
        const float3 _e251 = PathAtlasBand_u0028_u1_u003b_u1_u003b_vf2_u003b_i1_u003b_i1_u003b_b1_u003b(param_126_, param_127_, param_128_, param_129_, param_130_, param_131_);
        float _e331_1 = fraction_1_;
        local_27_ = lerp(_e322_1, _e251, (_e331_1).xxx);
    } else {
        float3 _e334_ = low;
        local_27_ = _e334_;
    }
    float3 _e335_1 = local_27_;
    float _e337_1 = metadata.z;
    return (_e335_1 * _e337_1);
}

bool IntersectsBounds_u0028_struct_u002d_TraceNode_u002d_vf4_u002d_vf41_u003b_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_vf3_u003b_f1_u003b(inout TraceNode node, inout TraceRay_ ray_2_, inout float3 inverse, inout float limit_1_)
{
    float nearDistance = (float)0;
    float farDistance = (float)0;
    int axis_2_ = (int)0;
    float origin = (float)0;
    float direction_5_ = (float)0;
    float lower_1_ = (float)0;
    float upper = (float)0;
    float reciprocal = (float)0;
    float a_1_ = (float)0;
    float local_28_ = (float)0;
    float b_1_ = (float)0;
    float local_29_ = (float)0;
    bool phi_322_ = (bool)0;

    float _e137_4 = ray_2_.origin.w;
    nearDistance = _e137_4;
    float _e138_8 = limit_1_;
    farDistance = _e138_8;
    axis_2_ = int(0);
    uint2 loop_bound_2 = uint2(4294967295u, 4294967295u);
    bool loop_init_1 = true;
    while(true) {
        if (all(loop_bound_2 == uint2(0u, 0u))) { break; }
        loop_bound_2 -= uint2(loop_bound_2.y == 0u, 1u);
        if (!loop_init_1) {
            int _e211_6 = axis_2_;
            axis_2_ = asint(asuint(_e211_6) + asuint(int(1)));
        }
        loop_init_1 = false;
        int _e139_5 = axis_2_;
        if ((_e139_5 < int(3))) {
            int _e141_5 = axis_2_;
            float _e144_9 = ray_2_.origin[min(uint(_e141_5), 3u)];
            origin = _e144_9;
            int _e145_7 = axis_2_;
            float _e148_5 = ray_2_.direction[min(uint(_e145_7), 3u)];
            direction_5_ = _e148_5;
            float _e149_5 = direction_5_;
            if ((_e149_5 == 0.0)) {
                float _e151_8 = origin;
                int _e152_7 = axis_2_;
                float _e155_8 = node.low[min(uint(_e152_7), 3u)];
                bool _e156_5 = (_e151_8 < _e155_8);
                phi_322_ = _e156_5;
                if (!(_e156_5)) {
                    float _e158_9 = origin;
                    int _e159_10 = axis_2_;
                    float _e162_9 = node.high[min(uint(_e159_10), 3u)];
                    phi_322_ = (_e158_9 > _e162_9);
                }
                bool _e165_8 = phi_322_;
                if (_e165_8) {
                    return false;
                }
            } else {
                int _e166_10 = axis_2_;
                float _e169_6 = node.low[min(uint(_e166_10), 3u)];
                float _e170_9 = origin;
                lower_1_ = (_e169_6 - _e170_9);
                int _e172_10 = axis_2_;
                float _e175_6 = node.high[min(uint(_e172_10), 3u)];
                float _e176_8 = origin;
                upper = (_e175_6 - _e176_8);
                int _e178_8 = axis_2_;
                float _e180_11 = inverse[min(uint(_e178_8), 2u)];
                reciprocal = _e180_11;
                float _e181_7 = reciprocal;
                if ((abs(_e181_7) <= 3e38)) {
                    float _e184_8 = lower_1_;
                    float _e185_8 = reciprocal;
                    local_28_ = (_e184_8 * _e185_8);
                } else {
                    float _e187_4 = lower_1_;
                    float _e188_8 = direction_5_;
                    local_28_ = (_e187_4 / _e188_8);
                }
                float _e190_6 = local_28_;
                a_1_ = _e190_6;
                float _e191_3 = reciprocal;
                if ((abs(_e191_3) <= 3e38)) {
                    float _e194_3 = upper;
                    float _e195_7 = reciprocal;
                    local_29_ = (_e194_3 * _e195_7);
                } else {
                    float _e197_2 = upper;
                    float _e198_2 = direction_5_;
                    local_29_ = (_e197_2 / _e198_2);
                }
                float _e200_5 = local_29_;
                b_1_ = _e200_5;
                float _e201_6 = nearDistance;
                float _e202_6 = a_1_;
                float _e203_2 = b_1_;
                nearDistance = max(_e201_6, min(_e202_6, _e203_2));
                float _e206_4 = farDistance;
                float _e207_5 = a_1_;
                float _e208_4 = b_1_;
                farDistance = min(_e206_4, max(_e207_5, _e208_4));
            }
            continue;
        } else {
            break;
        }
    }
    float _e213_4 = nearDistance;
    float _e214_7 = farDistance;
    return (_e213_4 <= _e214_7);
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

TraceHit QueryClosest_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(inout TraceRay_ ray_3_, inout uint size)
{
    TraceHit hit_2_ = (TraceHit)0;
    float3 inverse_1_ = (float3)0;
    uint index_10_ = (uint)0;
    TraceNode node_1_ = (TraceNode)0;
    TraceNode param_132_ = (TraceNode)0;
    TraceRay_ param_133_ = (TraceRay_)0;
    float3 param_134_ = (float3)0;
    float param_135_ = (float)0;
    uint id = (uint)0;
    TracePrimitive primitive = (TracePrimitive)0;
    float3 a_2_ = (float3)0;
    float3 ab = (float3)0;
    float3 ac = (float3)0;
    float3 p_1_ = (float3)0;
    float determinant_ = (float)0;
    float3 delta = (float3)0;
    float3 q = (float3)0;
    float u_1_ = (float)0;
    float v_1_ = (float)0;
    float t = (float)0;
    bool phi_550_ = (bool)0;
    bool phi_557_ = (bool)0;
    bool phi_564_ = (bool)0;

    float _e143_8 = ray_3_.direction.w;
    hit_2_.distance_ = _e143_8;
    hit_2_.u = 0.0;
    hit_2_.v = 0.0;
    hit_2_.primitiveIndex = 4294967295u;
    float4 _e149_6 = ray_3_.direction;
    inverse_1_ = ((1.0).xxx / _e149_6.xyz);
    index_10_ = 0u;
    uint2 loop_bound_3 = uint2(4294967295u, 4294967295u);
    while(true) {
        if (all(loop_bound_3 == uint2(0u, 0u))) { break; }
        loop_bound_3 -= uint2(loop_bound_3.y == 0u, 1u);
        uint _e153_5 = index_10_;
        uint _e154_6 = size;
        if ((_e153_5 < _e154_6)) {
            uint _e156_6 = index_10_;
            TraceNode _e159_11 = ConstructTraceNode(asfloat(unnamed.Load4(_e156_6*32+0+0)), asfloat(unnamed.Load4(_e156_6*32+0+16)));
            node_1_.low = _e159_11.low;
            node_1_.high = _e159_11.high;
            TraceNode _e164_9 = node_1_;
            param_132_ = _e164_9;
            TraceRay_ _e165_9 = ray_3_;
            param_133_ = _e165_9;
            float3 _e166_11 = inverse_1_;
            param_134_ = _e166_11;
            float _e168_7 = hit_2_.distance_;
            param_135_ = _e168_7;
            const bool _e59 = IntersectsBounds_u0028_struct_u002d_TraceNode_u002d_vf4_u002d_vf41_u003b_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_vf3_u003b_f1_u003b(param_132_, param_133_, param_134_, param_135_);
            if (!(_e59)) {
                float _e173_7 = node_1_.low.w;
                index_10_ = asuint(_e173_7);
                continue;
            }
            float _e177_2 = node_1_.high.w;
            id = asuint(_e177_2);
            uint _e179_7 = index_10_;
            index_10_ = (_e179_7 + asuint(int(1)));
            uint _e182_6 = id;
            if ((_e182_6 == 4294967295u)) {
                continue;
            }
            uint _e184_9 = id;
            TracePrimitive _e187_5 = ConstructTracePrimitive(asfloat(unnamed_1_.Load4(_e184_9*48+0+0)), asfloat(unnamed_1_.Load4(_e184_9*48+0+16)), asfloat(unnamed_1_.Load4(_e184_9*48+0+32)));
            primitive.a = _e187_5.a;
            primitive.b = _e187_5.b;
            primitive.c = _e187_5.c;
            float4 _e195_8 = primitive.a;
            a_2_ = _e195_8.xyz;
            float4 _e198_3 = primitive.b;
            float3 _e200_6 = a_2_;
            ab = (_e198_3.xyz - _e200_6);
            float4 _e203_3 = primitive.c;
            float3 _e205_4 = a_2_;
            ac = (_e203_3.xyz - _e205_4);
            float4 _e208_5 = ray_3_.direction;
            float3 _e210_3 = ac;
            p_1_ = cross(_e208_5.xyz, _e210_3);
            float3 _e212_5 = ab;
            float3 _e213_5 = p_1_;
            determinant_ = dot(_e212_5, _e213_5);
            float _e215_6 = determinant_;
            if ((_e215_6 == 0.0)) {
                continue;
            }
            float4 _e218_5 = ray_3_.origin;
            float3 _e220_4 = a_2_;
            delta = (_e218_5.xyz - _e220_4);
            float3 _e222_5 = delta;
            float3 _e223_3 = ab;
            q = cross(_e222_5, _e223_3);
            float3 _e225_7 = delta;
            float3 _e226_4 = p_1_;
            float _e228_2 = determinant_;
            u_1_ = (dot(_e225_7, _e226_4) / _e228_2);
            float4 _e231_8 = ray_3_.direction;
            float3 _e233_1 = q;
            float _e235_3 = determinant_;
            v_1_ = (dot(_e231_8.xyz, _e233_1) / _e235_3);
            float3 _e237_4 = ac;
            float3 _e238_ = q;
            float _e240_3 = determinant_;
            t = (dot(_e237_4, _e238_) / _e240_3);
            float _e242_4 = u_1_;
            float _e244_ = v_1_;
            bool _e246_4 = ((_e242_4 >= 0.0) && (_e244_ >= 0.0));
            phi_550_ = _e246_4;
            if (_e246_4) {
                float _e247_2 = u_1_;
                float _e248_3 = v_1_;
                phi_550_ = ((_e247_2 + _e248_3) <= 1.0);
            }
            bool _e252_4 = phi_550_;
            phi_557_ = _e252_4;
            if (_e252_4) {
                float _e253_1 = t;
                float _e256_1 = ray_3_.origin.w;
                phi_557_ = (_e253_1 >= _e256_1);
            }
            bool _e259_4 = phi_557_;
            phi_564_ = _e259_4;
            if (_e259_4) {
                float _e260_3 = t;
                float _e262_1 = hit_2_.distance_;
                phi_564_ = (_e260_3 < _e262_1);
            }
            bool _e265_ = phi_564_;
            if (_e265_) {
                float _e266_4 = t;
                hit_2_.distance_ = _e266_4;
                float _e268_2 = u_1_;
                hit_2_.u = _e268_2;
                float _e270_ = v_1_;
                hit_2_.v = _e270_;
                uint _e272_2 = id;
                hit_2_.primitiveIndex = _e272_2;
            }
            continue;
        } else {
            break;
        }
    }
    TraceHit _e274_2 = hit_2_;
    const TraceHit tracehit = _e274_2;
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

TraceHit PathIntersect_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(inout TraceRay_ ray_4_, inout uint rng_2_)
{
    TraceHit hit_3_ = (TraceHit)0;
    TraceRay_ param_136_ = (TraceRay_)0;
    uint param_137_ = (uint)0;
    PathFace face_3_ = (PathFace)0;
    uint param_138_ = (uint)0;
    PathMaterial material_1_ = (PathMaterial)0;
    uint param_139_ = (uint)0;
    uint flags = (uint)0;
    uint side = (uint)0;
    bool front_1_ = (bool)0;
    float cutoff = (float)0;
    bool blend = (bool)0;
    float alpha_2_ = (float)0;
    TraceHit param_140_ = (TraceHit)0;
    uint3 param_141_ = (uint3)0;
    float3 param_142_ = (float3)0;
    uint param_143_ = (uint)0;
    uint param_144_ = (uint)0;
    uint nearBits = (uint)0;
    bool phi_1164_ = (bool)0;
    bool phi_1223_ = (bool)0;
    bool phi_1224_ = (bool)0;
    bool phi_1225_ = (bool)0;

    uint2 loop_bound_4 = uint2(4294967295u, 4294967295u);
    while(true) {
        if (all(loop_bound_4 == uint2(0u, 0u))) { break; }
        loop_bound_4 -= uint2(loop_bound_4.y == 0u, 1u);
        float _e142_6 = ray_4_.origin.w;
        float _e145_8 = ray_4_.direction.w;
        if ((_e142_6 < _e145_8)) {
            TraceRay_ _e147_5 = ray_4_;
            param_136_ = _e147_5;
            uint _e150_9 = dispatch.tile.w;
            param_137_ = _e150_9;
            const TraceHit _e37 = QueryClosest_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(param_136_, param_137_);
            hit_3_ = _e37;
            uint _e153_6 = hit_3_.primitiveIndex;
            if ((_e153_6 == 4294967295u)) {
                TraceHit _e155_9 = hit_3_;
                const TraceHit tracehit_1 = _e155_9;
                return tracehit_1;
            }
            uint _e157_7 = hit_3_.primitiveIndex;
            param_138_ = _e157_7;
            const PathFace _e45 = PathLoadFace_u0028_u1_u003b(param_138_);
            face_3_ = _e45;
            uint _e161_3 = face_3_.verticesAndMaterial.w;
            param_139_ = _e161_3;
            const PathMaterial _e49 = PathLoadMaterial_u0028_u1_u003b(param_139_);
            material_1_ = _e49;
            float _e165_10 = material_1_.coverageFlagsModel.z;
            flags = naga_f2u32(_e165_10);
            uint _e167_7 = flags;
            side = (_e167_7 & 3u);
            float4 _e170_10 = ray_4_.direction;
            uint4 _e173_8 = face_3_.geometricBits;
            front_1_ = (dot(_e170_10.xyz, asfloat(_e173_8).xyz) < 0.0);
            uint _e178_9 = side;
            bool _e180_12 = front_1_;
            bool _e181_8 = ((_e178_9 != 0u) || _e180_12);
            phi_1164_ = _e181_8;
            if (_e181_8) {
                uint _e182_7 = side;
                bool _e184_10 = front_1_;
                phi_1164_ = ((_e182_7 != 1u) || !(_e184_10));
            }
            bool _e188_9 = phi_1164_;
            if (_e188_9) {
                float _e191_4 = material_1_.coverageFlagsModel.x;
                cutoff = _e191_4;
                uint _e192_5 = flags;
                blend = ((_e192_5 & 8u) != 0u);
                bool _e195_9 = blend;
                float _e197_3 = cutoff;
                if ((!(_e195_9) && (_e197_3 <= 0.0))) {
                    TraceHit _e200_7 = hit_3_;
                    const TraceHit tracehit_2 = _e200_7;
                    return tracehit_2;
                }
                float _e203_4 = material_1_.coverageFlagsModel.y;
                TraceHit _e204_9 = hit_3_;
                param_140_ = _e204_9;
                const float3 _e98 = PathBarycentric_u0028_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b(param_140_);
                uint4 _e207_6 = face_3_.verticesAndMaterial;
                param_141_ = _e207_6.xyz;
                param_142_ = _e98;
                uint _e211_7 = face_3_.geometricBits.w;
                param_143_ = _e211_7;
                const float4 _e105 = PathVertexColor_u0028_vu3_u003b_vf3_u003b_u1_u003b(param_141_, param_142_, param_143_);
                alpha_2_ = (_e203_4 * _e105.w);
                float _e215_7 = alpha_2_;
                float _e216_2 = cutoff;
                bool _e217_5 = (_e215_7 >= _e216_2);
                phi_1225_ = _e217_5;
                if (_e217_5) {
                    bool _e218_6 = blend;
                    float _e220_5 = alpha_2_;
                    bool _e222_6 = (!(_e218_6) || (_e220_5 >= 1.0));
                    phi_1224_ = _e222_6;
                    if (!(_e222_6)) {
                        float _e224_6 = alpha_2_;
                        bool _e225_8 = (_e224_6 > 0.0);
                        phi_1223_ = _e225_8;
                        if (_e225_8) {
                            uint _e226_5 = rng_2_;
                            param_144_ = _e226_5;
                            const float _e122 = PathRandom_u0028_u1_u003b(param_144_);
                            uint _e228_3 = param_144_;
                            rng_2_ = _e228_3;
                            float _e229_7 = alpha_2_;
                            phi_1223_ = (_e122 < _e229_7);
                        }
                        bool _e232_3 = phi_1223_;
                        phi_1224_ = _e232_3;
                    }
                    bool _e234_3 = phi_1224_;
                    phi_1225_ = _e234_3;
                }
                bool _e236_4 = phi_1225_;
                if (_e236_4) {
                    TraceHit _e237_5 = hit_3_;
                    const TraceHit tracehit_3 = _e237_5;
                    return tracehit_3;
                }
            }
            float _e240_4 = ray_4_.origin.w;
            float _e242_5 = hit_3_.distance_;
            nearBits = (asuint(max(_e240_4, _e242_5)) & 2147483647u);
            uint _e246_5 = nearBits;
            ray_4_.origin.w = asfloat(max((_e246_5 + 1u), 8388608u));
            continue;
        } else {
            break;
        }
    }
    float _e254_2 = ray_4_.direction.w;
    const TraceHit tracehit_4 = ConstructTraceHit(_e254_2, 0.0, 0.0, 4294967295u);
    return tracehit_4;
}

float4 IntegrateVulkanPath_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b_u1_u003b_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_u1_u003b_u1_u003b_vf3_u003b_u1_u003b(inout TraceRay_ ray_5_, inout uint maxBounces, inout uint lightCount, inout PathView view_8_, inout uint pixelSeed, inout uint absoluteSample, inout float3 primaryScatter, inout uint rng_3_)
{
    float3 radiance = (float3)0;
    float3 throughput = (float3)0;
    float3 absorption_2_ = (float3)0;
    float etaScale = (float)0;
    float coverage = (float)0;
    float scatteringPdf = (float)0;
    float minimumPdf = (float)0;
    bool hasEnvironment = (bool)0;
    bool uniformEnvironment_2_ = (bool)0;
    uint previousEnvironmentChoices = (uint)0;
    uint bounce = (uint)0;
    TraceHit hit_4_ = (TraceHit)0;
    TraceRay_ param_145_ = (TraceRay_)0;
    uint param_146_ = (uint)0;
    uint param_147_ = (uint)0;
    float4 param_148_ = (float4)0;
    float3 param_149_ = (float3)0;
    float param_150_ = (float)0;
    float weight_1_ = (float)0;
    float local_30_ = (float)0;
    float3 param_151_ = (float3)0;
    bool param_152_ = (bool)0;
    float param_153_ = (float)0;
    float param_154_ = (float)0;
    float3 param_155_ = (float3)0;
    float param_156_ = (float)0;
    uint param_157_ = (uint)0;
    float4 param_158_ = (float4)0;
    float3 param_159_ = (float3)0;
    float param_160_ = (float)0;
    float3 param_161_ = (float3)0;
    float param_162_ = (float)0;
    PathSurface surface_14_ = (PathSurface)0;
    TraceRay_ param_163_ = (TraceRay_)0;
    TraceHit param_164_ = (TraceHit)0;
    PathSurface param_165_ = (PathSurface)0;
    float param_166_ = (float)0;
    float roughnessFloor = (float)0;
    bool sampleEnvironment = (bool)0;
    uint lightChoices = (uint)0;
    float3 viewDirection = (float3)0;
    PathView param_167_ = (PathView)0;
    float3 param_168_ = (float3)0;
    float3 direct = (float3)0;
    uint light_3_ = (uint)0;
    uint shift = (uint)0;
    uint param_169_ = (uint)0;
    uint lightSequence = (uint)0;
    float selector_3_ = (float)0;
    uint param_170_ = (uint)0;
    TraceRay_ shadow_1_ = (TraceRay_)0;
    PathSurface param_171_ = (PathSurface)0;
    float3 param_172_ = (float3)0;
    PathLight param_173_ = (PathLight)0;
    float3 param_174_ = (float3)0;
    TraceRay_ param_175_ = (TraceRay_)0;
    uint param_176_ = (uint)0;
    float3 direction_6_ = (float3)0;
    uint param_177_ = (uint)0;
    bool param_178_ = (bool)0;
    float pdf_4_ = (float)0;
    float3 param_179_ = (float3)0;
    bool param_180_ = (bool)0;
    float3 response_3_ = (float3)0;
    float brdfPdf = (float)0;
    PathSurface param_181_ = (PathSurface)0;
    float3 param_182_ = (float3)0;
    float3 param_183_ = (float3)0;
    float param_184_ = (float)0;
    float weight_2_ = (float)0;
    float local_31_ = (float)0;
    float param_185_ = (float)0;
    float param_186_ = (float)0;
    float3 medium_1_ = (float3)0;
    PathSurface param_187_ = (PathSurface)0;
    float3 param_188_ = (float3)0;
    float3 local_32_ = (float3)0;
    float3 local_33_ = (float3)0;
    float3 param_189_ = (float3)0;
    float param_190_ = (float)0;
    uint param_191_ = (uint)0;
    float4 param_192_ = (float4)0;
    float3 param_193_ = (float3)0;
    float param_194_ = (float)0;
    PathSurface param_195_ = (PathSurface)0;
    float3 param_196_ = (float3)0;
    float param_197_ = (float)0;
    bool continues = (bool)0;
    bool dielectric = (bool)0;
    uint param_198_ = (uint)0;
    float3 variates_2_ = (float3)0;
    float local_34_ = (float)0;
    uint param_199_ = (uint)0;
    uint param_200_ = (uint)0;
    uint param_201_ = (uint)0;
    uint param_202_ = (uint)0;
    PathScatter scatter = (PathScatter)0;
    PathScatter local_35_ = (PathScatter)0;
    PathSurface param_203_ = (PathSurface)0;
    float3 param_204_ = (float3)0;
    float3 param_205_ = (float3)0;
    PathSurface param_206_ = (PathSurface)0;
    float3 param_207_ = (float3)0;
    float3 param_208_ = (float3)0;
    float3 next = (float3)0;
    float3 response_4_ = (float3)0;
    float pdf_5_ = (float)0;
    PathSurface param_209_ = (PathSurface)0;
    float3 param_210_ = (float3)0;
    float3 param_211_ = (float3)0;
    float param_212_ = (float)0;
    PathSurface param_213_ = (PathSurface)0;
    float3 param_214_ = (float3)0;
    float3 local_36_ = (float3)0;
    float ior2_ = (float)0;
    float local_37_ = (float)0;
    float peak = (float)0;
    float param_215_ = (float)0;
    float survive = (float)0;
    uint param_216_ = (uint)0;
    PathSurface param_217_ = (PathSurface)0;
    float3 param_218_ = (float3)0;
    float param_219_ = (float)0;
    TraceRay_ param_220_ = (TraceRay_)0;
    uint param_221_ = (uint)0;
    bool phi_3732_ = (bool)0;
    bool phi_3738_ = (bool)0;
    bool phi_3905_ = (bool)0;
    bool phi_3932_ = (bool)0;
    bool phi_4157_ = (bool)0;
    bool phi_4167_ = (bool)0;
    bool phi_4288_ = (bool)0;
    bool phi_4337_ = (bool)0;
    bool phi_4381_ = (bool)0;

    radiance = float3(0.0, 0.0, 0.0);
    throughput = float3(1.0, 1.0, 1.0);
    absorption_2_ = float3(0.0, 0.0, 0.0);
    etaScale = 1.0;
    coverage = 0.0;
    scatteringPdf = 0.0;
    float _e255_3 = view_8_.gradient[0].w;
    minimumPdf = _e255_3;
    uint _e258_1 = dispatch.sampling.w;
    hasEnvironment = ((_e258_1 & 4u) != 0u);
    bool _e261_3 = hasEnvironment;
    phi_3732_ = _e261_3;
    if (_e261_3) {
        uint _e264_3 = asuint(unnamed_2_.Load(32+0));
        phi_3732_ = (_e264_3 == 1u);
    }
    bool _e267_ = phi_3732_;
    phi_3738_ = _e267_;
    if (_e267_) {
        uint _e270_1 = asuint(unnamed_2_.Load(36+0));
        phi_3738_ = (_e270_1 == 1u);
    }
    bool _e273_2 = phi_3738_;
    uniformEnvironment_2_ = _e273_2;
    previousEnvironmentChoices = 0u;
    bounce = 0u;
    uint2 loop_bound_5 = uint2(4294967295u, 4294967295u);
    bool loop_init_2 = true;
    while(true) {
        if (all(loop_bound_5 == uint2(0u, 0u))) { break; }
        loop_bound_5 -= uint2(loop_bound_5.y == 0u, 1u);
        if (!loop_init_2) {
            uint _e734_ = bounce;
            bounce = (_e734_ + asuint(int(1)));
        }
        loop_init_2 = false;
        uint _e274_3 = bounce;
        uint _e275_3 = maxBounces;
        if ((_e274_3 <= _e275_3)) {
            TraceRay_ _e277_2 = ray_5_;
            param_145_ = _e277_2;
            uint _e278_1 = rng_3_;
            param_146_ = _e278_1;
            const TraceHit _e191 = PathIntersect_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(param_145_, param_146_);
            uint _e280_1 = param_146_;
            rng_3_ = _e280_1;
            hit_4_ = _e191;
            uint _e282_1 = hit_4_.primitiveIndex;
            if ((_e282_1 == 4294967295u)) {
                uint _e284_1 = bounce;
                if ((_e284_1 == 0u)) {
                    uint _e288_ = dispatch.sampling.w;
                    if (((_e288_ & 8u) != 0u)) {
                        param_147_ = 1u;
                        float4 _e292_ = view_8_.sky;
                        param_148_ = _e292_;
                        float4 _e294_1 = ray_5_.direction;
                        param_149_ = _e294_1.xyz;
                        float _e298_ = view_8_.up.w;
                        param_150_ = _e298_;
                        const float3 _e217 = PathRadiance_u0028_u1_u003b_vf4_u003b_vf3_u003b_f1_u003b(param_147_, param_148_, param_149_, param_150_);
                        return float4(_e217.x, _e217.y, _e217.z, 1.0);
                    }
                    float4 _e305_ = view_8_.background;
                    float _e309_2 = view_8_.background.w;
                    float3 _e310_1 = (_e305_.xyz * _e309_2);
                    float _e313_1 = view_8_.background.w;
                    return float4(_e310_1.x, _e310_1.y, _e310_1.z, _e313_1);
                }
                bool _e318_1 = hasEnvironment;
                if (_e318_1) {
                    float _e319_ = scatteringPdf;
                    uint _e321_ = previousEnvironmentChoices;
                    if (((_e319_ > 0.0) && (_e321_ > 0u))) {
                        float4 _e325_2 = ray_5_.direction;
                        param_151_ = _e325_2.xyz;
                        bool _e327_1 = uniformEnvironment_2_;
                        param_152_ = _e327_1;
                        const float _e249 = PathEnvironmentPdf_u0028_vf3_u003b_b1_u003b(param_151_, param_152_);
                        uint _e329_2 = previousEnvironmentChoices;
                        float _e332_ = scatteringPdf;
                        param_153_ = _e332_;
                        param_154_ = (_e249 / float(_e329_2));
                        const float _e254 = PathMisWeight_u0028_f1_u003b_f1_u003b(param_153_, param_154_);
                        local_30_ = _e254;
                    } else {
                        local_30_ = 1.0;
                    }
                    float _e334_1 = local_30_;
                    weight_1_ = _e334_1;
                    float3 _e335_2 = throughput;
                    float3 _e336_ = absorption_2_;
                    param_155_ = _e336_;
                    float _e339_ = ray_5_.direction.w;
                    param_156_ = _e339_;
                    const float3 _e262 = PathTransmittance_u0028_vf3_u003b_f1_u003b(param_155_, param_156_);
                    param_157_ = 0u;
                    float4 _e343_ = view_8_.environment;
                    param_158_ = _e343_;
                    float4 _e345_ = ray_5_.direction;
                    param_159_ = _e345_.xyz;
                    param_160_ = 0.0;
                    const float3 _e270 = PathRadiance_u0028_u1_u003b_vf4_u003b_vf3_u003b_f1_u003b(param_157_, param_158_, param_159_, param_160_);
                    float _e349_1 = weight_1_;
                    float3 _e351_ = radiance;
                    radiance = (_e351_ + (((_e335_2 * _e262) * _e270) * _e349_1));
                }
                break;
            }
            coverage = 1.0;
            float3 _e353_ = absorption_2_;
            param_161_ = _e353_;
            float _e355_1 = hit_4_.distance_;
            param_162_ = _e355_1;
            const float3 _e281 = PathTransmittance_u0028_vf3_u003b_f1_u003b(param_161_, param_162_);
            float3 _e357_1 = throughput;
            throughput = (_e357_1 * _e281);
            TraceRay_ _e359_1 = ray_5_;
            param_163_ = _e359_1;
            TraceHit _e360_1 = hit_4_;
            param_164_ = _e360_1;
            const PathSurface _e286 = PathReadSurface_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b(param_163_, param_164_);
            surface_14_ = _e286;
            uint _e363_ = surface_14_.model;
            if ((_e363_ == 0u)) {
                float3 _e365_ = throughput;
                float3 _e367_1 = surface_14_.color;
                float3 _e369_1 = radiance;
                radiance = (_e369_1 + (_e365_ * _e367_1));
                break;
            }
            float _e372_ = surface_14_.metalness;
            if ((_e372_ > 0.0)) {
                float3 _e375_ = surface_14_.normal;
                float4 _e377_1 = ray_5_.direction;
                PathSurface _e381_1 = surface_14_;
                param_165_ = _e381_1;
                param_166_ = -(dot(_e375_, _e377_1.xyz));
                const float3 _e309 = PathMetalScale_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_f1_u003b(param_165_, param_166_);
                surface_14_.glossScale = _e309;
            }
            uint _e385_ = surface_14_.model;
            bool _e386_ = (_e385_ == 2u);
            phi_3905_ = _e386_;
            if (_e386_) {
                float _e387_ = minimumPdf;
                float _e391_ = view_8_.gradient[0].w;
                phi_3905_ = (_e387_ < _e391_);
            }
            bool _e394_ = phi_3905_;
            if (_e394_) {
                float _e395_ = minimumPdf;
                float _e399_ = view_8_.gradient[0].w;
                roughnessFloor = sqrt((0.5 * sqrt((1.0 - (_e395_ / _e399_)))));
                float _e406_ = surface_14_.roughness;
                float _e407_ = roughnessFloor;
                surface_14_.roughness = max(_e406_, _e407_);
            }
            bool _e410_ = hasEnvironment;
            phi_3932_ = _e410_;
            if (_e410_) {
                bool _e411_ = uniformEnvironment_2_;
                uint _e413_ = bounce;
                uint _e414_ = maxBounces;
                phi_3932_ = (!(_e411_) || (_e413_ == _e414_));
            }
            bool _e418_ = phi_3932_;
            sampleEnvironment = _e418_;
            uint _e419_ = lightCount;
            bool _e420_ = sampleEnvironment;
            lightChoices = (_e419_ + (_e420_ ? 1u : 0u));
            bool _e423_ = sampleEnvironment;
            uint _e424_ = lightChoices;
            previousEnvironmentChoices = (_e423_ ? _e424_ : 0u);
            float4 _e427_ = ray_5_.direction;
            viewDirection = -(_e427_.xyz);
            float3 _e430_ = throughput;
            float3 _e432_ = surface_14_.color;
            PathView _e434_ = view_8_;
            param_167_ = _e434_;
            float3 _e436_ = surface_14_.normal;
            param_168_ = _e436_;
            const float3 _e367 = PathAmbient_u0028_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_vf3_u003b(param_167_, param_168_);
            float _e440_ = surface_14_.metalness;
            float _e443_ = surface_14_.transmission;
            float3 _e448_ = radiance;
            radiance = (_e448_ + (((_e430_ * _e432_) * _e367) * (((1.0 - _e440_) * (1.0 - _e443_)) / 3.1415927)));
            direct = float3(0.0, 0.0, 0.0);
            uint _e450_ = lightChoices;
            if ((_e450_ > 0u)) {
                light_3_ = 0u;
                uint _e452_ = lightChoices;
                if ((_e452_ > 1u)) {
                    uint _e454_ = pixelSeed;
                    uint _e455_ = bounce;
                    uint _e459_ = absoluteSample;
                    param_169_ = ((_e454_ ^ ((_e455_ + 1u) * 2769414579u)) ^ ((_e459_ >> asuint(4u)) * 1757159915u));
                    const uint _e409 = PathPermute_u0028_u1_u003b(param_169_);
                    shift = _e409;
                    uint _e465_ = absoluteSample;
                    uint _e466_ = absoluteSample;
                    uint _e470_ = absoluteSample;
                    lightSequence = reversebits(((_e465_ ^ (_e466_ >> asuint(1u))) ^ (_e470_ >> asuint(2u))));
                    uint _e475_ = shift;
                    uint _e476_ = lightSequence;
                    selector_3_ = (float(((_e475_ ^ _e476_) >> asuint(8u))) * 5.9604645e-8);
                    float _e482_ = selector_3_;
                    uint _e483_ = lightChoices;
                    uint _e487_ = lightChoices;
                    light_3_ = min(naga_f2u32((_e482_ * float(_e483_))), (_e487_ - 1u));
                }
                uint _e490_ = light_3_;
                uint _e491_ = lightCount;
                if ((_e490_ < _e491_)) {
                    float3 _e493_ = throughput;
                    uint _e494_ = light_3_;
                    param_170_ = _e494_;
                    const PathLight _e445 = PathLoadLight_u0028_u1_u003b(param_170_);
                    PathSurface _e496_ = surface_14_;
                    param_171_ = _e496_;
                    float3 _e497_ = viewDirection;
                    param_172_ = _e497_;
                    param_173_ = _e445;
                    float3 _e498_ = absorption_2_;
                    param_174_ = _e498_;
                    uint _e499_ = rng_3_;
                    param_176_ = _e499_;
                    const float3 _e450 = PathDirect_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_struct_u002d_PathLight_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf41_u003b_vf3_u003b_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(param_171_, param_172_, param_173_, param_174_, param_175_, param_176_);
                    TraceRay_ _e501_ = param_175_;
                    shadow_1_ = _e501_;
                    uint _e502_ = param_176_;
                    rng_3_ = _e502_;
                    uint _e504_ = lightChoices;
                    direct = ((_e493_ * _e450) * float(_e504_));
                } else {
                    uint _e507_ = rng_3_;
                    param_177_ = _e507_;
                    bool _e508_ = uniformEnvironment_2_;
                    param_178_ = _e508_;
                    const float3 _e459 = PathSampleEnvironment_u0028_u1_u003b_b1_u003b(param_177_, param_178_);
                    uint _e510_ = param_177_;
                    rng_3_ = _e510_;
                    direction_6_ = _e459;
                    float3 _e511_ = direction_6_;
                    param_179_ = _e511_;
                    bool _e512_ = uniformEnvironment_2_;
                    param_180_ = _e512_;
                    const float _e463 = PathEnvironmentPdf_u0028_vf3_u003b_b1_u003b(param_179_, param_180_);
                    pdf_4_ = _e463;
                    float _e514_ = pdf_4_;
                    if ((_e514_ > 0.0)) {
                        PathSurface _e516_ = surface_14_;
                        param_181_ = _e516_;
                        float3 _e517_ = viewDirection;
                        param_182_ = _e517_;
                        float3 _e518_ = direction_6_;
                        param_183_ = _e518_;
                        const float3 _e470 = PathEvaluate_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(param_181_, param_182_, param_183_, param_184_);
                        float _e520_ = param_184_;
                        brdfPdf = _e520_;
                        response_3_ = _e470;
                        uint _e521_ = bounce;
                        uint _e522_ = maxBounces;
                        if ((_e521_ < _e522_)) {
                            float _e524_ = pdf_4_;
                            uint _e525_ = lightChoices;
                            param_185_ = (_e524_ / float(_e525_));
                            float _e528_ = brdfPdf;
                            param_186_ = _e528_;
                            const float _e480 = PathMisWeight_u0028_f1_u003b_f1_u003b(param_185_, param_186_);
                            local_31_ = _e480;
                        } else {
                            local_31_ = 1.0;
                        }
                        float _e530_ = local_31_;
                        weight_2_ = _e530_;
                        PathSurface _e531_ = surface_14_;
                        param_187_ = _e531_;
                        float3 _e532_ = direction_6_;
                        param_188_ = _e532_;
                        const bool _e485 = PathCrossesVolume_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b(param_187_, param_188_);
                        if (_e485) {
                            bool _e535_ = surface_14_.front;
                            if (_e535_) {
                                float3 _e537_ = surface_14_.absorption;
                                local_33_ = _e537_;
                            } else {
                                local_33_ = float3(0.0, 0.0, 0.0);
                            }
                            float3 _e538_ = local_33_;
                            local_32_ = _e538_;
                        } else {
                            float3 _e539_ = absorption_2_;
                            local_32_ = _e539_;
                        }
                        float3 _e540_ = local_32_;
                        medium_1_ = _e540_;
                        float3 _e541_ = throughput;
                        float3 _e542_ = response_3_;
                        float3 _e544_ = medium_1_;
                        param_189_ = _e544_;
                        param_190_ = 3e38;
                        const float3 _e501 = PathTransmittance_u0028_vf3_u003b_f1_u003b(param_189_, param_190_);
                        param_191_ = 0u;
                        float4 _e548_ = view_8_.environment;
                        param_192_ = _e548_;
                        float3 _e549_ = direction_6_;
                        param_193_ = _e549_;
                        param_194_ = 0.0;
                        const float3 _e507 = PathRadiance_u0028_u1_u003b_vf4_u003b_vf3_u003b_f1_u003b(param_191_, param_192_, param_193_, param_194_);
                        float _e552_ = weight_2_;
                        uint _e553_ = lightChoices;
                        float _e556_ = pdf_4_;
                        direct = ((((_e541_ * _e542_) * _e501) * _e507) * ((_e552_ * float(_e553_)) / _e556_));
                        PathSurface _e559_ = surface_14_;
                        param_195_ = _e559_;
                        float3 _e560_ = direction_6_;
                        param_196_ = _e560_;
                        param_197_ = 3e38;
                        const TraceRay_ _e521 = PathSpawnRay_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_f1_u003b(param_195_, param_196_, param_197_);
                        shadow_1_ = _e521;
                    }
                }
            }
            uint _e562_ = bounce;
            uint _e563_ = maxBounces;
            continues = (_e562_ < _e563_);
            bool _e565_ = continues;
            if (_e565_) {
                uint _e568_ = dispatch.sampling.w;
                bool _e570_ = ((_e568_ & 2u) != 0u);
                phi_4157_ = _e570_;
                if (_e570_) {
                    float _e572_ = surface_14_.transmission;
                    phi_4157_ = (_e572_ > 0.0);
                }
                bool _e575_ = phi_4157_;
                phi_4167_ = _e575_;
                if (_e575_) {
                    uint _e576_ = rng_3_;
                    param_198_ = _e576_;
                    const float _e540 = PathRandom_u0028_u1_u003b(param_198_);
                    uint _e578_ = param_198_;
                    rng_3_ = _e578_;
                    float _e580_ = surface_14_.transmission;
                    phi_4167_ = (_e540 < _e580_);
                }
                bool _e583_ = phi_4167_;
                dielectric = _e583_;
                float3 _e584_ = primaryScatter;
                variates_2_ = _e584_;
                uint _e585_ = bounce;
                if ((_e585_ > 0u)) {
                    uint _e587_ = bounce;
                    if ((_e587_ == 1u)) {
                        uint _e589_ = pixelSeed;
                        param_199_ = (_e589_ ^ 2496678331u);
                        const uint _e556 = PathPermute_u0028_u1_u003b(param_199_);
                        uint _e592_ = absoluteSample;
                        local_34_ = (float(((_e556 + (_e592_ * 1779033703u)) >> asuint(8u))) * 5.9604645e-8);
                    } else {
                        uint _e599_ = rng_3_;
                        param_200_ = _e599_;
                        const float _e568 = PathRandom_u0028_u1_u003b(param_200_);
                        uint _e601_ = param_200_;
                        rng_3_ = _e601_;
                        local_34_ = _e568;
                    }
                    float _e602_ = local_34_;
                    variates_2_.x = _e602_;
                    uint _e604_ = rng_3_;
                    param_201_ = _e604_;
                    const float _e573 = PathRandom_u0028_u1_u003b(param_201_);
                    uint _e606_ = param_201_;
                    rng_3_ = _e606_;
                    variates_2_.y = _e573;
                    uint _e608_ = rng_3_;
                    param_202_ = _e608_;
                    const float _e577 = PathRandom_u0028_u1_u003b(param_202_);
                    uint _e610_ = param_202_;
                    rng_3_ = _e610_;
                    variates_2_.z = _e577;
                }
                bool _e612_ = dielectric;
                if (_e612_) {
                    PathSurface _e613_ = surface_14_;
                    param_203_ = _e613_;
                    float3 _e614_ = viewDirection;
                    param_204_ = _e614_;
                    float3 _e615_ = variates_2_;
                    param_205_ = _e615_;
                    const PathScatter _e584 = PathSampleDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b(param_203_, param_204_, param_205_);
                    local_35_ = _e584;
                } else {
                    PathSurface _e617_ = surface_14_;
                    param_206_ = _e617_;
                    float3 _e618_ = viewDirection;
                    param_207_ = _e618_;
                    float3 _e619_ = variates_2_;
                    param_208_ = _e619_;
                    const float3 _e588 = PathSampleReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b(param_206_, param_207_, param_208_);
                    local_35_ = ConstructPathScatter(_e588, float3(1.0, 1.0, 1.0), false);
                }
                PathScatter _e622_ = local_35_;
                scatter = _e622_;
                float3 _e624_ = scatter.direction;
                next = _e624_;
                float3 _e625_ = next;
                float3 _e626_ = next;
                continues = (dot(_e625_, _e626_) > 0.0);
                scatteringPdf = 0.0;
                bool _e629_ = continues;
                bool _e631_ = scatter.delta;
                if ((_e629_ && _e631_)) {
                    float3 _e634_ = scatter.weight;
                    float3 _e635_ = throughput;
                    throughput = (_e635_ * _e634_);
                } else {
                    bool _e637_ = continues;
                    if (_e637_) {
                        PathSurface _e638_ = surface_14_;
                        param_209_ = _e638_;
                        float3 _e639_ = viewDirection;
                        param_210_ = _e639_;
                        float3 _e640_ = next;
                        param_211_ = _e640_;
                        const float3 _e616 = PathEvaluate_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(param_209_, param_210_, param_211_, param_212_);
                        float _e642_ = param_212_;
                        pdf_5_ = _e642_;
                        response_4_ = _e616;
                        float _e643_ = pdf_5_;
                        continues = (_e643_ > 0.0);
                        bool _e645_ = continues;
                        if (_e645_) {
                            float3 _e646_ = response_4_;
                            float _e647_ = pdf_5_;
                            float3 _e650_ = throughput;
                            throughput = (_e650_ * (_e646_ / (_e647_).xxx));
                            float _e652_ = pdf_5_;
                            scatteringPdf = _e652_;
                            float _e653_ = minimumPdf;
                            float _e654_ = pdf_5_;
                            minimumPdf = min(_e653_, _e654_);
                        }
                    }
                }
                bool _e656_ = continues;
                bool _e657_ = dielectric;
                bool _e658_ = (_e656_ && _e657_);
                phi_4288_ = _e658_;
                if (_e658_) {
                    PathSurface _e659_ = surface_14_;
                    param_213_ = _e659_;
                    float3 _e660_ = next;
                    param_214_ = _e660_;
                    const bool _e637 = PathCrossesVolume_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b(param_213_, param_214_);
                    phi_4288_ = _e637;
                }
                bool _e663_ = phi_4288_;
                if (_e663_) {
                    bool _e665_ = surface_14_.front;
                    if (_e665_) {
                        float3 _e667_ = surface_14_.absorption;
                        local_36_ = _e667_;
                    } else {
                        local_36_ = float3(0.0, 0.0, 0.0);
                    }
                    float3 _e668_ = local_36_;
                    absorption_2_ = _e668_;
                    float _e670_ = surface_14_.ior;
                    float _e672_ = surface_14_.ior;
                    ior2_ = (_e670_ * _e672_);
                    bool _e675_ = surface_14_.front;
                    if (_e675_) {
                        float _e676_ = ior2_;
                        local_37_ = _e676_;
                    } else {
                        float _e677_ = ior2_;
                        local_37_ = (1.0 / _e677_);
                    }
                    float _e679_ = local_37_;
                    float _e680_ = etaScale;
                    etaScale = (_e680_ * _e679_);
                }
                bool _e682_ = continues;
                if (_e682_) {
                    float _e684_ = throughput.x;
                    float _e686_ = throughput.y;
                    float _e688_ = throughput.z;
                    peak = max(_e684_, max(_e686_, _e688_));
                    float _e691_ = peak;
                    bool _e692_ = (_e691_ > 0.0);
                    phi_4337_ = _e692_;
                    if (_e692_) {
                        float _e693_ = peak;
                        param_215_ = _e693_;
                        const bool _e675 = PathIsFinite_u0028_f1_u003b(param_215_);
                        phi_4337_ = _e675;
                    }
                    bool _e696_ = phi_4337_;
                    continues = _e696_;
                    bool _e697_ = continues;
                    uint _e698_ = bounce;
                    if ((_e697_ && (_e698_ >= 3u))) {
                        float _e701_ = peak;
                        float _e702_ = etaScale;
                        survive = clamp((_e701_ * _e702_), 0.05, 0.95);
                        uint _e705_ = rng_3_;
                        param_216_ = _e705_;
                        const float _e689 = PathRandom_u0028_u1_u003b(param_216_);
                        uint _e707_ = param_216_;
                        rng_3_ = _e707_;
                        float _e708_ = survive;
                        continues = (_e689 < _e708_);
                        float _e710_ = survive;
                        float3 _e711_ = throughput;
                        throughput = (_e711_ / (_e710_).xxx);
                    }
                    float3 _e714_ = next;
                    PathSurface _e716_ = surface_14_;
                    param_217_ = _e716_;
                    param_218_ = normalize(_e714_);
                    param_219_ = 3e38;
                    const TraceRay_ _e701 = PathSpawnRay_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_f1_u003b(param_217_, param_218_, param_219_);
                    ray_5_ = _e701;
                }
            }
            float3 _e718_ = direct;
            bool _e720_ = any((_e718_ != float3(0.0, 0.0, 0.0)));
            phi_4381_ = _e720_;
            if (_e720_) {
                TraceRay_ _e721_ = shadow_1_;
                param_220_ = _e721_;
                uint _e722_ = rng_3_;
                param_221_ = _e722_;
                const TraceHit _e711 = PathIntersect_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(param_220_, param_221_);
                uint _e724_ = param_221_;
                rng_3_ = _e724_;
                phi_4381_ = (_e711.primitiveIndex == 4294967295u);
            }
            bool _e728_ = phi_4381_;
            if (_e728_) {
                float3 _e729_ = direct;
                float3 _e730_ = radiance;
                radiance = (_e730_ + _e729_);
            }
            bool _e732_ = continues;
            if (!(_e732_)) {
                break;
            }
            continue;
        } else {
            break;
        }
    }
    float3 _e737_ = radiance;
    float _e738_ = coverage;
    return float4(_e737_.x, _e737_.y, _e737_.z, _e738_);
}

TraceRay_ PathCameraRay_u0028_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_vu2_u003b_u1_u003b_u1_u003b_vu2_u003b(inout PathView view_9_, inout uint2 dimensions, inout uint pixel_1_, inout uint absoluteSample_1_, inout uint2 scramble)
{
    uint row_1_ = (uint)0;
    uint cx = (uint)0;
    uint cy = (uint)0;
    float x_2_ = (float)0;
    float y_4_ = (float)0;
    float3 offset_1_ = (float3)0;
    float3 direction_7_ = (float3)0;
    float cosine_4_ = (float)0;

    uint _e132_4 = absoluteSample_1_;
    row_1_ = _e132_4;
    uint _e133_8 = row_1_;
    uint _e136_7 = row_1_;
    row_1_ = (_e136_7 ^ (_e133_8 >> asuint(16u)));
    uint _e138_9 = row_1_;
    uint _e142_7 = row_1_;
    row_1_ = (_e142_7 ^ ((_e138_9 >> asuint(8u)) & 16711935u));
    uint _e144_10 = row_1_;
    uint _e148_6 = row_1_;
    row_1_ = (_e148_6 ^ ((_e144_10 >> asuint(4u)) & 252645135u));
    uint _e150_10 = row_1_;
    uint _e154_7 = row_1_;
    row_1_ = (_e154_7 ^ ((_e150_10 >> asuint(2u)) & 858993459u));
    uint _e156_7 = row_1_;
    uint _e160_9 = row_1_;
    row_1_ = (_e160_9 ^ ((_e156_7 >> asuint(1u)) & 1431655765u));
    uint _e162_10 = absoluteSample_1_;
    uint _e165_11 = scramble.x;
    cx = reversebits(((_e162_10 * 2654435769u) + _e165_11));
    uint _e168_8 = row_1_;
    uint _e171_6 = scramble.y;
    cy = reversebits(((_e168_8 * 2246822507u) + _e171_6));
    uint _e174_7 = pixel_1_;
    uint _e176_9 = dimensions.x;
    uint _e179_8 = cx;
    uint _e186_5 = dimensions.x;
    x_2_ = ((float(naga_mod(_e174_7, _e176_9)) + (float((_e179_8 >> asuint(8u))) * 5.9604645e-8)) / float(_e186_5));
    uint _e189_8 = pixel_1_;
    uint _e191_5 = dimensions.x;
    uint _e194_4 = cy;
    uint _e201_7 = dimensions.y;
    y_4_ = ((float(naga_div(_e189_8, _e191_5)) + (float((_e194_4 >> asuint(8u))) * 5.9604645e-8)) / float(_e201_7));
    float4 _e205_5 = view_9_.rightOrtho;
    float _e209_8 = view_9_.bounds.x;
    float _e212_6 = view_9_.bounds.y;
    float _e213_6 = x_2_;
    float4 _e217_6 = view_9_.up;
    float _e221_6 = view_9_.bounds.w;
    float _e224_7 = view_9_.bounds.z;
    float _e225_9 = y_4_;
    offset_1_ = ((_e205_5.xyz * lerp(_e209_8, _e212_6, _e213_6)) + (_e217_6.xyz * lerp(_e221_6, _e224_7, _e225_9)));
    float _e231_9 = view_9_.rightOrtho.w;
    if ((_e231_9 != 0.0)) {
        float4 _e234_4 = view_9_.eyeNear;
        float3 _e236_5 = offset_1_;
        float3 _e237_6 = (_e234_4.xyz + _e236_5);
        float _e240_5 = view_9_.eyeNear.w;
        float4 _e246_6 = view_9_.forwardFar;
        const TraceRay_ traceray_1 = ConstructTraceRay_(float4(_e237_6.x, _e237_6.y, _e237_6.z, _e240_5), _e246_6);
        return traceray_1;
    }
    float4 _e249_5 = view_9_.forwardFar;
    float _e253_2 = view_9_.eyeNear.w;
    float3 _e255_4 = offset_1_;
    direction_7_ = normalize(((_e249_5.xyz * _e253_2) + _e255_4));
    float3 _e258_2 = direction_7_;
    float4 _e260_4 = view_9_.forwardFar;
    cosine_4_ = dot(_e258_2, _e260_4.xyz);
    float4 _e264_4 = view_9_.eyeNear;
    float3 _e265_1 = _e264_4.xyz;
    float _e268_3 = view_9_.eyeNear.w;
    float _e269_4 = cosine_4_;
    float3 _e275_4 = direction_7_;
    float _e278_2 = view_9_.forwardFar.w;
    float _e279_2 = cosine_4_;
    const TraceRay_ traceray_2 = ConstructTraceRay_(float4(_e265_1.x, _e265_1.y, _e265_1.z, (_e268_3 / _e269_4)), float4(_e275_4.x, _e275_4.y, _e275_4.z, (_e278_2 / _e279_2)));
    return traceray_2;
}

PathView PathLoadView_u0028_()
{
    uint start_4_ = (uint)0;
    PathView view_10_ = (PathView)0;
    uint param_222_ = (uint)0;
    uint param_223_ = (uint)0;
    uint param_224_ = (uint)0;
    uint param_225_ = (uint)0;
    uint param_226_ = (uint)0;
    uint param_227_ = (uint)0;
    uint param_228_ = (uint)0;
    uint i = (uint)0;
    uint param_229_ = (uint)0;
    uint i_1_ = (uint)0;
    uint param_230_ = (uint)0;
    uint param_231_ = (uint)0;
    uint param_232_ = (uint)0;

    uint _e136_8 = asuint(unnamed_2_.Load(0+0));
    start_4_ = _e136_8;
    uint _e137_5 = start_4_;
    param_222_ = _e137_5;
    const float4 _e20 = PathReadVector_u0028_u1_u003b(param_222_);
    view_10_.eyeNear = _e20;
    uint _e140_9 = start_4_;
    param_223_ = (_e140_9 + 4u);
    const float4 _e25 = PathReadVector_u0028_u1_u003b(param_223_);
    view_10_.forwardFar = _e25;
    uint _e144_11 = start_4_;
    param_224_ = (_e144_11 + 8u);
    const float4 _e30 = PathReadVector_u0028_u1_u003b(param_224_);
    view_10_.rightOrtho = _e30;
    uint _e148_7 = start_4_;
    param_225_ = (_e148_7 + 12u);
    const float4 _e35 = PathReadVector_u0028_u1_u003b(param_225_);
    view_10_.up = _e35;
    uint _e152_8 = start_4_;
    param_226_ = (_e152_8 + 16u);
    const float4 _e40 = PathReadVector_u0028_u1_u003b(param_226_);
    view_10_.bounds = _e40;
    uint _e156_8 = start_4_;
    param_227_ = (_e156_8 + 20u);
    const float4 _e45 = PathReadVector_u0028_u1_u003b(param_227_);
    view_10_.background = _e45;
    uint _e160_10 = start_4_;
    param_228_ = (_e160_10 + 24u);
    const float4 _e50 = PathReadVector_u0028_u1_u003b(param_228_);
    view_10_.ambient = _e50;
    i = 0u;
    uint2 loop_bound_6 = uint2(4294967295u, 4294967295u);
    bool loop_init_3 = true;
    while(true) {
        if (all(loop_bound_6 == uint2(0u, 0u))) { break; }
        loop_bound_6 -= uint2(loop_bound_6.y == 0u, 1u);
        if (!loop_init_3) {
            uint _e175_7 = i;
            i = (_e175_7 + asuint(int(1)));
        }
        loop_init_3 = false;
        uint _e164_10 = i;
        if ((_e164_10 < 3u)) {
            uint _e166_12 = i;
            uint _e167_8 = start_4_;
            uint _e169_7 = i;
            param_229_ = ((_e167_8 + 28u) + (4u * _e169_7));
            const float4 _e64 = PathReadVector_u0028_u1_u003b(param_229_);
            view_10_.gradient[min(uint(_e166_12), 2u)] = _e64;
            continue;
        } else {
            break;
        }
    }
    i_1_ = 0u;
    uint2 loop_bound_7 = uint2(4294967295u, 4294967295u);
    bool loop_init_4 = true;
    while(true) {
        if (all(loop_bound_7 == uint2(0u, 0u))) { break; }
        loop_bound_7 -= uint2(loop_bound_7.y == 0u, 1u);
        if (!loop_init_4) {
            uint _e189_9 = i_1_;
            i_1_ = (_e189_9 + asuint(int(1)));
        }
        loop_init_4 = false;
        uint _e178_10 = i_1_;
        if ((_e178_10 < 5u)) {
            uint _e180_13 = i_1_;
            uint _e181_9 = start_4_;
            uint _e183_4 = i_1_;
            param_230_ = ((_e181_9 + 40u) + (4u * _e183_4));
            const float4 _e83 = PathReadVector_u0028_u1_u003b(param_230_);
            view_10_.curvature[min(uint(_e180_13), 4u)] = _e83;
            continue;
        } else {
            break;
        }
    }
    uint _e192_6 = start_4_;
    param_231_ = (_e192_6 + 60u);
    const float4 _e93 = PathReadVector_u0028_u1_u003b(param_231_);
    view_10_.environment = _e93;
    uint _e196_9 = start_4_;
    param_232_ = (_e196_9 + 64u);
    const float4 _e98 = PathReadVector_u0028_u1_u003b(param_232_);
    view_10_.sky = _e98;
    PathView _e200_8 = view_10_;
    const PathView pathview = _e200_8;
    return pathview;
}

void main_1_()
{
    uint index_11_ = (uint)0;
    uint pixel_2_ = (uint)0;
    PathView view_11_ = (PathView)0;
    float4 sum_1_ = (float4)0;
    float4 local_38_ = (float4)0;
    uint pixelSeed_1_ = (uint)0;
    uint2 scramble_1_ = (uint2)0;
    uint param_233_ = (uint)0;
    uint param_234_ = (uint)0;
    uint azimuthOffset = (uint)0;
    uint param_235_ = (uint)0;
    uint radiusOffset = (uint)0;
    uint param_236_ = (uint)0;
    uint lobeOffset = (uint)0;
    uint param_237_ = (uint)0;
    uint sampleIndex = (uint)0;
    uint absoluteSample_2_ = (uint)0;
    uint rng_4_ = (uint)0;
    uint azimuth_3_ = (uint)0;
    uint radius_3_ = (uint)0;
    uint lobe = (uint)0;
    float3 primaryScatter_1_ = (float3)0;
    TraceRay_ ray_6_ = (TraceRay_)0;
    PathView param_238_ = (PathView)0;
    uint2 param_239_ = (uint2)0;
    uint param_240_ = (uint)0;
    uint param_241_ = (uint)0;
    uint2 param_242_ = (uint2)0;
    TraceRay_ param_243_ = (TraceRay_)0;
    uint param_244_ = (uint)0;
    uint param_245_ = (uint)0;
    PathView param_246_ = (PathView)0;
    uint param_247_ = (uint)0;
    uint param_248_ = (uint)0;
    float3 param_249_ = (float3)0;
    uint param_250_ = (uint)0;

    uint _e156_9 = gl_GlobalInvocationID_1_.x;
    index_11_ = _e156_9;
    uint _e157_8 = index_11_;
    uint _e160_11 = dispatch.tile.z;
    if ((_e157_8 >= _e160_11)) {
        return;
    }
    uint _e164_11 = dispatch.tile.x;
    uint _e165_12 = index_11_;
    uint _e168_9 = dispatch.tile.y;
    uint _e171_7 = index_11_;
    uint _e174_8 = dispatch.tile.y;
    uint _e178_11 = dispatch.frame.x;
    pixel_2_ = ((_e164_11 + naga_mod(_e165_12, _e168_9)) + (naga_div(_e171_7, _e174_8) * _e178_11));
    const PathView _e68 = PathLoadView_u0028_();
    view_11_ = _e68;
    uint _e184_11 = dispatch.sampling.w;
    if (((_e184_11 & 1u) != 0u)) {
        local_38_ = float4(0.0, 0.0, 0.0, 0.0);
    } else {
        uint _e187_6 = index_11_;
        float4 _e190_7 = asfloat(unnamed_3_.Load4(_e187_6*16+0));
        local_38_ = _e190_7;
    }
    float4 _e191_6 = local_38_;
    sum_1_ = _e191_6;
    uint _e194_5 = dispatch.frame.z;
    uint _e195_10 = pixel_2_;
    pixelSeed_1_ = (_e194_5 ^ (_e195_10 * 2654435769u));
    uint _e198_4 = pixelSeed_1_;
    param_233_ = (_e198_4 ^ 1757159915u);
    const uint _e99 = PathPermute_u0028_u1_u003b(param_233_);
    uint _e201_8 = pixelSeed_1_;
    param_234_ = (_e201_8 ^ 3266489909u);
    const uint _e103 = PathPermute_u0028_u1_u003b(param_234_);
    scramble_1_ = uint2(_e99, _e103);
    uint _e205_6 = pixelSeed_1_;
    param_235_ = (_e205_6 ^ 1993882357u);
    const uint _e108 = PathPermute_u0028_u1_u003b(param_235_);
    azimuthOffset = _e108;
    uint _e208_6 = pixelSeed_1_;
    param_236_ = (_e208_6 ^ 458671337u);
    const uint _e112 = PathPermute_u0028_u1_u003b(param_236_);
    radiusOffset = _e112;
    uint _e211_8 = pixelSeed_1_;
    param_237_ = (_e211_8 ^ 3875765969u);
    const uint _e116 = PathPermute_u0028_u1_u003b(param_237_);
    lobeOffset = _e116;
    sampleIndex = 0u;
    uint2 loop_bound_8 = uint2(4294967295u, 4294967295u);
    bool loop_init_5 = true;
    while(true) {
        if (all(loop_bound_8 == uint2(0u, 0u))) { break; }
        loop_bound_8 -= uint2(loop_bound_8.y == 0u, 1u);
        if (!loop_init_5) {
            uint _e278_3 = sampleIndex;
            sampleIndex = (_e278_3 + asuint(int(1)));
        }
        loop_init_5 = false;
        uint _e214_8 = sampleIndex;
        uint _e217_7 = dispatch.sampling.y;
        if ((_e214_8 < _e217_7)) {
            uint _e221_7 = dispatch.sampling.x;
            uint _e222_7 = sampleIndex;
            absoluteSample_2_ = (_e221_7 + _e222_7);
            uint _e224_8 = pixelSeed_1_;
            uint _e225_10 = absoluteSample_2_;
            rng_4_ = (_e224_8 ^ (_e225_10 * 2246822507u));
            uint _e228_4 = azimuthOffset;
            uint _e229_8 = absoluteSample_2_;
            azimuth_3_ = (_e228_4 + (_e229_8 * 3242174889u));
            uint _e232_4 = radiusOffset;
            uint _e233_2 = absoluteSample_2_;
            radius_3_ = (_e232_4 + (_e233_2 * 2447445413u));
            uint _e236_6 = lobeOffset;
            uint _e237_7 = absoluteSample_2_;
            lobe = (_e236_6 + (_e237_7 * 2654435769u));
            uint _e240_6 = lobe;
            uint _e244_1 = azimuth_3_;
            uint _e248_4 = radius_3_;
            primaryScatter_1_ = (float3(float((_e240_6 >> asuint(8u))), float((_e244_1 >> asuint(8u))), float((_e248_4 >> asuint(8u)))) * 5.9604645e-8);
            PathView _e254_3 = view_11_;
            param_238_ = _e254_3;
            uint4 _e256_2 = dispatch.frame;
            param_239_ = _e256_2.xy;
            uint _e258_3 = pixel_2_;
            param_240_ = _e258_3;
            uint _e259_5 = absoluteSample_2_;
            param_241_ = _e259_5;
            uint2 _e260_5 = scramble_1_;
            param_242_ = _e260_5;
            const TraceRay_ _e176 = PathCameraRay_u0028_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_vu2_u003b_u1_u003b_u1_u003b_vu2_u003b(param_238_, param_239_, param_240_, param_241_, param_242_);
            ray_6_ = _e176;
            TraceRay_ _e262_2 = ray_6_;
            param_243_ = _e262_2;
            uint _e265_2 = dispatch.frame.w;
            param_244_ = _e265_2;
            uint _e268_4 = dispatch.sampling.z;
            param_245_ = _e268_4;
            PathView _e269_5 = view_11_;
            param_246_ = _e269_5;
            uint _e270_2 = pixelSeed_1_;
            param_247_ = _e270_2;
            uint _e271_2 = absoluteSample_2_;
            param_248_ = _e271_2;
            float3 _e272_3 = primaryScatter_1_;
            param_249_ = _e272_3;
            uint _e273_3 = rng_4_;
            param_250_ = _e273_3;
            const float4 _e191 = IntegrateVulkanPath_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b_u1_u003b_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_u1_u003b_u1_u003b_vf3_u003b_u1_u003b(param_243_, param_244_, param_245_, param_246_, param_247_, param_248_, param_249_, param_250_);
            uint _e275_5 = param_250_;
            rng_4_ = _e275_5;
            float4 _e276_2 = sum_1_;
            sum_1_ = (_e276_2 + _e191);
            continue;
        } else {
            break;
        }
    }
    uint _e281_3 = index_11_;
    float4 _e282_2 = sum_1_;
    unnamed_3_.Store4(_e281_3*16+0, asuint(_e282_2));
    return;
}

[numthreads(64, 1, 1)]
void main(uint3 gl_GlobalInvocationID : SV_DispatchThreadID)
{
    gl_GlobalInvocationID_1_ = gl_GlobalInvocationID;
    main_1_();
    return;
}
