/*
 * WebGPU path integration kernel. Keep resource slots synchronized with this backend's tracer.
 * Originally translated by Naga. This source is maintained independently.
 */
struct TraceNode {
    low: vec4<f32>,
    high: vec4<f32>,
}

struct TraceRay {
    origin: vec4<f32>,
    direction: vec4<f32>,
}

struct TraceHit {
    distance: f32,
    u: f32,
    v: f32,
    primitiveIndex: u32,
}

struct PathView {
    eyeNear: vec4<f32>,
    forwardFar: vec4<f32>,
    rightOrtho: vec4<f32>,
    up: vec4<f32>,
    bounds: vec4<f32>,
    background: vec4<f32>,
    ambient: vec4<f32>,
    gradient: array<vec4<f32>, 3>,
    curvature: array<vec4<f32>, 5>,
    environment: vec4<f32>,
    sky: vec4<f32>,
}

struct PathFace {
    verticesAndMaterial: vec4<u32>,
    geometricBits: vec4<u32>,
}

struct PathMaterial {
    colorRoughness: vec4<f32>,
    specularMetalness: vec4<f32>,
    coverageFlagsModel: vec4<f32>,
    transmissionIorThin: vec4<f32>,
    absorption: vec4<f32>,
}

struct PathLight {
    position: vec4<f32>,
    energy: vec4<f32>,
    cone: vec4<f32>,
    decay: vec4<f32>,
}

struct PathSurface {
    position: vec3<f32>,
    normal: vec3<f32>,
    geometric: vec3<f32>,
    color: vec3<f32>,
    specular: vec3<f32>,
    roughness: f32,
    metalness: f32,
    model: u32,
    absorption: vec3<f32>,
    transmission: f32,
    ior: f32,
    thinWalled: bool,
    front: bool,
    glossScale: vec3<f32>,
}

struct PathScatter {
    direction: vec3<f32>,
    weight: vec3<f32>,
    delta: bool,
}

struct NodeBuffer {
    nodes: array<TraceNode>,
}

struct TracePrimitive {
    a: vec4<f32>,
    b: vec4<f32>,
    c: vec4<f32>,
}

struct TriangleBuffer {
    primitives: array<TracePrimitive>,
}

struct SceneData {
    sceneWords: array<u32>,
}

struct PathDispatch {
    frame: vec4<u32>,
    tile: vec4<u32>,
    sampling: vec4<u32>,
}

struct TileOutput {
    sums: array<vec4<f32>>,
}

@group(0) @binding(2)
var<storage> unnamed: NodeBuffer;
@group(0) @binding(3)
var<storage> unnamed_1: TriangleBuffer;
@group(0) @binding(0)
var<storage> unnamed_2: SceneData;
@group(0) @binding(4)
var<uniform> dispatch: PathDispatch;
var<private> gl_GlobalInvocationID_1: vec3<u32>;
@group(0) @binding(1)
var<storage, read_write> unnamed_3: TileOutput;

fn PathIsFinite_u0028_f1_u003b(value: ptr<function, f32>) -> bool {
    let _e120 = (*value);
    return ((bitcast<u32>(_e120) & 2147483647u) < 2139095040u);
}

fn PathVisibleMicrofacet_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_vf3_u003b_vf2_u003b(surface: ptr<function, PathSurface>, view: ptr<function, vec3<f32>>, tangent: ptr<function, vec3<f32>>, bitangent: ptr<function, vec3<f32>>, disk: ptr<function, vec2<f32>>) -> vec3<f32> {
    var n: vec3<f32>;
    var alpha: f32;
    var stretched: vec3<f32>;
    var radial2_: f32;
    var first: vec3<f32>;
    var local: vec3<f32>;
    var second: vec3<f32>;
    var projected: vec3<f32>;
    var microfacet: vec3<f32>;

    let _e134 = (*surface).normal;
    n = _e134;
    let _e136 = (*surface).roughness;
    let _e138 = (*surface).roughness;
    alpha = (_e136 * _e138);
    let _e140 = alpha;
    let _e141 = (*view);
    let _e142 = (*tangent);
    let _e145 = alpha;
    let _e146 = (*view);
    let _e147 = (*bitangent);
    let _e150 = (*view);
    let _e151 = n;
    stretched = normalize(vec3<f32>((_e140 * dot(_e141, _e142)), (_e145 * dot(_e146, _e147)), dot(_e150, _e151)));
    let _e155 = stretched;
    let _e157 = stretched;
    radial2_ = dot(_e155.xy, _e157.xy);
    let _e160 = radial2_;
    if (_e160 > 0f) {
        let _e163 = stretched[1u];
        let _e166 = stretched[0u];
        let _e168 = radial2_;
        local = (vec3<f32>(-(_e163), _e166, 0f) * inverseSqrt(_e168));
    } else {
        local = vec3<f32>(1f, 0f, 0f);
    }
    let _e171 = local;
    first = _e171;
    let _e172 = stretched;
    let _e173 = first;
    second = cross(_e172, _e173);
    let _e176 = (*disk)[0u];
    let _e178 = (*disk)[0u];
    let _e184 = (*disk)[1u];
    let _e186 = stretched[2u];
    (*disk)[1u] = mix(sqrt(max(0f, (1f - (_e176 * _e178)))), _e184, (0.5f * (1f + _e186)));
    let _e192 = (*disk)[0u];
    let _e193 = first;
    let _e196 = (*disk)[1u];
    let _e197 = second;
    let _e200 = (*disk);
    let _e201 = (*disk);
    let _e206 = stretched;
    projected = (((_e193 * _e192) + (_e197 * _e196)) + (_e206 * sqrt(max(0f, (1f - dot(_e200, _e201))))));
    let _e209 = alpha;
    let _e210 = projected;
    let _e212 = (_e210.xy * _e209);
    let _e214 = projected[2u];
    microfacet = normalize(vec3<f32>(_e212.x, _e212.y, max(0f, _e214)));
    let _e220 = (*tangent);
    let _e222 = microfacet[0u];
    let _e224 = (*bitangent);
    let _e226 = microfacet[1u];
    let _e229 = n;
    let _e231 = microfacet[2u];
    return (((_e220 * _e222) + (_e224 * _e226)) + (_e229 * _e231));
}

fn PathDiffuseProbability_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(surface_1: ptr<function, PathSurface>) -> f32 {
    var luminance: vec3<f32>;
    var diffuse: f32;
    var gloss: f32;
    var local_1: f32;

    let _e125 = (*surface_1).model;
    if (_e125 != 2u) {
        return 1f;
    }
    luminance = vec3<f32>(0.2126f, 0.7152f, 0.0722f);
    let _e128 = (*surface_1).metalness;
    let _e131 = (*surface_1).color;
    let _e133 = luminance;
    diffuse = dot((_e131 * (1f - _e128)), _e133);
    let _e136 = (*surface_1).specular;
    let _e138 = (*surface_1).color;
    let _e140 = (*surface_1).metalness;
    let _e143 = luminance;
    gloss = (2f * dot(mix(_e136, _e138, vec3(_e140)), _e143));
    let _e146 = diffuse;
    let _e147 = gloss;
    if ((_e146 + _e147) > 0f) {
        let _e150 = diffuse;
        let _e151 = diffuse;
        let _e152 = gloss;
        local_1 = (_e150 / (_e151 + _e152));
    } else {
        local_1 = 1f;
    }
    let _e155 = local_1;
    return _e155;
}

fn PathSampleReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b(surface_2: ptr<function, PathSurface>, view_1: ptr<function, vec3<f32>>, variates: ptr<function, vec3<f32>>) -> vec3<f32> {
    var selector: f32;
    var azimuth: f32;
    var elevation: f32;
    var disk_1: vec2<f32>;
    var n_1: vec3<f32>;
    var axis: vec3<f32>;
    var tangent_1: vec3<f32>;
    var bitangent_1: vec3<f32>;
    var param: PathSurface;
    var param_1: PathSurface;
    var param_2: vec3<f32>;
    var param_3: vec3<f32>;
    var param_4: vec3<f32>;
    var param_5: vec2<f32>;

    let _e137 = (*variates)[0u];
    selector = _e137;
    let _e139 = (*variates)[1u];
    azimuth = (6.2831855f * _e139);
    let _e142 = (*variates)[2u];
    elevation = _e142;
    let _e143 = azimuth;
    let _e145 = azimuth;
    let _e148 = elevation;
    disk_1 = (vec2<f32>(cos(_e143), sin(_e145)) * sqrt(_e148));
    let _e152 = (*surface_2).normal;
    n_1 = _e152;
    let _e154 = n_1[2u];
    axis = select(vec3<f32>(1f, 0f, 0f), vec3<f32>(0f, 0f, 1f), vec3((abs(_e154) < 0.99f)));
    let _e159 = axis;
    let _e160 = n_1;
    tangent_1 = normalize(cross(_e159, _e160));
    let _e163 = n_1;
    let _e164 = tangent_1;
    bitangent_1 = cross(_e163, _e164);
    let _e166 = selector;
    let _e167 = (*surface_2);
    param = _e167;
    let _e168 = PathDiffuseProbability_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param));
    if (_e166 < _e168) {
        let _e170 = tangent_1;
        let _e172 = disk_1[0u];
        let _e174 = bitangent_1;
        let _e176 = disk_1[1u];
        let _e179 = n_1;
        let _e180 = elevation;
        return (((_e170 * _e172) + (_e174 * _e176)) + (_e179 * sqrt((1f - _e180))));
    }
    let _e185 = (*view_1);
    let _e187 = (*surface_2);
    param_1 = _e187;
    let _e188 = (*view_1);
    param_2 = _e188;
    let _e189 = tangent_1;
    param_3 = _e189;
    let _e190 = bitangent_1;
    param_4 = _e190;
    let _e191 = disk_1;
    param_5 = _e191;
    let _e192 = PathVisibleMicrofacet_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_vf3_u003b_vf2_u003b((&param_1), (&param_2), (&param_3), (&param_4), (&param_5));
    return reflect(-(_e185), _e192);
}

fn PathFresnel_u0028_f1_u003b_f1_u003b_b1_u003b(cosine: ptr<function, f32>, eta: ptr<function, f32>, thinWalled: ptr<function, bool>) -> f32 {
    var sin2_: f32;
    var transmitted: f32;
    var s: f32;
    var p: f32;
    var value_1: f32;
    var local_2: f32;

    let _e128 = (*cosine);
    (*cosine) = clamp(_e128, 0f, 1f);
    let _e130 = (*cosine);
    let _e131 = (*cosine);
    let _e134 = (*eta);
    let _e135 = (*eta);
    sin2_ = ((1f - (_e130 * _e131)) / (_e134 * _e135));
    let _e138 = sin2_;
    if (_e138 >= 1f) {
        return 1f;
    }
    let _e140 = sin2_;
    transmitted = sqrt((1f - _e140));
    let _e143 = (*cosine);
    let _e144 = (*eta);
    let _e145 = transmitted;
    let _e148 = (*cosine);
    let _e149 = (*eta);
    let _e150 = transmitted;
    s = ((_e143 - (_e144 * _e145)) / (_e148 + (_e149 * _e150)));
    let _e154 = (*eta);
    let _e155 = (*cosine);
    let _e157 = transmitted;
    let _e159 = (*eta);
    let _e160 = (*cosine);
    let _e162 = transmitted;
    p = (((_e154 * _e155) - _e157) / ((_e159 * _e160) + _e162));
    let _e165 = s;
    let _e166 = s;
    let _e168 = p;
    let _e169 = p;
    value_1 = (0.5f * ((_e165 * _e166) + (_e168 * _e169)));
    let _e173 = (*thinWalled);
    if _e173 {
        let _e174 = value_1;
        let _e176 = value_1;
        local_2 = ((2f * _e174) / (1f + _e176));
    } else {
        let _e179 = value_1;
        local_2 = _e179;
    }
    let _e180 = local_2;
    return _e180;
}

fn PathRoughDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(surface_3: ptr<function, PathSurface>) -> bool {
    var phi_2050_: bool;

    let _e121 = (*surface_3).ior;
    let _e122 = (_e121 > 1f);
    phi_2050_ = _e122;
    if _e122 {
        let _e124 = (*surface_3).roughness;
        phi_2050_ = (_e124 > 0.015f);
    }
    let _e127 = phi_2050_;
    return _e127;
}

fn PathDielectricTint_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(surface_4: ptr<function, PathSurface>) -> vec3<f32> {
    var local_3: vec3<f32>;

    let _e122 = (*surface_4).thinWalled;
    if _e122 {
        let _e124 = (*surface_4).color;
        local_3 = _e124;
    } else {
        let _e126 = (*surface_4).color;
        local_3 = sqrt(_e126);
    }
    let _e128 = local_3;
    return _e128;
}

fn PathRelativeIor_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b(surface_5: ptr<function, PathSurface>) -> f32 {
    var local_4: f32;

    let _e122 = (*surface_5).front;
    let _e124 = (*surface_5).thinWalled;
    if (_e122 || _e124) {
        let _e127 = (*surface_5).ior;
        local_4 = _e127;
    } else {
        let _e129 = (*surface_5).ior;
        local_4 = (1f / _e129);
    }
    let _e131 = local_4;
    return _e131;
}

fn PathSampleDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b(surface_6: ptr<function, PathSurface>, view_2: ptr<function, vec3<f32>>, variates_1: ptr<function, vec3<f32>>) -> PathScatter {
    var selector_1: f32;
    var azimuth_1: f32;
    var elevation_1: f32;
    var eta_1: f32;
    var param_6: PathSurface;
    var param_7: PathSurface;
    var rough: bool;
    var param_8: PathSurface;
    var normal: vec3<f32>;
    var halfVector: vec3<f32>;
    var axis_1: vec3<f32>;
    var tangent_2: vec3<f32>;
    var param_9: PathSurface;
    var param_10: vec3<f32>;
    var param_11: vec3<f32>;
    var param_12: vec3<f32>;
    var param_13: vec2<f32>;
    var cosine_1: f32;
    var reflected: bool;
    var param_14: f32;
    var param_15: f32;
    var param_16: bool;
    var outgoing: vec3<f32>;
    var local_5: vec3<f32>;
    var sign: f32;
    var ratio: f32;
    var weight: vec3<f32>;
    var local_6: vec3<f32>;
    var param_17: PathSurface;
    var phi_2571_: bool;

    let _e152 = (*variates_1)[0u];
    selector_1 = _e152;
    let _e154 = (*variates_1)[1u];
    azimuth_1 = (6.2831855f * _e154);
    let _e157 = (*variates_1)[2u];
    elevation_1 = _e157;
    let _e158 = (*surface_6);
    param_6 = _e158;
    let _e159 = PathRelativeIor_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param_6));
    eta_1 = _e159;
    let _e160 = eta_1;
    if (_e160 == 1f) {
        let _e162 = (*view_2);
        let _e164 = (*surface_6);
        param_7 = _e164;
        let _e165 = PathDielectricTint_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param_7));
        return PathScatter(-(_e162), _e165, true);
    }
    let _e167 = (*surface_6);
    param_8 = _e167;
    let _e168 = PathRoughDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param_8));
    rough = _e168;
    let _e170 = (*surface_6).normal;
    normal = _e170;
    let _e171 = normal;
    halfVector = _e171;
    let _e172 = rough;
    if _e172 {
        let _e174 = normal[2u];
        axis_1 = select(vec3<f32>(1f, 0f, 0f), vec3<f32>(0f, 0f, 1f), vec3((abs(_e174) < 0.99f)));
        let _e179 = axis_1;
        let _e180 = normal;
        tangent_2 = normalize(cross(_e179, _e180));
        let _e183 = normal;
        let _e184 = tangent_2;
        let _e186 = azimuth_1;
        let _e188 = azimuth_1;
        let _e191 = elevation_1;
        let _e194 = (*surface_6);
        param_9 = _e194;
        let _e195 = (*view_2);
        param_10 = _e195;
        let _e196 = tangent_2;
        param_11 = _e196;
        param_12 = cross(_e183, _e184);
        param_13 = (vec2<f32>(cos(_e186), sin(_e188)) * sqrt(_e191));
        let _e197 = PathVisibleMicrofacet_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_vf3_u003b_vf2_u003b((&param_9), (&param_10), (&param_11), (&param_12), (&param_13));
        halfVector = _e197;
    }
    let _e198 = (*view_2);
    let _e199 = halfVector;
    cosine_1 = dot(_e198, _e199);
    let _e201 = cosine_1;
    if !((_e201 > 0f)) {
        return PathScatter(vec3<f32>(0f, 0f, 0f), vec3<f32>(0f, 0f, 0f), false);
    }
    let _e204 = selector_1;
    let _e205 = cosine_1;
    param_14 = _e205;
    let _e206 = eta_1;
    param_15 = _e206;
    let _e208 = (*surface_6).thinWalled;
    param_16 = _e208;
    let _e209 = PathFresnel_u0028_f1_u003b_f1_u003b_b1_u003b((&param_14), (&param_15), (&param_16));
    reflected = (_e204 < _e209);
    let _e211 = (*view_2);
    let _e213 = halfVector;
    outgoing = reflect(-(_e211), _e213);
    let _e215 = reflected;
    if !(_e215) {
        let _e218 = (*surface_6).thinWalled;
        if _e218 {
            let _e219 = outgoing;
            let _e220 = normal;
            local_5 = reflect(_e219, _e220);
        } else {
            let _e222 = (*view_2);
            let _e224 = halfVector;
            let _e225 = eta_1;
            local_5 = refract(-(_e222), _e224, (1f / _e225));
        }
        let _e228 = local_5;
        outgoing = _e228;
    }
    let _e229 = reflected;
    sign = select(-1f, 1f, _e229);
    let _e231 = sign;
    let _e232 = normal;
    let _e233 = outgoing;
    let _e236 = ((_e231 * dot(_e232, _e233)) > 0f);
    phi_2571_ = _e236;
    if _e236 {
        let _e237 = sign;
        let _e239 = (*surface_6).geometric;
        let _e240 = outgoing;
        phi_2571_ = ((_e237 * dot(_e239, _e240)) > 0f);
    }
    let _e245 = phi_2571_;
    if !(_e245) {
        return PathScatter(vec3<f32>(0f, 0f, 0f), vec3<f32>(0f, 0f, 0f), false);
    }
    let _e248 = (*surface_6).thinWalled;
    let _e249 = eta_1;
    ratio = select(_e249, 1f, _e248);
    let _e251 = reflected;
    if _e251 {
        local_6 = vec3<f32>(1f, 1f, 1f);
    } else {
        let _e252 = (*surface_6);
        param_17 = _e252;
        let _e253 = PathDielectricTint_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param_17));
        let _e254 = ratio;
        let _e255 = ratio;
        local_6 = (_e253 / vec3((_e254 * _e255)));
    }
    let _e259 = local_6;
    weight = _e259;
    let _e260 = outgoing;
    let _e261 = weight;
    let _e262 = rough;
    return PathScatter(_e260, _e261, !(_e262));
}

fn PathPermute_u0028_u1_u003b(value_2: ptr<function, u32>) -> u32 {
    var mixed: u32;

    let _e121 = (*value_2);
    let _e122 = (*value_2);
    let _e128 = (*value_2);
    mixed = (((_e121 >> bitcast<u32>(((_e122 >> bitcast<u32>(28u)) + 4u))) ^ _e128) * 277803737u);
    let _e131 = mixed;
    let _e134 = mixed;
    return ((_e131 >> bitcast<u32>(22u)) ^ _e134);
}

fn PathRandom_u0028_u1_u003b(state: ptr<function, u32>) -> f32 {
    var param_18: u32;

    let _e121 = (*state);
    (*state) = ((_e121 * 747796405u) + 2891336453u);
    let _e124 = (*state);
    param_18 = _e124;
    let _e125 = PathPermute_u0028_u1_u003b((&param_18));
    return (f32((_e125 >> bitcast<u32>(8u))) * 0.000000059604645f);
}

fn PathSpawnRay_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_f1_u003b(surface_7: ptr<function, PathSurface>, direction: ptr<function, vec3<f32>>, limit: ptr<function, f32>) -> TraceRay {
    var magnitudes: vec3<f32>;
    var bias: f32;
    var sign_1: f32;

    let _e126 = (*surface_7).position;
    magnitudes = abs(_e126);
    let _e129 = magnitudes[0u];
    let _e131 = magnitudes[1u];
    let _e133 = magnitudes[2u];
    bias = max(0.000001f, (max(_e129, max(_e131, _e133)) * 0.00000071525574f));
    let _e139 = (*surface_7).geometric;
    let _e140 = (*direction);
    sign_1 = select(1f, -1f, (dot(_e139, _e140) < 0f));
    let _e145 = (*surface_7).position;
    let _e146 = sign_1;
    let _e147 = bias;
    let _e150 = (*surface_7).geometric;
    let _e152 = (_e145 + (_e150 * (_e146 * _e147)));
    let _e157 = (*direction);
    let _e158 = (*limit);
    let _e159 = bias;
    return TraceRay(vec4<f32>(_e152.x, _e152.y, _e152.z, 0f), vec4<f32>(_e157.x, _e157.y, _e157.z, (_e158 - _e159)));
}

fn PathCrossesVolume_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b(surface_8: ptr<function, PathSurface>, direction_1: ptr<function, vec3<f32>>) -> bool {
    var phi_2636_: bool;
    var phi_2642_: bool;
    var phi_2650_: bool;

    let _e123 = dispatch.sampling[3u];
    let _e125 = ((_e123 & 2u) != 0u);
    phi_2636_ = _e125;
    if _e125 {
        let _e127 = (*surface_8).transmission;
        phi_2636_ = (_e127 > 0f);
    }
    let _e130 = phi_2636_;
    phi_2642_ = _e130;
    if _e130 {
        let _e132 = (*surface_8).thinWalled;
        phi_2642_ = !(_e132);
    }
    let _e135 = phi_2642_;
    phi_2650_ = _e135;
    if _e135 {
        let _e137 = (*surface_8).geometric;
        let _e138 = (*direction_1);
        phi_2650_ = (dot(_e137, _e138) < 0f);
    }
    let _e142 = phi_2650_;
    return _e142;
}

fn PathGgx_u0028_f1_u003b_f1_u003b_f1_u003b_vf3_u003b_vf3_u003b(roughness: ptr<function, f32>, nv: ptr<function, f32>, nl: ptr<function, f32>, normal_1: ptr<function, vec3<f32>>, halfVector_1: ptr<function, vec3<f32>>) -> vec3<f32> {
    var alpha_1: f32;
    var alpha2_: f32;
    var tangent_3: vec3<f32>;
    var denominator: f32;
    var distribution: f32;
    var viewMask: f32;
    var lightMask: f32;
    var visibility: f32;

    let _e132 = (*roughness);
    let _e133 = (*roughness);
    alpha_1 = (_e132 * _e133);
    let _e135 = alpha_1;
    let _e136 = alpha_1;
    alpha2_ = (_e135 * _e136);
    let _e138 = (*normal_1);
    let _e139 = (*halfVector_1);
    tangent_3 = cross(_e138, _e139);
    let _e141 = alpha2_;
    let _e142 = alpha2_;
    let _e144 = tangent_3;
    let _e145 = tangent_3;
    denominator = (_e141 + ((1f - _e142) * dot(_e144, _e145)));
    let _e149 = alpha2_;
    let _e150 = denominator;
    let _e152 = denominator;
    distribution = (_e149 / ((3.1415927f * _e150) * _e152));
    let _e155 = (*nv);
    let _e156 = (*nv);
    let _e158 = alpha2_;
    let _e161 = alpha2_;
    viewMask = sqrt((((_e155 * _e156) * (1f - _e158)) + _e161));
    let _e164 = (*nl);
    let _e165 = (*nl);
    let _e167 = alpha2_;
    let _e170 = alpha2_;
    lightMask = sqrt((((_e164 * _e165) * (1f - _e167)) + _e170));
    let _e173 = (*nl);
    let _e174 = viewMask;
    let _e176 = (*nv);
    let _e177 = lightMask;
    visibility = (0.5f / ((_e173 * _e174) + (_e176 * _e177)));
    let _e181 = distribution;
    let _e182 = visibility;
    let _e183 = distribution;
    let _e184 = (*nv);
    let _e185 = viewMask;
    return vec3<f32>(_e181, _e182, (_e183 / (2f * (_e184 + _e185))));
}

fn PathEvaluateDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(surface_9: ptr<function, PathSurface>, view_3: ptr<function, vec3<f32>>, outgoing_1: ptr<function, vec3<f32>>, pdf: ptr<function, f32>) -> vec3<f32> {
    var normal_2: vec3<f32>;
    var nv_1: f32;
    var nl_1: f32;
    var eta_2: f32;
    var param_19: PathSurface;
    var reflected_1: bool;
    var visible: vec3<f32>;
    var local_7: vec3<f32>;
    var refracted: bool;
    var sum: vec3<f32>;
    var local_8: vec3<f32>;
    var norm2_: f32;
    var halfVector_2: vec3<f32>;
    var local_9: vec3<f32>;
    var vh: f32;
    var lh: f32;
    var local_10: bool;
    var cosine_2: f32;
    var terms: vec3<f32>;
    var param_20: f32;
    var param_21: f32;
    var param_22: f32;
    var param_23: vec3<f32>;
    var param_24: vec3<f32>;
    var fresnel: f32;
    var param_25: f32;
    var param_26: f32;
    var param_27: bool;
    var response: f32;
    var conversion: f32;
    var radianceScale: f32;
    var denominator_1: f32;
    var param_28: PathSurface;
    var phi_2157_: bool;
    var phi_2187_: bool;
    var phi_2257_: bool;

    (*pdf) = 0f;
    let _e157 = (*surface_9).normal;
    normal_2 = _e157;
    let _e158 = normal_2;
    let _e159 = (*view_3);
    nv_1 = dot(_e158, _e159);
    let _e161 = normal_2;
    let _e162 = (*outgoing_1);
    nl_1 = dot(_e161, _e162);
    let _e164 = nv_1;
    let _e165 = (_e164 <= 0f);
    phi_2157_ = _e165;
    if !(_e165) {
        let _e167 = nl_1;
        let _e169 = (*surface_9).geometric;
        let _e170 = (*outgoing_1);
        phi_2157_ = ((_e167 * dot(_e169, _e170)) <= 0f);
    }
    let _e175 = phi_2157_;
    if _e175 {
        return vec3<f32>(0f, 0f, 0f);
    }
    let _e176 = (*surface_9);
    param_19 = _e176;
    let _e177 = PathRelativeIor_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param_19));
    eta_2 = _e177;
    let _e178 = nl_1;
    reflected_1 = (_e178 > 0f);
    let _e180 = reflected_1;
    if _e180 {
        let _e181 = (*outgoing_1);
        local_7 = _e181;
    } else {
        let _e182 = (*outgoing_1);
        let _e183 = normal_2;
        local_7 = reflect(_e182, _e183);
    }
    let _e185 = local_7;
    visible = _e185;
    let _e186 = reflected_1;
    let _e187 = !(_e186);
    phi_2187_ = _e187;
    if _e187 {
        let _e189 = (*surface_9).thinWalled;
        phi_2187_ = !(_e189);
    }
    let _e192 = phi_2187_;
    refracted = _e192;
    let _e193 = refracted;
    if _e193 {
        let _e194 = (*view_3);
        let _e195 = eta_2;
        let _e196 = (*outgoing_1);
        local_8 = (_e194 + (_e196 * _e195));
    } else {
        let _e199 = (*view_3);
        let _e200 = visible;
        local_8 = (_e199 + _e200);
    }
    let _e202 = local_8;
    sum = _e202;
    let _e203 = sum;
    let _e204 = sum;
    norm2_ = dot(_e203, _e204);
    let _e206 = norm2_;
    if !((_e206 > 0f)) {
        return vec3<f32>(0f, 0f, 0f);
    }
    let _e209 = sum;
    let _e210 = normal_2;
    if (dot(_e209, _e210) < 0f) {
        let _e213 = sum;
        local_9 = -(_e213);
    } else {
        let _e215 = sum;
        local_9 = _e215;
    }
    let _e216 = local_9;
    let _e217 = norm2_;
    halfVector_2 = (_e216 / vec3(sqrt(_e217)));
    let _e221 = (*view_3);
    let _e222 = halfVector_2;
    vh = dot(_e221, _e222);
    let _e224 = refracted;
    let _e225 = (*outgoing_1);
    let _e226 = visible;
    let _e229 = halfVector_2;
    lh = dot(select(_e226, _e225, vec3(_e224)), _e229);
    let _e231 = vh;
    let _e232 = (_e231 <= 0f);
    phi_2257_ = _e232;
    if !(_e232) {
        let _e234 = refracted;
        if _e234 {
            let _e235 = lh;
            local_10 = (_e235 >= 0f);
        } else {
            let _e237 = lh;
            local_10 = (_e237 <= 0f);
        }
        let _e239 = local_10;
        phi_2257_ = _e239;
    }
    let _e241 = phi_2257_;
    if _e241 {
        return vec3<f32>(0f, 0f, 0f);
    }
    let _e242 = nl_1;
    cosine_2 = abs(_e242);
    let _e245 = (*surface_9).roughness;
    param_20 = _e245;
    let _e246 = nv_1;
    param_21 = _e246;
    let _e247 = cosine_2;
    param_22 = _e247;
    let _e248 = normal_2;
    param_23 = _e248;
    let _e249 = halfVector_2;
    param_24 = _e249;
    let _e250 = PathGgx_u0028_f1_u003b_f1_u003b_f1_u003b_vf3_u003b_vf3_u003b((&param_20), (&param_21), (&param_22), (&param_23), (&param_24));
    terms = _e250;
    let _e251 = vh;
    param_25 = _e251;
    let _e252 = eta_2;
    param_26 = _e252;
    let _e254 = (*surface_9).thinWalled;
    param_27 = _e254;
    let _e255 = PathFresnel_u0028_f1_u003b_f1_u003b_b1_u003b((&param_25), (&param_26), (&param_27));
    fresnel = _e255;
    let _e257 = terms[0u];
    let _e259 = terms[1u];
    let _e261 = cosine_2;
    response = ((_e257 * _e259) * _e261);
    let _e263 = reflected_1;
    if _e263 {
        let _e264 = fresnel;
        let _e266 = terms[2u];
        (*pdf) = (_e264 * _e266);
        let _e268 = fresnel;
        let _e269 = response;
        return vec3((_e268 * _e269));
    }
    let _e272 = fresnel;
    if (_e272 == 1f) {
        return vec3<f32>(0f, 0f, 0f);
    }
    conversion = 1f;
    radianceScale = 1f;
    let _e274 = refracted;
    if _e274 {
        let _e275 = lh;
        let _e276 = vh;
        let _e277 = eta_2;
        denominator_1 = (_e275 + (_e276 / _e277));
        let _e280 = vh;
        let _e282 = lh;
        let _e284 = denominator_1;
        let _e285 = denominator_1;
        conversion = ((4f * _e280) * (-(_e282) / max((_e284 * _e285), 0.00000000000000000001f)));
        let _e290 = eta_2;
        let _e291 = eta_2;
        radianceScale = (1f / (_e290 * _e291));
    }
    let _e294 = fresnel;
    let _e297 = terms[2u];
    let _e299 = conversion;
    (*pdf) = (((1f - _e294) * _e297) * _e299);
    let _e301 = fresnel;
    let _e303 = (*surface_9);
    param_28 = _e303;
    let _e304 = PathDielectricTint_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param_28));
    let _e306 = response;
    let _e307 = conversion;
    let _e309 = radianceScale;
    return ((_e304 * (1f - _e301)) * ((_e306 * _e307) * _e309));
}

fn PathEvaluateReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(surface_10: ptr<function, PathSurface>, view_4: ptr<function, vec3<f32>>, light: ptr<function, vec3<f32>>, pdf_1: ptr<function, f32>) -> vec3<f32> {
    var nv_2: f32;
    var nl_2: f32;
    var diffusePdf: f32;
    var halfVector_3: vec3<f32>;
    var vh_1: f32;
    var grazing: f32;
    var grazing2_: f32;
    var f0_: vec3<f32>;
    var fresnel_1: vec3<f32>;
    var terms_1: vec3<f32>;
    var param_29: f32;
    var param_30: f32;
    var param_31: f32;
    var param_32: vec3<f32>;
    var param_33: vec3<f32>;
    var probability: f32;
    var param_34: PathSurface;
    var grazingView: f32;
    var grazingView2_: f32;
    var diffuse_1: vec3<f32>;
    var phi_1689_: bool;

    (*pdf_1) = 0f;
    let _e144 = (*surface_10).normal;
    let _e145 = (*view_4);
    nv_2 = dot(_e144, _e145);
    let _e148 = (*surface_10).normal;
    let _e149 = (*light);
    nl_2 = dot(_e148, _e149);
    let _e151 = nv_2;
    let _e153 = nl_2;
    let _e155 = ((_e151 <= 0f) || (_e153 <= 0f));
    phi_1689_ = _e155;
    if !(_e155) {
        let _e158 = (*surface_10).geometric;
        let _e159 = (*light);
        phi_1689_ = (dot(_e158, _e159) <= 0f);
    }
    let _e163 = phi_1689_;
    if _e163 {
        return vec3<f32>(0f, 0f, 0f);
    }
    let _e164 = nl_2;
    diffusePdf = (_e164 / 3.1415927f);
    let _e167 = (*surface_10).model;
    if (_e167 != 2u) {
        let _e169 = diffusePdf;
        (*pdf_1) = _e169;
        let _e171 = (*surface_10).color;
        let _e172 = diffusePdf;
        return (_e171 * _e172);
    }
    let _e174 = (*view_4);
    let _e175 = (*light);
    halfVector_3 = normalize((_e174 + _e175));
    let _e178 = (*view_4);
    let _e179 = halfVector_3;
    vh_1 = clamp(dot(_e178, _e179), 0f, 1f);
    let _e182 = vh_1;
    grazing = (1f - _e182);
    let _e184 = grazing;
    let _e185 = grazing;
    grazing2_ = (_e184 * _e185);
    let _e188 = (*surface_10).specular;
    let _e190 = (*surface_10).color;
    let _e192 = (*surface_10).metalness;
    f0_ = mix(_e188, _e190, vec3(_e192));
    let _e195 = f0_;
    let _e196 = f0_;
    let _e199 = grazing2_;
    let _e200 = grazing2_;
    let _e202 = grazing;
    fresnel_1 = (_e195 + ((vec3(1f) - _e196) * ((_e199 * _e200) * _e202)));
    let _e207 = (*surface_10).roughness;
    param_29 = _e207;
    let _e208 = nv_2;
    param_30 = _e208;
    let _e209 = nl_2;
    param_31 = _e209;
    let _e211 = (*surface_10).normal;
    param_32 = _e211;
    let _e212 = halfVector_3;
    param_33 = _e212;
    let _e213 = PathGgx_u0028_f1_u003b_f1_u003b_f1_u003b_vf3_u003b_vf3_u003b((&param_29), (&param_30), (&param_31), (&param_32), (&param_33));
    terms_1 = _e213;
    let _e214 = (*surface_10);
    param_34 = _e214;
    let _e215 = PathDiffuseProbability_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param_34));
    probability = _e215;
    let _e216 = probability;
    let _e217 = diffusePdf;
    let _e219 = probability;
    let _e222 = terms_1[2u];
    (*pdf_1) = ((_e216 * _e217) + ((1f - _e219) * _e222));
    let _e225 = nv_2;
    let _e229 = (*surface_10).roughness;
    let _e231 = (*surface_10).roughness;
    grazingView = ((1f - min(_e225, 1f)) * (1f - (_e229 * _e231)));
    let _e235 = grazingView;
    let _e236 = grazingView;
    grazingView2_ = (_e235 * _e236);
    let _e239 = (*surface_10).metalness;
    let _e242 = (*surface_10).specular;
    let _e247 = (*surface_10).color;
    let _e249 = grazingView2_;
    let _e250 = grazingView2_;
    let _e252 = grazingView;
    diffuse_1 = ((((vec3(1f) - _e242) * (1f - _e239)) * _e247) * ((1f - ((_e249 * _e250) * _e252)) / 3.1415927f));
    let _e257 = diffuse_1;
    let _e259 = (*surface_10).glossScale;
    let _e260 = fresnel_1;
    let _e263 = terms_1[0u];
    let _e266 = terms_1[1u];
    let _e269 = nl_2;
    return ((_e257 + (((_e259 * _e260) * _e263) * _e266)) * _e269);
}

fn PathEvaluate_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b(surface_11: ptr<function, PathSurface>, view_5: ptr<function, vec3<f32>>, outgoing_2: ptr<function, vec3<f32>>, pdf_2: ptr<function, f32>) -> vec3<f32> {
    var param_35: PathSurface;
    var param_36: vec3<f32>;
    var param_37: vec3<f32>;
    var param_38: f32;
    var response_1: vec3<f32>;
    var param_39: PathSurface;
    var param_40: vec3<f32>;
    var param_41: vec3<f32>;
    var param_42: f32;
    var param_43: PathSurface;
    var dielectricPdf: f32;
    var param_44: PathSurface;
    var param_45: vec3<f32>;
    var param_46: vec3<f32>;
    var param_47: f32;
    var phi_2370_: bool;

    let _e140 = dispatch.sampling[3u];
    let _e143 = !(((_e140 & 2u) != 0u));
    phi_2370_ = _e143;
    if !(_e143) {
        let _e146 = (*surface_11).transmission;
        phi_2370_ = (_e146 == 0f);
    }
    let _e149 = phi_2370_;
    if _e149 {
        let _e150 = (*surface_11);
        param_35 = _e150;
        let _e151 = (*view_5);
        param_36 = _e151;
        let _e152 = (*outgoing_2);
        param_37 = _e152;
        let _e153 = PathEvaluateReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b((&param_35), (&param_36), (&param_37), (&param_38));
        let _e154 = param_38;
        (*pdf_2) = _e154;
        return _e153;
    }
    (*pdf_2) = 0f;
    response_1 = vec3<f32>(0f, 0f, 0f);
    let _e156 = (*surface_11).transmission;
    if (_e156 < 1f) {
        let _e158 = (*surface_11);
        param_39 = _e158;
        let _e159 = (*view_5);
        param_40 = _e159;
        let _e160 = (*outgoing_2);
        param_41 = _e160;
        let _e161 = PathEvaluateReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b((&param_39), (&param_40), (&param_41), (&param_42));
        let _e162 = param_42;
        (*pdf_2) = _e162;
        let _e164 = (*surface_11).transmission;
        response_1 = (_e161 * (1f - _e164));
        let _e168 = (*surface_11).transmission;
        let _e170 = (*pdf_2);
        (*pdf_2) = (_e170 * (1f - _e168));
    }
    let _e172 = (*surface_11);
    param_43 = _e172;
    let _e173 = PathRoughDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b((&param_43));
    if _e173 {
        let _e174 = (*surface_11);
        param_44 = _e174;
        let _e175 = (*view_5);
        param_45 = _e175;
        let _e176 = (*outgoing_2);
        param_46 = _e176;
        let _e177 = PathEvaluateDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b((&param_44), (&param_45), (&param_46), (&param_47));
        let _e178 = param_47;
        dielectricPdf = _e178;
        let _e180 = (*surface_11).transmission;
        let _e182 = response_1;
        response_1 = (_e182 + (_e177 * _e180));
        let _e184 = dielectricPdf;
        let _e186 = (*surface_11).transmission;
        let _e188 = (*pdf_2);
        (*pdf_2) = (_e188 + (_e184 * _e186));
    }
    let _e190 = response_1;
    return _e190;
}

fn PathLoadCdf_u0028_u1_u003b(index: ptr<function, u32>) -> f32 {
    let _e122 = unnamed_2.sceneWords[5i];
    let _e123 = (*index);
    let _e127 = unnamed_2.sceneWords[(_e122 + _e123)];
    return bitcast<f32>(_e127);
}

fn PathSampleEnvironment_u0028_u1_u003b_b1_u003b(rng: ptr<function, u32>, uniformEnvironment: ptr<function, bool>) -> vec3<f32> {
    var param_48: u32;
    var phi: f32;
    var param_49: u32;
    var y: f32;
    var param_50: u32;
    var radius: f32;
    var total: f32;
    var param_51: u32;
    var selector_2: f32;
    var param_52: u32;
    var first_1: u32;
    var last: u32;
    var mid: u32;
    var param_53: u32;
    var phi_1: f32;
    var param_54: u32;
    var y_1: f32;
    var param_55: u32;
    var radius_1: f32;

    let _e140 = (*uniformEnvironment);
    if _e140 {
        let _e141 = (*rng);
        param_48 = _e141;
        let _e142 = PathRandom_u0028_u1_u003b((&param_48));
        let _e143 = param_48;
        (*rng) = _e143;
        let _e144 = (*rng);
        param_49 = _e144;
        let _e145 = PathRandom_u0028_u1_u003b((&param_49));
        let _e146 = param_49;
        (*rng) = _e146;
        phi = (6.2831855f * _e145);
        let _e148 = (*rng);
        param_50 = _e148;
        let _e149 = PathRandom_u0028_u1_u003b((&param_50));
        let _e150 = param_50;
        (*rng) = _e150;
        y = ((2f * _e149) - 1f);
        let _e153 = y;
        let _e154 = y;
        radius = sqrt(max(0f, (1f - (_e153 * _e154))));
        let _e159 = radius;
        let _e160 = phi;
        let _e163 = y;
        let _e164 = radius;
        let _e165 = phi;
        return vec3<f32>((_e159 * cos(_e160)), _e163, (_e164 * sin(_e165)));
    }
    param_51 = 32767u;
    let _e169 = PathLoadCdf_u0028_u1_u003b((&param_51));
    total = _e169;
    let _e170 = (*rng);
    param_52 = _e170;
    let _e171 = PathRandom_u0028_u1_u003b((&param_52));
    let _e172 = param_52;
    (*rng) = _e172;
    let _e173 = total;
    let _e175 = total;
    selector_2 = min((_e171 * _e173), bitcast<f32>((bitcast<u32>(_e175) - 1u)));
    first_1 = 0u;
    last = 32768u;
    loop {
        let _e180 = first_1;
        let _e181 = last;
        if (_e180 < _e181) {
            let _e183 = first_1;
            let _e184 = last;
            let _e185 = first_1;
            mid = (_e183 + ((_e184 - _e185) / 2u));
            let _e189 = mid;
            param_53 = _e189;
            let _e190 = PathLoadCdf_u0028_u1_u003b((&param_53));
            let _e191 = selector_2;
            if (_e190 <= _e191) {
                let _e193 = mid;
                first_1 = (_e193 + 1u);
            } else {
                let _e195 = mid;
                last = _e195;
            }
            continue;
        } else {
            break;
        }
    }
    let _e196 = first_1;
    let _e199 = (*rng);
    param_54 = _e199;
    let _e200 = PathRandom_u0028_u1_u003b((&param_54));
    let _e201 = param_54;
    (*rng) = _e201;
    phi_1 = ((f32((_e196 % 256u)) + _e200) * 0.024543693f);
    let _e204 = first_1;
    let _e207 = (*rng);
    param_55 = _e207;
    let _e208 = PathRandom_u0028_u1_u003b((&param_55));
    let _e209 = param_55;
    (*rng) = _e209;
    y_1 = (((2f * (f32((_e204 / 256u)) + _e208)) / 128f) - 1f);
    let _e214 = y_1;
    let _e215 = y_1;
    radius_1 = sqrt(max(0f, (1f - (_e214 * _e215))));
    let _e220 = radius_1;
    let _e221 = phi_1;
    let _e224 = y_1;
    let _e225 = radius_1;
    let _e226 = phi_1;
    return vec3<f32>((_e220 * cos(_e221)), _e224, (_e225 * sin(_e226)));
}

fn PathTransmittance_u0028_vf3_u003b_f1_u003b(absorption: ptr<function, vec3<f32>>, distance: ptr<function, f32>) -> vec3<f32> {
    var local_11: vec3<f32>;

    let _e122 = (*absorption);
    if !(any((_e122 > vec3<f32>(0f, 0f, 0f)))) {
        return vec3<f32>(1f, 1f, 1f);
    }
    let _e126 = (*distance);
    if (_e126 < 300000000000000000000000000000000000000f) {
        let _e128 = (*absorption);
        let _e130 = (*distance);
        local_11 = exp((-(_e128) * _e130));
    } else {
        let _e133 = (*absorption);
        local_11 = select(vec3<f32>(0f, 0f, 0f), vec3<f32>(1f, 1f, 1f), (_e133 == vec3<f32>(0f, 0f, 0f)));
    }
    let _e136 = local_11;
    return _e136;
}

fn PathDirect_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_struct_u002d_PathLight_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf41_u003b_vf3_u003b_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(surface_12: ptr<function, PathSurface>, view_6: ptr<function, vec3<f32>>, light_1: ptr<function, PathLight>, absorption_1: ptr<function, vec3<f32>>, shadow: ptr<function, TraceRay>, rng_1: ptr<function, u32>) -> vec3<f32> {
    var rectangle: bool;
    var direction_2: vec3<f32>;
    var distance_1: f32;
    var energy: vec3<f32>;
    var point: vec3<f32>;
    var halfWidth: vec3<f32>;
    var halfHeight: vec3<f32>;
    var u: f32;
    var param_56: u32;
    var v: f32;
    var param_57: u32;
    var offset: vec3<f32>;
    var param_58: f32;
    var projected_1: f32;
    var radius_2: f32;
    var squared: f32;
    var edge: f32;
    var angle: f32;
    var decay: f32;
    var falloff: f32;
    var local_12: f32;
    var coordinate: f32;
    var response_2: vec3<f32>;
    var pdf_3: f32;
    var param_59: PathSurface;
    var param_60: vec3<f32>;
    var param_61: vec3<f32>;
    var param_62: f32;
    var medium: vec3<f32>;
    var param_63: PathSurface;
    var param_64: vec3<f32>;
    var local_13: vec3<f32>;
    var local_14: vec3<f32>;
    var value_3: vec3<f32>;
    var param_65: vec3<f32>;
    var param_66: f32;
    var param_67: PathSurface;
    var param_68: vec3<f32>;
    var param_69: f32;
    var phi_2758_: bool;
    var phi_2775_: bool;
    var phi_2832_: bool;

    (*shadow) = TraceRay(vec4<f32>(0f, 0f, 0f, 0f), vec4<f32>(0f, 0f, 0f, 0f));
    let _e166 = dispatch.sampling[3u];
    let _e168 = ((_e166 & 16u) != 0u);
    phi_2758_ = _e168;
    if _e168 {
        let _e171 = (*light_1).decay[1u];
        phi_2758_ = (_e171 != 0f);
    }
    let _e174 = phi_2758_;
    rectangle = _e174;
    let _e176 = (*light_1).position;
    direction_2 = _e176.xyz;
    distance_1 = 300000000000000000000000000000000000000f;
    let _e179 = (*light_1).energy;
    energy = _e179.xyz;
    let _e181 = rectangle;
    phi_2775_ = _e181;
    if !(_e181) {
        let _e185 = (*light_1).position[3u];
        phi_2775_ = (_e185 >= 0f);
    }
    let _e188 = phi_2775_;
    if _e188 {
        let _e189 = direction_2;
        point = _e189;
        halfWidth = vec3<f32>(0f, 0f, 0f);
        halfHeight = vec3<f32>(0f, 0f, 0f);
        let _e190 = rectangle;
        if _e190 {
            let _e193 = (*light_1).position[3u];
            let _e196 = (*light_1).energy[3u];
            let _e199 = (*light_1).cone[3u];
            halfWidth = vec3<f32>(_e193, _e196, _e199);
            let _e202 = (*light_1).cone;
            halfHeight = _e202.xyz;
            let _e204 = (*rng_1);
            param_56 = _e204;
            let _e205 = PathRandom_u0028_u1_u003b((&param_56));
            let _e206 = param_56;
            (*rng_1) = _e206;
            u = ((_e205 * 2f) - 1f);
            let _e209 = (*rng_1);
            param_57 = _e209;
            let _e210 = PathRandom_u0028_u1_u003b((&param_57));
            let _e211 = param_57;
            (*rng_1) = _e211;
            v = ((_e210 * 2f) - 1f);
            let _e214 = u;
            let _e215 = halfWidth;
            let _e217 = v;
            let _e218 = halfHeight;
            let _e221 = point;
            point = (_e221 + ((_e215 * _e214) + (_e218 * _e217)));
        }
        let _e223 = point;
        let _e225 = (*surface_12).position;
        offset = (_e223 - _e225);
        let _e227 = offset;
        distance_1 = length(_e227);
        let _e229 = distance_1;
        let _e230 = (_e229 > 0.000001f);
        phi_2832_ = _e230;
        if _e230 {
            let _e231 = distance_1;
            param_58 = _e231;
            let _e232 = PathIsFinite_u0028_f1_u003b((&param_58));
            phi_2832_ = _e232;
        }
        let _e234 = phi_2832_;
        if !(_e234) {
            return vec3<f32>(0f, 0f, 0f);
        }
        let _e236 = offset;
        let _e237 = distance_1;
        direction_2 = (_e236 / vec3(_e237));
        let _e240 = rectangle;
        if _e240 {
            let _e241 = direction_2;
            let _e242 = halfWidth;
            let _e243 = halfHeight;
            projected_1 = dot(_e241, cross(_e242, _e243));
            let _e246 = projected_1;
            if !((_e246 > 0f)) {
                return vec3<f32>(0f, 0f, 0f);
            }
            let _e249 = projected_1;
            let _e251 = distance_1;
            let _e252 = distance_1;
            let _e255 = energy;
            energy = (_e255 * ((4f * _e249) / (_e251 * _e252)));
        } else {
            let _e259 = (*light_1).position[3u];
            if (_e259 > 0f) {
                let _e261 = distance_1;
                let _e264 = (*light_1).position[3u];
                if (_e261 >= _e264) {
                    return vec3<f32>(0f, 0f, 0f);
                }
                let _e266 = distance_1;
                let _e269 = (*light_1).position[3u];
                radius_2 = (_e266 / _e269);
                let _e271 = radius_2;
                let _e272 = radius_2;
                squared = (_e271 * _e272);
                let _e274 = squared;
                let _e275 = squared;
                edge = (1f - (_e274 * _e275));
                let _e278 = edge;
                let _e279 = edge;
                let _e281 = energy;
                energy = (_e281 * (_e278 * _e279));
            }
            let _e285 = (*light_1).cone[3u];
            if (_e285 > 0f) {
                let _e287 = direction_2;
                let _e290 = (*light_1).cone;
                angle = dot(-(_e287), _e290.xyz);
                let _e293 = angle;
                let _e296 = (*light_1).cone[3u];
                if !((_e293 >= _e296)) {
                    return vec3<f32>(0f, 0f, 0f);
                }
                let _e301 = (*light_1).energy[3u];
                let _e304 = (*light_1).cone[3u];
                if (_e301 > _e304) {
                    let _e308 = (*light_1).cone[3u];
                    let _e311 = (*light_1).energy[3u];
                    let _e312 = angle;
                    let _e314 = energy;
                    energy = (_e314 * smoothstep(_e308, _e311, _e312));
                }
            }
            let _e318 = (*light_1).decay[0u];
            decay = max(0f, _e318);
            let _e320 = decay;
            if (_e320 == 2f) {
                let _e322 = distance_1;
                let _e323 = distance_1;
                local_12 = (_e322 * _e323);
            } else {
                let _e325 = distance_1;
                let _e326 = decay;
                local_12 = pow(_e325, _e326);
            }
            let _e328 = local_12;
            falloff = _e328;
            let _e329 = falloff;
            let _e331 = energy;
            energy = (_e331 / vec3(max(0.01f, _e329)));
        }
    }
    let _e335 = (*surface_12).model;
    let _e337 = rectangle;
    if ((_e335 == 3u) && !(_e337)) {
        let _e341 = (*surface_12).normal;
        let _e342 = direction_2;
        coordinate = clamp((0.5f + (0.5f * dot(_e341, _e342))), 0f, 1f);
        let _e348 = (*surface_12).color;
        let _e349 = coordinate;
        response_2 = (_e348 * ((0.7f + (0.3f * smoothstep(0.699999f, 0.700001f, _e349))) / 3.1415927f));
    } else {
        let _e355 = (*surface_12);
        param_59 = _e355;
        let _e356 = (*view_6);
        param_60 = _e356;
        let _e357 = direction_2;
        param_61 = _e357;
        let _e358 = PathEvaluate_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b((&param_59), (&param_60), (&param_61), (&param_62));
        let _e359 = param_62;
        pdf_3 = _e359;
        response_2 = _e358;
    }
    let _e360 = (*surface_12);
    param_63 = _e360;
    let _e361 = direction_2;
    param_64 = _e361;
    let _e362 = PathCrossesVolume_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b((&param_63), (&param_64));
    if _e362 {
        let _e364 = (*surface_12).front;
        if _e364 {
            let _e366 = (*surface_12).absorption;
            local_14 = _e366;
        } else {
            local_14 = vec3<f32>(0f, 0f, 0f);
        }
        let _e367 = local_14;
        local_13 = _e367;
    } else {
        let _e368 = (*absorption_1);
        local_13 = _e368;
    }
    let _e369 = local_13;
    medium = _e369;
    let _e370 = response_2;
    let _e371 = energy;
    let _e373 = medium;
    param_65 = _e373;
    let _e374 = distance_1;
    param_66 = _e374;
    let _e375 = PathTransmittance_u0028_vf3_u003b_f1_u003b((&param_65), (&param_66));
    value_3 = ((_e370 * _e371) * _e375);
    let _e377 = value_3;
    if any((_e377 != vec3<f32>(0f, 0f, 0f))) {
        let _e380 = (*surface_12);
        param_67 = _e380;
        let _e381 = direction_2;
        param_68 = _e381;
        let _e382 = distance_1;
        param_69 = _e382;
        let _e383 = PathSpawnRay_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_f1_u003b((&param_67), (&param_68), (&param_69));
        (*shadow) = _e383;
    }
    let _e384 = value_3;
    return _e384;
}

fn PathReadWords_u0028_u1_u003b(index_1: ptr<function, u32>) -> vec4<u32> {
    let _e120 = (*index_1);
    let _e123 = unnamed_2.sceneWords[_e120];
    let _e124 = (*index_1);
    let _e128 = unnamed_2.sceneWords[(_e124 + 1u)];
    let _e129 = (*index_1);
    let _e133 = unnamed_2.sceneWords[(_e129 + 2u)];
    let _e134 = (*index_1);
    let _e138 = unnamed_2.sceneWords[(_e134 + 3u)];
    return vec4<u32>(_e123, _e128, _e133, _e138);
}

fn PathReadVector_u0028_u1_u003b(index_2: ptr<function, u32>) -> vec4<f32> {
    var param_70: u32;

    let _e121 = (*index_2);
    param_70 = _e121;
    let _e122 = PathReadWords_u0028_u1_u003b((&param_70));
    return bitcast<vec4<f32>>(_e122);
}

fn PathLoadLight_u0028_u1_u003b(index_3: ptr<function, u32>) -> PathLight {
    var start: u32;
    var param_71: u32;
    var param_72: u32;
    var param_73: u32;
    var param_74: u32;

    let _e127 = unnamed_2.sceneWords[4i];
    let _e128 = (*index_3);
    start = (_e127 + (16u * _e128));
    let _e131 = start;
    param_71 = _e131;
    let _e132 = PathReadVector_u0028_u1_u003b((&param_71));
    let _e133 = start;
    param_72 = (_e133 + 4u);
    let _e135 = PathReadVector_u0028_u1_u003b((&param_72));
    let _e136 = start;
    param_73 = (_e136 + 8u);
    let _e138 = PathReadVector_u0028_u1_u003b((&param_73));
    let _e139 = start;
    param_74 = (_e139 + 12u);
    let _e141 = PathReadVector_u0028_u1_u003b((&param_74));
    return PathLight(_e132, _e135, _e138, _e141);
}

fn PathAmbient_u0028_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_vf3_u003b(view_7: ptr<function, PathView>, normal_3: ptr<function, vec3<f32>>) -> vec3<f32> {
    var light_2: vec3<f32>;
    var index_4: u32;
    var x: f32;
    var y_2: f32;
    var z: f32;

    let _e127 = (*view_7).ambient;
    light_2 = _e127.xyz;
    let _e131 = (*view_7).ambient[3u];
    if (_e131 >= 1f) {
        index_4 = 0u;
        loop {
            let _e133 = index_4;
            if (_e133 < 3u) {
                let _e135 = index_4;
                let _e138 = (*view_7).gradient[_e135];
                let _e140 = index_4;
                let _e142 = (*normal_3)[_e140];
                let _e144 = light_2;
                light_2 = (_e144 + (_e138.xyz * _e142));
                continue;
            } else {
                break;
            }
            continuing {
                let _e146 = index_4;
                index_4 = (_e146 + bitcast<u32>(1i));
            }
        }
    }
    let _e151 = (*view_7).ambient[3u];
    if (_e151 >= 2f) {
        let _e154 = (*normal_3)[0u];
        x = _e154;
        let _e156 = (*normal_3)[1u];
        y_2 = _e156;
        let _e158 = (*normal_3)[2u];
        z = _e158;
        let _e161 = (*view_7).curvature[0i];
        let _e163 = x;
        let _e164 = y_2;
        let _e169 = (*view_7).curvature[1i];
        let _e171 = y_2;
        let _e172 = z;
        let _e178 = (*view_7).curvature[2i];
        let _e180 = z;
        let _e181 = z;
        let _e187 = (*view_7).curvature[3i];
        let _e189 = x;
        let _e190 = z;
        let _e196 = (*view_7).curvature[4i];
        let _e198 = x;
        let _e199 = x;
        let _e201 = y_2;
        let _e202 = y_2;
        let _e207 = light_2;
        light_2 = (_e207 + (((((_e161.xyz * (_e163 * _e164)) + (_e169.xyz * (_e171 * _e172))) + (_e178.xyz * (_e180 * _e181))) + (_e187.xyz * (_e189 * _e190))) + (_e196.xyz * ((_e198 * _e199) - (_e201 * _e202)))));
    }
    let _e209 = light_2;
    return max(_e209, vec3(0f));
}

fn PathGgxEnergy_u0028_u1_u003b(index_5: ptr<function, u32>) -> f32 {
    let _e122 = unnamed_2.sceneWords[0i];
    let _e124 = (*index_5);
    let _e128 = unnamed_2.sceneWords[((_e122 + 68u) + _e124)];
    return bitcast<f32>(_e128);
}

fn PathMetalScale_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_f1_u003b(surface_13: ptr<function, PathSurface>, cosine_3: ptr<function, f32>) -> vec3<f32> {
    var x_1: f32;
    var y_3: f32;
    var a: u32;
    var b: u32;
    var top: u32;
    var bottom: u32;
    var energy_1: f32;
    var param_75: u32;
    var param_76: u32;
    var param_77: u32;
    var param_78: u32;
    var average: f32;
    var param_79: u32;
    var param_80: u32;
    var f0_1: vec3<f32>;
    var fresnel_2: vec3<f32>;
    var multiple: vec3<f32>;

    let _e139 = (*surface_13).roughness;
    x_1 = clamp(((16f * _e139) - 0.5f), 0f, 15f);
    let _e143 = (*cosine_3);
    y_3 = clamp(((16f * _e143) - 0.5f), 0f, 15f);
    let _e147 = x_1;
    a = u32(_e147);
    let _e149 = a;
    b = min((_e149 + 1u), 15u);
    let _e152 = y_3;
    top = (u32(_e152) * 16u);
    let _e155 = top;
    bottom = min((_e155 + 16u), 240u);
    let _e158 = top;
    let _e159 = a;
    param_75 = (_e158 + _e159);
    let _e161 = PathGgxEnergy_u0028_u1_u003b((&param_75));
    let _e162 = top;
    let _e163 = b;
    param_76 = (_e162 + _e163);
    let _e165 = PathGgxEnergy_u0028_u1_u003b((&param_76));
    let _e166 = x_1;
    let _e167 = a;
    let _e171 = bottom;
    let _e172 = a;
    param_77 = (_e171 + _e172);
    let _e174 = PathGgxEnergy_u0028_u1_u003b((&param_77));
    let _e175 = bottom;
    let _e176 = b;
    param_78 = (_e175 + _e176);
    let _e178 = PathGgxEnergy_u0028_u1_u003b((&param_78));
    let _e179 = x_1;
    let _e180 = a;
    let _e184 = y_3;
    let _e185 = y_3;
    energy_1 = mix(mix(_e161, _e165, (_e166 - f32(_e167))), mix(_e174, _e178, (_e179 - f32(_e180))), (_e184 - floor(_e185)));
    let _e189 = a;
    param_79 = (256u + _e189);
    let _e191 = PathGgxEnergy_u0028_u1_u003b((&param_79));
    let _e192 = b;
    param_80 = (256u + _e192);
    let _e194 = PathGgxEnergy_u0028_u1_u003b((&param_80));
    let _e195 = x_1;
    let _e196 = a;
    average = mix(_e191, _e194, (_e195 - f32(_e196)));
    let _e201 = (*surface_13).color;
    f0_1 = min(_e201, vec3(1f));
    let _e204 = f0_1;
    let _e205 = f0_1;
    fresnel_2 = (_e204 + ((vec3(1f) - _e205) / vec3(21f)));
    let _e211 = fresnel_2;
    let _e212 = average;
    let _e214 = fresnel_2;
    let _e215 = average;
    multiple = ((_e211 * _e212) / (vec3(1f) - (_e214 * (1f - _e215))));
    let _e222 = (*surface_13).metalness;
    let _e223 = multiple;
    let _e225 = energy_1;
    return (vec3<f32>(1f, 1f, 1f) + ((_e223 * _e222) * ((1f / _e225) - 1f)));
}

fn PathLoadAttribute_u0028_u1_u003b(index_6: ptr<function, u32>) -> vec4<f32> {
    var param_81: u32;

    let _e123 = unnamed_2.sceneWords[1i];
    let _e124 = (*index_6);
    param_81 = (_e123 + (4u * _e124));
    let _e127 = PathReadVector_u0028_u1_u003b((&param_81));
    return _e127;
}

fn PathVertexColor_u0028_vu3_u003b_vf3_u003b_u1_u003b(indices: ptr<function, vec3<u32>>, weights: ptr<function, vec3<f32>>, colorBase: ptr<function, u32>) -> vec4<f32> {
    var param_82: u32;
    var param_83: u32;
    var param_84: u32;

    let _e125 = (*colorBase);
    if (_e125 == 0u) {
        return vec4<f32>(1f, 1f, 1f, 1f);
    }
    let _e127 = (*colorBase);
    let _e129 = (*indices)[0u];
    param_82 = (_e127 + _e129);
    let _e131 = PathLoadAttribute_u0028_u1_u003b((&param_82));
    let _e133 = (*weights)[0u];
    let _e135 = (*colorBase);
    let _e137 = (*indices)[1u];
    param_83 = (_e135 + _e137);
    let _e139 = PathLoadAttribute_u0028_u1_u003b((&param_83));
    let _e141 = (*weights)[1u];
    let _e144 = (*colorBase);
    let _e146 = (*indices)[2u];
    param_84 = (_e144 + _e146);
    let _e148 = PathLoadAttribute_u0028_u1_u003b((&param_84));
    let _e150 = (*weights)[2u];
    return (((_e131 * _e133) + (_e139 * _e141)) + (_e148 * _e150));
}

fn PathBarycentric_u0028_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b(hit: ptr<function, TraceHit>) -> vec3<f32> {
    let _e121 = (*hit).u;
    let _e124 = (*hit).v;
    let _e127 = (*hit).u;
    let _e129 = (*hit).v;
    return vec3<f32>(((1f - _e121) - _e124), _e127, _e129);
}

fn PathLoadMaterial_u0028_u1_u003b(index_7: ptr<function, u32>) -> PathMaterial {
    var start_1: u32;
    var param_85: u32;
    var param_86: u32;
    var param_87: u32;
    var param_88: u32;
    var param_89: u32;

    let _e128 = unnamed_2.sceneWords[3i];
    let _e129 = (*index_7);
    start_1 = (_e128 + (20u * _e129));
    let _e132 = start_1;
    param_85 = _e132;
    let _e133 = PathReadVector_u0028_u1_u003b((&param_85));
    let _e134 = start_1;
    param_86 = (_e134 + 4u);
    let _e136 = PathReadVector_u0028_u1_u003b((&param_86));
    let _e137 = start_1;
    param_87 = (_e137 + 8u);
    let _e139 = PathReadVector_u0028_u1_u003b((&param_87));
    let _e140 = start_1;
    param_88 = (_e140 + 12u);
    let _e142 = PathReadVector_u0028_u1_u003b((&param_88));
    let _e143 = start_1;
    param_89 = (_e143 + 16u);
    let _e145 = PathReadVector_u0028_u1_u003b((&param_89));
    return PathMaterial(_e133, _e136, _e139, _e142, _e145);
}

fn PathLoadFace_u0028_u1_u003b(index_8: ptr<function, u32>) -> PathFace {
    var start_2: u32;
    var param_90: u32;
    var param_91: u32;

    let _e125 = unnamed_2.sceneWords[2i];
    let _e126 = (*index_8);
    start_2 = (_e125 + (8u * _e126));
    let _e129 = start_2;
    param_90 = _e129;
    let _e130 = PathReadWords_u0028_u1_u003b((&param_90));
    let _e131 = start_2;
    param_91 = (_e131 + 4u);
    let _e133 = PathReadWords_u0028_u1_u003b((&param_91));
    return PathFace(_e130, _e133);
}

fn PathReadSurface_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b(ray: ptr<function, TraceRay>, hit_1: ptr<function, TraceHit>) -> PathSurface {
    var face: PathFace;
    var param_92: u32;
    var material: PathMaterial;
    var param_93: u32;
    var indices_1: vec3<u32>;
    var weights_1: vec3<f32>;
    var param_94: TraceHit;
    var geometric: vec3<f32>;
    var front: bool;
    var local_15: vec3<f32>;
    var normal_4: vec3<f32>;
    var interpolated: vec3<f32>;
    var param_95: u32;
    var param_96: u32;
    var param_97: u32;
    var norm2_1: f32;
    var param_98: f32;
    var candidate: vec3<f32>;
    var local_16: vec3<f32>;
    var param_99: vec3<u32>;
    var param_100: vec3<f32>;
    var param_101: u32;
    var phi_1335_: bool;
    var phi_1363_: bool;

    let _e144 = (*hit_1).primitiveIndex;
    param_92 = _e144;
    let _e145 = PathLoadFace_u0028_u1_u003b((&param_92));
    face = _e145;
    let _e148 = face.verticesAndMaterial[3u];
    param_93 = _e148;
    let _e149 = PathLoadMaterial_u0028_u1_u003b((&param_93));
    material = _e149;
    let _e151 = face.verticesAndMaterial;
    indices_1 = _e151.xyz;
    let _e153 = (*hit_1);
    param_94 = _e153;
    let _e154 = PathBarycentric_u0028_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b((&param_94));
    weights_1 = _e154;
    let _e156 = face.geometricBits;
    geometric = bitcast<vec4<f32>>(_e156).xyz;
    let _e160 = (*ray).direction;
    let _e162 = geometric;
    front = (dot(_e160.xyz, _e162) < 0f);
    let _e165 = front;
    if _e165 {
        let _e166 = geometric;
        local_15 = _e166;
    } else {
        let _e167 = geometric;
        local_15 = -(_e167);
    }
    let _e169 = local_15;
    geometric = _e169;
    let _e170 = geometric;
    normal_4 = _e170;
    let _e173 = material.coverageFlagsModel[2u];
    if ((u32(_e173) & 4u) == 0u) {
        let _e178 = indices_1[0u];
        param_95 = _e178;
        let _e179 = PathLoadAttribute_u0028_u1_u003b((&param_95));
        let _e182 = weights_1[0u];
        let _e185 = indices_1[1u];
        param_96 = _e185;
        let _e186 = PathLoadAttribute_u0028_u1_u003b((&param_96));
        let _e189 = weights_1[1u];
        let _e193 = indices_1[2u];
        param_97 = _e193;
        let _e194 = PathLoadAttribute_u0028_u1_u003b((&param_97));
        let _e197 = weights_1[2u];
        interpolated = (((_e179.xyz * _e182) + (_e186.xyz * _e189)) + (_e194.xyz * _e197));
        let _e200 = interpolated;
        let _e201 = interpolated;
        norm2_1 = dot(_e200, _e201);
        let _e203 = norm2_1;
        let _e204 = (_e203 > 0f);
        phi_1335_ = _e204;
        if _e204 {
            let _e205 = norm2_1;
            param_98 = _e205;
            let _e206 = PathIsFinite_u0028_f1_u003b((&param_98));
            phi_1335_ = _e206;
        }
        let _e208 = phi_1335_;
        if _e208 {
            let _e209 = front;
            if _e209 {
                let _e210 = interpolated;
                local_16 = _e210;
            } else {
                let _e211 = interpolated;
                local_16 = -(_e211);
            }
            let _e213 = local_16;
            let _e214 = norm2_1;
            candidate = (_e213 * inverseSqrt(_e214));
            let _e217 = candidate;
            let _e218 = geometric;
            let _e220 = (dot(_e217, _e218) > 0f);
            phi_1363_ = _e220;
            if _e220 {
                let _e221 = candidate;
                let _e223 = (*ray).direction;
                phi_1363_ = (dot(_e221, _e223.xyz) < 0f);
            }
            let _e228 = phi_1363_;
            if _e228 {
                let _e229 = candidate;
                normal_4 = _e229;
            }
        }
    }
    let _e231 = (*ray).origin;
    let _e234 = (*hit_1).distance;
    let _e236 = (*ray).direction;
    let _e240 = normal_4;
    let _e241 = geometric;
    let _e243 = material.colorRoughness;
    let _e245 = indices_1;
    param_99 = _e245;
    let _e246 = weights_1;
    param_100 = _e246;
    let _e249 = face.geometricBits[3u];
    param_101 = _e249;
    let _e250 = PathVertexColor_u0028_vu3_u003b_vf3_u003b_u1_u003b((&param_99), (&param_100), (&param_101));
    let _e256 = material.specularMetalness;
    let _e260 = material.colorRoughness[3u];
    let _e263 = material.specularMetalness[3u];
    let _e266 = material.coverageFlagsModel[3u];
    let _e269 = material.absorption;
    let _e273 = material.transmissionIorThin[0u];
    let _e276 = material.transmissionIorThin[1u];
    let _e279 = material.transmissionIorThin[2u];
    let _e281 = front;
    return PathSurface((_e231.xyz + (_e236.xyz * _e234)), _e240, _e241, max((_e243.xyz * _e250.xyz), vec3(0f)), _e256.xyz, _e260, _e263, u32(_e266), _e269.xyz, _e273, _e276, (_e279 != 0f), _e281, vec3<f32>(1f, 1f, 1f));
}

fn PathMisWeight_u0028_f1_u003b_f1_u003b(sampled: ptr<function, f32>, alternative: ptr<function, f32>) -> f32 {
    var ratio_1: f32;

    let _e122 = (*alternative);
    if !((_e122 > 0f)) {
        return 1f;
    }
    let _e125 = (*alternative);
    let _e126 = (*sampled);
    ratio_1 = (_e125 / _e126);
    let _e128 = ratio_1;
    let _e129 = ratio_1;
    return (1f / (1f + (_e128 * _e129)));
}

fn PathEnvironmentPdf_u0028_vf3_u003b_b1_u003b(direction_3: ptr<function, vec3<f32>>, uniformEnvironment_1: ptr<function, bool>) -> f32 {
    var azimuth_2: f32;
    var phi_2: f32;
    var local_17: f32;
    var column: u32;
    var row: u32;
    var index_9: u32;
    var previous: f32;
    var local_18: f32;
    var param_102: u32;
    var param_103: u32;
    var param_104: u32;

    let _e132 = (*uniformEnvironment_1);
    if _e132 {
        return 0.07957747f;
    }
    let _e134 = (*direction_3)[2u];
    let _e136 = (*direction_3)[0u];
    azimuth_2 = atan2(_e134, _e136);
    let _e138 = azimuth_2;
    if (_e138 < 0f) {
        let _e140 = azimuth_2;
        local_17 = (_e140 + 6.2831855f);
    } else {
        let _e142 = azimuth_2;
        local_17 = _e142;
    }
    let _e143 = local_17;
    phi_2 = _e143;
    let _e144 = phi_2;
    column = bitcast<u32>(clamp(i32((_e144 * 40.743664f)), 0i, 255i));
    let _e150 = (*direction_3)[1u];
    row = bitcast<u32>(clamp(i32(((_e150 + 1f) * 64f)), 0i, 127i));
    let _e156 = row;
    let _e158 = column;
    index_9 = ((256u * _e156) + _e158);
    let _e160 = index_9;
    if (_e160 == 0u) {
        local_18 = 0f;
    } else {
        let _e162 = index_9;
        param_102 = (_e162 - 1u);
        let _e164 = PathLoadCdf_u0028_u1_u003b((&param_102));
        local_18 = _e164;
    }
    let _e165 = local_18;
    previous = _e165;
    let _e166 = index_9;
    param_103 = _e166;
    let _e167 = PathLoadCdf_u0028_u1_u003b((&param_103));
    let _e168 = previous;
    param_104 = 32767u;
    let _e170 = PathLoadCdf_u0028_u1_u003b((&param_104));
    return (((_e167 - _e168) / _e170) * 2607.5945f);
}

fn PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b(atlas: ptr<function, u32>, coordinate_1: ptr<function, vec2<i32>>, rgbm: ptr<function, bool>) -> vec3<f32> {
    var extent: vec2<i32>;
    var point_1: vec2<u32>;
    var pixel: u32;
    var start_3: u32;
    var value_4: vec4<f32>;
    var local_19: vec4<f32>;
    var local_20: vec3<f32>;

    let _e129 = (*atlas);
    let _e134 = unnamed_2.sceneWords[(8u + (_e129 * 2u))];
    let _e136 = (*atlas);
    let _e141 = unnamed_2.sceneWords[(9u + (_e136 * 2u))];
    extent = vec2<i32>(bitcast<i32>(_e134), bitcast<i32>(_e141));
    let _e144 = (*coordinate_1);
    let _e145 = extent;
    point_1 = bitcast<vec2<u32>>(clamp(_e144, vec2<i32>(0i, 0i), (_e145 - vec2(1i))));
    let _e151 = point_1[1u];
    let _e153 = extent[0u];
    let _e157 = point_1[0u];
    pixel = ((_e151 * bitcast<u32>(_e153)) + _e157);
    let _e159 = (*atlas);
    let _e163 = unnamed_2.sceneWords[(6u + _e159)];
    start_3 = _e163;
    let _e164 = (*rgbm);
    if _e164 {
        let _e165 = start_3;
        let _e166 = pixel;
        let _e170 = unnamed_2.sceneWords[(_e165 + _e166)];
        local_19 = unpack4x8unorm(_e170);
    } else {
        let _e172 = start_3;
        let _e173 = pixel;
        let _e178 = unnamed_2.sceneWords[(_e172 + (2u * _e173))];
        let _e179 = unpack2x16float(_e178);
        let _e180 = start_3;
        let _e181 = pixel;
        let _e187 = unnamed_2.sceneWords[((_e180 + (2u * _e181)) + 1u)];
        let _e188 = unpack2x16float(_e187);
        local_19 = vec4<f32>(_e179.x, _e179.y, _e188.x, _e188.y);
    }
    let _e194 = local_19;
    value_4 = _e194;
    let _e195 = (*rgbm);
    if _e195 {
        let _e196 = value_4;
        let _e199 = value_4[3u];
        local_20 = (_e196.xyz * (16f * _e199));
    } else {
        let _e202 = value_4;
        local_20 = _e202.xyz;
    }
    let _e204 = local_20;
    return _e204;
}

fn PathAtlasBand_u0028_u1_u003b_u1_u003b_vf2_u003b_i1_u003b_i1_u003b_b1_u003b(atlas_1: ptr<function, u32>, face_1: ptr<function, u32>, uv: ptr<function, vec2<f32>>, base: ptr<function, i32>, level: ptr<function, i32>, rgbm_1: ptr<function, bool>) -> vec3<f32> {
    var extent_1: i32;
    var stride: i32;
    var left: i32;
    var local_21: i32;
    var top_1: i32;
    var local_22: i32;
    var point_2: vec2<f32>;
    var lower: vec2<i32>;
    var fraction: vec2<f32>;
    var param_105: u32;
    var param_106: vec2<i32>;
    var param_107: bool;
    var param_108: u32;
    var param_109: vec2<i32>;
    var param_110: bool;
    var param_111: u32;
    var param_112: vec2<i32>;
    var param_113: bool;
    var param_114: u32;
    var param_115: vec2<i32>;
    var param_116: bool;

    let _e146 = (*base);
    let _e147 = (*level);
    extent_1 = max((_e146 >> bitcast<u32>(_e147)), 1i);
    let _e151 = extent_1;
    stride = (_e151 + 2i);
    let _e153 = (*level);
    if (_e153 < 2i) {
        local_21 = 0i;
    } else {
        let _e155 = (*base);
        local_21 = (3i * ((_e155 / 2i) + 2i));
    }
    let _e159 = local_21;
    left = _e159;
    let _e160 = (*level);
    if (_e160 == 0i) {
        local_22 = 0i;
    } else {
        let _e162 = (*base);
        local_22 = (2i * (_e162 + 2i));
    }
    let _e165 = local_22;
    top_1 = _e165;
    let _e166 = (*level);
    if (_e166 > 1i) {
        let _e168 = (*base);
        let _e170 = extent_1;
        let _e173 = (*level);
        let _e178 = top_1;
        top_1 = (_e178 + (2i * (((_e168 / 2i) - (2i * _e170)) + (2i * (_e173 - 2i)))));
    }
    let _e180 = left;
    let _e181 = (*face_1);
    let _e184 = stride;
    let _e188 = top_1;
    let _e189 = (*face_1);
    let _e192 = stride;
    let _e199 = (*uv);
    let _e200 = extent_1;
    point_2 = ((vec2<f32>(f32((_e180 + (bitcast<i32>((_e181 % 3u)) * _e184))), f32((_e188 + (bitcast<i32>((_e189 / 3u)) * _e192)))) + vec2(0.5f)) + (_e199 * f32(_e200)));
    let _e204 = point_2;
    lower = vec2<i32>(floor(_e204));
    let _e207 = point_2;
    let _e208 = lower;
    fraction = (_e207 - vec2<f32>(_e208));
    let _e211 = (*atlas_1);
    param_105 = _e211;
    let _e212 = lower;
    param_106 = _e212;
    let _e213 = (*rgbm_1);
    param_107 = _e213;
    let _e214 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b((&param_105), (&param_106), (&param_107));
    let _e215 = lower;
    let _e217 = (*atlas_1);
    param_108 = _e217;
    param_109 = (_e215 + vec2<i32>(1i, 0i));
    let _e218 = (*rgbm_1);
    param_110 = _e218;
    let _e219 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b((&param_108), (&param_109), (&param_110));
    let _e221 = fraction[0u];
    let _e224 = lower;
    let _e226 = (*atlas_1);
    param_111 = _e226;
    param_112 = (_e224 + vec2<i32>(0i, 1i));
    let _e227 = (*rgbm_1);
    param_113 = _e227;
    let _e228 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b((&param_111), (&param_112), (&param_113));
    let _e229 = lower;
    let _e231 = (*atlas_1);
    param_114 = _e231;
    param_115 = (_e229 + vec2<i32>(1i, 1i));
    let _e232 = (*rgbm_1);
    param_116 = _e232;
    let _e233 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b((&param_114), (&param_115), (&param_116));
    let _e235 = fraction[0u];
    let _e239 = fraction[1u];
    return mix(mix(_e214, _e219, vec3(_e221)), mix(_e228, _e233, vec3(_e235)), vec3(_e239));
}

fn PathRadiance_u0028_u1_u003b_vf4_u003b_vf3_u003b_f1_u003b(atlas_2: ptr<function, u32>, metadata: ptr<function, vec4<f32>>, direction_4: ptr<function, vec3<f32>>, blur: ptr<function, f32>) -> vec3<f32> {
    var rgbm_2: bool;
    var base_1: i32;
    var param_117: u32;
    var param_118: vec2<i32>;
    var param_119: bool;
    var ray_1: vec3<f32>;
    var absolute: vec3<f32>;
    var face_2: u32;
    var uv_1: vec2<f32>;
    var local_23: f32;
    var local_24: f32;
    var local_25: f32;
    var last_1: i32;
    var local_26: i32;
    var lod: f32;
    var level_1: i32;
    var low: vec3<f32>;
    var param_120: u32;
    var param_121: u32;
    var param_122: vec2<f32>;
    var param_123: i32;
    var param_124: i32;
    var param_125: bool;
    var fraction_1: f32;
    var local_27: vec3<f32>;
    var param_126: u32;
    var param_127: u32;
    var param_128: vec2<f32>;
    var param_129: i32;
    var param_130: i32;
    var param_131: bool;
    var phi_3326_: bool;

    let _e155 = (*metadata)[3u];
    rgbm_2 = (_e155 == 2f);
    let _e157 = (*atlas_2);
    let _e162 = unnamed_2.sceneWords[(8u + (_e157 * 2u))];
    base_1 = ((bitcast<i32>(_e162) / 3i) - 2i);
    let _e166 = base_1;
    if (_e166 <= 0i) {
        let _e168 = (*atlas_2);
        param_117 = _e168;
        param_118 = vec2<i32>(0i, 0i);
        let _e169 = rgbm_2;
        param_119 = _e169;
        let _e170 = PathAtlasTexel_u0028_u1_u003b_vi2_u003b_b1_u003b((&param_117), (&param_118), (&param_119));
        let _e172 = (*metadata)[2u];
        return (_e170 * _e172);
    }
    let _e175 = (*metadata)[0u];
    let _e177 = (*direction_4)[0u];
    let _e180 = (*metadata)[1u];
    let _e182 = (*direction_4)[2u];
    let _e186 = (*direction_4)[1u];
    let _e188 = (*metadata)[0u];
    let _e190 = (*direction_4)[2u];
    let _e193 = (*metadata)[1u];
    let _e195 = (*direction_4)[0u];
    ray_1 = vec3<f32>(((_e175 * _e177) + (_e180 * _e182)), _e186, ((_e188 * _e190) - (_e193 * _e195)));
    let _e199 = ray_1;
    absolute = abs(_e199);
    let _e202 = absolute[0u];
    let _e204 = absolute[1u];
    let _e205 = (_e202 >= _e204);
    phi_3326_ = _e205;
    if _e205 {
        let _e207 = absolute[0u];
        let _e209 = absolute[2u];
        phi_3326_ = (_e207 >= _e209);
    }
    let _e212 = phi_3326_;
    if _e212 {
        let _e214 = ray_1[0u];
        face_2 = select(1u, 0u, (_e214 >= 0f));
        let _e218 = ray_1[0u];
        if (_e218 >= 0f) {
            let _e221 = ray_1[2u];
            local_23 = -(_e221);
        } else {
            let _e224 = ray_1[2u];
            local_23 = _e224;
        }
        let _e225 = local_23;
        let _e227 = ray_1[1u];
        let _e231 = absolute[0u];
        uv_1 = ((vec2<f32>(_e225, -(_e227)) * (0.5f / _e231)) + vec2(0.5f));
    } else {
        let _e237 = absolute[1u];
        let _e239 = absolute[2u];
        if (_e237 >= _e239) {
            let _e242 = ray_1[1u];
            face_2 = select(3u, 2u, (_e242 >= 0f));
            let _e246 = ray_1[0u];
            let _e248 = ray_1[1u];
            if (_e248 >= 0f) {
                let _e251 = ray_1[2u];
                local_24 = _e251;
            } else {
                let _e253 = ray_1[2u];
                local_24 = -(_e253);
            }
            let _e255 = local_24;
            let _e258 = absolute[1u];
            uv_1 = ((vec2<f32>(_e246, _e255) * (0.5f / _e258)) + vec2(0.5f));
        } else {
            let _e264 = ray_1[2u];
            face_2 = select(5u, 4u, (_e264 >= 0f));
            let _e268 = ray_1[2u];
            if (_e268 >= 0f) {
                let _e271 = ray_1[0u];
                local_25 = _e271;
            } else {
                let _e273 = ray_1[0u];
                local_25 = -(_e273);
            }
            let _e275 = local_25;
            let _e277 = ray_1[1u];
            let _e281 = absolute[2u];
            uv_1 = ((vec2<f32>(_e275, -(_e277)) * (0.5f / _e281)) + vec2(0.5f));
        }
    }
    let _e286 = (*atlas_2);
    let _e291 = unnamed_2.sceneWords[(9u + (_e286 * 2u))];
    let _e293 = base_1;
    if (bitcast<i32>(_e291) == (2i * (_e293 + 2i))) {
        local_26 = 0i;
    } else {
        let _e297 = base_1;
        local_26 = max(0i, (firstLeadingBit(_e297) - 3i));
    }
    let _e301 = local_26;
    last_1 = _e301;
    let _e302 = (*blur);
    let _e304 = last_1;
    lod = (clamp(_e302, 0f, 1f) * f32(_e304));
    let _e307 = lod;
    level_1 = i32(_e307);
    let _e309 = (*atlas_2);
    param_120 = _e309;
    let _e310 = face_2;
    param_121 = _e310;
    let _e311 = uv_1;
    param_122 = _e311;
    let _e312 = base_1;
    param_123 = _e312;
    let _e313 = level_1;
    param_124 = _e313;
    let _e314 = rgbm_2;
    param_125 = _e314;
    let _e315 = PathAtlasBand_u0028_u1_u003b_u1_u003b_vf2_u003b_i1_u003b_i1_u003b_b1_u003b((&param_120), (&param_121), (&param_122), (&param_123), (&param_124), (&param_125));
    low = _e315;
    let _e316 = lod;
    let _e317 = level_1;
    fraction_1 = (_e316 - f32(_e317));
    let _e320 = fraction_1;
    if (_e320 > 0f) {
        let _e322 = low;
        let _e323 = level_1;
        let _e325 = (*atlas_2);
        param_126 = _e325;
        let _e326 = face_2;
        param_127 = _e326;
        let _e327 = uv_1;
        param_128 = _e327;
        let _e328 = base_1;
        param_129 = _e328;
        param_130 = (_e323 + 1i);
        let _e329 = rgbm_2;
        param_131 = _e329;
        let _e330 = PathAtlasBand_u0028_u1_u003b_u1_u003b_vf2_u003b_i1_u003b_i1_u003b_b1_u003b((&param_126), (&param_127), (&param_128), (&param_129), (&param_130), (&param_131));
        let _e331 = fraction_1;
        local_27 = mix(_e322, _e330, vec3(_e331));
    } else {
        let _e334 = low;
        local_27 = _e334;
    }
    let _e335 = local_27;
    let _e337 = (*metadata)[2u];
    return (_e335 * _e337);
}

fn IntersectsBounds_u0028_struct_u002d_TraceNode_u002d_vf4_u002d_vf41_u003b_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_vf3_u003b_f1_u003b(node: ptr<function, TraceNode>, ray_2: ptr<function, TraceRay>, inverse: ptr<function, vec3<f32>>, limit_1: ptr<function, f32>) -> bool {
    var nearDistance: f32;
    var farDistance: f32;
    var axis_2: i32;
    var origin: f32;
    var direction_5: f32;
    var lower_1: f32;
    var upper: f32;
    var reciprocal: f32;
    var a_1: f32;
    var local_28: f32;
    var b_1: f32;
    var local_29: f32;
    var phi_322_: bool;

    let _e137 = (*ray_2).origin[3u];
    nearDistance = _e137;
    let _e138 = (*limit_1);
    farDistance = _e138;
    axis_2 = 0i;
    loop {
        let _e139 = axis_2;
        if (_e139 < 3i) {
            let _e141 = axis_2;
            let _e144 = (*ray_2).origin[_e141];
            origin = _e144;
            let _e145 = axis_2;
            let _e148 = (*ray_2).direction[_e145];
            direction_5 = _e148;
            let _e149 = direction_5;
            if (_e149 == 0f) {
                let _e151 = origin;
                let _e152 = axis_2;
                let _e155 = (*node).low[_e152];
                let _e156 = (_e151 < _e155);
                phi_322_ = _e156;
                if !(_e156) {
                    let _e158 = origin;
                    let _e159 = axis_2;
                    let _e162 = (*node).high[_e159];
                    phi_322_ = (_e158 > _e162);
                }
                let _e165 = phi_322_;
                if _e165 {
                    return false;
                }
            } else {
                let _e166 = axis_2;
                let _e169 = (*node).low[_e166];
                let _e170 = origin;
                lower_1 = (_e169 - _e170);
                let _e172 = axis_2;
                let _e175 = (*node).high[_e172];
                let _e176 = origin;
                upper = (_e175 - _e176);
                let _e178 = axis_2;
                let _e180 = (*inverse)[_e178];
                reciprocal = _e180;
                let _e181 = reciprocal;
                if (abs(_e181) <= 300000000000000000000000000000000000000f) {
                    let _e184 = lower_1;
                    let _e185 = reciprocal;
                    local_28 = (_e184 * _e185);
                } else {
                    let _e187 = lower_1;
                    let _e188 = direction_5;
                    local_28 = (_e187 / _e188);
                }
                let _e190 = local_28;
                a_1 = _e190;
                let _e191 = reciprocal;
                if (abs(_e191) <= 300000000000000000000000000000000000000f) {
                    let _e194 = upper;
                    let _e195 = reciprocal;
                    local_29 = (_e194 * _e195);
                } else {
                    let _e197 = upper;
                    let _e198 = direction_5;
                    local_29 = (_e197 / _e198);
                }
                let _e200 = local_29;
                b_1 = _e200;
                let _e201 = nearDistance;
                let _e202 = a_1;
                let _e203 = b_1;
                nearDistance = max(_e201, min(_e202, _e203));
                let _e206 = farDistance;
                let _e207 = a_1;
                let _e208 = b_1;
                farDistance = min(_e206, max(_e207, _e208));
            }
            continue;
        } else {
            break;
        }
        continuing {
            let _e211 = axis_2;
            axis_2 = (_e211 + 1i);
        }
    }
    let _e213 = nearDistance;
    let _e214 = farDistance;
    return (_e213 <= _e214);
}

fn QueryClosest_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(ray_3: ptr<function, TraceRay>, size: ptr<function, u32>) -> TraceHit {
    var hit_2: TraceHit;
    var inverse_1: vec3<f32>;
    var index_10: u32;
    var node_1: TraceNode;
    var param_132: TraceNode;
    var param_133: TraceRay;
    var param_134: vec3<f32>;
    var param_135: f32;
    var id: u32;
    var primitive: TracePrimitive;
    var a_2: vec3<f32>;
    var ab: vec3<f32>;
    var ac: vec3<f32>;
    var p_1: vec3<f32>;
    var determinant: f32;
    var delta: vec3<f32>;
    var q: vec3<f32>;
    var u_1: f32;
    var v_1: f32;
    var t: f32;
    var phi_550_: bool;
    var phi_557_: bool;
    var phi_564_: bool;

    let _e143 = (*ray_3).direction[3u];
    hit_2.distance = _e143;
    hit_2.u = 0f;
    hit_2.v = 0f;
    hit_2.primitiveIndex = 4294967295u;
    let _e149 = (*ray_3).direction;
    inverse_1 = (vec3(1f) / _e149.xyz);
    index_10 = 0u;
    loop {
        let _e153 = index_10;
        let _e154 = (*size);
        if (_e153 < _e154) {
            let _e156 = index_10;
            let _e159 = unnamed.nodes[_e156];
            node_1.low = _e159.low;
            node_1.high = _e159.high;
            let _e164 = node_1;
            param_132 = _e164;
            let _e165 = (*ray_3);
            param_133 = _e165;
            let _e166 = inverse_1;
            param_134 = _e166;
            let _e168 = hit_2.distance;
            param_135 = _e168;
            let _e169 = IntersectsBounds_u0028_struct_u002d_TraceNode_u002d_vf4_u002d_vf41_u003b_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_vf3_u003b_f1_u003b((&param_132), (&param_133), (&param_134), (&param_135));
            if !(_e169) {
                let _e173 = node_1.low[3u];
                index_10 = bitcast<u32>(_e173);
                continue;
            }
            let _e177 = node_1.high[3u];
            id = bitcast<u32>(_e177);
            let _e179 = index_10;
            index_10 = (_e179 + bitcast<u32>(1i));
            let _e182 = id;
            if (_e182 == 4294967295u) {
                continue;
            }
            let _e184 = id;
            let _e187 = unnamed_1.primitives[_e184];
            primitive.a = _e187.a;
            primitive.b = _e187.b;
            primitive.c = _e187.c;
            let _e195 = primitive.a;
            a_2 = _e195.xyz;
            let _e198 = primitive.b;
            let _e200 = a_2;
            ab = (_e198.xyz - _e200);
            let _e203 = primitive.c;
            let _e205 = a_2;
            ac = (_e203.xyz - _e205);
            let _e208 = (*ray_3).direction;
            let _e210 = ac;
            p_1 = cross(_e208.xyz, _e210);
            let _e212 = ab;
            let _e213 = p_1;
            determinant = dot(_e212, _e213);
            let _e215 = determinant;
            if (_e215 == 0f) {
                continue;
            }
            let _e218 = (*ray_3).origin;
            let _e220 = a_2;
            delta = (_e218.xyz - _e220);
            let _e222 = delta;
            let _e223 = ab;
            q = cross(_e222, _e223);
            let _e225 = delta;
            let _e226 = p_1;
            let _e228 = determinant;
            u_1 = (dot(_e225, _e226) / _e228);
            let _e231 = (*ray_3).direction;
            let _e233 = q;
            let _e235 = determinant;
            v_1 = (dot(_e231.xyz, _e233) / _e235);
            let _e237 = ac;
            let _e238 = q;
            let _e240 = determinant;
            t = (dot(_e237, _e238) / _e240);
            let _e242 = u_1;
            let _e244 = v_1;
            let _e246 = ((_e242 >= 0f) && (_e244 >= 0f));
            phi_550_ = _e246;
            if _e246 {
                let _e247 = u_1;
                let _e248 = v_1;
                phi_550_ = ((_e247 + _e248) <= 1f);
            }
            let _e252 = phi_550_;
            phi_557_ = _e252;
            if _e252 {
                let _e253 = t;
                let _e256 = (*ray_3).origin[3u];
                phi_557_ = (_e253 >= _e256);
            }
            let _e259 = phi_557_;
            phi_564_ = _e259;
            if _e259 {
                let _e260 = t;
                let _e262 = hit_2.distance;
                phi_564_ = (_e260 < _e262);
            }
            let _e265 = phi_564_;
            if _e265 {
                let _e266 = t;
                hit_2.distance = _e266;
                let _e268 = u_1;
                hit_2.u = _e268;
                let _e270 = v_1;
                hit_2.v = _e270;
                let _e272 = id;
                hit_2.primitiveIndex = _e272;
            }
            continue;
        } else {
            break;
        }
    }
    let _e274 = hit_2;
    return _e274;
}

fn PathIntersect_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b(ray_4: ptr<function, TraceRay>, rng_2: ptr<function, u32>) -> TraceHit {
    var hit_3: TraceHit;
    var param_136: TraceRay;
    var param_137: u32;
    var face_3: PathFace;
    var param_138: u32;
    var material_1: PathMaterial;
    var param_139: u32;
    var flags: u32;
    var side: u32;
    var front_1: bool;
    var cutoff: f32;
    var blend: bool;
    var alpha_2: f32;
    var param_140: TraceHit;
    var param_141: vec3<u32>;
    var param_142: vec3<f32>;
    var param_143: u32;
    var param_144: u32;
    var nearBits: u32;
    var phi_1164_: bool;
    var phi_1223_: bool;
    var phi_1224_: bool;
    var phi_1225_: bool;

    loop {
        let _e142 = (*ray_4).origin[3u];
        let _e145 = (*ray_4).direction[3u];
        if (_e142 < _e145) {
            let _e147 = (*ray_4);
            param_136 = _e147;
            let _e150 = dispatch.tile[3u];
            param_137 = _e150;
            let _e151 = QueryClosest_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b((&param_136), (&param_137));
            hit_3 = _e151;
            let _e153 = hit_3.primitiveIndex;
            if (_e153 == 4294967295u) {
                let _e155 = hit_3;
                return _e155;
            }
            let _e157 = hit_3.primitiveIndex;
            param_138 = _e157;
            let _e158 = PathLoadFace_u0028_u1_u003b((&param_138));
            face_3 = _e158;
            let _e161 = face_3.verticesAndMaterial[3u];
            param_139 = _e161;
            let _e162 = PathLoadMaterial_u0028_u1_u003b((&param_139));
            material_1 = _e162;
            let _e165 = material_1.coverageFlagsModel[2u];
            flags = u32(_e165);
            let _e167 = flags;
            side = (_e167 & 3u);
            let _e170 = (*ray_4).direction;
            let _e173 = face_3.geometricBits;
            front_1 = (dot(_e170.xyz, bitcast<vec4<f32>>(_e173).xyz) < 0f);
            let _e178 = side;
            let _e180 = front_1;
            let _e181 = ((_e178 != 0u) || _e180);
            phi_1164_ = _e181;
            if _e181 {
                let _e182 = side;
                let _e184 = front_1;
                phi_1164_ = ((_e182 != 1u) || !(_e184));
            }
            let _e188 = phi_1164_;
            if _e188 {
                let _e191 = material_1.coverageFlagsModel[0u];
                cutoff = _e191;
                let _e192 = flags;
                blend = ((_e192 & 8u) != 0u);
                let _e195 = blend;
                let _e197 = cutoff;
                if (!(_e195) && (_e197 <= 0f)) {
                    let _e200 = hit_3;
                    return _e200;
                }
                let _e203 = material_1.coverageFlagsModel[1u];
                let _e204 = hit_3;
                param_140 = _e204;
                let _e205 = PathBarycentric_u0028_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b((&param_140));
                let _e207 = face_3.verticesAndMaterial;
                param_141 = _e207.xyz;
                param_142 = _e205;
                let _e211 = face_3.geometricBits[3u];
                param_143 = _e211;
                let _e212 = PathVertexColor_u0028_vu3_u003b_vf3_u003b_u1_u003b((&param_141), (&param_142), (&param_143));
                alpha_2 = (_e203 * _e212.w);
                let _e215 = alpha_2;
                let _e216 = cutoff;
                let _e217 = (_e215 >= _e216);
                phi_1225_ = _e217;
                if _e217 {
                    let _e218 = blend;
                    let _e220 = alpha_2;
                    let _e222 = (!(_e218) || (_e220 >= 1f));
                    phi_1224_ = _e222;
                    if !(_e222) {
                        let _e224 = alpha_2;
                        let _e225 = (_e224 > 0f);
                        phi_1223_ = _e225;
                        if _e225 {
                            let _e226 = (*rng_2);
                            param_144 = _e226;
                            let _e227 = PathRandom_u0028_u1_u003b((&param_144));
                            let _e228 = param_144;
                            (*rng_2) = _e228;
                            let _e229 = alpha_2;
                            phi_1223_ = (_e227 < _e229);
                        }
                        let _e232 = phi_1223_;
                        phi_1224_ = _e232;
                    }
                    let _e234 = phi_1224_;
                    phi_1225_ = _e234;
                }
                let _e236 = phi_1225_;
                if _e236 {
                    let _e237 = hit_3;
                    return _e237;
                }
            }
            let _e240 = (*ray_4).origin[3u];
            let _e242 = hit_3.distance;
            nearBits = (bitcast<u32>(max(_e240, _e242)) & 2147483647u);
            let _e246 = nearBits;
            (*ray_4).origin[3u] = bitcast<f32>(max((_e246 + 1u), 8388608u));
            continue;
        } else {
            break;
        }
    }
    let _e254 = (*ray_4).direction[3u];
    return TraceHit(_e254, 0f, 0f, 4294967295u);
}

fn IntegrateVulkanPath_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b_u1_u003b_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_u1_u003b_u1_u003b_vf3_u003b_u1_u003b(ray_5: ptr<function, TraceRay>, maxBounces: ptr<function, u32>, lightCount: ptr<function, u32>, view_8: ptr<function, PathView>, pixelSeed: ptr<function, u32>, absoluteSample: ptr<function, u32>, primaryScatter: ptr<function, vec3<f32>>, rng_3: ptr<function, u32>) -> vec4<f32> {
    var radiance: vec3<f32>;
    var throughput: vec3<f32>;
    var absorption_2: vec3<f32>;
    var etaScale: f32;
    var coverage: f32;
    var scatteringPdf: f32;
    var minimumPdf: f32;
    var hasEnvironment: bool;
    var uniformEnvironment_2: bool;
    var previousEnvironmentChoices: u32;
    var bounce: u32;
    var hit_4: TraceHit;
    var param_145: TraceRay;
    var param_146: u32;
    var param_147: u32;
    var param_148: vec4<f32>;
    var param_149: vec3<f32>;
    var param_150: f32;
    var weight_1: f32;
    var local_30: f32;
    var param_151: vec3<f32>;
    var param_152: bool;
    var param_153: f32;
    var param_154: f32;
    var param_155: vec3<f32>;
    var param_156: f32;
    var param_157: u32;
    var param_158: vec4<f32>;
    var param_159: vec3<f32>;
    var param_160: f32;
    var param_161: vec3<f32>;
    var param_162: f32;
    var surface_14: PathSurface;
    var param_163: TraceRay;
    var param_164: TraceHit;
    var param_165: PathSurface;
    var param_166: f32;
    var roughnessFloor: f32;
    var sampleEnvironment: bool;
    var lightChoices: u32;
    var viewDirection: vec3<f32>;
    var param_167: PathView;
    var param_168: vec3<f32>;
    var direct: vec3<f32>;
    var light_3: u32;
    var shift: u32;
    var param_169: u32;
    var lightSequence: u32;
    var selector_3: f32;
    var param_170: u32;
    var shadow_1: TraceRay;
    var param_171: PathSurface;
    var param_172: vec3<f32>;
    var param_173: PathLight;
    var param_174: vec3<f32>;
    var param_175: TraceRay;
    var param_176: u32;
    var direction_6: vec3<f32>;
    var param_177: u32;
    var param_178: bool;
    var pdf_4: f32;
    var param_179: vec3<f32>;
    var param_180: bool;
    var response_3: vec3<f32>;
    var brdfPdf: f32;
    var param_181: PathSurface;
    var param_182: vec3<f32>;
    var param_183: vec3<f32>;
    var param_184: f32;
    var weight_2: f32;
    var local_31: f32;
    var param_185: f32;
    var param_186: f32;
    var medium_1: vec3<f32>;
    var param_187: PathSurface;
    var param_188: vec3<f32>;
    var local_32: vec3<f32>;
    var local_33: vec3<f32>;
    var param_189: vec3<f32>;
    var param_190: f32;
    var param_191: u32;
    var param_192: vec4<f32>;
    var param_193: vec3<f32>;
    var param_194: f32;
    var param_195: PathSurface;
    var param_196: vec3<f32>;
    var param_197: f32;
    var continues: bool;
    var dielectric: bool;
    var param_198: u32;
    var variates_2: vec3<f32>;
    var local_34: f32;
    var param_199: u32;
    var param_200: u32;
    var param_201: u32;
    var param_202: u32;
    var scatter: PathScatter;
    var local_35: PathScatter;
    var param_203: PathSurface;
    var param_204: vec3<f32>;
    var param_205: vec3<f32>;
    var param_206: PathSurface;
    var param_207: vec3<f32>;
    var param_208: vec3<f32>;
    var next: vec3<f32>;
    var response_4: vec3<f32>;
    var pdf_5: f32;
    var param_209: PathSurface;
    var param_210: vec3<f32>;
    var param_211: vec3<f32>;
    var param_212: f32;
    var param_213: PathSurface;
    var param_214: vec3<f32>;
    var local_36: vec3<f32>;
    var ior2_: f32;
    var local_37: f32;
    var peak: f32;
    var param_215: f32;
    var survive: f32;
    var param_216: u32;
    var param_217: PathSurface;
    var param_218: vec3<f32>;
    var param_219: f32;
    var param_220: TraceRay;
    var param_221: u32;
    var phi_3732_: bool;
    var phi_3738_: bool;
    var phi_3905_: bool;
    var phi_3932_: bool;
    var phi_4157_: bool;
    var phi_4167_: bool;
    var phi_4288_: bool;
    var phi_4337_: bool;
    var phi_4381_: bool;

    radiance = vec3<f32>(0f, 0f, 0f);
    throughput = vec3<f32>(1f, 1f, 1f);
    absorption_2 = vec3<f32>(0f, 0f, 0f);
    etaScale = 1f;
    coverage = 0f;
    scatteringPdf = 0f;
    let _e255 = (*view_8).gradient[0i][3u];
    minimumPdf = _e255;
    let _e258 = dispatch.sampling[3u];
    hasEnvironment = ((_e258 & 4u) != 0u);
    let _e261 = hasEnvironment;
    phi_3732_ = _e261;
    if _e261 {
        let _e264 = unnamed_2.sceneWords[8i];
        phi_3732_ = (_e264 == 1u);
    }
    let _e267 = phi_3732_;
    phi_3738_ = _e267;
    if _e267 {
        let _e270 = unnamed_2.sceneWords[9i];
        phi_3738_ = (_e270 == 1u);
    }
    let _e273 = phi_3738_;
    uniformEnvironment_2 = _e273;
    previousEnvironmentChoices = 0u;
    bounce = 0u;
    loop {
        let _e274 = bounce;
        let _e275 = (*maxBounces);
        if (_e274 <= _e275) {
            let _e277 = (*ray_5);
            param_145 = _e277;
            let _e278 = (*rng_3);
            param_146 = _e278;
            let _e279 = PathIntersect_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b((&param_145), (&param_146));
            let _e280 = param_146;
            (*rng_3) = _e280;
            hit_4 = _e279;
            let _e282 = hit_4.primitiveIndex;
            if (_e282 == 4294967295u) {
                let _e284 = bounce;
                if (_e284 == 0u) {
                    let _e288 = dispatch.sampling[3u];
                    if ((_e288 & 8u) != 0u) {
                        param_147 = 1u;
                        let _e292 = (*view_8).sky;
                        param_148 = _e292;
                        let _e294 = (*ray_5).direction;
                        param_149 = _e294.xyz;
                        let _e298 = (*view_8).up[3u];
                        param_150 = _e298;
                        let _e299 = PathRadiance_u0028_u1_u003b_vf4_u003b_vf3_u003b_f1_u003b((&param_147), (&param_148), (&param_149), (&param_150));
                        return vec4<f32>(_e299.x, _e299.y, _e299.z, 1f);
                    }
                    let _e305 = (*view_8).background;
                    let _e309 = (*view_8).background[3u];
                    let _e310 = (_e305.xyz * _e309);
                    let _e313 = (*view_8).background[3u];
                    return vec4<f32>(_e310.x, _e310.y, _e310.z, _e313);
                }
                let _e318 = hasEnvironment;
                if _e318 {
                    let _e319 = scatteringPdf;
                    let _e321 = previousEnvironmentChoices;
                    if ((_e319 > 0f) && (_e321 > 0u)) {
                        let _e325 = (*ray_5).direction;
                        param_151 = _e325.xyz;
                        let _e327 = uniformEnvironment_2;
                        param_152 = _e327;
                        let _e328 = PathEnvironmentPdf_u0028_vf3_u003b_b1_u003b((&param_151), (&param_152));
                        let _e329 = previousEnvironmentChoices;
                        let _e332 = scatteringPdf;
                        param_153 = _e332;
                        param_154 = (_e328 / f32(_e329));
                        let _e333 = PathMisWeight_u0028_f1_u003b_f1_u003b((&param_153), (&param_154));
                        local_30 = _e333;
                    } else {
                        local_30 = 1f;
                    }
                    let _e334 = local_30;
                    weight_1 = _e334;
                    let _e335 = throughput;
                    let _e336 = absorption_2;
                    param_155 = _e336;
                    let _e339 = (*ray_5).direction[3u];
                    param_156 = _e339;
                    let _e340 = PathTransmittance_u0028_vf3_u003b_f1_u003b((&param_155), (&param_156));
                    param_157 = 0u;
                    let _e343 = (*view_8).environment;
                    param_158 = _e343;
                    let _e345 = (*ray_5).direction;
                    param_159 = _e345.xyz;
                    param_160 = 0f;
                    let _e347 = PathRadiance_u0028_u1_u003b_vf4_u003b_vf3_u003b_f1_u003b((&param_157), (&param_158), (&param_159), (&param_160));
                    let _e349 = weight_1;
                    let _e351 = radiance;
                    radiance = (_e351 + (((_e335 * _e340) * _e347) * _e349));
                }
                break;
            }
            coverage = 1f;
            let _e353 = absorption_2;
            param_161 = _e353;
            let _e355 = hit_4.distance;
            param_162 = _e355;
            let _e356 = PathTransmittance_u0028_vf3_u003b_f1_u003b((&param_161), (&param_162));
            let _e357 = throughput;
            throughput = (_e357 * _e356);
            let _e359 = (*ray_5);
            param_163 = _e359;
            let _e360 = hit_4;
            param_164 = _e360;
            let _e361 = PathReadSurface_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_struct_u002d_TraceHit_u002d_f1_u002d_f1_u002d_f1_u002d_u11_u003b((&param_163), (&param_164));
            surface_14 = _e361;
            let _e363 = surface_14.model;
            if (_e363 == 0u) {
                let _e365 = throughput;
                let _e367 = surface_14.color;
                let _e369 = radiance;
                radiance = (_e369 + (_e365 * _e367));
                break;
            }
            let _e372 = surface_14.metalness;
            if (_e372 > 0f) {
                let _e375 = surface_14.normal;
                let _e377 = (*ray_5).direction;
                let _e381 = surface_14;
                param_165 = _e381;
                param_166 = -(dot(_e375, _e377.xyz));
                let _e382 = PathMetalScale_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_f1_u003b((&param_165), (&param_166));
                surface_14.glossScale = _e382;
            }
            let _e385 = surface_14.model;
            let _e386 = (_e385 == 2u);
            phi_3905_ = _e386;
            if _e386 {
                let _e387 = minimumPdf;
                let _e391 = (*view_8).gradient[0i][3u];
                phi_3905_ = (_e387 < _e391);
            }
            let _e394 = phi_3905_;
            if _e394 {
                let _e395 = minimumPdf;
                let _e399 = (*view_8).gradient[0i][3u];
                roughnessFloor = sqrt((0.5f * sqrt((1f - (_e395 / _e399)))));
                let _e406 = surface_14.roughness;
                let _e407 = roughnessFloor;
                surface_14.roughness = max(_e406, _e407);
            }
            let _e410 = hasEnvironment;
            phi_3932_ = _e410;
            if _e410 {
                let _e411 = uniformEnvironment_2;
                let _e413 = bounce;
                let _e414 = (*maxBounces);
                phi_3932_ = (!(_e411) || (_e413 == _e414));
            }
            let _e418 = phi_3932_;
            sampleEnvironment = _e418;
            let _e419 = (*lightCount);
            let _e420 = sampleEnvironment;
            lightChoices = (_e419 + select(0u, 1u, _e420));
            let _e423 = sampleEnvironment;
            let _e424 = lightChoices;
            previousEnvironmentChoices = select(0u, _e424, _e423);
            let _e427 = (*ray_5).direction;
            viewDirection = -(_e427.xyz);
            let _e430 = throughput;
            let _e432 = surface_14.color;
            let _e434 = (*view_8);
            param_167 = _e434;
            let _e436 = surface_14.normal;
            param_168 = _e436;
            let _e437 = PathAmbient_u0028_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_vf3_u003b((&param_167), (&param_168));
            let _e440 = surface_14.metalness;
            let _e443 = surface_14.transmission;
            let _e448 = radiance;
            radiance = (_e448 + (((_e430 * _e432) * _e437) * (((1f - _e440) * (1f - _e443)) / 3.1415927f)));
            direct = vec3<f32>(0f, 0f, 0f);
            let _e450 = lightChoices;
            if (_e450 > 0u) {
                light_3 = 0u;
                let _e452 = lightChoices;
                if (_e452 > 1u) {
                    let _e454 = (*pixelSeed);
                    let _e455 = bounce;
                    let _e459 = (*absoluteSample);
                    param_169 = ((_e454 ^ ((_e455 + 1u) * 2769414579u)) ^ ((_e459 >> bitcast<u32>(4u)) * 1757159915u));
                    let _e464 = PathPermute_u0028_u1_u003b((&param_169));
                    shift = _e464;
                    let _e465 = (*absoluteSample);
                    let _e466 = (*absoluteSample);
                    let _e470 = (*absoluteSample);
                    lightSequence = reverseBits(((_e465 ^ (_e466 >> bitcast<u32>(1u))) ^ (_e470 >> bitcast<u32>(2u))));
                    let _e475 = shift;
                    let _e476 = lightSequence;
                    selector_3 = (f32(((_e475 ^ _e476) >> bitcast<u32>(8u))) * 0.000000059604645f);
                    let _e482 = selector_3;
                    let _e483 = lightChoices;
                    let _e487 = lightChoices;
                    light_3 = min(u32((_e482 * f32(_e483))), (_e487 - 1u));
                }
                let _e490 = light_3;
                let _e491 = (*lightCount);
                if (_e490 < _e491) {
                    let _e493 = throughput;
                    let _e494 = light_3;
                    param_170 = _e494;
                    let _e495 = PathLoadLight_u0028_u1_u003b((&param_170));
                    let _e496 = surface_14;
                    param_171 = _e496;
                    let _e497 = viewDirection;
                    param_172 = _e497;
                    param_173 = _e495;
                    let _e498 = absorption_2;
                    param_174 = _e498;
                    let _e499 = (*rng_3);
                    param_176 = _e499;
                    let _e500 = PathDirect_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_struct_u002d_PathLight_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf41_u003b_vf3_u003b_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b((&param_171), (&param_172), (&param_173), (&param_174), (&param_175), (&param_176));
                    let _e501 = param_175;
                    shadow_1 = _e501;
                    let _e502 = param_176;
                    (*rng_3) = _e502;
                    let _e504 = lightChoices;
                    direct = ((_e493 * _e500) * f32(_e504));
                } else {
                    let _e507 = (*rng_3);
                    param_177 = _e507;
                    let _e508 = uniformEnvironment_2;
                    param_178 = _e508;
                    let _e509 = PathSampleEnvironment_u0028_u1_u003b_b1_u003b((&param_177), (&param_178));
                    let _e510 = param_177;
                    (*rng_3) = _e510;
                    direction_6 = _e509;
                    let _e511 = direction_6;
                    param_179 = _e511;
                    let _e512 = uniformEnvironment_2;
                    param_180 = _e512;
                    let _e513 = PathEnvironmentPdf_u0028_vf3_u003b_b1_u003b((&param_179), (&param_180));
                    pdf_4 = _e513;
                    let _e514 = pdf_4;
                    if (_e514 > 0f) {
                        let _e516 = surface_14;
                        param_181 = _e516;
                        let _e517 = viewDirection;
                        param_182 = _e517;
                        let _e518 = direction_6;
                        param_183 = _e518;
                        let _e519 = PathEvaluate_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b((&param_181), (&param_182), (&param_183), (&param_184));
                        let _e520 = param_184;
                        brdfPdf = _e520;
                        response_3 = _e519;
                        let _e521 = bounce;
                        let _e522 = (*maxBounces);
                        if (_e521 < _e522) {
                            let _e524 = pdf_4;
                            let _e525 = lightChoices;
                            param_185 = (_e524 / f32(_e525));
                            let _e528 = brdfPdf;
                            param_186 = _e528;
                            let _e529 = PathMisWeight_u0028_f1_u003b_f1_u003b((&param_185), (&param_186));
                            local_31 = _e529;
                        } else {
                            local_31 = 1f;
                        }
                        let _e530 = local_31;
                        weight_2 = _e530;
                        let _e531 = surface_14;
                        param_187 = _e531;
                        let _e532 = direction_6;
                        param_188 = _e532;
                        let _e533 = PathCrossesVolume_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b((&param_187), (&param_188));
                        if _e533 {
                            let _e535 = surface_14.front;
                            if _e535 {
                                let _e537 = surface_14.absorption;
                                local_33 = _e537;
                            } else {
                                local_33 = vec3<f32>(0f, 0f, 0f);
                            }
                            let _e538 = local_33;
                            local_32 = _e538;
                        } else {
                            let _e539 = absorption_2;
                            local_32 = _e539;
                        }
                        let _e540 = local_32;
                        medium_1 = _e540;
                        let _e541 = throughput;
                        let _e542 = response_3;
                        let _e544 = medium_1;
                        param_189 = _e544;
                        param_190 = 300000000000000000000000000000000000000f;
                        let _e545 = PathTransmittance_u0028_vf3_u003b_f1_u003b((&param_189), (&param_190));
                        param_191 = 0u;
                        let _e548 = (*view_8).environment;
                        param_192 = _e548;
                        let _e549 = direction_6;
                        param_193 = _e549;
                        param_194 = 0f;
                        let _e550 = PathRadiance_u0028_u1_u003b_vf4_u003b_vf3_u003b_f1_u003b((&param_191), (&param_192), (&param_193), (&param_194));
                        let _e552 = weight_2;
                        let _e553 = lightChoices;
                        let _e556 = pdf_4;
                        direct = ((((_e541 * _e542) * _e545) * _e550) * ((_e552 * f32(_e553)) / _e556));
                        let _e559 = surface_14;
                        param_195 = _e559;
                        let _e560 = direction_6;
                        param_196 = _e560;
                        param_197 = 300000000000000000000000000000000000000f;
                        let _e561 = PathSpawnRay_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_f1_u003b((&param_195), (&param_196), (&param_197));
                        shadow_1 = _e561;
                    }
                }
            }
            let _e562 = bounce;
            let _e563 = (*maxBounces);
            continues = (_e562 < _e563);
            let _e565 = continues;
            if _e565 {
                let _e568 = dispatch.sampling[3u];
                let _e570 = ((_e568 & 2u) != 0u);
                phi_4157_ = _e570;
                if _e570 {
                    let _e572 = surface_14.transmission;
                    phi_4157_ = (_e572 > 0f);
                }
                let _e575 = phi_4157_;
                phi_4167_ = _e575;
                if _e575 {
                    let _e576 = (*rng_3);
                    param_198 = _e576;
                    let _e577 = PathRandom_u0028_u1_u003b((&param_198));
                    let _e578 = param_198;
                    (*rng_3) = _e578;
                    let _e580 = surface_14.transmission;
                    phi_4167_ = (_e577 < _e580);
                }
                let _e583 = phi_4167_;
                dielectric = _e583;
                let _e584 = (*primaryScatter);
                variates_2 = _e584;
                let _e585 = bounce;
                if (_e585 > 0u) {
                    let _e587 = bounce;
                    if (_e587 == 1u) {
                        let _e589 = (*pixelSeed);
                        param_199 = (_e589 ^ 2496678331u);
                        let _e591 = PathPermute_u0028_u1_u003b((&param_199));
                        let _e592 = (*absoluteSample);
                        local_34 = (f32(((_e591 + (_e592 * 1779033703u)) >> bitcast<u32>(8u))) * 0.000000059604645f);
                    } else {
                        let _e599 = (*rng_3);
                        param_200 = _e599;
                        let _e600 = PathRandom_u0028_u1_u003b((&param_200));
                        let _e601 = param_200;
                        (*rng_3) = _e601;
                        local_34 = _e600;
                    }
                    let _e602 = local_34;
                    variates_2[0u] = _e602;
                    let _e604 = (*rng_3);
                    param_201 = _e604;
                    let _e605 = PathRandom_u0028_u1_u003b((&param_201));
                    let _e606 = param_201;
                    (*rng_3) = _e606;
                    variates_2[1u] = _e605;
                    let _e608 = (*rng_3);
                    param_202 = _e608;
                    let _e609 = PathRandom_u0028_u1_u003b((&param_202));
                    let _e610 = param_202;
                    (*rng_3) = _e610;
                    variates_2[2u] = _e609;
                }
                let _e612 = dielectric;
                if _e612 {
                    let _e613 = surface_14;
                    param_203 = _e613;
                    let _e614 = viewDirection;
                    param_204 = _e614;
                    let _e615 = variates_2;
                    param_205 = _e615;
                    let _e616 = PathSampleDielectric_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b((&param_203), (&param_204), (&param_205));
                    local_35 = _e616;
                } else {
                    let _e617 = surface_14;
                    param_206 = _e617;
                    let _e618 = viewDirection;
                    param_207 = _e618;
                    let _e619 = variates_2;
                    param_208 = _e619;
                    let _e620 = PathSampleReflection_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b((&param_206), (&param_207), (&param_208));
                    local_35 = PathScatter(_e620, vec3<f32>(1f, 1f, 1f), false);
                }
                let _e622 = local_35;
                scatter = _e622;
                let _e624 = scatter.direction;
                next = _e624;
                let _e625 = next;
                let _e626 = next;
                continues = (dot(_e625, _e626) > 0f);
                scatteringPdf = 0f;
                let _e629 = continues;
                let _e631 = scatter.delta;
                if (_e629 && _e631) {
                    let _e634 = scatter.weight;
                    let _e635 = throughput;
                    throughput = (_e635 * _e634);
                } else {
                    let _e637 = continues;
                    if _e637 {
                        let _e638 = surface_14;
                        param_209 = _e638;
                        let _e639 = viewDirection;
                        param_210 = _e639;
                        let _e640 = next;
                        param_211 = _e640;
                        let _e641 = PathEvaluate_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_vf3_u003b_f1_u003b((&param_209), (&param_210), (&param_211), (&param_212));
                        let _e642 = param_212;
                        pdf_5 = _e642;
                        response_4 = _e641;
                        let _e643 = pdf_5;
                        continues = (_e643 > 0f);
                        let _e645 = continues;
                        if _e645 {
                            let _e646 = response_4;
                            let _e647 = pdf_5;
                            let _e650 = throughput;
                            throughput = (_e650 * (_e646 / vec3(_e647)));
                            let _e652 = pdf_5;
                            scatteringPdf = _e652;
                            let _e653 = minimumPdf;
                            let _e654 = pdf_5;
                            minimumPdf = min(_e653, _e654);
                        }
                    }
                }
                let _e656 = continues;
                let _e657 = dielectric;
                let _e658 = (_e656 && _e657);
                phi_4288_ = _e658;
                if _e658 {
                    let _e659 = surface_14;
                    param_213 = _e659;
                    let _e660 = next;
                    param_214 = _e660;
                    let _e661 = PathCrossesVolume_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b((&param_213), (&param_214));
                    phi_4288_ = _e661;
                }
                let _e663 = phi_4288_;
                if _e663 {
                    let _e665 = surface_14.front;
                    if _e665 {
                        let _e667 = surface_14.absorption;
                        local_36 = _e667;
                    } else {
                        local_36 = vec3<f32>(0f, 0f, 0f);
                    }
                    let _e668 = local_36;
                    absorption_2 = _e668;
                    let _e670 = surface_14.ior;
                    let _e672 = surface_14.ior;
                    ior2_ = (_e670 * _e672);
                    let _e675 = surface_14.front;
                    if _e675 {
                        let _e676 = ior2_;
                        local_37 = _e676;
                    } else {
                        let _e677 = ior2_;
                        local_37 = (1f / _e677);
                    }
                    let _e679 = local_37;
                    let _e680 = etaScale;
                    etaScale = (_e680 * _e679);
                }
                let _e682 = continues;
                if _e682 {
                    let _e684 = throughput[0u];
                    let _e686 = throughput[1u];
                    let _e688 = throughput[2u];
                    peak = max(_e684, max(_e686, _e688));
                    let _e691 = peak;
                    let _e692 = (_e691 > 0f);
                    phi_4337_ = _e692;
                    if _e692 {
                        let _e693 = peak;
                        param_215 = _e693;
                        let _e694 = PathIsFinite_u0028_f1_u003b((&param_215));
                        phi_4337_ = _e694;
                    }
                    let _e696 = phi_4337_;
                    continues = _e696;
                    let _e697 = continues;
                    let _e698 = bounce;
                    if (_e697 && (_e698 >= 3u)) {
                        let _e701 = peak;
                        let _e702 = etaScale;
                        survive = clamp((_e701 * _e702), 0.05f, 0.95f);
                        let _e705 = (*rng_3);
                        param_216 = _e705;
                        let _e706 = PathRandom_u0028_u1_u003b((&param_216));
                        let _e707 = param_216;
                        (*rng_3) = _e707;
                        let _e708 = survive;
                        continues = (_e706 < _e708);
                        let _e710 = survive;
                        let _e711 = throughput;
                        throughput = (_e711 / vec3(_e710));
                    }
                    let _e714 = next;
                    let _e716 = surface_14;
                    param_217 = _e716;
                    param_218 = normalize(_e714);
                    param_219 = 300000000000000000000000000000000000000f;
                    let _e717 = PathSpawnRay_u0028_struct_u002d_PathSurface_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_vf3_u002d_f1_u002d_f1_u002d_u1_u002d_vf3_u002d_f1_u002d_f1_u002d_b1_u002d_b1_u002d_vf31_u003b_vf3_u003b_f1_u003b((&param_217), (&param_218), (&param_219));
                    (*ray_5) = _e717;
                }
            }
            let _e718 = direct;
            let _e720 = any((_e718 != vec3<f32>(0f, 0f, 0f)));
            phi_4381_ = _e720;
            if _e720 {
                let _e721 = shadow_1;
                param_220 = _e721;
                let _e722 = (*rng_3);
                param_221 = _e722;
                let _e723 = PathIntersect_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b((&param_220), (&param_221));
                let _e724 = param_221;
                (*rng_3) = _e724;
                phi_4381_ = (_e723.primitiveIndex == 4294967295u);
            }
            let _e728 = phi_4381_;
            if _e728 {
                let _e729 = direct;
                let _e730 = radiance;
                radiance = (_e730 + _e729);
            }
            let _e732 = continues;
            if !(_e732) {
                break;
            }
            continue;
        } else {
            break;
        }
        continuing {
            let _e734 = bounce;
            bounce = (_e734 + bitcast<u32>(1i));
        }
    }
    let _e737 = radiance;
    let _e738 = coverage;
    return vec4<f32>(_e737.x, _e737.y, _e737.z, _e738);
}

fn PathCameraRay_u0028_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_vu2_u003b_u1_u003b_u1_u003b_vu2_u003b(view_9: ptr<function, PathView>, dimensions: ptr<function, vec2<u32>>, pixel_1: ptr<function, u32>, absoluteSample_1: ptr<function, u32>, scramble: ptr<function, vec2<u32>>) -> TraceRay {
    var row_1: u32;
    var cx: u32;
    var cy: u32;
    var x_2: f32;
    var y_4: f32;
    var offset_1: vec3<f32>;
    var direction_7: vec3<f32>;
    var cosine_4: f32;

    let _e132 = (*absoluteSample_1);
    row_1 = _e132;
    let _e133 = row_1;
    let _e136 = row_1;
    row_1 = (_e136 ^ (_e133 >> bitcast<u32>(16u)));
    let _e138 = row_1;
    let _e142 = row_1;
    row_1 = (_e142 ^ ((_e138 >> bitcast<u32>(8u)) & 16711935u));
    let _e144 = row_1;
    let _e148 = row_1;
    row_1 = (_e148 ^ ((_e144 >> bitcast<u32>(4u)) & 252645135u));
    let _e150 = row_1;
    let _e154 = row_1;
    row_1 = (_e154 ^ ((_e150 >> bitcast<u32>(2u)) & 858993459u));
    let _e156 = row_1;
    let _e160 = row_1;
    row_1 = (_e160 ^ ((_e156 >> bitcast<u32>(1u)) & 1431655765u));
    let _e162 = (*absoluteSample_1);
    let _e165 = (*scramble)[0u];
    cx = reverseBits(((_e162 * 2654435769u) + _e165));
    let _e168 = row_1;
    let _e171 = (*scramble)[1u];
    cy = reverseBits(((_e168 * 2246822507u) + _e171));
    let _e174 = (*pixel_1);
    let _e176 = (*dimensions)[0u];
    let _e179 = cx;
    let _e186 = (*dimensions)[0u];
    x_2 = ((f32((_e174 % _e176)) + (f32((_e179 >> bitcast<u32>(8u))) * 0.000000059604645f)) / f32(_e186));
    let _e189 = (*pixel_1);
    let _e191 = (*dimensions)[0u];
    let _e194 = cy;
    let _e201 = (*dimensions)[1u];
    y_4 = ((f32((_e189 / _e191)) + (f32((_e194 >> bitcast<u32>(8u))) * 0.000000059604645f)) / f32(_e201));
    let _e205 = (*view_9).rightOrtho;
    let _e209 = (*view_9).bounds[0u];
    let _e212 = (*view_9).bounds[1u];
    let _e213 = x_2;
    let _e217 = (*view_9).up;
    let _e221 = (*view_9).bounds[3u];
    let _e224 = (*view_9).bounds[2u];
    let _e225 = y_4;
    offset_1 = ((_e205.xyz * mix(_e209, _e212, _e213)) + (_e217.xyz * mix(_e221, _e224, _e225)));
    let _e231 = (*view_9).rightOrtho[3u];
    if (_e231 != 0f) {
        let _e234 = (*view_9).eyeNear;
        let _e236 = offset_1;
        let _e237 = (_e234.xyz + _e236);
        let _e240 = (*view_9).eyeNear[3u];
        let _e246 = (*view_9).forwardFar;
        return TraceRay(vec4<f32>(_e237.x, _e237.y, _e237.z, _e240), _e246);
    }
    let _e249 = (*view_9).forwardFar;
    let _e253 = (*view_9).eyeNear[3u];
    let _e255 = offset_1;
    direction_7 = normalize(((_e249.xyz * _e253) + _e255));
    let _e258 = direction_7;
    let _e260 = (*view_9).forwardFar;
    cosine_4 = dot(_e258, _e260.xyz);
    let _e264 = (*view_9).eyeNear;
    let _e265 = _e264.xyz;
    let _e268 = (*view_9).eyeNear[3u];
    let _e269 = cosine_4;
    let _e275 = direction_7;
    let _e278 = (*view_9).forwardFar[3u];
    let _e279 = cosine_4;
    return TraceRay(vec4<f32>(_e265.x, _e265.y, _e265.z, (_e268 / _e269)), vec4<f32>(_e275.x, _e275.y, _e275.z, (_e278 / _e279)));
}

fn PathLoadView_u0028_() -> PathView {
    var start_4: u32;
    var view_10: PathView;
    var param_222: u32;
    var param_223: u32;
    var param_224: u32;
    var param_225: u32;
    var param_226: u32;
    var param_227: u32;
    var param_228: u32;
    var i: u32;
    var param_229: u32;
    var i_1: u32;
    var param_230: u32;
    var param_231: u32;
    var param_232: u32;

    let _e136 = unnamed_2.sceneWords[0i];
    start_4 = _e136;
    let _e137 = start_4;
    param_222 = _e137;
    let _e138 = PathReadVector_u0028_u1_u003b((&param_222));
    view_10.eyeNear = _e138;
    let _e140 = start_4;
    param_223 = (_e140 + 4u);
    let _e142 = PathReadVector_u0028_u1_u003b((&param_223));
    view_10.forwardFar = _e142;
    let _e144 = start_4;
    param_224 = (_e144 + 8u);
    let _e146 = PathReadVector_u0028_u1_u003b((&param_224));
    view_10.rightOrtho = _e146;
    let _e148 = start_4;
    param_225 = (_e148 + 12u);
    let _e150 = PathReadVector_u0028_u1_u003b((&param_225));
    view_10.up = _e150;
    let _e152 = start_4;
    param_226 = (_e152 + 16u);
    let _e154 = PathReadVector_u0028_u1_u003b((&param_226));
    view_10.bounds = _e154;
    let _e156 = start_4;
    param_227 = (_e156 + 20u);
    let _e158 = PathReadVector_u0028_u1_u003b((&param_227));
    view_10.background = _e158;
    let _e160 = start_4;
    param_228 = (_e160 + 24u);
    let _e162 = PathReadVector_u0028_u1_u003b((&param_228));
    view_10.ambient = _e162;
    i = 0u;
    loop {
        let _e164 = i;
        if (_e164 < 3u) {
            let _e166 = i;
            let _e167 = start_4;
            let _e169 = i;
            param_229 = ((_e167 + 28u) + (4u * _e169));
            let _e172 = PathReadVector_u0028_u1_u003b((&param_229));
            view_10.gradient[_e166] = _e172;
            continue;
        } else {
            break;
        }
        continuing {
            let _e175 = i;
            i = (_e175 + bitcast<u32>(1i));
        }
    }
    i_1 = 0u;
    loop {
        let _e178 = i_1;
        if (_e178 < 5u) {
            let _e180 = i_1;
            let _e181 = start_4;
            let _e183 = i_1;
            param_230 = ((_e181 + 40u) + (4u * _e183));
            let _e186 = PathReadVector_u0028_u1_u003b((&param_230));
            view_10.curvature[_e180] = _e186;
            continue;
        } else {
            break;
        }
        continuing {
            let _e189 = i_1;
            i_1 = (_e189 + bitcast<u32>(1i));
        }
    }
    let _e192 = start_4;
    param_231 = (_e192 + 60u);
    let _e194 = PathReadVector_u0028_u1_u003b((&param_231));
    view_10.environment = _e194;
    let _e196 = start_4;
    param_232 = (_e196 + 64u);
    let _e198 = PathReadVector_u0028_u1_u003b((&param_232));
    view_10.sky = _e198;
    let _e200 = view_10;
    return _e200;
}

fn main_1() {
    var index_11: u32;
    var pixel_2: u32;
    var view_11: PathView;
    var sum_1: vec4<f32>;
    var local_38: vec4<f32>;
    var pixelSeed_1: u32;
    var scramble_1: vec2<u32>;
    var param_233: u32;
    var param_234: u32;
    var azimuthOffset: u32;
    var param_235: u32;
    var radiusOffset: u32;
    var param_236: u32;
    var lobeOffset: u32;
    var param_237: u32;
    var sampleIndex: u32;
    var absoluteSample_2: u32;
    var rng_4: u32;
    var azimuth_3: u32;
    var radius_3: u32;
    var lobe: u32;
    var primaryScatter_1: vec3<f32>;
    var ray_6: TraceRay;
    var param_238: PathView;
    var param_239: vec2<u32>;
    var param_240: u32;
    var param_241: u32;
    var param_242: vec2<u32>;
    var param_243: TraceRay;
    var param_244: u32;
    var param_245: u32;
    var param_246: PathView;
    var param_247: u32;
    var param_248: u32;
    var param_249: vec3<f32>;
    var param_250: u32;

    let _e156 = gl_GlobalInvocationID_1[0u];
    index_11 = _e156;
    let _e157 = index_11;
    let _e160 = dispatch.tile[2u];
    if (_e157 >= _e160) {
        return;
    }
    let _e164 = dispatch.tile[0u];
    let _e165 = index_11;
    let _e168 = dispatch.tile[1u];
    let _e171 = index_11;
    let _e174 = dispatch.tile[1u];
    let _e178 = dispatch.frame[0u];
    pixel_2 = ((_e164 + (_e165 % _e168)) + ((_e171 / _e174) * _e178));
    let _e181 = PathLoadView_u0028_();
    view_11 = _e181;
    let _e184 = dispatch.sampling[3u];
    if ((_e184 & 1u) != 0u) {
        local_38 = vec4<f32>(0f, 0f, 0f, 0f);
    } else {
        let _e187 = index_11;
        let _e190 = unnamed_3.sums[_e187];
        local_38 = _e190;
    }
    let _e191 = local_38;
    sum_1 = _e191;
    let _e194 = dispatch.frame[2u];
    let _e195 = pixel_2;
    pixelSeed_1 = (_e194 ^ (_e195 * 2654435769u));
    let _e198 = pixelSeed_1;
    param_233 = (_e198 ^ 1757159915u);
    let _e200 = PathPermute_u0028_u1_u003b((&param_233));
    let _e201 = pixelSeed_1;
    param_234 = (_e201 ^ 3266489909u);
    let _e203 = PathPermute_u0028_u1_u003b((&param_234));
    scramble_1 = vec2<u32>(_e200, _e203);
    let _e205 = pixelSeed_1;
    param_235 = (_e205 ^ 1993882357u);
    let _e207 = PathPermute_u0028_u1_u003b((&param_235));
    azimuthOffset = _e207;
    let _e208 = pixelSeed_1;
    param_236 = (_e208 ^ 458671337u);
    let _e210 = PathPermute_u0028_u1_u003b((&param_236));
    radiusOffset = _e210;
    let _e211 = pixelSeed_1;
    param_237 = (_e211 ^ 3875765969u);
    let _e213 = PathPermute_u0028_u1_u003b((&param_237));
    lobeOffset = _e213;
    sampleIndex = 0u;
    loop {
        let _e214 = sampleIndex;
        let _e217 = dispatch.sampling[1u];
        if (_e214 < _e217) {
            let _e221 = dispatch.sampling[0u];
            let _e222 = sampleIndex;
            absoluteSample_2 = (_e221 + _e222);
            let _e224 = pixelSeed_1;
            let _e225 = absoluteSample_2;
            rng_4 = (_e224 ^ (_e225 * 2246822507u));
            let _e228 = azimuthOffset;
            let _e229 = absoluteSample_2;
            azimuth_3 = (_e228 + (_e229 * 3242174889u));
            let _e232 = radiusOffset;
            let _e233 = absoluteSample_2;
            radius_3 = (_e232 + (_e233 * 2447445413u));
            let _e236 = lobeOffset;
            let _e237 = absoluteSample_2;
            lobe = (_e236 + (_e237 * 2654435769u));
            let _e240 = lobe;
            let _e244 = azimuth_3;
            let _e248 = radius_3;
            primaryScatter_1 = (vec3<f32>(f32((_e240 >> bitcast<u32>(8u))), f32((_e244 >> bitcast<u32>(8u))), f32((_e248 >> bitcast<u32>(8u)))) * 0.000000059604645f);
            let _e254 = view_11;
            param_238 = _e254;
            let _e256 = dispatch.frame;
            param_239 = _e256.xy;
            let _e258 = pixel_2;
            param_240 = _e258;
            let _e259 = absoluteSample_2;
            param_241 = _e259;
            let _e260 = scramble_1;
            param_242 = _e260;
            let _e261 = PathCameraRay_u0028_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_vu2_u003b_u1_u003b_u1_u003b_vu2_u003b((&param_238), (&param_239), (&param_240), (&param_241), (&param_242));
            ray_6 = _e261;
            let _e262 = ray_6;
            param_243 = _e262;
            let _e265 = dispatch.frame[3u];
            param_244 = _e265;
            let _e268 = dispatch.sampling[2u];
            param_245 = _e268;
            let _e269 = view_11;
            param_246 = _e269;
            let _e270 = pixelSeed_1;
            param_247 = _e270;
            let _e271 = absoluteSample_2;
            param_248 = _e271;
            let _e272 = primaryScatter_1;
            param_249 = _e272;
            let _e273 = rng_4;
            param_250 = _e273;
            let _e274 = IntegrateVulkanPath_u0028_struct_u002d_TraceRay_u002d_vf4_u002d_vf41_u003b_u1_u003b_u1_u003b_struct_u002d_PathView_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u002d_vf4_u005b_3_u005d_u002d_vf4_u005b_5_u005d_u002d_vf4_u002d_vf41_u003b_u1_u003b_u1_u003b_vf3_u003b_u1_u003b((&param_243), (&param_244), (&param_245), (&param_246), (&param_247), (&param_248), (&param_249), (&param_250));
            let _e275 = param_250;
            rng_4 = _e275;
            let _e276 = sum_1;
            sum_1 = (_e276 + _e274);
            continue;
        } else {
            break;
        }
        continuing {
            let _e278 = sampleIndex;
            sampleIndex = (_e278 + bitcast<u32>(1i));
        }
    }
    let _e281 = index_11;
    let _e282 = sum_1;
    unnamed_3.sums[_e281] = _e282;
    return;
}

@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) gl_GlobalInvocationID: vec3<u32>) {
    gl_GlobalInvocationID_1 = gl_GlobalInvocationID;
    main_1();
}
