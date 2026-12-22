/*
 * WebGPU path integration kernel. Keep resource slots synchronized with this backend's tracer.
 * Originally translated by Naga. This source is maintained independently.
 */
/**
 * WGSL forbids infinite constants. Use the same finite sentinel when spawning
 * unbounded rays and evaluating their medium transmittance.
 */
const pathRayLimit: f32 = 3.4028234e38f;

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
    tintInterface: bool,
    front: bool,
    glossScale: vec3<f32>,
    emission: vec4<f32>,
    relief: vec4f,
    tangentWidth: vec4f,
    scattering: u32,
    edge: vec4f,
    dielectric: vec4f,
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

// Imported strength broadens X. Graph widths saturate independently.
fn pathSlopeAxes(alpha: f32, mode: f32) -> vec2f {
    if mode > 0 { return saturate(vec2f(alpha * mode, alpha / mode)); }
    return vec2f(mix(alpha,1.0,mode*mode),alpha);
}

fn pathSampleVisible(s: PathSurface, eye: vec3f, u: vec3f, v: vec3f, sampleDisk: vec2f) -> vec3f {
    let n = s.normal;
    let useFrame = s.tangentWidth.w != 0;
    let x = select(u, s.tangentWidth.xyz, useFrame);
    let y = select(v, cross(n,x), useFrame);
    let axes = pathSlopeAxes(s.roughness*s.roughness, s.tangentWidth.w);
    let localView = vec3f(dot(eye,x), dot(eye,y), dot(eye,n));
    let stretched = normalize(localView * vec3f(axes,1));
    var first = vec3f(1,0,0);
    let radius2 = dot(stretched.xy,stretched.xy);
    if radius2 > 0 {
        first = vec3f(-stretched.y,stretched.x,0) * inverseSqrt(radius2);
    }
    let second = cross(stretched,first);
    let cap = sqrt(max(0.0,1.0-sampleDisk.x*sampleDisk.x));
    let d = vec2f(sampleDisk.x, mix(cap,sampleDisk.y,0.5*(1.0+stretched.z)));
    let p = first*d.x + second*d.y + stretched*sqrt(max(0.0,1.0-dot(d,d)));
    let m = normalize(vec3f(p.xy*axes,max(0.0,p.z)));
    return x*m.x + y*m.y + n*m.z;
}

fn pathElliptic(s: PathSurface, eye: vec3f, ray: vec3f, h: vec3f, nv: f32, nl: f32) -> vec3f {
    let axis = s.tangentWidth.xyz;
    let ortho = cross(s.normal,axis);
    let r = pathSlopeAxes(s.roughness*s.roughness,s.tangentWidth.w);
    let projected = vec2f(dot(h,axis), dot(h,ortho))/r;
    let z = dot(s.normal,h);
    let q = dot(projected,projected)+z*z;
    let density = 1.0/(3.14159265359*r.x*r.y*q*q);
    let a = length(vec3f(r*vec2f(dot(eye,axis),dot(eye,ortho)),nv));
    let b = length(vec3f(r*vec2f(dot(ray,axis),dot(ray,ortho)),nl));
    return vec3f(density,0.5/(a*nl+b*nv),density/(2.0*(nv+a)));
}

/*
 * Opaque records have no volume. Use their two free components for the coating
 * and keep its selection probability in the same distribution as the base.
 */
/**
 * @brief Evaluate conductor reflection without complex arithmetic.
 * @param cosI Microfacet incidence cosine.
 * @param index Real component of the RGB indices.
 * @param loss Extinction coefficients.
 * @return Average of the s and p polarization powers.
 */
fn conductorFresnel(cosI: f32, index: vec3f, loss: vec3f) -> vec3f {
    let cosSq = cosI * cosI;
    let sinSq = 1.0 - cosSq;
    let diff = index * index - loss * loss - sinSq;
    let product = 2.0 * index * loss;
    let magnitude = sqrt(diff * diff + product * product);
    let amplitude = cosI * sqrt(max(2.0 * (magnitude + diff), vec3f(0)));
    let sum = magnitude + cosSq;
    let per = (sum - amplitude) / max(sum + amplitude, vec3f(1e-30));
    let factor = magnitude * cosSq + sinSq * sinSq;
    return per * factor / max(factor + amplitude * sinSq, vec3f(1e-30));
}

fn PathLobeWeights(surface: PathSurface) -> vec3<f32> {
    if (surface.model != 2u) {
        return vec3(1f, 0f, 0f);
    }
    let luminance = vec3(0.2126f, 0.7152f, 0.0722f);
    let diffuse = dot(surface.color * (1f - surface.metalness), luminance);
    let gloss = 2f * dot(mix(surface.specular, surface.color, surface.metalness), luminance);
    let coat = select(0f, 0.15f * surface.absorption.x, surface.transmission == 0f);
    let total = diffuse + gloss + coat;
    if (total > 0f) {
        return vec3(diffuse, gloss, coat) / total;
    }
    return vec3(1f, 0f, 0f);
}

fn PathSampleReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3_(surface_2: ptr<function, PathSurface>, view_1: ptr<function, vec3<f32>>, variates: ptr<function, vec3<f32>>, choseDiffuse: ptr<function, bool>) -> vec3<f32> {
    var selector: f32;
    var azimuth: f32;
    var elevation: f32;
    var disk_1: vec2<f32>;
    var n_1: vec3<f32>;
    var axis: vec3<f32>;
    var tangent_1: vec3<f32>;
    var bitangent_1: vec3<f32>;
    var param_1: PathSurface;
    var param_2: vec3<f32>;
    var param_3: vec3<f32>;
    var param_4: vec3<f32>;
    var param_5: vec2<f32>;

    let _e149 = (*variates)[0u];
    selector = _e149;
    let _e151 = (*variates)[1u];
    azimuth = (6.2831855f * _e151);
    let _e154 = (*variates)[2u];
    elevation = _e154;
    let _e155 = azimuth;
    let _e157 = azimuth;
    let _e160 = elevation;
    disk_1 = (vec2<f32>(cos(_e155), sin(_e157)) * sqrt(_e160));
    let _e164 = (*surface_2).normal;
    if (*surface_2).model == 8u || (*surface_2).model == 9u {
        *choseDiffuse = (*surface_2).model == 8u;
        let center = select(reflect(-(*view_1), _e164), _e164, *choseDiffuse);
        let seed = select(vec3f(1, 0, 0), vec3f(0, 0, 1), abs(center.z) < 0.99);
        let x = normalize(cross(seed, center));
        let height = elevation * (*surface_2).specular.z;
        let radius = sqrt(height * (2.0 - height));
        let direction = center * (1.0 - height) +
                        (x * cos(azimuth) + cross(center, x) * sin(azimuth)) * radius;
        return select(vec3f(0), direction, dot(direction, _e164) > 0 &&
                      dot(direction, (*surface_2).geometric) > 0);
    }
    let through = (*surface_2).model == 5u;
    n_1 = select(_e164, -_e164, through);
    let _e166 = n_1[2u];
    axis = select(vec3<f32>(1f, 0f, 0f), vec3<f32>(0f, 0f, 1f), vec3((abs(_e166) < 0.99f)));
    let _e171 = axis;
    let _e172 = n_1;
    tangent_1 = normalize(cross(_e171, _e172));
    let _e175 = n_1;
    let _e176 = tangent_1;
    bitangent_1 = cross(_e175, _e176);
    let weights = PathLobeWeights(*surface_2);
    *choseDiffuse = selector < weights.x;
    if *choseDiffuse {
        let _e182 = tangent_1;
        let _e184 = disk_1[0u];
        let _e186 = bitangent_1;
        let _e188 = disk_1[1u];
        let _e191 = n_1;
        let _e192 = elevation;
        let direction = _e182 * _e184 + _e186 * _e188 + _e191 * sqrt(1f - _e192);
        if through && dot((*surface_2).geometric, direction) >= 0 { return vec3f(0); }
        return direction;
    }
    let _e197 = (*view_1);
    let _e199 = (*surface_2);
    param_1 = _e199;
    if (weights.z > 0f && selector >= weights.x + weights.y) {
        param_1.roughness = (*surface_2).absorption.y;
        param_1.tangentWidth.w = 0;
    }
    let _e200 = (*view_1);
    param_2 = _e200;
    let _e201 = tangent_1;
    param_3 = _e201;
    let _e202 = bitangent_1;
    param_4 = _e202;
    let _e203 = disk_1;
    param_5 = _e203;
    let _e204 = pathSampleVisible(param_1, param_2, param_3, param_4, param_5);
    return reflect(-(_e197), _e204);
}

fn PathFresnelf1f1b1_(cosine: ptr<function, f32>, eta: ptr<function, f32>, thinWalled: ptr<function, bool>) -> f32 {
    var sin2_: f32;
    var transmitted: f32;
    var s: f32;
    var p: f32;
    var value: f32;
    var local_2: f32;

    let _e140 = (*cosine);
    (*cosine) = clamp(_e140, 0f, 1f);
    let _e142 = (*cosine);
    let _e143 = (*cosine);
    let _e146 = (*eta);
    let _e147 = (*eta);
    sin2_ = ((1f - (_e142 * _e143)) / (_e146 * _e147));
    let _e150 = sin2_;
    if (_e150 >= 1f) {
        return 1f;
    }
    let _e152 = sin2_;
    transmitted = sqrt((1f - _e152));
    let _e155 = (*cosine);
    let _e156 = (*eta);
    let _e157 = transmitted;
    let _e160 = (*cosine);
    let _e161 = (*eta);
    let _e162 = transmitted;
    s = ((_e155 - (_e156 * _e157)) / (_e160 + (_e161 * _e162)));
    let _e166 = (*eta);
    let _e167 = (*cosine);
    let _e169 = transmitted;
    let _e171 = (*eta);
    let _e172 = (*cosine);
    let _e174 = transmitted;
    p = (((_e166 * _e167) - _e169) / ((_e171 * _e172) + _e174));
    let _e177 = s;
    let _e178 = s;
    let _e180 = p;
    let _e181 = p;
    value = (0.5f * ((_e177 * _e178) + (_e180 * _e181)));
    let _e185 = (*thinWalled);
    if _e185 {
        let _e186 = value;
        let _e188 = value;
        local_2 = ((2f * _e186) / (1f + _e188));
    } else {
        let _e191 = value;
        local_2 = _e191;
    }
    let _e192 = local_2;
    return _e192;
}

/*
 * Sample the incident projected Gaussian with two positive proposals. The
 * conditional coordinate of the second proposal is a Rayleigh variate.
 */
fn pathBeckmannVisible(n: vec3f, v: vec3f, alpha: f32, sample3: vec3f) -> vec3f {
    let c = clamp(dot(n,v),0.0,1.0);
    let lateral = v-c*n;
    let radius = length(lateral);
    var axis = select(vec3f(1,0,0),vec3f(0,0,1),abs(n.z)<0.99);
    if radius > 1e-6 {
        axis = lateral / radius;
    } else {
        axis = normalize(cross(axis,n));
    }
    let scale = alpha*radius;
    let mass = c + scale*0.28209479177;
    var u = sample3;
    var rng = u32(u.y*16777216.0) ^ (u32(u.z*16777216.0)<<8u);
    for (var i = 0; i < 16; i++) {
        let proposal = u.x * mass;
        let phi = 6.28318530718*u.y;
        let r = sqrt(-log(max(1.0-u.z,1e-8)));
        var x = r * cos(phi);
        if proposal >= c && mass > c {
            x = sqrt(-log(max((proposal-c)/(mass-c),1e-8)));
        } else if proposal > c + scale*x {
            u.x = PathRandomu1_(&rng);
            u.y = PathRandomu1_(&rng);
            u.z = PathRandomu1_(&rng);
            continue;
        }
        return normalize(n + alpha*(x*axis + r*sin(phi)*cross(n,axis)));
    }
    return vec3f(0);
}

fn pathRefractionLambda(mu: f32, variance: f32, gaussian: bool) -> f32 {
    let q = variance*max(1.0/(mu*mu)-1.0,0.0);
    if !gaussian { return 0.5*(sqrt(1.0+q)-1.0); }
    if q < 0.39 { return 0.0; }
    let t = inverseSqrt(q);
    return (1.0+t*(0.396*t-1.259))/(t*(3.535+2.181*t));
}

fn PathRoughDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(surface_3: ptr<function, PathSurface>) -> bool {
    var phi_2880_: bool;

    let _e133 = (*surface_3).ior;
    if (*surface_3).model >= 6u {
        let a = (*surface_3).roughness * (*surface_3).roughness;
        let ratio = select(1.0/_e133, _e133, (*surface_3).front);
        return abs(ratio-1.0) >= 1e-4 && a*a > 2e-10;
    }
    let _e134 = (_e133 > 1f);
    phi_2880_ = _e134;
    if _e134 {
        let _e136 = (*surface_3).roughness;
        phi_2880_ = _e136 > 0.015f || (*surface_3).tangentWidth.w != 0;
    }
    let _e139 = phi_2880_;
    return _e139;
}

fn PathDielectricTintstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(surface_4: ptr<function, PathSurface>) -> vec3<f32> {
    var local_3: vec3<f32>;

    let _e134 = (*surface_4).thinWalled || (*surface_4).tintInterface;
    if _e134 {
        let _e136 = (*surface_4).color;
        local_3 = _e136;
    } else {
        let _e138 = (*surface_4).color;
        local_3 = sqrt(_e138);
    }
    let _e140 = local_3;
    return _e140;
}

fn PathRelativeIorstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_(surface_5: ptr<function, PathSurface>) -> f32 {
    var local_4: f32;

    let _e134 = (*surface_5).front;
    let _e136 = (*surface_5).thinWalled;
    if (_e134 || _e136) {
        let _e139 = (*surface_5).ior;
        local_4 = _e139;
    } else {
        let _e141 = (*surface_5).ior;
        local_4 = (1f / _e141);
    }
    let _e143 = local_4;
    return _e143;
}

fn PathSampleDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3_(surface_6: ptr<function, PathSurface>, view_2: ptr<function, vec3<f32>>, variates_1: ptr<function, vec3<f32>>) -> PathScatter {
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
    var phi_3401_: bool;

    let _e164 = (*variates_1)[0u];
    selector_1 = _e164;
    let _e166 = (*variates_1)[1u];
    azimuth_1 = (6.2831855f * _e166);
    let _e169 = (*variates_1)[2u];
    elevation_1 = _e169;
    let _e170 = (*surface_6);
    param_6 = _e170;
    let _e171 = PathRelativeIorstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_((&param_6));
    eta_1 = _e171;
    let _e172 = eta_1;
    if _e172 == 1f || ((*surface_6).model >= 6u && abs(_e172-1.0)<1e-4) {
        let _e174 = (*view_2);
        let _e176 = (*surface_6);
        param_7 = _e176;
        let _e177 = PathDielectricTintstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_((&param_7));
        return PathScatter(-(_e174), _e177, true);
    }
    let _e179 = (*surface_6);
    param_8 = _e179;
    let _e180 = PathRoughDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_((&param_8));
    rough = _e180;
    let _e182 = (*surface_6).normal;
    normal = _e182;
    let _e183 = normal;
    halfVector = _e183;
    let _e184 = rough;
    if rough && (*surface_6).model == 7u {
        let width = (*surface_6).roughness;
        halfVector = pathBeckmannVisible(normal,*view_2,width*width,*variates_1);
    } else if _e184 {
        let _e186 = normal[2u];
        axis_1 = select(vec3<f32>(1f, 0f, 0f), vec3<f32>(0f, 0f, 1f), vec3((abs(_e186) < 0.99f)));
        let _e191 = axis_1;
        let _e192 = normal;
        tangent_2 = normalize(cross(_e191, _e192));
        let _e195 = normal;
        let _e196 = tangent_2;
        let _e198 = azimuth_1;
        let _e200 = azimuth_1;
        let _e203 = elevation_1;
        let _e206 = (*surface_6);
        param_9 = _e206;
        let _e207 = (*view_2);
        param_10 = _e207;
        let _e208 = tangent_2;
        param_11 = _e208;
        param_12 = cross(_e195, _e196);
        param_13 = (vec2<f32>(cos(_e198), sin(_e200)) * sqrt(_e203));
        let _e209 = pathSampleVisible(param_9, param_10, param_11, param_12, param_13);
        halfVector = _e209;
    }
    let _e210 = (*view_2);
    let _e211 = halfVector;
    cosine_1 = dot(_e210, _e211);
    let _e213 = cosine_1;
    if !((_e213 > 0f)) {
        return PathScatter(vec3<f32>(0f, 0f, 0f), vec3<f32>(0f, 0f, 0f), false);
    }
    if (*surface_6).model >= 6u {
        let ray = refract(-(*view_2), halfVector, 1.0/eta_1);
        if dot(normal,ray) >= 0 || dot((*surface_6).geometric,ray) >= 0 {
            return PathScatter(vec3f(0),vec3f(0),false);
        }
        return PathScatter(ray,(*surface_6).color,!rough);
    }
    let _e216 = selector_1;
    let _e217 = cosine_1;
    param_14 = _e217;
    let _e218 = eta_1;
    param_15 = _e218;
    let _e220 = (*surface_6).thinWalled;
    param_16 = _e220;
    let _e221 = PathFresnelf1f1b1_((&param_14), (&param_15), (&param_16));
    reflected = (_e216 < _e221);
    let _e223 = (*view_2);
    let _e225 = halfVector;
    outgoing = reflect(-(_e223), _e225);
    let _e227 = reflected;
    if !(_e227) {
        let _e230 = (*surface_6).thinWalled;
        if _e230 {
            let _e231 = outgoing;
            let _e232 = normal;
            local_5 = reflect(_e231, _e232);
        } else {
            let _e234 = (*view_2);
            let _e236 = halfVector;
            let _e237 = eta_1;
            local_5 = refract(-(_e234), _e236, (1f / _e237));
        }
        let _e240 = local_5;
        outgoing = _e240;
    }
    let _e241 = reflected;
    sign = select(-1f, 1f, _e241);
    let _e243 = sign;
    let _e244 = normal;
    let _e245 = outgoing;
    let _e248 = ((_e243 * dot(_e244, _e245)) > 0f);
    phi_3401_ = _e248;
    if _e248 {
        let _e249 = sign;
        let _e251 = (*surface_6).geometric;
        let _e252 = outgoing;
        phi_3401_ = ((_e249 * dot(_e251, _e252)) > 0f);
    }
    let _e257 = phi_3401_;
    if !(_e257) {
        return PathScatter(vec3<f32>(0f, 0f, 0f), vec3<f32>(0f, 0f, 0f), false);
    }
    let _e260 = (*surface_6).thinWalled;
    let _e261 = eta_1;
    let glass = ((*surface_6).scattering & 3u) == 3u;
    ratio = select(_e261, 1f, _e260 || glass);
    let _e263 = reflected;
    if _e263 {
        local_6 = select(vec3(1f), (*surface_6).color, (*surface_6).tintInterface);
    } else {
        let _e264 = (*surface_6);
        param_17 = _e264;
        let _e265 = PathDielectricTintstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_((&param_17));
        let _e266 = ratio;
        let _e267 = ratio;
        local_6 = (_e265 / vec3((_e266 * _e267)));
    }
    let _e271 = local_6;
    weight = _e271;
    let _e272 = outgoing;
    let _e273 = weight;
    let _e274 = rough;
    return PathScatter(_e272, _e273 * select(vec3f(1), (*surface_6).glossScale, glass), !(_e274));
}

fn PathLoadCdfu1_(index: ptr<function, u32>) -> f32 {
    let _e134 = unnamed_2.sceneWords[5i];
    let _e135 = (*index);
    let _e139 = unnamed_2.sceneWords[(_e134 + _e135)];
    return bitcast<f32>(_e139);
}

fn PathPermuteu1_(value_1: ptr<function, u32>) -> u32 {
    var mixed: u32;

    let _e133 = (*value_1);
    let _e134 = (*value_1);
    let _e140 = (*value_1);
    mixed = (((_e133 >> bitcast<u32>(((_e134 >> bitcast<u32>(28u)) + 4u))) ^ _e140) * 277803737u);
    let _e143 = mixed;
    let _e146 = mixed;
    return ((_e143 >> bitcast<u32>(22u)) ^ _e146);
}

fn PathRandomu1_(state: ptr<function, u32>) -> f32 {
    var param_18: u32;

    let _e133 = (*state);
    (*state) = ((_e133 * 747796405u) + 2891336453u);
    let _e136 = (*state);
    param_18 = _e136;
    let _e137 = PathPermuteu1_((&param_18));
    return (f32((_e137 >> bitcast<u32>(8u))) * 0.000000059604645f);
}

fn PathSampleEnvironmentu1b1_(rng: ptr<function, u32>, uniformEnvironment: ptr<function, bool>) -> vec3<f32> {
    var param_19: u32;
    var phi: f32;
    var param_20: u32;
    var y: f32;
    var param_21: u32;
    var radius: f32;
    var total: f32;
    var param_22: u32;
    var selector_2: f32;
    var param_23: u32;
    var first_1: u32;
    var last: u32;
    var mid: u32;
    var param_24: u32;
    var phi_1: f32;
    var param_25: u32;
    var y_1: f32;
    var param_26: u32;
    var radius_1: f32;

    let _e152 = (*uniformEnvironment);
    if _e152 {
        let _e153 = (*rng);
        param_19 = _e153;
        let _e154 = PathRandomu1_((&param_19));
        let _e155 = param_19;
        (*rng) = _e155;
        let _e156 = (*rng);
        param_20 = _e156;
        let _e157 = PathRandomu1_((&param_20));
        let _e158 = param_20;
        (*rng) = _e158;
        phi = (6.2831855f * _e157);
        let _e160 = (*rng);
        param_21 = _e160;
        let _e161 = PathRandomu1_((&param_21));
        let _e162 = param_21;
        (*rng) = _e162;
        y = ((2f * _e161) - 1f);
        let _e165 = y;
        let _e166 = y;
        radius = sqrt(max(0f, (1f - (_e165 * _e166))));
        let _e171 = radius;
        let _e172 = phi;
        let _e175 = y;
        let _e176 = radius;
        let _e177 = phi;
        return vec3<f32>((_e171 * cos(_e172)), _e175, (_e176 * sin(_e177)));
    }
    param_22 = 32767u;
    let _e181 = PathLoadCdfu1_((&param_22));
    total = _e181;
    let _e182 = (*rng);
    param_23 = _e182;
    let _e183 = PathRandomu1_((&param_23));
    let _e184 = param_23;
    (*rng) = _e184;
    let _e185 = total;
    let _e187 = total;
    selector_2 = min((_e183 * _e185), bitcast<f32>((bitcast<u32>(_e187) - 1u)));
    first_1 = 0u;
    last = 32768u;
    loop {
        let _e192 = first_1;
        let _e193 = last;
        if (_e192 < _e193) {
            let _e195 = first_1;
            let _e196 = last;
            let _e197 = first_1;
            mid = (_e195 + ((_e196 - _e197) / 2u));
            let _e201 = mid;
            param_24 = _e201;
            let _e202 = PathLoadCdfu1_((&param_24));
            let _e203 = selector_2;
            if (_e202 <= _e203) {
                let _e205 = mid;
                first_1 = (_e205 + 1u);
            } else {
                let _e207 = mid;
                last = _e207;
            }
            continue;
        } else {
            break;
        }
    }
    let _e208 = first_1;
    let _e211 = (*rng);
    param_25 = _e211;
    let _e212 = PathRandomu1_((&param_25));
    let _e213 = param_25;
    (*rng) = _e213;
    phi_1 = ((f32((_e208 % 256u)) + _e212) * 0.024543693f);
    let _e216 = first_1;
    let _e219 = (*rng);
    param_26 = _e219;
    let _e220 = PathRandomu1_((&param_26));
    let _e221 = param_26;
    (*rng) = _e221;
    y_1 = (((2f * (f32((_e216 / 256u)) + _e220)) / 128f) - 1f);
    let _e226 = y_1;
    let _e227 = y_1;
    radius_1 = sqrt(max(0f, (1f - (_e226 * _e227))));
    let _e232 = radius_1;
    let _e233 = phi_1;
    let _e236 = y_1;
    let _e237 = radius_1;
    let _e238 = phi_1;
    return vec3<f32>((_e232 * cos(_e233)), _e236, (_e237 * sin(_e238)));
}

fn PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_(surface_7: ptr<function, PathSurface>, direction: ptr<function, vec3<f32>>, limit: ptr<function, f32>) -> TraceRay {
    var magnitudes: vec3<f32>;
    var bias: f32;
    var sign_1: f32;

    let _e138 = (*surface_7).position;
    magnitudes = abs(_e138);
    let _e141 = magnitudes[0u];
    let _e143 = magnitudes[1u];
    let _e145 = magnitudes[2u];
    bias = max(0.000001f, (max(_e141, max(_e143, _e145)) * 0.00000071525574f));
    let _e151 = (*surface_7).geometric;
    let _e152 = (*direction);
    sign_1 = select(1f, -1f, (dot(_e151, _e152) < 0f));
    let _e157 = (*surface_7).position;
    let _e158 = sign_1;
    let _e159 = bias;
    let _e162 = (*surface_7).geometric;
    let _e164 = (_e157 + (_e162 * (_e158 * _e159)));
    let _e169 = (*direction);
    let _e170 = (*limit);
    let _e171 = bias;
    return TraceRay(vec4<f32>(_e164.x, _e164.y, _e164.z, 0f), vec4<f32>(_e169.x, _e169.y, _e169.z, (_e170 - _e171)));
}

fn PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_(surface_8: ptr<function, PathSurface>, direction_1: ptr<function, vec3<f32>>) -> bool {
    var phi_3467_: bool;
    var phi_3473_: bool;
    var phi_3481_: bool;

    let _e135 = dispatch.sampling[3u];
    let _e137 = ((_e135 & 2u) != 0u);
    phi_3467_ = _e137;
    if _e137 {
        let _e139 = (*surface_8).transmission;
        phi_3467_ = (_e139 > 0f);
    }
    let _e142 = phi_3467_;
    phi_3473_ = _e142;
    if _e142 {
        let _e144 = (*surface_8).thinWalled;
        phi_3473_ = !(_e144);
    }
    let _e147 = phi_3473_;
    phi_3481_ = _e147;
    if _e147 {
        let _e149 = (*surface_8).geometric;
        let _e150 = (*direction_1);
        phi_3481_ = (dot(_e149, _e150) < 0f);
    }
    let _e154 = phi_3481_;
    return _e154;
}

fn PathGgxf1f1f1vf3vf3_(roughness: ptr<function, f32>, nv: ptr<function, f32>, nl: ptr<function, f32>, normal_1: ptr<function, vec3<f32>>, halfVector_1: ptr<function, vec3<f32>>) -> vec3<f32> {
    var alpha_1: f32;
    var alpha2_: f32;
    var tangent_3: vec3<f32>;
    var denominator: f32;
    var distribution: f32;
    var viewMask: f32;
    var lightMask: f32;
    var visibility: f32;

    let _e144 = (*roughness);
    let _e145 = (*roughness);
    alpha_1 = (_e144 * _e145);
    let _e147 = alpha_1;
    let _e148 = alpha_1;
    alpha2_ = (_e147 * _e148);
    let _e150 = (*normal_1);
    let _e151 = (*halfVector_1);
    tangent_3 = cross(_e150, _e151);
    let _e153 = alpha2_;
    let _e154 = alpha2_;
    let _e156 = tangent_3;
    let _e157 = tangent_3;
    denominator = (_e153 + ((1f - _e154) * dot(_e156, _e157)));
    let _e161 = alpha2_;
    let _e162 = denominator;
    let _e164 = denominator;
    distribution = (_e161 / ((3.1415927f * _e162) * _e164));
    let _e167 = (*nv);
    let _e168 = (*nv);
    let _e170 = alpha2_;
    let _e173 = alpha2_;
    viewMask = sqrt((((_e167 * _e168) * (1f - _e170)) + _e173));
    let _e176 = (*nl);
    let _e177 = (*nl);
    let _e179 = alpha2_;
    let _e182 = alpha2_;
    lightMask = sqrt((((_e176 * _e177) * (1f - _e179)) + _e182));
    let _e185 = (*nl);
    let _e186 = viewMask;
    let _e188 = (*nv);
    let _e189 = lightMask;
    visibility = (0.5f / ((_e185 * _e186) + (_e188 * _e189)));
    let _e193 = distribution;
    let _e194 = visibility;
    let _e195 = distribution;
    let _e196 = (*nv);
    let _e197 = viewMask;
    return vec3<f32>(_e193, _e194, (_e195 / (2f * (_e196 + _e197))));
}

fn PathEvaluateDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_(surface_9: ptr<function, PathSurface>, view_3: ptr<function, vec3<f32>>, outgoing_1: ptr<function, vec3<f32>>, pdf: ptr<function, f32>) -> vec3<f32> {
    var normal_2: vec3<f32>;
    var nv_1: f32;
    var nl_1: f32;
    var eta_2: f32;
    var param_27: PathSurface;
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
    var param_28: f32;
    var param_29: f32;
    var param_30: f32;
    var param_31: vec3<f32>;
    var param_32: vec3<f32>;
    var fresnel: f32;
    var param_33: f32;
    var param_34: f32;
    var param_35: bool;
    var response: f32;
    var conversion: f32;
    var radianceScale: f32;
    var denominator_1: f32;
    var param_36: PathSurface;
    var phi_2987_: bool;
    var phi_3017_: bool;
    var phi_3087_: bool;

    (*pdf) = 0f;
    let _e169 = (*surface_9).normal;
    normal_2 = _e169;
    let _e170 = normal_2;
    let _e171 = (*view_3);
    nv_1 = dot(_e170, _e171);
    let _e173 = normal_2;
    let _e174 = (*outgoing_1);
    nl_1 = dot(_e173, _e174);
    let _e176 = nv_1;
    let _e177 = (_e176 <= 0f);
    phi_2987_ = _e177;
    if !(_e177) {
        let _e179 = nl_1;
        let _e181 = (*surface_9).geometric;
        let _e182 = (*outgoing_1);
        phi_2987_ = select(_e179 * dot(_e181, _e182) <= 0f, nl_1 >= 0f, (*surface_9).model >= 6u);
    }
    let _e187 = phi_2987_;
    if _e187 {
        return vec3<f32>(0f, 0f, 0f);
    }
    let _e188 = (*surface_9);
    param_27 = _e188;
    let _e189 = PathRelativeIorstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_((&param_27));
    eta_2 = _e189;
    let _e190 = nl_1;
    reflected_1 = (_e190 > 0f);
    let _e192 = reflected_1;
    if _e192 {
        let _e193 = (*outgoing_1);
        local_7 = _e193;
    } else {
        let _e194 = (*outgoing_1);
        let _e195 = normal_2;
        local_7 = reflect(_e194, _e195);
    }
    let _e197 = local_7;
    visible = _e197;
    let _e198 = reflected_1;
    let _e199 = !(_e198);
    phi_3017_ = _e199;
    if _e199 {
        let _e201 = (*surface_9).thinWalled;
        phi_3017_ = !(_e201);
    }
    let _e204 = phi_3017_;
    refracted = _e204;
    let _e205 = refracted;
    if _e205 {
        let _e206 = (*view_3);
        let _e207 = eta_2;
        let _e208 = (*outgoing_1);
        local_8 = (_e206 + (_e208 * _e207));
    } else {
        let _e211 = (*view_3);
        let _e212 = visible;
        local_8 = (_e211 + _e212);
    }
    let _e214 = local_8;
    sum = _e214;
    let _e215 = sum;
    let _e216 = sum;
    norm2_ = dot(_e215, _e216);
    let _e218 = norm2_;
    if !((_e218 > 0f)) {
        return vec3<f32>(0f, 0f, 0f);
    }
    let _e221 = sum;
    let _e222 = normal_2;
    if (dot(_e221, _e222) < 0f) {
        let _e225 = sum;
        local_9 = -(_e225);
    } else {
        let _e227 = sum;
        local_9 = _e227;
    }
    let _e228 = local_9;
    let _e229 = norm2_;
    halfVector_2 = (_e228 / vec3(sqrt(_e229)));
    let _e233 = (*view_3);
    let _e234 = halfVector_2;
    vh = dot(_e233, _e234);
    let _e236 = refracted;
    let _e237 = (*outgoing_1);
    let _e238 = visible;
    let _e241 = halfVector_2;
    lh = dot(select(_e238, _e237, vec3(_e236)), _e241);
    let _e243 = vh;
    let _e244 = (_e243 <= 0f);
    phi_3087_ = _e244;
    if !(_e244) {
        let _e246 = refracted;
        if _e246 {
            let _e247 = lh;
            local_10 = (_e247 >= 0f);
        } else {
            let _e249 = lh;
            local_10 = (_e249 <= 0f);
        }
        let _e251 = local_10;
        phi_3087_ = _e251;
    }
    let _e253 = phi_3087_;
    if _e253 && (*surface_9).model < 6u {
        return vec3<f32>(0f, 0f, 0f);
    }
    if (*surface_9).model >= 6u {
        if nl_1 >= 0 || 1.0-vh*vh >= eta_2*eta_2 { return vec3f(0); }
        let gaussian = (*surface_9).model == 7u;
        let a = (*surface_9).roughness*(*surface_9).roughness;
        let a2 = a*a;
        let radial = cross(normal_2,halfVector_2);
        let s = dot(radial,radial);
        let c = max(1.0-s,1e-12);
        let w = a2+(1.0-a2)*s;
        var density = a2/(3.14159265359*w*w);
        if gaussian { density = exp(-s/(a2*c))/(3.14159265359*a2*c*c); }
        let projected = density * (abs(vh * lh) * eta_2 * eta_2 / norm2_) / nv_1;
        let incidence = 1.0+pathRefractionLambda(nv_1,a2,gaussian);
        *pdf = projected/incidence;
        return (*surface_9).color*(projected/(incidence+pathRefractionLambda(-nl_1,a2,gaussian)));
    }
    let _e254 = nl_1;
    cosine_2 = abs(_e254);
    let _e257 = (*surface_9).roughness;
    param_28 = _e257;
    let _e258 = nv_1;
    param_29 = _e258;
    let _e259 = cosine_2;
    param_30 = _e259;
    let _e260 = normal_2;
    param_31 = _e260;
    let _e261 = halfVector_2;
    param_32 = _e261;
    if (*surface_9).tangentWidth.w != 0 {
        terms = pathElliptic(*surface_9,*view_3,visible,halfVector_2,nv_1,cosine_2);
    } else {
        terms = PathGgxf1f1f1vf3vf3_(&param_28,&param_29,&param_30,&param_31,&param_32);
    }
    let _e263 = vh;
    param_33 = _e263;
    let _e264 = eta_2;
    param_34 = _e264;
    let _e266 = (*surface_9).thinWalled;
    param_35 = _e266;
    let _e267 = PathFresnelf1f1b1_((&param_33), (&param_34), (&param_35));
    fresnel = _e267;
    let _e269 = terms[0u];
    let _e271 = terms[1u];
    let _e273 = cosine_2;
    response = ((_e269 * _e271) * _e273);
    let glass = ((*surface_9).scattering & 3u) == 3u;
    let gain = select(vec3f(1), (*surface_9).glossScale, glass);
    let _e275 = reflected_1;
    if _e275 {
        let _e276 = fresnel;
        let _e278 = terms[2u];
        (*pdf) = (_e276 * _e278);
        let _e280 = fresnel;
        let _e281 = response;
        return gain * select(vec3(1f), (*surface_9).color, (*surface_9).tintInterface) * (_e280 * _e281);
    }
    let _e284 = fresnel;
    if (_e284 == 1f) {
        return vec3<f32>(0f, 0f, 0f);
    }
    conversion = 1f;
    radianceScale = 1f;
    let _e286 = refracted;
    if _e286 {
        let _e287 = lh;
        let _e288 = vh;
        let _e289 = eta_2;
        denominator_1 = (_e287 + (_e288 / _e289));
        let _e292 = vh;
        let _e294 = lh;
        let _e296 = denominator_1;
        let _e297 = denominator_1;
        conversion = ((4f * _e292) * (-(_e294) / max((_e296 * _e297), 0.00000000000000000001f)));
        let _e302 = eta_2;
        let _e303 = eta_2;
        radianceScale = select(1f / (_e302 * _e303), 1f, glass);
    }
    let _e306 = fresnel;
    let _e309 = terms[2u];
    let _e311 = conversion;
    (*pdf) = (((1f - _e306) * _e309) * _e311);
    let _e313 = fresnel;
    let _e315 = (*surface_9);
    param_36 = _e315;
    let _e316 = PathDielectricTintstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_((&param_36));
    let _e318 = response;
    let _e319 = conversion;
    let _e321 = radianceScale;
    return gain * ((_e316 * (1f - _e313)) * ((_e318 * _e319) * _e321));
}

/**
 * @brief Evaluate the projected angular integral for energy-preserving diffuse reflection.
 * @param cosine Incident or outgoing cosine.
 * @return Projected tangent integral for the Fujii diffuse model.
 */
fn pathDiffuseIntegral(cosine: f32) -> f32 {
    let c = saturate(cosine);
    if c < 1e-6 {
        return 0.9041296601 - c;
    }
    let s = sqrt((1 - c) * (1 + c));
    return s * (acos(c) - s * c + (2.0 / 3.0) * ((1 - s * s * s) / c - 1));
}

/**
 * @brief Combine single and multiple scattering before applying the cosine density.
 * @param surface Packed surface. Opaque materials store roughness in absorption.z.
 * @param nv Positive view cosine.
 * @param nl Positive light cosine.
 * @param cosine Dot product of outgoing and incoming directions.
 * @return Linear reflected color including energy compensation.
 */
fn pathDiffuseResponse(surface: PathSurface, nv: f32, nl: f32, cosine: f32) -> vec3f {
    let rough = surface.absorption.z;
    if surface.transmission > 0 || rough <= 1e-7 {
        return surface.color;
    }
    let pi = 3.14159265359;
    let scale = 1 / (1 + (0.5 - 2 / (3 * pi)) * rough);
    let average = scale * (1 + (2.0 / 3.0 - 28 / (15 * pi)) * rough);
    let color = saturate(surface.color);
    let tangent = cosine - nv * nl;
    let alignment = select(tangent, tangent / max(1e-7, max(nl, nv)), tangent > 0);
    let lossV = max(1e-7, 1 - scale * (1 + rough * pathDiffuseIntegral(nv) / pi));
    let lossL = max(1e-7, 1 - scale * (1 + rough * pathDiffuseIntegral(nl) / pi));
    let trapped = color * color * color * average / max(vec3f(1e-7), 1 - color * (1 - average));
    return color * scale * (1 + rough * alignment) + trapped * lossL * (lossV / max(1e-7, 1 - average));
}

fn PathEvaluateReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_(surface_10: ptr<function, PathSurface>, view_4: ptr<function, vec3<f32>>, light: ptr<function, vec3<f32>>, pdf_1: ptr<function, f32>) -> vec3<f32> {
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
    var param_37: f32;
    var param_38: f32;
    var param_39: f32;
    var param_40: vec3<f32>;
    var param_41: vec3<f32>;
    var grazingView: f32;
    var grazingView2_: f32;
    var phi_2520_: bool;

    (*pdf_1) = 0f;
    let _e156 = (*surface_10).normal;
    let _e157 = (*view_4);
    nv_2 = dot(_e156, _e157);
    let _e160 = (*surface_10).normal;
    let _e161 = (*light);
    nl_2 = dot(_e160, _e161);
    let _e163 = nv_2;
    let _e165 = nl_2;
    let _e167 = ((_e163 <= 0f) || (_e165 <= 0f));
    phi_2520_ = _e167;
    if !(_e167) {
        let _e170 = (*surface_10).geometric;
        let _e171 = (*light);
        phi_2520_ = (dot(_e170, _e171) <= 0f);
    }
    let _e175 = phi_2520_;
    if _e175 {
        return vec3<f32>(0f, 0f, 0f);
    }
    let _e176 = nl_2;
    diffusePdf = (_e176 / 3.1415927f);
    let bump = (*surface_10).relief;
    var visibility = 1.0;
    if bump.w >= 0.0 {
        let c = dot(bump.xyz, *light);
        visibility = 0.0;
        if c > 1e-6 {
            visibility = 2.0 * c / (c + sqrt(mix(c*c, 1.0, bump.w)));
        }
    }
    let diffuseColor = pathDiffuseResponse(*surface_10, nv_2, nl_2, dot(*view_4, *light));
    let _e179 = (*surface_10).model;
    if (_e179 != 2u) {
        let _e181 = diffusePdf;
        (*pdf_1) = _e181;
        return diffuseColor * (diffusePdf * visibility);
    }
    let _e186 = (*view_4);
    let _e187 = (*light);
    halfVector_3 = normalize((_e186 + _e187));
    let _e190 = (*view_4);
    let _e191 = halfVector_3;
    vh_1 = clamp(dot(_e190, _e191), 0f, 1f);
    let _e194 = vh_1;
    grazing = (1f - _e194);
    let _e196 = grazing;
    let _e197 = grazing;
    grazing2_ = (_e196 * _e197);
    let _e200 = (*surface_10).specular;
    let _e202 = (*surface_10).color;
    let _e204 = (*surface_10).metalness;
    f0_ = mix(_e200, _e202, vec3(_e204));
    let _e207 = f0_;
    let _e208 = f0_;
    let _e211 = grazing2_;
    let _e212 = grazing2_;
    let _e214 = grazing;
    fresnel_1 = (_e207 + ((vec3(1f) - _e208) * ((_e211 * _e212) * _e214)));
    let _e219 = (*surface_10).roughness;
    param_37 = _e219;
    let _e220 = nv_2;
    param_38 = _e220;
    let _e221 = nl_2;
    param_39 = _e221;
    let _e223 = (*surface_10).normal;
    param_40 = _e223;
    let _e224 = halfVector_3;
    param_41 = _e224;
    if (*surface_10).tangentWidth.w != 0 {
        terms_1 = pathElliptic(*surface_10,*view_4,*light,halfVector_3,nv_2,nl_2);
    } else {
        terms_1 = PathGgxf1f1f1vf3vf3_(&param_37,&param_38,&param_39,&param_40,&param_41);
    }
    let weights = PathLobeWeights(*surface_10);
    (*pdf_1) = weights.x * diffusePdf + weights.y * terms_1.z;
    let _e237 = nv_2;
    let _e241 = (*surface_10).roughness;
    let _e243 = (*surface_10).roughness;
    grazingView = ((1f - min(_e237, 1f)) * (1f - (_e241 * _e243)));
    let _e247 = grazingView;
    let _e248 = grazingView;
    grazingView2_ = (_e247 * _e248);
    let s = *surface_10;
    var layer = (vec3f(1) - s.specular) * (1.0 - grazingView2_ * grazingView2_ * grazingView);
    var gloss = s.glossScale * fresnel_1;
    let kind = s.scattering & 3u;
    if kind == 1u {
        gloss = s.glossScale * s.color;
    } else if (s.scattering >> 3u) == 65535u {
        gloss = conductorFresnel(vh_1, s.specular, s.edge.xyz) * s.glossScale;
    } else if kind == 2u {
        let w = grazing2_ * grazing2_ * grazing;
        let metal = mix(s.color, vec3f(1), w) - s.edge.xyz * (vh_1 * grazing * w);
        var spec = vec3f(0);
        var eta = s.edge.w;
        if eta > 1.0 {
            var thin = false;
            var cosine = vh_1;
            let a = (eta-1.0)/(eta+1.0);
            let f = PathFresnelf1f1b1_(&cosine, &eta, &thin);
            spec = mix(s.specular, vec3f(1), saturate((f-a*a)/(1.0-a*a))) * s.dielectric.xyz;
        }
        gloss = mix(spec, s.glossScale * metal, s.metalness);
        layer = vec3f(s.dielectric.w);
    }
    let base = (1.0 - s.metalness) * diffuseColor * layer * visibility / 3.1415927f;
    var response = (base + gloss * terms_1.x * terms_1.y) * nl_2;
    if (weights.z > 0f) {
        param_37 = (*surface_10).absorption.y;
        let coat = PathGgxf1f1f1vf3vf3_(&param_37, &param_38, &param_39, &param_40, &param_41);
        let strength = (*surface_10).absorption.x * (0.04f + 0.96f * grazing2_ * grazing2_ * grazing);
        (*pdf_1) += weights.z * coat.z;
        response = response * (1f - strength) + vec3(strength * coat.x * coat.y * nl_2);
    }
    return response;
}

fn pathEvaluateSingle(surface_11: ptr<function, PathSurface>, view_5: ptr<function, vec3<f32>>, outgoing_2: ptr<function, vec3<f32>>, pdf_2: ptr<function, f32>) -> vec3<f32> {
    var param_43: PathSurface;
    var param_44: vec3<f32>;
    var param_45: vec3<f32>;
    var param_46: f32;
    var response_1: vec3<f32>;
    var param_47: PathSurface;
    var param_48: vec3<f32>;
    var param_49: vec3<f32>;
    var param_50: f32;
    var param_51: PathSurface;
    var dielectricPdf: f32;
    var param_52: PathSurface;
    var param_53: vec3<f32>;
    var param_54: vec3<f32>;
    var param_55: f32;
    var phi_3200_: bool;

    if (*surface_11).model == 8u || (*surface_11).model == 9u {
        *pdf_2 = 0;
        let n = (*surface_11).normal;
        if dot(n, *view_5) <= 0 || dot(n, *outgoing_2) <= 0 ||
           dot((*surface_11).geometric, *outgoing_2) <= 0 { return vec3f(0); }
        let cone = (*surface_11).specular;
        let center = select(reflect(-(*view_5), n), n, (*surface_11).model == 8u);
        let angle = acos(saturate(dot(center, *outgoing_2)));
        if angle >= min(cone.x + cone.y, 1.570796327) { return vec3f(0); }
        var gain = 1.0;
        if angle >= cone.x { gain -= (angle - cone.x) / cone.y; }
        *pdf_2 = 1.0 / (6.283185307 * cone.z);
        return (*surface_11).color * (gain * (*pdf_2));
    }
    if (*surface_11).model == 5u {
        let cosine = max(-dot((*surface_11).normal, *outgoing_2), 0.0);
        let backside = dot((*surface_11).geometric, *outgoing_2) < 0;
        *pdf_2 = select(0.0, cosine / 3.14159265, backside);
        return (*surface_11).color * (*pdf_2);
    }

    let _e152 = dispatch.sampling[3u];
    let _e155 = !(((_e152 & 2u) != 0u));
    phi_3200_ = _e155;
    if !(_e155) {
        let _e158 = (*surface_11).transmission;
        phi_3200_ = (_e158 == 0f);
    }
    let _e161 = phi_3200_;
    if _e161 {
        let _e162 = (*surface_11);
        param_43 = _e162;
        let _e163 = (*view_5);
        param_44 = _e163;
        let _e164 = (*outgoing_2);
        param_45 = _e164;
        let _e165 = PathEvaluateReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_((&param_43), (&param_44), (&param_45), (&param_46));
        let _e166 = param_46;
        (*pdf_2) = _e166;
        return _e165;
    }
    (*pdf_2) = 0f;
    response_1 = vec3<f32>(0f, 0f, 0f);
    let _e168 = (*surface_11).transmission;
    if (_e168 < 1f) {
        let _e170 = (*surface_11);
        param_47 = _e170;
        let _e171 = (*view_5);
        param_48 = _e171;
        let _e172 = (*outgoing_2);
        param_49 = _e172;
        let _e173 = PathEvaluateReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_((&param_47), (&param_48), (&param_49), (&param_50));
        let _e174 = param_50;
        (*pdf_2) = _e174;
        let _e176 = (*surface_11).transmission;
        response_1 = (_e173 * (1f - _e176));
        let _e180 = (*surface_11).transmission;
        let _e182 = (*pdf_2);
        (*pdf_2) = (_e182 * (1f - _e180));
    }
    let _e184 = (*surface_11);
    param_51 = _e184;
    let _e185 = PathRoughDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41_((&param_51));
    if _e185 {
        let _e186 = (*surface_11);
        param_52 = _e186;
        let _e187 = (*view_5);
        param_53 = _e187;
        let _e188 = (*outgoing_2);
        param_54 = _e188;
        let _e189 = PathEvaluateDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3f1_((&param_52), (&param_53), (&param_54), (&param_55));
        let _e190 = param_55;
        dielectricPdf = _e190;
        let _e192 = (*surface_11).transmission;
        let _e194 = response_1;
        response_1 = (_e194 + (_e189 * _e192));
        let _e196 = dielectricPdf;
        let _e198 = (*surface_11).transmission;
        let _e200 = (*pdf_2);
        (*pdf_2) = (_e200 + (_e196 * _e198));
    }
    let _e202 = response_1;
    return _e202;
}

fn PathTexeli1i1u1_(index_1: ptr<function, i32>, size: ptr<function, i32>, wrap: ptr<function, u32>) -> i32 {
    var period: i32;
    var local_11: i32;
    var tap: i32;
    var local_12: i32;

    let _e138 = (*wrap);
    if (_e138 == 0u) {
        let _e140 = (*index_1);
        let _e141 = (*size);
        return clamp(_e140, 0i, (_e141 - 1i));
    }
    let _e144 = (*wrap);
    if (_e144 == 1u) {
        let _e146 = (*size);
        local_11 = _e146;
    } else {
        let _e147 = (*size);
        local_11 = (2i * _e147);
    }
    let _e149 = local_11;
    period = _e149;
    let _e150 = (*index_1);
    let _e151 = period;
    tap = (_e150 - (i32(floor((f32(_e150) / f32(_e151)))) * _e151));
    let _e159 = tap;
    if (_e159 < 0i) {
        let _e161 = period;
        let _e162 = tap;
        tap = (_e162 + _e161);
    }
    let _e164 = tap;
    let _e165 = (*size);
    if (_e164 < _e165) {
        let _e167 = tap;
        local_12 = _e167;
    } else {
        let _e168 = period;
        let _e170 = tap;
        local_12 = ((_e168 - 1i) - _e170);
    }
    let _e172 = local_12;
    return _e172;
}

fn PathTexelColoru1vi2vi2u1_(base: ptr<function, u32>, pixel: ptr<function, vec2<i32>>, size_1: ptr<function, vec2<i32>>, flags: ptr<function, u32>) -> vec4<f32> {
    var x: i32;
    var param_56: i32;
    var param_57: i32;
    var param_58: u32;
    var y_2: i32;
    var param_59: i32;
    var param_60: i32;
    var param_61: u32;
    var index_2: u32;
    var color: vec4<f32>;
    var high: vec3<f32>;

    let _e146 = (*flags);
    let _e149 = (*pixel)[0u];
    param_56 = _e149;
    let _e151 = (*size_1)[0u];
    param_57 = _e151;
    param_58 = (_e146 & 3u);
    let _e152 = PathTexeli1i1u1_((&param_56), (&param_57), (&param_58));
    x = _e152;
    let _e153 = (*flags);
    let _e158 = (*pixel)[1u];
    param_59 = _e158;
    let _e160 = (*size_1)[1u];
    param_60 = _e160;
    param_61 = ((_e153 >> bitcast<u32>(2u)) & 3u);
    let _e161 = PathTexeli1i1u1_((&param_59), (&param_60), (&param_61));
    y_2 = _e161;
    let _e162 = y_2;
    let _e164 = (*size_1)[0u];
    let _e166 = x;
    index_2 = bitcast<u32>(((_e162 * _e164) + _e166));
    let _e171 = unnamed_2.sceneWords[1i];
    let _e172 = (*base);
    if (((*flags) & 64u) != 0u) {
        let word = _e171 + _e172 * 4u + index_2 * 2u;
        let rg = unpack2x16float(unnamed_2.sceneWords[word]);
        let ba = unpack2x16float(unnamed_2.sceneWords[word + 1u]);
        return vec4<f32>(rg, ba);
    }
    let _e175 = index_2;
    let _e179 = unnamed_2.sceneWords[((_e171 + (4u * _e172)) + _e175)];
    color = unpack4x8unorm(_e179);
    let _e181 = (*flags);
    if ((_e181 & 32u) != 0u) {
        let _e184 = color;
        high = pow(((_e184.xyz + vec3(0.055f)) / vec3(1.055f)), vec3<f32>(2.4f, 2.4f, 2.4f));
        let _e191 = high;
        let _e192 = color;
        let _e196 = color;
        let _e199 = select(_e191, (_e192.xyz / vec3(12.92f)), (_e196.xyz <= vec3<f32>(0.04045f, 0.04045f, 0.04045f)));
        let _e200 = color;
        color = vec4<f32>(_e199.x, _e199.y, _e199.z, _e200.w);
    }
    let _e206 = color;
    return _e206;
}

fn PathIsFinitef1_(value_2: ptr<function, f32>) -> bool {
    let _e132 = (*value_2);
    return ((bitcast<u32>(_e132) & 2147483647u) < 2139095040u);
}

fn PathCoordinatef1u1_(value_3: ptr<function, f32>, wrap_1: ptr<function, u32>) -> f32 {
    var param_62: f32;
    var period_1: f32;

    let _e135 = (*value_3);
    param_62 = _e135;
    let _e136 = PathIsFinitef1_((&param_62));
    if !(_e136) {
        return 0f;
    }
    let _e138 = (*wrap_1);
    if (_e138 == 0u) {
        let _e140 = (*value_3);
        return clamp(_e140, 0f, 1f);
    }
    let _e142 = (*wrap_1);
    period_1 = select(2f, 1f, (_e142 == 1u));
    let _e145 = (*value_3);
    let _e146 = period_1;
    return (_e145 - (floor((_e145 / _e146)) * _e146));
}

fn PathReadWordsu1_(index_3: ptr<function, u32>) -> vec4<u32> {
    let _e132 = (*index_3);
    let _e135 = unnamed_2.sceneWords[_e132];
    let _e136 = (*index_3);
    let _e140 = unnamed_2.sceneWords[(_e136 + 1u)];
    let _e141 = (*index_3);
    let _e145 = unnamed_2.sceneWords[(_e141 + 2u)];
    let _e146 = (*index_3);
    let _e150 = unnamed_2.sceneWords[(_e146 + 3u)];
    return vec4<u32>(_e135, _e140, _e145, _e150);
}

fn PathReadVectoru1_(index_4: ptr<function, u32>) -> vec4<f32> {
    var param_63: u32;

    let _e133 = (*index_4);
    param_63 = _e133;
    let _e134 = PathReadWordsu1_((&param_63));
    return bitcast<vec4<f32>>(_e134);
}

fn PathLoadAttributeu1_(index_5: ptr<function, u32>) -> vec4<f32> {
    var param_64: u32;

    let _e135 = unnamed_2.sceneWords[1i];
    let _e136 = (*index_5);
    param_64 = (_e135 + (4u * _e136));
    let _e139 = PathReadVectoru1_((&param_64));
    return _e139;
}

fn PathBaseMapu1vu3vf3_(block: ptr<function, u32>, indices: ptr<function, vec3<u32>>, weights: ptr<function, vec3<f32>>) -> vec4<f32> {
    var header: vec4<f32>;
    var param_65: u32;
    var size_2: vec2<i32>;
    var uvBase: u32;
    var flags_1: u32;
    var uv: vec2<f32>;
    var param_66: u32;
    var param_67: u32;
    var param_68: u32;
    var u: f32;
    var param_69: u32;
    var v: f32;
    var param_70: u32;
    var st: vec2<f32>;
    var param_71: f32;
    var param_72: u32;
    var param_73: f32;
    var param_74: u32;
    var point: vec2<f32>;
    var base_1: u32;
    var param_75: u32;
    var param_76: vec2<i32>;
    var param_77: vec2<i32>;
    var param_78: u32;
    var lo: vec2<i32>;
    var t: vec2<f32>;
    var a: vec4<f32>;
    var param_79: u32;
    var param_80: vec2<i32>;
    var param_81: vec2<i32>;
    var param_82: u32;
    var b: vec4<f32>;
    var param_83: u32;
    var param_84: vec2<i32>;
    var param_85: vec2<i32>;
    var param_86: u32;
    var c: vec4<f32>;
    var param_87: u32;
    var param_88: vec2<i32>;
    var param_89: vec2<i32>;
    var param_90: u32;
    var d: vec4<f32>;
    var param_91: u32;
    var param_92: vec2<i32>;
    var param_93: vec2<i32>;
    var param_94: u32;

    let _e180 = (*block);
    param_65 = _e180;
    let _e181 = PathLoadAttributeu1_((&param_65));
    header = _e181;
    let _e182 = header;
    size_2 = vec2<i32>(_e182.xy);
    let _e186 = header[2u];
    uvBase = u32(_e186);
    let _e189 = header[3u];
    flags_1 = u32(_e189);
    let _e191 = uvBase;
    let _e193 = (*indices)[0u];
    param_66 = (_e191 + _e193);
    let _e195 = PathLoadAttributeu1_((&param_66));
    let _e198 = (*weights)[0u];
    let _e200 = uvBase;
    let _e202 = (*indices)[1u];
    param_67 = (_e200 + _e202);
    let _e204 = PathLoadAttributeu1_((&param_67));
    let _e207 = (*weights)[1u];
    let _e210 = uvBase;
    let _e212 = (*indices)[2u];
    param_68 = (_e210 + _e212);
    let _e214 = PathLoadAttributeu1_((&param_68));
    let _e217 = (*weights)[2u];
    uv = (((_e195.xy * _e198) + (_e204.xy * _e207)) + (_e214.xy * _e217));
    let _e220 = (*block);
    param_69 = (_e220 + 1u);
    let _e222 = PathLoadAttributeu1_((&param_69));
    let _e224 = uv;
    u = dot(_e222.xyz, vec3<f32>(_e224.x, _e224.y, 1f));
    let _e229 = (*block);
    param_70 = (_e229 + 2u);
    let _e231 = PathLoadAttributeu1_((&param_70));
    let _e233 = uv;
    v = dot(_e231.xyz, vec3<f32>(_e233.x, _e233.y, 1f));
    let _e238 = flags_1;
    let _e240 = u;
    param_71 = _e240;
    param_72 = (_e238 & 3u);
    let _e241 = PathCoordinatef1u1_((&param_71), (&param_72));
    let _e242 = flags_1;
    let _e246 = v;
    param_73 = _e246;
    param_74 = ((_e242 >> bitcast<u32>(2u)) & 3u);
    let _e247 = PathCoordinatef1u1_((&param_73), (&param_74));
    st = vec2<f32>(_e241, _e247);
    let _e249 = st;
    let _e250 = size_2;
    point = ((_e249 * vec2<f32>(_e250)) - vec2(0.5f));
    let _e255 = (*block);
    base_1 = (_e255 + 3u);
    let _e257 = flags_1;
    if ((_e257 & 16u) == 0u) {
        let _e260 = point;
        let _e265 = base_1;
        param_75 = _e265;
        param_76 = vec2<i32>(floor((_e260 + vec2(0.5f))));
        let _e266 = size_2;
        param_77 = _e266;
        let _e267 = flags_1;
        param_78 = _e267;
        let _e268 = PathTexelColoru1vi2vi2u1_((&param_75), (&param_76), (&param_77), (&param_78));
        return _e268;
    }
    let _e269 = point;
    lo = vec2<i32>(floor(_e269));
    let _e272 = point;
    t = fract(_e272);
    let _e274 = base_1;
    param_79 = _e274;
    let _e275 = lo;
    param_80 = _e275;
    let _e276 = size_2;
    param_81 = _e276;
    let _e277 = flags_1;
    param_82 = _e277;
    let _e278 = PathTexelColoru1vi2vi2u1_((&param_79), (&param_80), (&param_81), (&param_82));
    a = _e278;
    let _e279 = lo;
    let _e281 = base_1;
    param_83 = _e281;
    param_84 = (_e279 + vec2<i32>(1i, 0i));
    let _e282 = size_2;
    param_85 = _e282;
    let _e283 = flags_1;
    param_86 = _e283;
    let _e284 = PathTexelColoru1vi2vi2u1_((&param_83), (&param_84), (&param_85), (&param_86));
    b = _e284;
    let _e285 = lo;
    let _e287 = base_1;
    param_87 = _e287;
    param_88 = (_e285 + vec2<i32>(0i, 1i));
    let _e288 = size_2;
    param_89 = _e288;
    let _e289 = flags_1;
    param_90 = _e289;
    let _e290 = PathTexelColoru1vi2vi2u1_((&param_87), (&param_88), (&param_89), (&param_90));
    c = _e290;
    let _e291 = lo;
    let _e293 = base_1;
    param_91 = _e293;
    param_92 = (_e291 + vec2<i32>(1i, 1i));
    let _e294 = size_2;
    param_93 = _e294;
    let _e295 = flags_1;
    param_94 = _e295;
    let _e296 = PathTexelColoru1vi2vi2u1_((&param_91), (&param_92), (&param_93), (&param_94));
    d = _e296;
    let _e297 = a;
    let _e298 = b;
    let _e300 = t[0u];
    let _e303 = c;
    let _e304 = d;
    let _e306 = t[0u];
    let _e310 = t[1u];
    return mix(mix(_e297, _e298, vec4(_e300)), mix(_e303, _e304, vec4(_e306)), vec4(_e310));
}

fn PathVertexColorvu3vf3u1u1_(indices_1: ptr<function, vec3<u32>>, weights_1: ptr<function, vec3<f32>>, colorBase: ptr<function, u32>, block_1: ptr<function, u32>) -> vec4<f32> {
    var tint: vec4<f32>;
    var param_95: u32;
    var param_96: u32;
    var param_97: u32;
    var param_98: u32;
    var param_99: vec3<u32>;
    var param_100: vec3<f32>;

    tint = vec4<f32>(1f, 1f, 1f, 1f);
    let _e142 = (*colorBase);
    if (_e142 != 0u) {
        let _e144 = (*colorBase);
        let _e146 = (*indices_1)[0u];
        param_95 = (_e144 + _e146);
        let _e148 = PathLoadAttributeu1_((&param_95));
        let _e150 = (*weights_1)[0u];
        let _e152 = (*colorBase);
        let _e154 = (*indices_1)[1u];
        param_96 = (_e152 + _e154);
        let _e156 = PathLoadAttributeu1_((&param_96));
        let _e158 = (*weights_1)[1u];
        let _e161 = (*colorBase);
        let _e163 = (*indices_1)[2u];
        param_97 = (_e161 + _e163);
        let _e165 = PathLoadAttributeu1_((&param_97));
        let _e167 = (*weights_1)[2u];
        tint = (((_e148 * _e150) + (_e156 * _e158)) + (_e165 * _e167));
    }
    let _e172 = dispatch.sampling[3u];
    let _e175 = (*block_1);
    if (((_e172 & 128u) != 0u) && (_e175 != 0u)) {
        let _e178 = (*block_1);
        param_98 = _e178;
        let _e179 = (*indices_1);
        param_99 = _e179;
        let _e180 = (*weights_1);
        param_100 = _e180;
        let _e181 = PathBaseMapu1vu3vf3_((&param_98), (&param_99), (&param_100));
        let _e182 = tint;
        tint = (_e182 * _e181);
    }
    let _e184 = tint;
    return _e184;
}

fn PathEmissionu1vu3vf3_(extra: ptr<function, u32>, ids: ptr<function, vec3<u32>>, weights_2: ptr<function, vec3<f32>>) -> vec4<f32> {
    var light_1: vec4<f32>;
    var param_101: u32;
    var param_102: u32;
    var param_103: vec3<u32>;
    var param_104: vec3<f32>;
    var param_105: u32;

    let _e140 = (*extra);
    param_101 = (_e140 + 2u);
    let _e142 = PathLoadAttributeu1_((&param_101));
    light_1 = _e142;
    let _e144 = light_1[3u];
    if (_e144 > 0f) {
        let _e147 = light_1[3u];
        param_102 = u32(_e147);
        let _e149 = (*ids);
        param_103 = _e149;
        let _e150 = (*weights_2);
        param_104 = _e150;
        let _e151 = PathBaseMapu1vu3vf3_((&param_102), (&param_103), (&param_104));
        let _e153 = light_1;
        let _e155 = (_e153.xyz * _e151.xyz);
        let _e156 = light_1;
        light_1 = vec4<f32>(_e155.x, _e155.y, _e155.z, _e156.w);
    }
    let _e162 = light_1;
    let _e163 = _e162.xyz;
    let _e164 = (*extra);
    param_105 = (_e164 + 1u);
    let _e166 = PathLoadAttributeu1_((&param_105));
    return vec4<f32>(_e163.x, _e163.y, _e163.z, _e166.w);
}

fn PathLoadMaterialu1_(index_6: ptr<function, u32>) -> PathMaterial {
    var start: u32;
    var param_106: u32;
    var param_107: u32;
    var param_108: u32;
    var param_109: u32;
    var param_110: u32;

    let _e140 = unnamed_2.sceneWords[3i];
    let _e141 = (*index_6);
    start = (_e140 + (20u * _e141));
    let _e144 = start;
    param_106 = _e144;
    let _e145 = PathReadVectoru1_((&param_106));
    let _e146 = start;
    param_107 = (_e146 + 4u);
    let _e148 = PathReadVectoru1_((&param_107));
    let _e149 = start;
    param_108 = (_e149 + 8u);
    let _e151 = PathReadVectoru1_((&param_108));
    let _e152 = start;
    param_109 = (_e152 + 12u);
    let _e154 = PathReadVectoru1_((&param_109));
    let _e155 = start;
    param_110 = (_e155 + 16u);
    let _e157 = PathReadVectoru1_((&param_110));
    return PathMaterial(_e145, _e148, _e151, _e154, _e157);
}

fn PathLoadFaceu1_(index_7: ptr<function, u32>) -> PathFace {
    var start_1: u32;
    var param_111: u32;
    var param_112: u32;

    let _e137 = unnamed_2.sceneWords[2i];
    let _e138 = (*index_7);
    start_1 = (_e137 + (8u * _e138));
    let _e141 = start_1;
    param_111 = _e141;
    let _e142 = PathReadWordsu1_((&param_111));
    let _e143 = start_1;
    param_112 = (_e143 + 4u);
    let _e145 = PathReadWordsu1_((&param_112));
    return PathFace(_e142, _e145);
}

fn PathTransmittancevf3f1_(absorption: ptr<function, vec3<f32>>, distance: ptr<function, f32>) -> vec3<f32> {
    var local_13: vec3<f32>;

    let _e134 = (*absorption);
    if !(any((_e134 > vec3<f32>(0f, 0f, 0f)))) {
        return vec3<f32>(1f, 1f, 1f);
    }
    let _e138 = (*distance);
    if (_e138 < pathRayLimit) {
        let _e141 = (*absorption);
        let _e143 = (*distance);
        local_13 = exp((-(_e141) * _e143));
    } else {
        let _e146 = (*absorption);
        local_13 = select(vec3<f32>(0f, 0f, 0f), vec3<f32>(1f, 1f, 1f), (_e146 == vec3<f32>(0f, 0f, 0f)));
    }
    let _e149 = local_13;
    return _e149;
}

fn pathDirect(group: ptr<function, ClosureGroup>, surface_12: ptr<function, PathSurface>, view_6: ptr<function, vec3<f32>>, light_2: ptr<function, PathLight>, absorption_1: ptr<function, vec3<f32>>, shadow: ptr<function, TraceRay>, rng_1: ptr<function, u32>) -> vec3<f32> {
    var rectangle: bool;
    var direction_2: vec3<f32>;
    var distance_1: f32;
    var energy: vec3<f32>;
    var point_1: vec3<f32>;
    var halfWidth: vec3<f32>;
    var halfHeight: vec3<f32>;
    var u_1: f32;
    var param_113: u32;
    var v_1: f32;
    var param_114: u32;
    var offset: vec3<f32>;
    var param_115: f32;
    var projected_1: f32;
    var radius_2: f32;
    var squared: f32;
    var edge: f32;
    var angle: f32;
    var decay: f32;
    var falloff: f32;
    var local_14: f32;
    var coordinate: f32;
    var response_2: vec3<f32>;
    var pdf_3: f32;
    var param_116: PathSurface;
    var param_117: vec3<f32>;
    var param_118: vec3<f32>;
    var param_119: f32;
    var medium: vec3<f32>;
    var param_120: PathSurface;
    var param_121: vec3<f32>;
    var local_15: vec3<f32>;
    var local_16: vec3<f32>;
    var value_4: vec3<f32>;
    var param_122: vec3<f32>;
    var param_123: f32;
    var param_124: PathSurface;
    var param_125: vec3<f32>;
    var param_126: f32;
    var phi_3588_: bool;
    var phi_3606_: bool;
    var phi_3663_: bool;

    (*shadow) = TraceRay(vec4<f32>(0f, 0f, 0f, 0f), vec4<f32>(0f, 0f, 0f, 0f));
    let _e178 = dispatch.sampling[3u];
    let _e180 = ((_e178 & 16u) != 0u);
    phi_3588_ = _e180;
    if _e180 {
        let _e183 = (*light_2).decay[1u];
        phi_3588_ = (_e183 != 0f);
    }
    let _e186 = phi_3588_;
    rectangle = _e186;
    let _e188 = (*light_2).position;
    direction_2 = _e188.xyz;
    distance_1 = pathRayLimit;
    let _e192 = (*light_2).energy;
    energy = _e192.xyz;
    let _e194 = rectangle;
    phi_3606_ = _e194;
    if !(_e194) {
        let _e198 = (*light_2).position[3u];
        phi_3606_ = (_e198 >= 0f);
    }
    let _e201 = phi_3606_;
    if _e201 {
        let _e202 = direction_2;
        point_1 = _e202;
        halfWidth = vec3<f32>(0f, 0f, 0f);
        halfHeight = vec3<f32>(0f, 0f, 0f);
        let _e203 = rectangle;
        if _e203 {
            let _e206 = (*light_2).position[3u];
            let _e209 = (*light_2).energy[3u];
            let _e212 = (*light_2).cone[3u];
            halfWidth = vec3<f32>(_e206, _e209, _e212);
            let _e215 = (*light_2).cone;
            halfHeight = _e215.xyz;
            let _e217 = (*rng_1);
            param_113 = _e217;
            let _e218 = PathRandomu1_((&param_113));
            let _e219 = param_113;
            (*rng_1) = _e219;
            u_1 = ((_e218 * 2f) - 1f);
            let _e222 = (*rng_1);
            param_114 = _e222;
            let _e223 = PathRandomu1_((&param_114));
            let _e224 = param_114;
            (*rng_1) = _e224;
            v_1 = ((_e223 * 2f) - 1f);
            let _e227 = u_1;
            let _e228 = halfWidth;
            let _e230 = v_1;
            let _e231 = halfHeight;
            let _e234 = point_1;
            point_1 = (_e234 + ((_e228 * _e227) + (_e231 * _e230)));
        }
        let _e236 = point_1;
        let _e238 = (*surface_12).position;
        offset = (_e236 - _e238);
        let _e240 = offset;
        distance_1 = length(_e240);
        let _e242 = distance_1;
        let _e243 = (_e242 > 0.000001f);
        phi_3663_ = _e243;
        if _e243 {
            let _e244 = distance_1;
            param_115 = _e244;
            let _e245 = PathIsFinitef1_((&param_115));
            phi_3663_ = _e245;
        }
        let _e247 = phi_3663_;
        if !(_e247) {
            return vec3<f32>(0f, 0f, 0f);
        }
        let _e249 = offset;
        let _e250 = distance_1;
        direction_2 = (_e249 / vec3(_e250));
        let _e253 = rectangle;
        if _e253 {
            let _e254 = direction_2;
            let _e255 = halfWidth;
            let _e256 = halfHeight;
            projected_1 = dot(_e254, cross(_e255, _e256));
            let _e259 = projected_1;
            if !((_e259 > 0f)) {
                return vec3<f32>(0f, 0f, 0f);
            }
            let _e262 = projected_1;
            let _e264 = distance_1;
            let _e265 = distance_1;
            let _e268 = energy;
            energy = (_e268 * ((4f * _e262) / (_e264 * _e265)));
        } else {
            let _e272 = (*light_2).position[3u];
            if (_e272 > 0f) {
                let _e274 = distance_1;
                let _e277 = (*light_2).position[3u];
                if (_e274 >= _e277) {
                    return vec3<f32>(0f, 0f, 0f);
                }
                let _e279 = distance_1;
                let _e282 = (*light_2).position[3u];
                radius_2 = (_e279 / _e282);
                let _e284 = radius_2;
                let _e285 = radius_2;
                squared = (_e284 * _e285);
                let _e287 = squared;
                let _e288 = squared;
                edge = (1f - (_e287 * _e288));
                let _e291 = edge;
                let _e292 = edge;
                let _e294 = energy;
                energy = (_e294 * (_e291 * _e292));
            }
            let _e298 = (*light_2).cone[3u];
            if (_e298 > 0f) {
                let _e300 = direction_2;
                let _e303 = (*light_2).cone;
                angle = dot(-(_e300), _e303.xyz);
                let _e306 = angle;
                let _e309 = (*light_2).cone[3u];
                if !((_e306 >= _e309)) {
                    return vec3<f32>(0f, 0f, 0f);
                }
                let _e314 = (*light_2).energy[3u];
                let _e317 = (*light_2).cone[3u];
                if (_e314 > _e317) {
                    let _e321 = (*light_2).cone[3u];
                    let _e324 = (*light_2).energy[3u];
                    let _e325 = angle;
                    let _e327 = energy;
                    energy = (_e327 * smoothstep(_e321, _e324, _e325));
                }
            }
            let _e331 = (*light_2).decay[0u];
            decay = max(0f, _e331);
            let _e333 = decay;
            if (_e333 == 2f) {
                let _e335 = distance_1;
                let _e336 = distance_1;
                local_14 = (_e335 * _e336);
            } else {
                let _e338 = distance_1;
                let _e339 = decay;
                local_14 = pow(_e338, _e339);
            }
            let _e341 = local_14;
            falloff = _e341;
            let _e342 = falloff;
            let _e344 = energy;
            energy = (_e344 / vec3(max(0.01f, _e342)));
        }
    }
    let _e348 = (*surface_12).model;
    let _e350 = rectangle;
    if ((_e348 == 3u) && !(_e350)) {
        let _e354 = (*surface_12).normal;
        let _e355 = direction_2;
        coordinate = clamp((0.5f + (0.5f * dot(_e354, _e355))), 0f, 1f);
        let _e361 = (*surface_12).color;
        let _e362 = coordinate;
        response_2 = (_e361 * ((0.7f + (0.3f * smoothstep(0.699999f, 0.700001f, _e362))) / 3.1415927f));
    } else {
        let _e368 = (*surface_12);
        param_116 = _e368;
        let _e369 = (*view_6);
        param_117 = _e369;
        let _e370 = direction_2;
        param_118 = _e370;
        let _e371 = pathEvaluateGroup(group, (&param_116), (&param_117), (&param_118), (&param_119));
        let _e372 = param_119;
        pdf_3 = _e372;
        response_2 = _e371;
    }
    let _e373 = (*surface_12);
    param_120 = _e373;
    let _e374 = direction_2;
    param_121 = _e374;
    let _e375 = PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_((&param_120), (&param_121));
    if _e375 {
        let _e377 = (*surface_12).front;
        if _e377 {
            let _e379 = (*surface_12).absorption;
            local_16 = _e379;
        } else {
            local_16 = vec3<f32>(0f, 0f, 0f);
        }
        let _e380 = local_16;
        local_15 = _e380;
    } else {
        let _e381 = (*absorption_1);
        local_15 = _e381;
    }
    let _e382 = local_15;
    medium = _e382;
    let _e383 = response_2;
    let _e384 = energy;
    let _e386 = medium;
    param_122 = _e386;
    let _e387 = distance_1;
    param_123 = _e387;
    let _e388 = PathTransmittancevf3f1_((&param_122), (&param_123));
    value_4 = ((_e383 * _e384) * _e388);
    let _e390 = value_4;
    if any((_e390 != vec3<f32>(0f, 0f, 0f))) {
        let _e393 = (*surface_12);
        param_124 = _e393;
        let _e394 = direction_2;
        param_125 = _e394;
        let _e395 = distance_1;
        param_126 = _e395;
        let _e396 = PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_((&param_124), (&param_125), (&param_126));
        (*shadow) = _e396;
    }
    let _e397 = value_4;
    return _e397;
}

fn PathLoadLightu1_(index_8: ptr<function, u32>) -> PathLight {
    var start_2: u32;
    var param_127: u32;
    var param_128: u32;
    var param_129: u32;
    var param_130: u32;

    let _e139 = unnamed_2.sceneWords[4i];
    let _e140 = (*index_8);
    start_2 = (_e139 + (16u * _e140));
    let _e143 = start_2;
    param_127 = _e143;
    let _e144 = PathReadVectoru1_((&param_127));
    let _e145 = start_2;
    param_128 = (_e145 + 4u);
    let _e147 = PathReadVectoru1_((&param_128));
    let _e148 = start_2;
    param_129 = (_e148 + 8u);
    let _e150 = PathReadVectoru1_((&param_129));
    let _e151 = start_2;
    param_130 = (_e151 + 12u);
    let _e153 = PathReadVectoru1_((&param_130));
    return PathLight(_e144, _e147, _e150, _e153);
}

fn pathAmbient(view_7: ptr<function, PathView>, normal_3: ptr<function, vec3<f32>>) -> vec3<f32> {
    var light_3: vec3<f32>;
    var index_9: u32;
    var x_1: f32;
    var y_3: f32;
    var z: f32;

    let _e139 = (*view_7).ambient;
    light_3 = _e139.xyz;
    let _e143 = (*view_7).ambient[3u];
    if (_e143 >= 1f) {
        index_9 = 0u;
        loop {
            let _e145 = index_9;
            if (_e145 < 3u) {
                let _e147 = index_9;
                let _e150 = (*view_7).gradient[_e147];
                let _e152 = index_9;
                let _e154 = (*normal_3)[_e152];
                let _e156 = light_3;
                light_3 = (_e156 + (_e150.xyz * _e154));
                continue;
            } else {
                break;
            }
            continuing {
                let _e158 = index_9;
                index_9 = (_e158 + bitcast<u32>(1i));
            }
        }
    }
    let _e163 = (*view_7).ambient[3u];
    if (_e163 >= 2f) {
        let _e166 = (*normal_3)[0u];
        x_1 = _e166;
        let _e168 = (*normal_3)[1u];
        y_3 = _e168;
        let _e170 = (*normal_3)[2u];
        z = _e170;
        let _e173 = (*view_7).curvature[0i];
        let _e175 = x_1;
        let _e176 = y_3;
        let _e181 = (*view_7).curvature[1i];
        let _e183 = y_3;
        let _e184 = z;
        let _e190 = (*view_7).curvature[2i];
        let _e192 = z;
        let _e193 = z;
        let _e199 = (*view_7).curvature[3i];
        let _e201 = x_1;
        let _e202 = z;
        let _e208 = (*view_7).curvature[4i];
        let _e210 = x_1;
        let _e211 = x_1;
        let _e213 = y_3;
        let _e214 = y_3;
        let _e219 = light_3;
        light_3 = (_e219 + (((((_e173.xyz * (_e175 * _e176)) + (_e181.xyz * (_e183 * _e184))) + (_e190.xyz * (_e192 * _e193))) + (_e199.xyz * (_e201 * _e202))) + (_e208.xyz * ((_e210 * _e211) - (_e213 * _e214)))));
    }
    let _e221 = light_3;
    return max(_e221, vec3(0f));
}

// Scene words after the 17 view records contain vertex-sampled GGX data.
fn PathEnergyRow(base: u32, side: u32, r: f32) -> f32 {
    let p = saturate(r) * f32(side - 1u);
    let cell = min(u32(p), side - 2u);
    let start = unnamed_2.sceneWords[0] + 72u + base + cell;
    let a = bitcast<f32>(unnamed_2.sceneWords[start]);
    let b = bitcast<f32>(unnamed_2.sceneWords[start + 1u]);
    return mix(a, b, p - f32(cell));
}

fn PathEnergyPlane(base: u32, side: u32, uv: vec2f) -> f32 {
    let p = saturate(uv.y) * f32(side - 1u);
    let cell = min(u32(p), side - 2u);
    let start = base + cell * side;
    return mix(PathEnergyRow(start, side, uv.x), PathEnergyRow(start + side, side, uv.x), p - f32(cell));
}

fn PathEnergyCube(base: u32, uv: vec2f, z: f32) -> f32 {
    let p = saturate(z) * 15.0;
    let cell = min(u32(p), 14u);
    let start = base + cell * 256u;
    return mix(PathEnergyPlane(start, 16u, uv), PathEnergyPlane(start + 256u, 16u, uv), p - f32(cell));
}

fn PathRecovered(mean: vec3f, energy: f32, avg: f32) -> vec3f {
    let f = saturate(mean);
    let returned = f * avg / (vec3f(1) - f * (1.0 - avg));
    return vec3f(1) + returned * (1.0 / max(energy, 1e-6) - 1.0);
}

fn PathPrepareGgx(s: ptr<function, PathSurface>, cosine: f32) {
    let kind = (*s).scattering & 3u;
    if kind == 0u && (*s).metalness == 0.0 { return; }
    let multi = ((*s).scattering & 4u) == 0u;
    var uv = vec2f((*s).roughness, cosine);
    if (*s).tangentWidth.w > 0 {
        let slopes = pathSlopeAxes(uv.x*uv.x, (*s).tangentWidth.w);
        uv.x = sqrt(sqrt(slopes.x * slopes.y));
    }
    let amplitude = ((*s).ior - 1.0) / ((*s).ior + 1.0);
    if kind == 3u {
        if multi {
            let z = sqrt(abs(amplitude));
            let e = PathEnergyCube(select(9504u, 1056u, (*s).front), uv, z);
            let avg = PathEnergyPlane(select(13600u, 5152u, (*s).front), 16u, vec2f(uv.x, z));
            (*s).glossScale = PathRecovered((*s).color, e, avg);
        }
        return;
    }
    var energy = 1.0f;
    var avg = 1.0f;
    if multi {
        energy = PathEnergyPlane(0u, 32u, uv);
        avg = PathEnergyRow(1024u, 32u, uv.x);
    }
    if kind == 1u {
        (*s).glossScale = PathRecovered((*s).color, energy, avg);
        return;
    }
    if ((*s).scattering >> 3u) == 65535u {
        let loss = (*s).absorption;
        (*s).edge = vec4f(loss, 0);
        (*s).absorption = vec3f(0);
        if multi {
            let normal = (*s).color;
            let oblique = conductorFresnel(1.0/7.0, (*s).specular, loss);
            const x = 6.0f / 7.0f;
            const p5 = x*x*x*x*x;
            let delta = oblique - mix(normal, vec3f(1), p5);
            let integral = mix(normal, vec3f(1), 1.0/21.0) + delta / (18.0 * p5 * x);
            (*s).glossScale = PathRecovered(saturate(integral), energy, avg);
        }
        return;
    }
    if (*s).metalness > 0.0 {
        let base = saturate((*s).color);
        var b = vec3f(0);
        if kind == 2u {
            const g = 6.0f / 7.0f;
            const w = g*g*g*g*g;
            b = mix(base, vec3f(1), w) * (7.0 / (g*w)) * (vec3f(1) - saturate((*s).specular));
            (*s).edge = vec4f(b, 1);
        }
        let gain = PathRecovered(base + (vec3f(1)-base)/21.0 - b/126.0, energy, avg);
        (*s).glossScale = select(gain, mix(vec3f(1), gain, (*s).metalness), kind == 0u);
    }
    if kind != 2u { return; }
    let intensity = f32((*s).scattering >> 3u) / 32767.0;
    let power = amplitude * amplitude * intensity;
    (*s).specular = saturate((*s).specular * power);
    if power == 0.0 || (*s).metalness >= 1.0 { return; }
    let f0 = min(0.99, power);
    let root = sqrt(f0);
    let eta = (1.0+root)/(1.0-root);
    (*s).edge.w = eta;
    let projected = (eta-1.0)/(4.08567 + 1.00071*eta);
    let blend = saturate((projected-f0)/(1.0-f0));
    let scale = PathRecovered(mix((*s).specular, vec3f(1), blend), energy, avg);
    let factor = PathEnergyCube(5408u, uv, sqrt(root));
    let rho = scale * energy * mix((*s).specular, vec3f(1), factor);
    (*s).dielectric = vec4f(scale, max(0.0, 1.0 - max(rho.r, max(rho.g, rho.b))));
}

// Attribute addresses are indices into the packed per-scene float4 buffer.
fn normalRow(address: u32) -> vec4f {
    var row = address;
    return PathLoadAttributeu1_(&row);
}

fn mappedNormal(extra: u32, ids: vec3u, weights: vec3f, normal: vec3f, front: bool) -> vec3f {
    let maps = normalRow(extra);
    let frame = normalRow(extra + 1u);
    var image = u32(maps.x);
    var vertices = ids;
    var barycentric = weights;
    let texel = PathBaseMapu1vu3vf3_(&image, &vertices, &barycentric);
    var m = texel.xyz * 2.0 - 1.0;
    let side = select(-1.0, 1.0, front);
    if frame.z == 1.0 {
        let object = normalRow(extra + 3u).xyz * m.x + normalRow(extra + 4u).xyz * m.y +
                     normalRow(extra + 5u).xyz * m.z;
        if dot(object, object) > 0.0 { return normalize(object) * side; }
        return normal;
    }
    let base = u32(frame.x);
    var tangent = vec4f(0.0);
    if base != 0u && frame.z != 3.0 {
        tangent = normalRow(base + ids.x) * weights.x + normalRow(base + ids.y) * weights.y +
                  normalRow(base + ids.z) * weights.z;
    }
    let signFace = select(1.0, side, frame.z == 2.0);
    let axis = normal * signFace;
    if dot(tangent.xyz, tangent.xyz) < 1e-12 || tangent.w == 0.0 {
        let chart = u32(normalRow(image).z);
        let uv = normalRow(chart + ids.x).xy;
        let u = normalRow(chart + ids.y).xy - uv;
        let v = normalRow(chart + ids.z).xy - uv;
        let start = u32(frame.y);
        let p = normalRow(start + ids.x).xyz;
        let a = normalRow(start + ids.y).xyz - p;
        let b = normalRow(start + ids.z).xyz - p;
        if frame.z == 3.0 {
            let rx = cross(b, normal);
            let ry = cross(normal, a);
            let area = dot(a, rx);
            if abs(area) <= 1e-20 { return normal; }
            let slope = (texel.rg * 65280 + texel.ba * 255 - 32768) * maps.w;
            let gradient = rx * dot(u, slope) + ry * dot(v, slope);
            let tilted = normalize(normal - gradient * (side / area));
            return normalize(mix(normal, tilted, maps.z));
        }
        let det = u.x*v.y - v.x*u.y;
        if abs(det) <= 1e-12 { return normal; }
        let tx = (v.y*a - u.y*b) / det;
        let ty = (u.x*b - v.x*a) / det;
        tangent = vec4f(tx, select(1.0, -1.0, dot(cross(axis, tx), ty) < 0.0));
    }
    let projected = tangent.xyz - axis * dot(axis, tangent.xyz);
    if dot(projected, projected) <= 0.0 { return normal; }
    let t = normalize(projected);
    let b = cross(axis, t) * sign(tangent.w);
    if frame.z == 2.0 { m.z = mix(1.0, m.z, saturate(maps.z)); }
    let result = t * (m.x * maps.z) + b * (m.y * maps.w) + axis * m.z;
    if dot(result, result) > 0.0 { return normalize(result) * signFace; }
    return normal;
}

fn PathBarycentricstructTraceHitf1f1f1u11_(hit: ptr<function, TraceHit>) -> vec3<f32> {
    let _e133 = (*hit).u;
    let _e136 = (*hit).v;
    let _e139 = (*hit).u;
    let _e141 = (*hit).v;
    return vec3<f32>(((1f - _e133) - _e136), _e139, _e141);
}

/**
 * @brief Interpret a signed curve at the current ray boundary.
 */
fn pathIncidence(law: f32, c: f32, exterior: bool) -> f32 {
    if law < 0 {
        let power = -law - 1;
        if power == 0 {
            return 0;
        }
        return 1 - pow(c, power);
    }
    let eta = select(1 / law, law, exterior);
    let projection = eta * eta - 1 + c * c;
    if projection <= 0 {
        return 1;
    }
    let transmitted = sqrt(projection);
    let parallel = c * eta * eta;
    let s = (c - transmitted) / (c + transmitted);
    let p = (parallel - transmitted) / (parallel + transmitted);
    return 0.5 * (s * s + p * p);
}

/**
 * @brief Incoming frame shared by all material programs at a surface hit.
 * Each lobe applies its own normal perturbation after evaluating its weight.
 */
struct ClosureHit {
    camera: vec4f,
    ids: vec3u,
    bary: vec3f,
    position: vec3f,
    geometric: vec3f,
    normal: vec3f,
    tint: vec3f,
    front: bool,
    travel: f32,
    view: vec3f,
    events: vec4u,
}

/**
 * @brief Stream material records from GPU storage without a fixed array per invocation.
 * The root and each leaf use the same five-row material ABI.
 */
struct ClosureGroup {
    hit: ClosureHit,
    header: u32,
    first: u32,
    count: u32,
    mass: f32,
    roughnessFloor: f32,
    ambient: vec3f,
}

/**
 * @brief Sample a packed UV field at an arbitrary shading point.
 * @param address Texture descriptor in the attribute section.
 * @param hit Shared triangle interpolation data.
 * @return Linear texel including alpha.
 */
fn pathTexture(address: u32, hit: ClosureHit) -> vec4f {
    var block = address;
    var ids = hit.ids;
    var bary = hit.bary;
    return PathBaseMapu1vu3vf3_(&block, &ids, &bary);
}

/**
 * @brief Execute validated scalar instructions attached to one path hit.
 * @param address First attribute row for this socket.
 * @param size Instruction count from the material compiler.
 * @param cosine Projected shading direction.
 * @param hit Interpolation data and incoming path state.
 * @return Three channel values or a broadcast scalar.
 */
fn pathRunMaterial(address: u32, size: u32, cosine: f32, hit: ClosureHit) -> vec3f {
    let radius = hit.travel;
    let entering = hit.front;
    let events = hit.events;
    var values: array<f32, 16>;
    var outputValue = 0.0;
    var index = address;
    for (var i = 0u; i < min(512u, size); i++) {
        let data = PathLoadAttributeu1_(&index);
        index++;
        let bits = u32(data.x);
        let kind = bits & 63u;
        var a = data.y;
        var b = data.z;
        if (bits & 64u) != 0u { a = values[u32(data.y)]; }
        if (bits & 128u) != 0u { b = values[u32(data.z)]; }
        var c = data.w;
        if (bits & 256u) != 0u { c = values[u32(data.w)]; }
        switch kind {
            case 1u, 2u, 3u: {
                outputValue = a;
                if radius < pathRayLimit {
                    let length2 = radius * radius;
                    if kind == 2u { outputValue *= radius; }
                    if kind == 3u { outputValue *= length2; }
                    if b > 0 { outputValue *= length2 / (b + length2); }
                }
            }
            case 4u: { outputValue = a + b; }
            case 5u: { outputValue = a - b; }
            case 6u: { outputValue = a * b; }
            case 7u: {
                outputValue = 0;
                if b != 0 { outputValue = a / b; }
            }
            case 8u: { outputValue = min(a, b); }
            case 9u: { outputValue = max(a, b); }
            case 10u: { outputValue = abs(a); }
            case 11u: { outputValue = sqrt(max(0.0, a)); }
            case 12u: { outputValue = select(0.0, 1.0, a < b); }
            case 13u: { outputValue = select(0.0, 1.0, a > b); }
            case 51u: { outputValue = pathIncidence(a, b, entering); }
            case 14u: { outputValue = pathIncidence(a, cosine, entering); }
            case 15u: { outputValue = a * b + c; }
            case 16u: {
                outputValue = 0.0;
                if b == 0.0 {
                    outputValue = 1.0;
                } else if a > 0.0 || (a < 0.0 && b == trunc(b)) {
                    let magnitude = pow(abs(a), b);
                    outputValue = select(magnitude, -magnitude, a < 0.0 && b % 2.0 != 0.0);
                }
            }
            case 17u: {
                outputValue = 0.0;
                if a > 0 && b > 0 && b != 1 { outputValue = log(a) / log(b); }
            }
            case 18u: {
                outputValue = 0.0;
                if a > 0 { outputValue = inverseSqrt(a); }
            }
            case 19u: { outputValue = exp(a); }
            case 20u: { outputValue = sign(a); }
            case 21u: {
                let close = a == b || abs(a - b) <= max(c, 1.192092896e-7);
                outputValue = select(0.0, 1.0, close);
            }
            case 22u, 23u: {
                var delta = 0.0;
                let overlap = c - abs(a - b);
                if overlap > 0.0 {
                    let h = overlap / c;
                    delta = h * h * overlap / 6.0;
                }
                outputValue = select(max(a, b) + delta, min(a, b) - delta, kind == 22u);
            }
            case 24u: { outputValue = floor(a + 0.5); }
            case 25u: { outputValue = floor(a); }
            case 26u: { outputValue = ceil(a); }
            case 27u: { outputValue = trunc(a); }
            case 28u: { outputValue = fract(a); }
            case 29u: {
                outputValue = 0.0;
                if b != 0.0 { outputValue = a % b; }
            }
            case 30u: {
                outputValue = 0.0;
                if b != 0.0 { outputValue = a - floor(a / b) * b; }
            }
            case 31u: {
                let span = b - c;
                outputValue = c;
                if span != 0.0 { outputValue = a - span * floor((a - c) / span); }
            }
            case 32u: {
                outputValue = 0.0;
                if b != 0.0 { outputValue = floor(a / b) * b; }
            }
            case 33u: {
                outputValue = 0.0;
                if b != 0.0 {
                    let period = 2.0 * b;
                    outputValue = abs(fract((a - b) / period) * period - b);
                }
            }
            case 34u: { outputValue = sin(a); }
            case 35u: { outputValue = cos(a); }
            case 36u: { outputValue = tan(a); }
            case 37u: { outputValue = asin(clamp(a, -1, 1)); }
            case 38u: { outputValue = acos(clamp(a, -1, 1)); }
            case 39u: { outputValue = atan(a); }
            case 40u: {
                outputValue = 0.0;
                if a != 0 || b != 0 { outputValue = atan2(a, b); }
            }
            case 41u: { outputValue = sinh(a); }
            case 42u: { outputValue = cosh(a); }
            case 43u: { outputValue = tanh(a); }
            case 44u: { outputValue = radians(a); }
            case 45u: { outputValue = degrees(a); }
            case 46u: { return vec3f(a,b,c); }
            case 50u: {
                let lane = u32(a) % 3u;
                switch u32(a) / 3u {
                    case 0u: { outputValue = hit.position[lane]; }
                    case 1u: { outputValue = hit.normal[lane]; }
                    case 2u: { outputValue = hit.geometric[lane]; }
                    case 3u: { outputValue = hit.view[lane]; }
                    case 4u: {
                        outputValue = select(hit.bary.y, hit.bary.x, lane == 1u);
                        if lane == 0u { outputValue = select(1.0, 0.0, hit.front); }
                    }
                    default: {
                        let field = u32(a);
                        outputValue = 0.0;
                        if field == 15u && b != 0 {
                            let addresses = hit.ids + vec3u(u32(c));
                            let v0 = normalRow(addresses.x).xyz;
                            let u = normalRow(addresses.y).xyz - v0;
                            let v = normalRow(addresses.z).xyz - v0;
                            let area = cross(u,v);
                            let squares = vec3f(dot(v-u,v-u),dot(v,v),dot(u,u));
                            let scale = hit.bary * hit.bary / max(squares,vec3f(1e-30));
                            outputValue = 2.0 * sqrt(dot(area,area)*min(scale.x,min(scale.y,scale.z)));
                            if b == 2 {
                                let n = hit.geometric;
                                let seed = select(vec3f(1),vec3f(-1,1,1),all(n == n.xxx));
                                let tangent = normalize(cross(seed,n));
                                let facing = vec2f(dot(tangent,hit.view),dot(cross(n,tangent),hit.view));
                                let span = sqrt(max(vec2f(0), vec2f(1)-facing*facing));
                                outputValue /= max(hit.camera.w * 0.5 * (span.x+span.y),1e-30);
                            }
                        } else if field > 15u {
                            var first = u32(b) + hit.ids.x;
                            let x = PathLoadAttributeu1_(&first);
                            if field == 20u {
                                outputValue = x.w;
                            } else {
                                var second = u32(b) + hit.ids.y;
                                var last = u32(b) + hit.ids.z;
                                let dataAtHit = hit.bary.x * x + hit.bary.y * PathLoadAttributeu1_(&second) +
                                                hit.bary.z * PathLoadAttributeu1_(&last);
                                if field >= 21u {
                                    outputValue = dataAtHit[field - 21u];
                                } else if field == 19u {
                                    outputValue = dataAtHit.w;
                                } else {
                                    let side = cross(dataAtHit.xyz, hit.normal);
                                    if dot(side, side) > 0 {
                                        outputValue = cross(hit.normal, normalize(side))[field - 16u];
                                    }
                                }
                            }
                        }
                    }
                }
            }
            case 49u: {
                let distanceToEye = length(hit.camera.xyz);
                outputValue = select(hit.camera.z, distanceToEye, a == 4);
                if a < 3 {
                    outputValue = hit.camera[u32(a)] / max(distanceToEye, 1e-30);
                }
            }
            case 48u: {
                outputValue = pathTexture(u32(a), hit).r;
            }
            case 47u: {
                let socket = u32(a);
                switch socket {
                    case 8u: { outputValue = radius; }
                    case 9u: {
                        let endpoint = select(0u, 1u, (events.x & 258u) != 0u);
                        outputValue = f32(events.y + events.z + events.w + endpoint);
                    }
                    case 10u: { outputValue = f32(events.y); }
                    case 11u: { outputValue = f32(events.z); }
                    case 12u: { outputValue = f32(events.x >> 9u); }
                    case 13u: { outputValue = f32(events.w); }
                    case 14u: { outputValue = 0.0; }
                    default: { outputValue = f32((events.x >> socket) & 1u); }
                }
            }
            default: { return vec3f(0); }
        }
        if (bits & 512u) != 0u { outputValue = saturate(outputValue); }
        values[bits >> 10u] = outputValue;
    }
    return vec3f(outputValue);
}

/**
 * @brief Resolve one optional response from the draw's extended material rows.
 * @param offset Attribute address of the curve header.
 * @param normal Oriented surface normal.
 * @param hit Incident view and path state at the shading point.
 * @return Linear weight with unit fallback.
 */
fn pathViewWeight(offset: u32, normal: vec3f, hit: ClosureHit) -> vec3f {
    let exterior = hit.front;
    let view = hit.view;
    let rayLength = hit.travel;
    var index = offset;
    let curve = PathLoadAttributeu1_(&index);
    if curve.w == 0 {
        return vec3f(1);
    }
    index += 1u;
    let low = PathLoadAttributeu1_(&index);
    index += 1u;
    let high = PathLoadAttributeu1_(&index).rgb;
    if curve.w == -0.5 || curve.w == -0.25 {
        var intensity = curve.z;
        if curve.w == -0.25 {
            let tint = pathRunMaterial(offset + u32(curve.x), u32(curve.y),
                                        abs(dot(normal, view)), hit);
            if low.w == 0 { return tint; }
            intensity = tint.x;
        } else if rayLength < pathRayLimit {
            let d2 = rayLength * rayLength;
            switch u32(curve.x) {
                case 1u: { intensity *= rayLength; }
                case 2u: { intensity *= d2; }
                default: {}
            }
            if curve.y > 0 {
                intensity *= d2 / (curve.y + d2);
            }
        }
        if low.w == 0 {
            return vec3f(intensity);
        }
        return mix(low.rgb, high, select(intensity, saturate(intensity), low.w > 0));
    }
    let axis = select(normal, curve.xyz, low.w != 0);
    let c = abs(dot(axis, view));
    return mix(low.rgb, high, pathIncidence(curve.w, c, exterior));
}

/**
 * @brief Reconstruct the common smooth frame once, before applying maps or weights.
 * @param ray Incident segment with the lens offset in origin.w.
 * @param hit Triangle and barycentric coordinates.
 * @param face Vertex and material indices.
 * @param flags Root coverage and flat shading controls.
 * @param events Light Path state, including sampled emitter endpoints.
 * @return Immutable shading point reused by every branch.
 */
fn pathFrame(ray: TraceRay, hit: TraceHit, face: PathFace, flags: u32, events: vec4u, lens: ptr<function, PathView>, footprint: f32) -> ClosureHit {
    let ids = face.verticesAndMaterial.xyz;
    let bary = vec3f(1.0 - hit.u - hit.v, hit.u, hit.v);
    let view = -ray.direction.xyz;
    let raw = bitcast<vec4f>(face.geometricBits).xyz;
    let front = dot(raw, view) > 0;
    let orientation = select(-1.0, 1.0, front);
    let geometric = raw * orientation;
    var normal = geometric;
    if (flags & 4u) == 0u {
        let interpolated = normalRow(ids.x).xyz * bary.x + normalRow(ids.y).xyz * bary.y +
                           normalRow(ids.z).xyz * bary.z;
        var norm2 = dot(interpolated, interpolated);
        if norm2 > 0 && PathIsFinitef1_(&norm2) {
            let candidate = (interpolated * orientation) * inverseSqrt(norm2);
            if dot(candidate, geometric) > 0 && dot(candidate, view) > 0 {
                normal = candidate;
            }
        }
    }
    var tint = vec3f(1);
    let colors = face.geometricBits.w;
    if colors != 0u {
        tint = normalRow(colors + ids.x).rgb * bary.x + normalRow(colors + ids.y).rgb * bary.y +
               normalRow(colors + ids.z).rgb * bary.z;
    }
    let relative = (ray.origin.xyz - (*lens).eyeNear.xyz) + ray.direction.xyz * hit.distance;
    let local = vec3f(dot(relative, (*lens).rightOrtho.xyz), dot(relative, (*lens).up.xyz),
                      dot(relative, (*lens).forwardFar.xyz));
    return ClosureHit(vec4f(local,footprint), ids, bary, ray.origin.xyz + ray.direction.xyz * hit.distance,
                      geometric, normal, tint, front, max(0.0, hit.distance - ray.origin.w), view, events);
}

fn pathReadTangent(hit: ClosureHit, p: u32, n: vec3f) -> vec4f {
    let info = normalRow(p);
    let i = hit.ids + vec3u(u32(info.x));
    let basis = normalRow(i.x).xyz * hit.bary.x + normalRow(i.y).xyz * hit.bary.y +
                normalRow(i.z).xyz * hit.bary.z;
    var axis = basis - dot(n,basis)*n;
    if dot(axis,axis) <= 1e-20 {
        axis = cross(select(vec3f(0,0,1),vec3f(1,0,0),abs(n.z)>=0.99),n);
    }
    var angle = info.z;
    var strength = info.y;
    if info.w > 0 {
        let map = pathTexture(u32(info.w),hit);
        let pair = map.rg*2.0 - 1.0;
        if dot(pair,pair) > 0 { angle += atan2(pair.y,pair.x); }
        strength *= saturate(map.b);
    }
    let t = normalize(axis);
    return vec4f(t*cos(angle) + cross(n,t)*sin(angle),strength);
}

/**
 * @brief Read a single BSDF and its emission in the shared hit frame.
 * @param hit Unperturbed geometry and incident path.
 * @param source Five material vectors for this leaf.
 * @return Local surface before GGX preparation.
 */
fn pathReadLeaf(hit: ClosureHit, source: PathMaterial) -> PathSurface {
    var normal = hit.normal;
    var relief = vec4f(0, 0, 0, -1);
    var emission = vec4f(0);
    var color = source.colorRoughness;
    var specular = source.specularMetalness;
    let kind = source.coverageFlagsModel.w;
    var optical = source.transmissionIorThin;
    let flags = u32(source.coverageFlagsModel.z);
    var tangentWidth = vec4f(0);
    var extra = u32(source.absorption.w);
    if extra != 0u {
        let maps = normalRow(extra);
        var gains = vec2f(1);
        if maps.x != 0 {
            normal = mappedNormal(extra, hit.ids, hit.bary, hit.normal, hit.front);
            if !(dot(normal, hit.geometric) > 0 && dot(normal, hit.view) > 0) {
                normal = hit.geometric;
            }
            let c = dot(hit.normal, normal);
            if normalRow(extra + 1u).z >= 2 && c < 1 {
                relief = vec4f(hit.normal, saturate((1.0 / max(c*c, 1e-20) - 1.0) * 0.125));
            }
        }
        if maps.y < 0 {
            gains = pathTexture(u32(-maps.y), hit).gb;
        } else if maps.y > 0 {
            specular = vec4f(specular.xyz * pathTexture(u32(maps.y), hit).r, specular.w);
        }
        var ids = hit.ids;
        var bary = hit.bary;
        let tangentRecord = u32(normalRow(extra+3u).w);
        if tangentRecord != 0u { tangentWidth = pathReadTangent(hit, tangentRecord, normal); }
        emission = PathEmissionu1vu3vf3_(&extra, &ids, &bary);
        if (flags & 16u) != 0u {
            let base = pathViewWeight(extra + 6u, normal, hit);
            let glow = pathViewWeight(extra + 9u, normal, hit);
            gains.x *= pathViewWeight(extra + 12u, normal, hit).x;
            gains.y *= pathViewWeight(extra + 15u, normal, hit).x;
            emission = vec4f(emission.xyz * glow, emission.w);
            color = vec4f(color.rgb * base, color.w);
        }
        color.w = clamp(color.w * gains.x, select(0.015, 0.0, kind >= 6), 1);
        if kind == 6 || kind == 7 {
            optical.y = max(1e-5, optical.y * gains.y);
        } else {
            specular.w = saturate(specular.w * gains.y);
        }
    }
    if kind == 8 || kind == 9 {
        let core = 1.570796327 * clamp(color.w, 1e-5, 1);
        let fade = 1.570796327 * saturate(specular.w);
        let sine = sin(0.5 * min(core + fade, 1.570796327));
        specular = vec4f(core, fade, 2.0 * sine * sine, 0);
    }
    var tint = hit.tint;
    if optical.w != 0 {
        tint *= pathTexture(u32(optical.w), hit).xyz;
    }
    return PathSurface(hit.position, normal, hit.geometric, max(color.xyz * tint, vec3f(0)),
                       specular.xyz, color.w, specular.w, u32(source.coverageFlagsModel.w),
                       source.absorption.xyz, optical.x, optical.y, (optical.z > 0), (optical.z < 0),
                       hit.front, vec3f(1), emission, relief, tangentWidth, flags >> 5u, vec4f(0,0,0,1), vec4f(1));
}

/**
 * @brief Evaluate the material weight independently of the sampling probability.
 * @param group Hit and descriptor offsets of the current surface.
 * @param i Zero-based local index.
 * @return Uniform or evaluated SVM weight, including shared branch contributions.
 */
fn pathClosureWeight(group: ptr<function, ClosureGroup>, i: u32) -> f32 {
    let entry = normalRow((*group).header + 6u + i);
    if entry.z == 0 {
        return entry.x;
    }
    let hit = (*group).hit;
    return pathRunMaterial((*group).header + u32(entry.y), u32(entry.z),
                           abs(dot(hit.normal, hit.view)), hit).x;
}

/**
 * @brief Weight the sampling distribution by average spectral energy.
 * @param leaf Fully mapped scattering component.
 * @return Importance per unit graph weight, retaining dielectric reflections on black paint.
 */
fn pathImportance(leaf: PathSurface) -> f32 {
    let mean = (leaf.color.x + leaf.color.y + leaf.color.z) / 3.0;
    return select(mean, max(mean, 0.05), (leaf.scattering & 3u) == 2u);
}

/**
 * @brief Prepare a single scattering law and filter its roughness after GGX compensation.
 * @param leaf BSDF modified in the local invocation.
 * @param group Incoming direction and path regularization bound.
 */
fn pathPrepareLeaf(leaf: ptr<function, PathSurface>, group: ptr<function, ClosureGroup>) {
    if (*leaf).model == 2u {
        PathPrepareGgx(leaf, dot((*leaf).normal, (*group).hit.view));
        let limit = (*group).roughnessFloor;
        (*leaf).roughness = max((*leaf).roughness, limit);
        if (*leaf).transmission == 0 && (*leaf).absorption.x > 0 {
            (*leaf).absorption.y = max((*leaf).absorption.y, limit);
        }
    }
}

/**
 * @brief Integrate irradiance at the normal of a scattering component.
 * @param view Scene lighting coefficients.
 * @param leaf Surface with its own mapped normal and albedo.
 * @return Diffuse radiance per unit graph weight.
 */
fn pathAmbientLeaf(view: ptr<function, PathView>, leaf: PathSurface) -> vec3f {
    var normal = select(leaf.normal, -leaf.normal, leaf.model == 5u);
    let irradiance = pathAmbient(view, &normal);
    return leaf.color * irradiance * ((1 - leaf.metalness) * (1 - leaf.transmission) / 3.1415927);
}

/**
 * @brief Resolve a material root, accumulating per-lobe emission and selection weights.
 * @param ray Current path segment.
 * @param hit Current surface or area-light endpoint.
 * @param events Incoming ray type and depths.
 * @param view Scene lighting data and roughness filter controls.
 * @param minimumPdf Minimum path density through the previous vertex.
 * @param endpoint Skip receiver lighting at a sampled emitter.
 * @param group Output context for direct evaluation and continuation sampling.
 * @return A prepared single surface or the aggregate with the root emitter density.
 */
fn pathGather(ray: TraceRay, hit: TraceHit, events: vec4u, view: ptr<function, PathView>,
              minimumPdf: f32, endpoint: bool, footprint: f32, group: ptr<function, ClosureGroup>) -> PathSurface {
    var triangle = hit.primitiveIndex;
    let face = PathLoadFaceu1_(&triangle);
    var rootIndex = face.verticesAndMaterial.w;
    let root = PathLoadMaterialu1_(&rootIndex);
    let point = pathFrame(ray, hit, face, u32(root.coverageFlagsModel.z), events, view, footprint);
    (*group).hit = point;
    let filterScale = (*view).gradient[0].w;
    if !endpoint && minimumPdf < filterScale {
        (*group).roughnessFloor = sqrt(0.5 * sqrt(1 - minimumPdf / filterScale));
    }
    var result = pathReadLeaf(point, root);
    if result.model != 4u {
        if !endpoint {
            pathPrepareLeaf(&result, group);
            (*group).ambient = pathAmbientLeaf(view, result);
        }
        return result;
    }

    let header = u32(root.absorption.w);
    let range = vec2u(normalRow(header + 3u).xy);
    (*group).header = header;
    (*group).first = range.x;
    (*group).count = range.y;
    var energy = vec3f(0);
    for (var i = 0u; i < range.y; i++) {
        let weight = pathClosureWeight(group, i);
        if !(weight > 0) {
            continue;
        }
        var index = range.x + i;
        let leaf = pathReadLeaf(point, PathLoadMaterialu1_(&index));
        energy += weight * leaf.emission.xyz;
        if !endpoint {
            (*group).mass += weight * pathImportance(leaf);
            (*group).ambient += weight * pathAmbientLeaf(view, leaf);
        }
    }
    result.emission = vec4f(energy, result.emission.w);
    return result;
}

/**
 * @brief Evaluate all continuous lobes using their lighting weights and proposal densities.
 * @param group Prepared material descriptor, empty for a single surface.
 * @param surface Single BSDF or the selected scatter.
 * @param view Direction toward the previous vertex.
 * @param direction Sampled illumination or continuation direction.
 * @param pdf Receives the normalized mixture density used for MIS.
 * @return Directional response summed over all weighted scattering laws.
 */
fn pathEvaluateGroup(group: ptr<function, ClosureGroup>, surface: ptr<function, PathSurface>,
                     view: ptr<function, vec3f>, direction: ptr<function, vec3f>,
                     pdf: ptr<function, f32>) -> vec3f {
    if (*group).count == 0u {
        return pathEvaluateSingle(surface, view, direction, pdf);
    }
    *pdf = 0.0;
    var energy = vec3f(0);
    for (var i = 0u; i < (*group).count; i++) {
        let weight = pathClosureWeight(group, i);
        if !(weight > 0) {
            continue;
        }
        var index = (*group).first + i;
        var leaf = pathReadLeaf((*group).hit, PathLoadMaterialu1_(&index));
        let mass = weight * pathImportance(leaf);
        if mass > 0 {
            pathPrepareLeaf(&leaf, group);
            var density = 0.0;
            energy += weight * pathEvaluateSingle(&leaf, view, direction, &density);
            *pdf += (mass / (*group).mass) * density;
        }
    }
    return energy;
}

/**
 * @brief Select one proposal and recycle the residual uniform variate.
 * @param group Nonempty mixture of positive total mass.
 * @param variates Random triple with the proposal selector in x.
 * @param selected Receives the local BSDF used to scatter the ray.
 * @return Weight divided by probability for a singular reflection or transmission.
 */
fn pathPick(group: ptr<function, ClosureGroup>, variates: ptr<function, vec3f>,
            selected: ptr<function, PathSurface>) -> f32 {
    var selector = (*variates).x;
    var gain = 0.0;
    for (var i = 0u; i < (*group).count; i++) {
        let weight = pathClosureWeight(group, i);
        if !(weight > 0) {
            continue;
        }
        var index = (*group).first + i;
        let leaf = pathReadLeaf((*group).hit, PathLoadMaterialu1_(&index));
        let probability = weight * pathImportance(leaf) / (*group).mass;
        if probability > 0 {
            *selected = leaf;
            gain = weight / probability;
            (*variates).x = min(selector / probability, 0.99999994);
            if selector < probability {
                break;
            }
            selector -= probability;
        }
    }
    pathPrepareLeaf(selected, group);
    return gain;
}

fn PathMisWeightf1f1_(sampled: ptr<function, f32>, alternative: ptr<function, f32>) -> f32 {
    var ratio_1: f32;

    let _e134 = (*alternative);
    if !((_e134 > 0f)) {
        return 1f;
    }
    let _e137 = (*alternative);
    let _e138 = (*sampled);
    ratio_1 = (_e137 / _e138);
    let _e140 = ratio_1;
    let _e141 = ratio_1;
    return (1f / (1f + (_e140 * _e141)));
}

fn PathEnvironmentPdfvf3b1_(direction_3: ptr<function, vec3<f32>>, uniformEnvironment_1: ptr<function, bool>) -> f32 {
    var azimuth_2: f32;
    var phi_2: f32;
    var local_20: f32;
    var column: u32;
    var row: u32;
    var index_11: u32;
    var previous: f32;
    var local_21: f32;
    var param_179: u32;
    var param_180: u32;
    var param_181: u32;

    let _e144 = (*uniformEnvironment_1);
    if _e144 {
        return 0.07957747f;
    }
    let _e146 = (*direction_3)[2u];
    let _e148 = (*direction_3)[0u];
    azimuth_2 = atan2(_e146, _e148);
    let _e150 = azimuth_2;
    if (_e150 < 0f) {
        let _e152 = azimuth_2;
        local_20 = (_e152 + 6.2831855f);
    } else {
        let _e154 = azimuth_2;
        local_20 = _e154;
    }
    let _e155 = local_20;
    phi_2 = _e155;
    let _e156 = phi_2;
    column = bitcast<u32>(clamp(i32((_e156 * 40.743664f)), 0i, 255i));
    let _e162 = (*direction_3)[1u];
    row = bitcast<u32>(clamp(i32(((_e162 + 1f) * 64f)), 0i, 127i));
    let _e168 = row;
    let _e170 = column;
    index_11 = ((256u * _e168) + _e170);
    let _e172 = index_11;
    if (_e172 == 0u) {
        local_21 = 0f;
    } else {
        let _e174 = index_11;
        param_179 = (_e174 - 1u);
        let _e176 = PathLoadCdfu1_((&param_179));
        local_21 = _e176;
    }
    let _e177 = local_21;
    previous = _e177;
    let _e178 = index_11;
    param_180 = _e178;
    let _e179 = PathLoadCdfu1_((&param_180));
    let _e180 = previous;
    param_181 = 32767u;
    let _e182 = PathLoadCdfu1_((&param_181));
    return (((_e179 - _e180) / _e182) * 2607.5945f);
}

fn PathAtlasTexelu1vi2b1_(atlas: ptr<function, u32>, coordinate_1: ptr<function, vec2<i32>>, rgbm: ptr<function, bool>) -> vec3<f32> {
    var extent: vec2<i32>;
    var point_2: vec2<u32>;
    var pixel_1: u32;
    var start_4: u32;
    var value_5: vec4<f32>;
    var local_22: vec4<f32>;
    var local_23: vec3<f32>;

    let _e141 = (*atlas);
    let _e146 = unnamed_2.sceneWords[(8u + (_e141 * 2u))];
    let _e148 = (*atlas);
    let _e153 = unnamed_2.sceneWords[(9u + (_e148 * 2u))];
    extent = vec2<i32>(bitcast<i32>(_e146), bitcast<i32>(_e153));
    let _e156 = (*coordinate_1);
    let _e157 = extent;
    point_2 = bitcast<vec2<u32>>(clamp(_e156, vec2<i32>(0i, 0i), (_e157 - vec2(1i))));
    let _e163 = point_2[1u];
    let _e165 = extent[0u];
    let _e169 = point_2[0u];
    pixel_1 = ((_e163 * bitcast<u32>(_e165)) + _e169);
    let _e171 = (*atlas);
    let _e175 = unnamed_2.sceneWords[(6u + _e171)];
    start_4 = _e175;
    let _e176 = (*rgbm);
    if _e176 {
        let _e177 = start_4;
        let _e178 = pixel_1;
        let _e182 = unnamed_2.sceneWords[(_e177 + _e178)];
        local_22 = unpack4x8unorm(_e182);
    } else {
        let _e184 = start_4;
        let _e185 = pixel_1;
        let _e190 = unnamed_2.sceneWords[(_e184 + (2u * _e185))];
        let _e191 = unpack2x16float(_e190);
        let _e192 = start_4;
        let _e193 = pixel_1;
        let _e199 = unnamed_2.sceneWords[((_e192 + (2u * _e193)) + 1u)];
        let _e200 = unpack2x16float(_e199);
        local_22 = vec4<f32>(_e191.x, _e191.y, _e200.x, _e200.y);
    }
    let _e206 = local_22;
    value_5 = _e206;
    let _e207 = (*rgbm);
    if _e207 {
        let _e208 = value_5;
        let _e211 = value_5[3u];
        local_23 = (_e208.xyz * (16f * _e211));
    } else {
        let _e214 = value_5;
        local_23 = _e214.xyz;
    }
    let _e216 = local_23;
    return _e216;
}

fn PathAtlasBandu1u1vf2i1i1b1_(atlas_1: ptr<function, u32>, face_1: ptr<function, u32>, uv_2: ptr<function, vec2<f32>>, base_3: ptr<function, i32>, level: ptr<function, i32>, rgbm_1: ptr<function, bool>) -> vec3<f32> {
    var extent_1: i32;
    var stride: i32;
    var left: i32;
    var local_24: i32;
    var top_1: i32;
    var local_25: i32;
    var point_3: vec2<f32>;
    var lower: vec2<i32>;
    var fraction: vec2<f32>;
    var param_182: u32;
    var param_183: vec2<i32>;
    var param_184: bool;
    var param_185: u32;
    var param_186: vec2<i32>;
    var param_187: bool;
    var param_188: u32;
    var param_189: vec2<i32>;
    var param_190: bool;
    var param_191: u32;
    var param_192: vec2<i32>;
    var param_193: bool;

    let _e158 = (*base_3);
    let _e159 = (*level);
    extent_1 = max((_e158 >> bitcast<u32>(_e159)), 1i);
    let _e163 = extent_1;
    stride = (_e163 + 2i);
    let _e165 = (*level);
    if (_e165 < 2i) {
        local_24 = 0i;
    } else {
        let _e167 = (*base_3);
        local_24 = (3i * ((_e167 / 2i) + 2i));
    }
    let _e171 = local_24;
    left = _e171;
    let _e172 = (*level);
    if (_e172 == 0i) {
        local_25 = 0i;
    } else {
        let _e174 = (*base_3);
        local_25 = (2i * (_e174 + 2i));
    }
    let _e177 = local_25;
    top_1 = _e177;
    let _e178 = (*level);
    if (_e178 > 1i) {
        let _e180 = (*base_3);
        let _e182 = extent_1;
        let _e185 = (*level);
        let _e190 = top_1;
        top_1 = (_e190 + (2i * (((_e180 / 2i) - (2i * _e182)) + (2i * (_e185 - 2i)))));
    }
    let _e192 = left;
    let _e193 = (*face_1);
    let _e196 = stride;
    let _e200 = top_1;
    let _e201 = (*face_1);
    let _e204 = stride;
    let _e211 = (*uv_2);
    let _e212 = extent_1;
    point_3 = ((vec2<f32>(f32((_e192 + (bitcast<i32>((_e193 % 3u)) * _e196))), f32((_e200 + (bitcast<i32>((_e201 / 3u)) * _e204)))) + vec2(0.5f)) + (_e211 * f32(_e212)));
    let _e216 = point_3;
    lower = vec2<i32>(floor(_e216));
    let _e219 = point_3;
    let _e220 = lower;
    fraction = (_e219 - vec2<f32>(_e220));
    let _e223 = (*atlas_1);
    param_182 = _e223;
    let _e224 = lower;
    param_183 = _e224;
    let _e225 = (*rgbm_1);
    param_184 = _e225;
    let _e226 = PathAtlasTexelu1vi2b1_((&param_182), (&param_183), (&param_184));
    let _e227 = lower;
    let _e229 = (*atlas_1);
    param_185 = _e229;
    param_186 = (_e227 + vec2<i32>(1i, 0i));
    let _e230 = (*rgbm_1);
    param_187 = _e230;
    let _e231 = PathAtlasTexelu1vi2b1_((&param_185), (&param_186), (&param_187));
    let _e233 = fraction[0u];
    let _e236 = lower;
    let _e238 = (*atlas_1);
    param_188 = _e238;
    param_189 = (_e236 + vec2<i32>(0i, 1i));
    let _e239 = (*rgbm_1);
    param_190 = _e239;
    let _e240 = PathAtlasTexelu1vi2b1_((&param_188), (&param_189), (&param_190));
    let _e241 = lower;
    let _e243 = (*atlas_1);
    param_191 = _e243;
    param_192 = (_e241 + vec2<i32>(1i, 1i));
    let _e244 = (*rgbm_1);
    param_193 = _e244;
    let _e245 = PathAtlasTexelu1vi2b1_((&param_191), (&param_192), (&param_193));
    let _e247 = fraction[0u];
    let _e251 = fraction[1u];
    return mix(mix(_e226, _e231, vec3(_e233)), mix(_e240, _e245, vec3(_e247)), vec3(_e251));
}

fn PathRadiance(tilt: vec2<f32>, atlas_2: ptr<function, u32>, metadata: ptr<function, vec4<f32>>, direction_4: ptr<function, vec3<f32>>, blur: ptr<function, f32>) -> vec3<f32> {
    /*
     * A uniform environment carries linear RGB in the view record.
     */
    if ((*metadata).w == 3.0f) {
        return (*metadata).xyz;
    }
    var rgbm_2: bool;
    var base_4: i32;
    var param_194: u32;
    var param_195: vec2<i32>;
    var param_196: bool;
    var ray_1: vec3<f32>;
    var absolute: vec3<f32>;
    var face_2: u32;
    var uv_3: vec2<f32>;
    var local_26: f32;
    var local_27: f32;
    var local_28: f32;
    var last_1: i32;
    var local_29: i32;
    var lod: f32;
    var level_1: i32;
    var low: vec3<f32>;
    var param_197: u32;
    var param_198: u32;
    var param_199: vec2<f32>;
    var param_200: i32;
    var param_201: i32;
    var param_202: bool;
    var fraction_1: f32;
    var local_30: vec3<f32>;
    var param_203: u32;
    var param_204: u32;
    var param_205: vec2<f32>;
    var param_206: i32;
    var param_207: i32;
    var param_208: bool;
    var phi_4154_: bool;

    let _e167 = (*metadata)[3u];
    rgbm_2 = (_e167 == 2f);
    let _e169 = (*atlas_2);
    let _e174 = unnamed_2.sceneWords[(8u + (_e169 * 2u))];
    base_4 = ((bitcast<i32>(_e174) / 3i) - 2i);
    let _e178 = base_4;
    if (_e178 <= 0i) {
        let _e180 = (*atlas_2);
        param_194 = _e180;
        param_195 = vec2<i32>(0i, 0i);
        let _e181 = rgbm_2;
        param_196 = _e181;
        let _e182 = PathAtlasTexelu1vi2b1_((&param_194), (&param_195), (&param_196));
        let _e184 = (*metadata)[2u];
        return (_e182 * _e184);
    }
    /*
     * Rotate directions before choosing the cube face, including the two
     * tilt components stored in the unused quadratic probe channels.
     */
    let lookupAxis = vec3<f32>(tilt.x, (*metadata).y, tilt.y);
    let turn = 2.0f * cross(lookupAxis, *direction_4);
    ray_1 = *direction_4 + (*metadata).x * turn + cross(lookupAxis, turn);
    let _e211 = ray_1;
    absolute = abs(_e211);
    let _e214 = absolute[0u];
    let _e216 = absolute[1u];
    let _e217 = (_e214 >= _e216);
    phi_4154_ = _e217;
    if _e217 {
        let _e219 = absolute[0u];
        let _e221 = absolute[2u];
        phi_4154_ = (_e219 >= _e221);
    }
    let _e224 = phi_4154_;
    if _e224 {
        let _e226 = ray_1[0u];
        face_2 = select(1u, 0u, (_e226 >= 0f));
        let _e230 = ray_1[0u];
        if (_e230 >= 0f) {
            let _e233 = ray_1[2u];
            local_26 = -(_e233);
        } else {
            let _e236 = ray_1[2u];
            local_26 = _e236;
        }
        let _e237 = local_26;
        let _e239 = ray_1[1u];
        let _e243 = absolute[0u];
        uv_3 = ((vec2<f32>(_e237, -(_e239)) * (0.5f / _e243)) + vec2(0.5f));
    } else {
        let _e249 = absolute[1u];
        let _e251 = absolute[2u];
        if (_e249 >= _e251) {
            let _e254 = ray_1[1u];
            face_2 = select(3u, 2u, (_e254 >= 0f));
            let _e258 = ray_1[0u];
            let _e260 = ray_1[1u];
            if (_e260 >= 0f) {
                let _e263 = ray_1[2u];
                local_27 = _e263;
            } else {
                let _e265 = ray_1[2u];
                local_27 = -(_e265);
            }
            let _e267 = local_27;
            let _e270 = absolute[1u];
            uv_3 = ((vec2<f32>(_e258, _e267) * (0.5f / _e270)) + vec2(0.5f));
        } else {
            let _e276 = ray_1[2u];
            face_2 = select(5u, 4u, (_e276 >= 0f));
            let _e280 = ray_1[2u];
            if (_e280 >= 0f) {
                let _e283 = ray_1[0u];
                local_28 = _e283;
            } else {
                let _e285 = ray_1[0u];
                local_28 = -(_e285);
            }
            let _e287 = local_28;
            let _e289 = ray_1[1u];
            let _e293 = absolute[2u];
            uv_3 = ((vec2<f32>(_e287, -(_e289)) * (0.5f / _e293)) + vec2(0.5f));
        }
    }
    let _e298 = (*atlas_2);
    let _e303 = unnamed_2.sceneWords[(9u + (_e298 * 2u))];
    let _e305 = base_4;
    if (bitcast<i32>(_e303) == (2i * (_e305 + 2i))) {
        local_29 = 0i;
    } else {
        let _e309 = base_4;
        local_29 = max(0i, (firstLeadingBit(_e309) - 3i));
    }
    let _e313 = local_29;
    last_1 = _e313;
    let _e314 = (*blur);
    let _e316 = last_1;
    lod = (clamp(_e314, 0f, 1f) * f32(_e316));
    let _e319 = lod;
    level_1 = i32(_e319);
    let _e321 = (*atlas_2);
    param_197 = _e321;
    let _e322 = face_2;
    param_198 = _e322;
    let _e323 = uv_3;
    param_199 = _e323;
    let _e324 = base_4;
    param_200 = _e324;
    let _e325 = level_1;
    param_201 = _e325;
    let _e326 = rgbm_2;
    param_202 = _e326;
    let _e327 = PathAtlasBandu1u1vf2i1i1b1_((&param_197), (&param_198), (&param_199), (&param_200), (&param_201), (&param_202));
    low = _e327;
    let _e328 = lod;
    let _e329 = level_1;
    fraction_1 = (_e328 - f32(_e329));
    let _e332 = fraction_1;
    if (_e332 > 0f) {
        let _e334 = low;
        let _e335 = level_1;
        let _e337 = (*atlas_2);
        param_203 = _e337;
        let _e338 = face_2;
        param_204 = _e338;
        let _e339 = uv_3;
        param_205 = _e339;
        let _e340 = base_4;
        param_206 = _e340;
        param_207 = (_e335 + 1i);
        let _e341 = rgbm_2;
        param_208 = _e341;
        let _e342 = PathAtlasBandu1u1vf2i1i1b1_((&param_203), (&param_204), (&param_205), (&param_206), (&param_207), (&param_208));
        let _e343 = fraction_1;
        local_30 = mix(_e334, _e342, vec3(_e343));
    } else {
        let _e346 = low;
        local_30 = _e346;
    }
    let _e347 = local_30;
    let _e349 = (*metadata)[2u];
    return (_e347 * _e349);
}

fn IntersectsBoundsstructTraceNodevf4vf41structTraceRayvf4vf41vf3f1_(node: ptr<function, TraceNode>, ray_2: ptr<function, TraceRay>, inverse: ptr<function, vec3<f32>>, limit_1: ptr<function, f32>) -> bool {
    var nearDistance: f32;
    var farDistance: f32;
    var axis_3: i32;
    var origin: f32;
    var direction_5: f32;
    var lower_1: f32;
    var upper: f32;
    var reciprocal: f32;
    var a_3: f32;
    var local_31: f32;
    var b_3: f32;
    var local_32: f32;
    var phi_360_: bool;

    let _e149 = (*ray_2).origin[3u];
    nearDistance = _e149;
    let _e150 = (*limit_1);
    farDistance = _e150;
    axis_3 = 0i;
    loop {
        let _e151 = axis_3;
        if (_e151 < 3i) {
            let _e153 = axis_3;
            let _e156 = (*ray_2).origin[_e153];
            origin = _e156;
            let _e157 = axis_3;
            let _e160 = (*ray_2).direction[_e157];
            direction_5 = _e160;
            let _e161 = direction_5;
            if (_e161 == 0f) {
                let _e163 = origin;
                let _e164 = axis_3;
                let _e167 = (*node).low[_e164];
                let _e168 = (_e163 < _e167);
                phi_360_ = _e168;
                if !(_e168) {
                    let _e170 = origin;
                    let _e171 = axis_3;
                    let _e174 = (*node).high[_e171];
                    phi_360_ = (_e170 > _e174);
                }
                let _e177 = phi_360_;
                if _e177 {
                    return false;
                }
            } else {
                let _e178 = axis_3;
                let _e181 = (*node).low[_e178];
                let _e182 = origin;
                lower_1 = (_e181 - _e182);
                let _e184 = axis_3;
                let _e187 = (*node).high[_e184];
                let _e188 = origin;
                upper = (_e187 - _e188);
                let _e190 = axis_3;
                let _e192 = (*inverse)[_e190];
                reciprocal = _e192;
                let _e193 = reciprocal;
                if (abs(_e193) <= 300000000000000000000000000000000000000f) {
                    let _e196 = lower_1;
                    let _e197 = reciprocal;
                    local_31 = (_e196 * _e197);
                } else {
                    let _e199 = lower_1;
                    let _e200 = direction_5;
                    local_31 = (_e199 / _e200);
                }
                let _e202 = local_31;
                a_3 = _e202;
                let _e203 = reciprocal;
                if (abs(_e203) <= 300000000000000000000000000000000000000f) {
                    let _e206 = upper;
                    let _e207 = reciprocal;
                    local_32 = (_e206 * _e207);
                } else {
                    let _e209 = upper;
                    let _e210 = direction_5;
                    local_32 = (_e209 / _e210);
                }
                let _e212 = local_32;
                b_3 = _e212;
                let _e213 = nearDistance;
                let _e214 = a_3;
                let _e215 = b_3;
                nearDistance = max(_e213, min(_e214, _e215));
                let _e218 = farDistance;
                let _e219 = a_3;
                let _e220 = b_3;
                farDistance = min(_e218, max(_e219, _e220));
            }
            continue;
        } else {
            break;
        }
        continuing {
            let _e223 = axis_3;
            axis_3 = (_e223 + 1i);
        }
    }
    let _e225 = nearDistance;
    let _e226 = farDistance;
    return (_e225 <= _e226);
}

fn QueryCloseststructTraceRayvf4vf41u1_(ray_3: ptr<function, TraceRay>, size_3: ptr<function, u32>) -> TraceHit {
    var hit_2: TraceHit;
    var inverse_1: vec3<f32>;
    var index_12: u32;
    var node_1: TraceNode;
    var param_209: TraceNode;
    var param_210: TraceRay;
    var param_211: vec3<f32>;
    var param_212: f32;
    var id: u32;
    var primitive: TracePrimitive;
    var a_4: vec3<f32>;
    var ab: vec3<f32>;
    var ac: vec3<f32>;
    var p_2: vec3<f32>;
    var determinant: f32;
    var delta: vec3<f32>;
    var q: vec3<f32>;
    var u_2: f32;
    var v_2: f32;
    var t_1: f32;
    var phi_588_: bool;
    var phi_595_: bool;
    var phi_602_: bool;

    let _e155 = (*ray_3).direction[3u];
    hit_2.distance = _e155;
    hit_2.u = 0f;
    hit_2.v = 0f;
    hit_2.primitiveIndex = 4294967295u;
    let _e161 = (*ray_3).direction;
    inverse_1 = (vec3(1f) / _e161.xyz);
    index_12 = 0u;
    loop {
        let _e165 = index_12;
        let _e166 = (*size_3);
        if (_e165 < _e166) {
            let _e168 = index_12;
            let _e171 = unnamed.nodes[_e168];
            node_1.low = _e171.low;
            node_1.high = _e171.high;
            let _e176 = node_1;
            param_209 = _e176;
            let _e177 = (*ray_3);
            param_210 = _e177;
            let _e178 = inverse_1;
            param_211 = _e178;
            let _e180 = hit_2.distance;
            param_212 = _e180;
            let _e181 = IntersectsBoundsstructTraceNodevf4vf41structTraceRayvf4vf41vf3f1_((&param_209), (&param_210), (&param_211), (&param_212));
            if !(_e181) {
                let _e185 = node_1.low[3u];
                index_12 = bitcast<u32>(_e185);
                continue;
            }
            let _e189 = node_1.high[3u];
            id = bitcast<u32>(_e189);
            let _e191 = index_12;
            index_12 = (_e191 + bitcast<u32>(1i));
            let _e194 = id;
            if (_e194 == 4294967295u) {
                continue;
            }
            let _e196 = id;
            let _e199 = unnamed_1.primitives[_e196];
            primitive.a = _e199.a;
            primitive.b = _e199.b;
            primitive.c = _e199.c;
            let _e207 = primitive.a;
            a_4 = _e207.xyz;
            let _e210 = primitive.b;
            let _e212 = a_4;
            ab = (_e210.xyz - _e212);
            let _e215 = primitive.c;
            let _e217 = a_4;
            ac = (_e215.xyz - _e217);
            let _e220 = (*ray_3).direction;
            let _e222 = ac;
            p_2 = cross(_e220.xyz, _e222);
            let _e224 = ab;
            let _e225 = p_2;
            determinant = dot(_e224, _e225);
            let _e227 = determinant;
            if (_e227 == 0f) {
                continue;
            }
            let _e230 = (*ray_3).origin;
            let _e232 = a_4;
            delta = (_e230.xyz - _e232);
            let _e234 = delta;
            let _e235 = ab;
            q = cross(_e234, _e235);
            let _e237 = delta;
            let _e238 = p_2;
            let _e240 = determinant;
            u_2 = (dot(_e237, _e238) / _e240);
            let _e243 = (*ray_3).direction;
            let _e245 = q;
            let _e247 = determinant;
            v_2 = (dot(_e243.xyz, _e245) / _e247);
            let _e249 = ac;
            let _e250 = q;
            let _e252 = determinant;
            t_1 = (dot(_e249, _e250) / _e252);
            let _e254 = u_2;
            let _e256 = v_2;
            let _e258 = ((_e254 >= 0f) && (_e256 >= 0f));
            phi_588_ = _e258;
            if _e258 {
                let _e259 = u_2;
                let _e260 = v_2;
                phi_588_ = ((_e259 + _e260) <= 1f);
            }
            let _e264 = phi_588_;
            phi_595_ = _e264;
            if _e264 {
                let _e265 = t_1;
                let _e268 = (*ray_3).origin[3u];
                phi_595_ = (_e265 >= _e268);
            }
            let _e271 = phi_595_;
            phi_602_ = _e271;
            if _e271 {
                let _e272 = t_1;
                let _e274 = hit_2.distance;
                phi_602_ = (_e272 < _e274);
            }
            let _e277 = phi_602_;
            if _e277 {
                let _e278 = t_1;
                hit_2.distance = _e278;
                let _e280 = u_2;
                hit_2.u = _e280;
                let _e282 = v_2;
                hit_2.v = _e282;
                let _e284 = id;
                hit_2.primitiveIndex = _e284;
            }
            continue;
        } else {
            break;
        }
    }
    let _e286 = hit_2;
    return _e286;
}

fn PathIntersectstructTraceRayvf4vf41u1_(ray_4: ptr<function, TraceRay>, rng_2: ptr<function, u32>, rayFlags: ptr<function, u32>) -> TraceHit {
    var hit_3: TraceHit;
    var param_213: TraceRay;
    var param_214: u32;
    var face_3: PathFace;
    var param_215: u32;
    var material_1: PathMaterial;
    var param_216: u32;
    var flags_2: u32;
    var side: u32;
    var front_2: bool;
    var cutoff: f32;
    var blend: bool;
    var alpha_2: f32;
    var param_217: TraceHit;
    var param_218: vec3<u32>;
    var param_219: vec3<f32>;
    var param_220: u32;
    var param_221: u32;
    var param_222: u32;
    var nearBits: u32;
    var phi_1557_: bool;
    var phi_1620_: bool;
    var phi_1621_: bool;
    var phi_1622_: bool;

    loop {
        let _e155 = (*ray_4).origin[3u];
        let _e158 = (*ray_4).direction[3u];
        if (_e155 < _e158) {
            let _e160 = (*ray_4);
            param_213 = _e160;
            let _e163 = dispatch.tile[3u];
            param_214 = _e163;
            let _e164 = QueryCloseststructTraceRayvf4vf41u1_((&param_213), (&param_214));
            hit_3 = _e164;
            let _e166 = hit_3.primitiveIndex;
            if (_e166 == 4294967295u) {
                let _e168 = hit_3;
                return _e168;
            }
            let _e170 = hit_3.primitiveIndex;
            param_215 = _e170;
            let _e171 = PathLoadFaceu1_((&param_215));
            face_3 = _e171;
            let _e174 = face_3.verticesAndMaterial[3u];
            param_216 = _e174;
            let _e175 = PathLoadMaterialu1_((&param_216));
            material_1 = _e175;
            let _e178 = material_1.coverageFlagsModel[2u];
            flags_2 = u32(_e178);
            let _e180 = flags_2;
            side = (_e180 & 3u);
            let _e183 = (*ray_4).direction;
            let _e186 = face_3.geometricBits;
            front_2 = (dot(_e183.xyz, bitcast<vec4<f32>>(_e186).xyz) < 0f);
            let _e191 = side;
            let _e193 = front_2;
            let _e194 = ((_e191 != 0u) || _e193);
            phi_1557_ = _e194;
            if _e194 {
                let _e195 = side;
                let _e197 = front_2;
                phi_1557_ = ((_e195 != 1u) || !(_e197));
            }
            let _e201 = phi_1557_;
            if _e201 {
                let _e204 = material_1.coverageFlagsModel[0u];
                cutoff = _e204;
                let _e205 = flags_2;
                blend = ((_e205 & 8u) != 0u);
                let _e208 = blend;
                let _e210 = cutoff;
                if (!(_e208) && (_e210 <= 0f)) {
                    let _e213 = hit_3;
                    return _e213;
                }
                let _e216 = material_1.coverageFlagsModel[1u];
                let _e217 = hit_3;
                param_217 = _e217;
                let _e218 = PathBarycentricstructTraceHitf1f1f1u11_((&param_217));
                let _e221 = material_1.transmissionIorThin[3u];
                let _e224 = face_3.verticesAndMaterial;
                param_218 = _e224.xyz;
                param_219 = _e218;
                let _e228 = face_3.geometricBits[3u];
                param_220 = _e228;
                param_221 = u32(_e221);
                let _e229 = PathVertexColorvu3vf3u1u1_((&param_218), (&param_219), (&param_220), (&param_221));
                alpha_2 = (_e216 * _e229.w);
                let _e232 = alpha_2;
                let _e233 = cutoff;
                let _e234 = (_e232 >= _e233);
                phi_1622_ = _e234;
                if _e234 {
                    let _e235 = blend;
                    let _e237 = alpha_2;
                    let _e239 = (!(_e235) || (_e237 >= 1f));
                    phi_1621_ = _e239;
                    if !(_e239) {
                        let _e241 = alpha_2;
                        let _e242 = (_e241 > 0f);
                        phi_1620_ = _e242;
                        if _e242 {
                            let _e243 = (*rng_2);
                            param_222 = _e243;
                            let _e244 = PathRandomu1_((&param_222));
                            let _e245 = param_222;
                            (*rng_2) = _e245;
                            let _e246 = alpha_2;
                            phi_1620_ = (_e244 < _e246);
                        }
                        let _e249 = phi_1620_;
                        phi_1621_ = _e249;
                    }
                    let _e251 = phi_1621_;
                    phi_1622_ = _e251;
                }
                let _e253 = phi_1622_;
                if _e253 {
                    let _e254 = hit_3;
                    return _e254;
                }
                *rayFlags += 512u;
            }
            let _e257 = (*ray_4).origin[3u];
            let _e259 = hit_3.distance;
            nearBits = (bitcast<u32>(max(_e257, _e259)) & 2147483647u);
            let _e263 = nearBits;
            (*ray_4).origin[3u] = bitcast<f32>(max((_e263 + 1u), 8388608u));
            continue;
        } else {
            break;
        }
    }
    let _e271 = (*ray_4).direction[3u];
    return TraceHit(_e271, 0f, 0f, 4294967295u);
}

/*
 * Wrapper for the read-only attribute address used by mesh-light sampling.
 */
fn pathEmitterVertex(index: u32, origin: vec3f) -> vec3f {
    var address = index;
    return PathLoadAttributeu1_(&address).xyz - origin;
}

/*
 * Return barycentrics and area per steradian. The reverse MIS calculation
 * requires only W. Small or coplanar projections retain the planar mapping.
 */
fn pathProjectLight(a: vec3f, b: vec3f, c: vec3f, variates: vec2f, warp: bool) -> vec4f {
    let ab = b-a;
    let ac = c-a;
    let bc = c-b;
    let n = cross(ab,ac);
    let size = max(dot(ab,ab), max(dot(ac,ac),dot(bc,bc))) * dot(n,n);
    let h = dot(n,a);
    let uv = variates - 0.5 * min(variates.x, variates.y);
    let flatLight = vec4f(1.0-uv.x-uv.y, uv, 0.0);
    if !(h*h < size && h*h > 1e-14*size) { return flatLight; }
    let x = normalize(a);
    let y = normalize(b);
    let z = normalize(c);
    let triple = abs(dot(x, cross(y,z)));
    if triple <= 1e-7 { return flatLight; }
    let omega = 2.0 * atan2(triple, 1.0 + dot(x,y) + dot(y,z) + dot(z,x));
    if omega <= 1e-5 { return flatLight; }
    let scale = 0.5 * length(n) / omega;
    if !warp { return vec4f(0,0,0,scale); }

    /*
     * Parameterize the first arc with half the requested spherical area.
     * Intersect the resulting solid-angle sample with the emitter plane.
     */
    let tangent = z - dot(z,x)*x;
    let phi = 0.5 * omega * variates.x;
    let u = sin(phi) * (1.0+dot(x,y));
    let v = cos(phi)*triple - sin(phi)*dot(y,tangent);
    let s = u*u*dot(tangent,tangent);
    let q = ((v*v-s)*x + 2*u*v*tangent) / max(1e-30,v*v+s);
    let projection = clamp(dot(q,y),-1.0,1.0);
    let edge = q - projection*y;
    let cosine = mix(1.0,projection,variates.y);
    let direction = cosine*y + edge*sqrt(max(0.0,1.0-cosine*cosine)/max(dot(edge,edge),1e-30));
    let weights = abs(vec3f(dot(direction,cross(b,c)),dot(direction,cross(c,a)),dot(direction,cross(a,b))));
    return vec4f(weights/max(1e-30,weights.x+weights.y+weights.z),scale);
}

fn IntegrateVulkanPathstructTraceRayvf4vf41u1u1structPathViewvf4vf4vf4vf4vf4vf4vf4vf43vf45vf4vf41u1u1vf3u1_(ray_5: ptr<function, TraceRay>, maxBounces: ptr<function, u32>, lightCount: ptr<function, u32>, view_8: ptr<function, PathView>, pixelSeed: ptr<function, u32>, absoluteSample: ptr<function, u32>, primaryScatter: ptr<function, vec3<f32>>, rng_3: ptr<function, u32>) -> vec4<f32> {
    var radiance: vec3<f32>;
    var throughput: vec3<f32>;
    var absorption_2: vec3<f32>;
    var coverage: f32;
    var scatteringPdf: f32;
    var minimumPdf: f32;
    var hasEnvironment: bool;
    var uniformEnvironment_2: bool;
    var previousLightChoices: u32;
    var emitterCount: u32;
    var local_33: u32;
    var previousEnvironmentChoices: u32;
    var bounce: u32;
    var hit_4: TraceHit;
    var param_223: TraceRay;
    var param_224: u32;
    var param_225: u32;
    var param_226: vec4<f32>;
    var param_227: vec3<f32>;
    var param_228: f32;
    var weight_1: f32;
    var local_34: f32;
    var param_229: vec3<f32>;
    var param_230: bool;
    var param_231: f32;
    var param_232: f32;
    var param_233: vec3<f32>;
    var param_234: f32;
    var param_235: u32;
    var param_236: vec4<f32>;
    var param_237: vec3<f32>;
    var param_238: f32;
    var param_239: vec3<f32>;
    var param_240: f32;
    var surface_14: PathSurface;
    var weight_2: f32;
    var cosine_4: f32;
    var pdf_4: f32;
    var param_243: f32;
    var param_244: f32;
    var sampleEnvironment: bool;
    var lightChoices: u32;
    var lightTriangle: u32;
    var viewDirection: vec3<f32>;
    var direct: vec3<f32>;
    var light_4: u32;
    var shift: u32;
    var param_249: u32;
    var lightSequence: u32;
    var selector_3: f32;
    var param_250: u32;
    var shadow_1: TraceRay;
    var param_251: PathSurface;
    var param_252: vec3<f32>;
    var param_253: PathLight;
    var param_254: vec3<f32>;
    var param_255: TraceRay;
    var param_256: u32;
    var start_5: u32;
    var lo_1: u32;
    var hi: u32;
    var selector_4: f32;
    var param_257: u32;
    var mid_1: u32;
    var param_258: u32;
    var entry: vec4<f32>;
    var param_259: u32;
    var pos: u32;
    var source: PathFace;
    var param_260: u32;
    var lamp: PathMaterial;
    var param_261: u32;
    var ids_2: vec3<u32>;
    var u_3: f32;
    var param_262: u32;
    var v_3: f32;
    var param_263: u32;
    var bary: vec3<f32>;
    var delta_1: vec3<f32>;
    var distanceToLight: f32;
    var param_267: f32;
    var direction_6: vec3<f32>;
    var cosine_5: f32;
    var flags_3: u32;
    var side_1: u32;
    var emitted: vec4<f32>;
    var param_268: u32;
    var param_269: vec3<u32>;
    var param_270: vec3<f32>;
    var alpha_3: f32;
    var param_271: vec3<u32>;
    var param_272: vec3<f32>;
    var param_273: u32;
    var param_274: u32;
    var opacity: f32;
    var local_35: f32;
    var local_36: f32;
    var pdf_5: f32;
    var response_3: vec3<f32>;
    var bsdfPdf: f32;
    var param_275: PathSurface;
    var param_276: vec3<f32>;
    var param_277: vec3<f32>;
    var param_278: f32;
    var weight_3: f32;
    var local_37: f32;
    var param_279: f32;
    var param_280: f32;
    var medium_1: vec3<f32>;
    var param_281: PathSurface;
    var param_282: vec3<f32>;
    var local_38: vec3<f32>;
    var local_39: vec3<f32>;
    var param_283: vec3<f32>;
    var param_284: f32;
    var param_285: PathSurface;
    var param_286: vec3<f32>;
    var param_287: f32;
    var direction_7: vec3<f32>;
    var param_288: u32;
    var param_289: bool;
    var pdf_6: f32;
    var param_290: vec3<f32>;
    var param_291: bool;
    var response_4: vec3<f32>;
    var brdfPdf: f32;
    var param_292: PathSurface;
    var param_293: vec3<f32>;
    var param_294: vec3<f32>;
    var param_295: f32;
    var weight_4: f32;
    var local_40: f32;
    var param_296: f32;
    var param_297: f32;
    var medium_2: vec3<f32>;
    var param_298: PathSurface;
    var param_299: vec3<f32>;
    var local_41: vec3<f32>;
    var local_42: vec3<f32>;
    var param_300: vec3<f32>;
    var param_301: f32;
    var param_302: u32;
    var param_303: vec4<f32>;
    var param_304: vec3<f32>;
    var param_305: f32;
    var param_306: PathSurface;
    var param_307: vec3<f32>;
    var param_308: f32;
    var continues: bool;
    var dielectric: bool;
    var param_309: u32;
    var variates_2: vec3<f32>;
    var local_43: f32;
    var param_310: u32;
    var param_311: u32;
    var param_312: u32;
    var param_313: u32;
    var scatter: PathScatter;
    var local_44: PathScatter;
    var param_314: PathSurface;
    var param_315: vec3<f32>;
    var param_316: vec3<f32>;
    var param_317: PathSurface;
    var param_318: vec3<f32>;
    var param_319: vec3<f32>;
    var next: vec3<f32>;
    var response_5: vec3<f32>;
    var pdf_7: f32;
    var param_320: PathSurface;
    var param_321: vec3<f32>;
    var param_322: vec3<f32>;
    var param_323: f32;
    var param_324: PathSurface;
    var param_325: vec3<f32>;
    var local_45: vec3<f32>;
    var peak: f32;
    var param_326: f32;
    var survive: f32;
    var param_327: u32;
    var param_328: PathSurface;
    var param_329: vec3<f32>;
    var param_330: f32;
    var blocker: u32;
    var param_331: TraceRay;
    var param_332: u32;
    var phi_4560_: bool;
    var phi_4566_: bool;
    var phi_4717_: bool;
    var phi_4833_: bool;
    var phi_4959_: bool;
    var phi_5102_: bool;
    var phi_5134_: bool;
    var phi_5142_: bool;
    var phi_5399_: bool;
    var phi_5409_: bool;
    var phi_5530_: bool;
    var phi_5579_: bool;

    radiance = vec3<f32>(0f, 0f, 0f);
    throughput = vec3<f32>(1f, 1f, 1f);
    absorption_2 = vec3<f32>(0f, 0f, 0f);
    coverage = 0f;
    scatteringPdf = 0f;
    let _e340 = (*view_8).gradient[0i][3u];
    minimumPdf = _e340;
    let _e343 = dispatch.sampling[3u];
    hasEnvironment = ((_e343 & 4u) != 0u);
    let _e346 = hasEnvironment;
    phi_4560_ = _e346;
    if _e346 {
        let _e349 = unnamed_2.sceneWords[8i];
        phi_4560_ = (_e349 == 1u);
    }
    let _e352 = phi_4560_;
    phi_4566_ = _e352;
    if _e352 {
        let _e355 = unnamed_2.sceneWords[9i];
        phi_4566_ = (_e355 == 1u);
    }
    let _e358 = phi_4566_;
    uniformEnvironment_2 = _e358;
    previousLightChoices = 0u;
    let _e361 = dispatch.sampling[3u];
    if ((_e361 & 128u) != 0u) {
        let _e367 = (*view_8).gradient[2i][3u];
        local_33 = u32(_e367);
    } else {
        local_33 = 0u;
    }
    let _e369 = local_33;
    emitterCount = _e369;
    previousEnvironmentChoices = 0u;
    /*
     * Pack flags and Transparent Depth in X, then diffuse, glossy and
     * transmission depths in YZW. Each sample begins on the camera.
     */
    var spacingRow = unnamed_2.sceneWords[0] + 68u;
    let spacing = PathReadVectoru1_(&spacingRow).xy;
    var spread = 0.0;
    var footprint = abs(spacing.x);
    if spacing.x != 0 && (*view_8).rightOrtho.w <= 0 {
        footprint = 0;
        var d = (*ray_5).direction.xyz;
        var plane = d * ((*view_8).eyeNear.w / dot(d, (*view_8).forwardFar.xyz));
        if (*view_8).rightOrtho.w < 0 {
            plane += ((*ray_5).origin.xyz - (*view_8).eyeNear.xyz) * ((*view_8).eyeNear.w / (*view_8).curvature[4].w);
            d = normalize(plane);
        }
        let du = normalize(plane + (*view_8).rightOrtho.xyz * spacing.x);
        let dv = normalize(plane + (*view_8).up.xyz * spacing.y);
        spread = 0.5 * (distance(du,d) + distance(dv,d));
    }
    var events = vec4u(1u, 0u, 0u, 0u);
    bounce = 0u;
    loop {
        let _e370 = bounce;
        let _e371 = (*maxBounces);
        if (_e370 <= _e371) {
            let _e373 = (*ray_5);
            param_223 = _e373;
            let _e374 = (*rng_3);
            param_224 = _e374;
            var hitFlags = events.x;
            let _e375 = PathIntersectstructTraceRayvf4vf41u1_(&param_223, &param_224, &hitFlags);
            events.x = hitFlags;
            let _e376 = param_224;
            (*rng_3) = _e376;
            hit_4 = _e375;
            let _e378 = hit_4.primitiveIndex;
            if (_e378 == 4294967295u) {
                let _e380 = bounce;
                if (_e380 == 0u) {
                    let _e384 = dispatch.sampling[3u];
                    if ((_e384 & 8u) != 0u) {
                        param_225 = 1u;
                        let _e388 = (*view_8).sky;
                        param_226 = _e388;
                        let _e390 = (*ray_5).direction;
                        param_227 = _e390.xyz;
                        let _e394 = (*view_8).up[3u];
                        param_228 = _e394;
                        let _e395 = PathRadiance(vec2<f32>((*view_8).curvature[2].w, (*view_8).curvature[3].w), (&param_225), (&param_226), (&param_227), (&param_228));
                        return vec4<f32>(_e395.x, _e395.y, _e395.z, 1f);
                    }
                    let _e401 = (*view_8).background;
                    let _e405 = (*view_8).background[3u];
                    let _e406 = (_e401.xyz * _e405);
                    let _e409 = (*view_8).background[3u];
                    return vec4<f32>(_e406.x, _e406.y, _e406.z, _e409);
                }
                let _e414 = hasEnvironment;
                if _e414 {
                    let _e415 = scatteringPdf;
                    let _e417 = previousEnvironmentChoices;
                    if ((_e415 > 0f) && (_e417 > 0u)) {
                        let _e421 = (*ray_5).direction;
                        param_229 = _e421.xyz;
                        let _e423 = uniformEnvironment_2;
                        param_230 = _e423;
                        let _e424 = PathEnvironmentPdfvf3b1_((&param_229), (&param_230));
                        let _e425 = previousEnvironmentChoices;
                        let _e428 = scatteringPdf;
                        param_231 = _e428;
                        param_232 = (_e424 / f32(_e425));
                        let _e429 = PathMisWeightf1f1_((&param_231), (&param_232));
                        local_34 = _e429;
                    } else {
                        local_34 = 1f;
                    }
                    let _e430 = local_34;
                    weight_1 = _e430;
                    let _e431 = throughput;
                    let _e432 = absorption_2;
                    param_233 = _e432;
                    let _e435 = (*ray_5).direction[3u];
                    param_234 = _e435;
                    let _e436 = PathTransmittancevf3f1_((&param_233), (&param_234));
                    param_235 = 0u;
                    let _e439 = (*view_8).environment;
                    param_236 = _e439;
                    let _e441 = (*ray_5).direction;
                    param_237 = _e441.xyz;
                    param_238 = 0f;
                    let _e443 = PathRadiance(vec2<f32>((*view_8).curvature[0].w, (*view_8).curvature[1].w), (&param_235), (&param_236), (&param_237), (&param_238));
                    let _e445 = weight_1;
                    let _e447 = radiance;
                    radiance = (_e447 + (((_e431 * _e436) * _e443) * _e445));
                }
                break;
            }
            coverage = 1f;
            let _e449 = absorption_2;
            param_239 = _e449;
            let _e451 = hit_4.distance;
            param_240 = _e451;
            let _e452 = PathTransmittancevf3f1_((&param_239), (&param_240));
            let _e453 = throughput;
            throughput = (_e453 * _e452);
            var group: ClosureGroup;
            footprint += spread * hit_4.distance;
            surface_14 = pathGather(*ray_5, hit_4, events, view_8, minimumPdf, false, footprint, &group);
            let _e458 = emitterCount;
            let _e459 = (_e458 > 0u);
            phi_4717_ = _e459;
            if _e459 {
                let _e462 = surface_14.emission[3u];
                phi_4717_ = (_e462 > 0f);
            }
            let _e465 = phi_4717_;
            if _e465 {
                weight_2 = 1f;
                let _e467 = surface_14.geometric;
                let _e469 = (*ray_5).direction;
                cosine_4 = abs(dot(_e467, _e469.xyz));
                let _e473 = scatteringPdf;
                let _e475 = previousLightChoices;
                let _e478 = cosine_4;
                if (((_e473 > 0f) && (_e475 > 0u)) && (_e478 > 0.00000001f)) {
                    var primitive = hit_4.primitiveIndex;
                    let indices = PathLoadFaceu1_(&primitive).verticesAndMaterial.xyz;
                    var firstEntry = u32((*view_8).gradient[1].w);
                    let positions = u32(PathLoadAttributeu1_(&firstEntry).z);
                    let origin = (*ray_5).origin.xyz;
                    let gain = pathProjectLight(pathEmitterVertex(positions + indices.x, origin),
                                                pathEmitterVertex(positions + indices.y, origin),
                                                pathEmitterVertex(positions + indices.z, origin),
                                                vec2f(0), false).w;
                    pdf_4 = surface_14.emission.w * select(hit_4.distance * hit_4.distance / cosine_4,
                                                           gain, gain > 0);
                    let _e492 = pdf_4;
                    let _e493 = previousLightChoices;
                    let _e496 = scatteringPdf;
                    param_243 = _e496;
                    param_244 = (_e492 / f32(_e493));
                    let _e497 = PathMisWeightf1f1_((&param_243), (&param_244));
                    weight_2 = _e497;
                }
                let _e498 = throughput;
                let _e500 = surface_14.emission;
                let _e503 = weight_2;
                let _e505 = radiance;
                radiance = (_e505 + ((_e498 * _e500.xyz) * _e503));
            }
            let _e508 = surface_14.model;
            if (_e508 == 0u) {
                let _e510 = throughput;
                let _e512 = surface_14.color;
                let _e514 = radiance;
                radiance = (_e514 + (_e510 * _e512));
                break;
            }
            if group.count != 0u && !(group.mass > 0) {
                break;
            }
            let _e555 = hasEnvironment;
            phi_4833_ = _e555;
            if _e555 {
                let _e556 = uniformEnvironment_2;
                let _e558 = bounce;
                let _e559 = (*maxBounces);
                phi_4833_ = (!(_e556) || (_e558 == _e559));
            }
            let _e563 = phi_4833_;
            sampleEnvironment = _e563;
            let _e564 = (*lightCount);
            let _e565 = sampleEnvironment;
            let _e568 = emitterCount;
            lightChoices = ((_e564 + select(0u, 1u, _e565)) + select(0u, 1u, (_e568 > 0u)));
            let _e572 = lightChoices;
            previousLightChoices = _e572;
            lightTriangle = 4294967295u;
            let _e573 = sampleEnvironment;
            let _e574 = lightChoices;
            previousEnvironmentChoices = select(0u, _e574, _e573);
            let _e577 = (*ray_5).direction;
            viewDirection = -(_e577.xyz);
            radiance += throughput * group.ambient;
            direct = vec3<f32>(0f, 0f, 0f);
            let _e600 = lightChoices;
            if (_e600 > 0u) {
                light_4 = 0u;
                let _e602 = lightChoices;
                if (_e602 > 1u) {
                    let _e604 = (*pixelSeed);
                    let _e605 = bounce;
                    let _e609 = (*absoluteSample);
                    param_249 = ((_e604 ^ ((_e605 + 1u) * 2769414579u)) ^ ((_e609 >> bitcast<u32>(4u)) * 1757159915u));
                    let _e614 = PathPermuteu1_((&param_249));
                    shift = _e614;
                    let _e615 = (*absoluteSample);
                    let _e616 = (*absoluteSample);
                    let _e620 = (*absoluteSample);
                    lightSequence = reverseBits(((_e615 ^ (_e616 >> bitcast<u32>(1u))) ^ (_e620 >> bitcast<u32>(2u))));
                    let _e625 = shift;
                    let _e626 = lightSequence;
                    selector_3 = (f32(((_e625 ^ _e626) >> bitcast<u32>(8u))) * 0.000000059604645f);
                    let _e632 = selector_3;
                    let _e633 = lightChoices;
                    let _e637 = lightChoices;
                    light_4 = min(u32((_e632 * f32(_e633))), (_e637 - 1u));
                }
                let _e640 = light_4;
                let _e641 = (*lightCount);
                if (_e640 < _e641) {
                    let _e643 = throughput;
                    let _e644 = light_4;
                    param_250 = _e644;
                    let _e645 = PathLoadLightu1_((&param_250));
                    let _e646 = surface_14;
                    param_251 = _e646;
                    let _e647 = viewDirection;
                    param_252 = _e647;
                    param_253 = _e645;
                    let _e648 = absorption_2;
                    param_254 = _e648;
                    let _e649 = (*rng_3);
                    param_256 = _e649;
                    let _e650 = pathDirect(&group, (&param_251), (&param_252), (&param_253), (&param_254), (&param_255), (&param_256));
                    let _e651 = param_255;
                    shadow_1 = _e651;
                    let _e652 = param_256;
                    (*rng_3) = _e652;
                    let _e654 = lightChoices;
                    direct = ((_e643 * _e650) * f32(_e654));
                } else {
                    let _e657 = emitterCount;
                    let _e658 = (_e657 > 0u);
                    phi_4959_ = _e658;
                    if _e658 {
                        let _e659 = light_4;
                        let _e661 = lightChoices;
                        phi_4959_ = ((_e659 + 1u) == _e661);
                    }
                    let _e664 = phi_4959_;
                    if _e664 {
                        let _e668 = (*view_8).gradient[1i][3u];
                        start_5 = u32(_e668);
                        lo_1 = 0u;
                        let _e670 = emitterCount;
                        hi = (_e670 - 1u);
                        let _e672 = (*rng_3);
                        param_257 = _e672;
                        let _e673 = PathRandomu1_((&param_257));
                        let _e674 = param_257;
                        (*rng_3) = _e674;
                        selector_4 = _e673;
                        loop {
                            let _e675 = lo_1;
                            let _e676 = hi;
                            if (_e675 < _e676) {
                                let _e678 = lo_1;
                                let _e679 = hi;
                                mid_1 = ((_e678 + _e679) / 2u);
                                let _e682 = start_5;
                                let _e683 = mid_1;
                                param_258 = (_e682 + _e683);
                                let _e685 = PathLoadAttributeu1_((&param_258));
                                let _e687 = selector_4;
                                if (_e685.x > _e687) {
                                    let _e689 = mid_1;
                                    hi = _e689;
                                } else {
                                    let _e690 = mid_1;
                                    lo_1 = (_e690 + 1u);
                                }
                                continue;
                            } else {
                                break;
                            }
                        }
                        let _e692 = start_5;
                        let _e693 = lo_1;
                        param_259 = (_e692 + _e693);
                        let _e695 = PathLoadAttributeu1_((&param_259));
                        entry = _e695;
                        let _e697 = entry[1u];
                        lightTriangle = u32(_e697);
                        let _e700 = entry[2u];
                        pos = u32(_e700);
                        let _e702 = lightTriangle;
                        param_260 = _e702;
                        let _e703 = PathLoadFaceu1_((&param_260));
                        source = _e703;
                        let _e706 = source.verticesAndMaterial[3u];
                        param_261 = _e706;
                        let _e707 = PathLoadMaterialu1_((&param_261));
                        lamp = _e707;
                        let _e709 = source.verticesAndMaterial;
                        ids_2 = _e709.xyz;
                        let _e711 = (*rng_3);
                        param_262 = _e711;
                        let _e712 = PathRandomu1_((&param_262));
                        let _e713 = param_262;
                        (*rng_3) = _e713;
                        u_3 = _e712;
                        let _e714 = (*rng_3);
                        param_263 = _e714;
                        let _e715 = PathRandomu1_((&param_263));
                        let _e716 = param_263;
                        (*rng_3) = _e716;
                        v_3 = _e715;
                        let a = pathEmitterVertex(pos + ids_2.x, surface_14.position);
                        let b = pathEmitterVertex(pos + ids_2.y, surface_14.position);
                        let c = pathEmitterVertex(pos + ids_2.z, surface_14.position);
                        let projected = pathProjectLight(a,b,c,vec2f(u_3,v_3),true);
                        bary = projected.xyz;
                        u_3 = bary.y;
                        v_3 = bary.z;
                        delta_1 = a*bary.x + b*bary.y + c*bary.z;
                        let _e764 = delta_1;
                        distanceToLight = length(_e764);
                        let _e766 = distanceToLight;
                        let _e767 = (_e766 > 0.000001f);
                        phi_5102_ = _e767;
                        if _e767 {
                            let _e768 = distanceToLight;
                            param_267 = _e768;
                            let _e769 = PathIsFinitef1_((&param_267));
                            phi_5102_ = _e769;
                        }
                        let _e771 = phi_5102_;
                        if _e771 {
                            let _e772 = delta_1;
                            let _e773 = distanceToLight;
                            direction_6 = (_e772 / vec3(_e773));
                            let _e777 = source.geometricBits;
                            let _e780 = direction_6;
                            cosine_5 = dot(bitcast<vec4<f32>>(_e777).xyz, _e780);
                            let _e784 = lamp.coverageFlagsModel[2u];
                            flags_3 = u32(_e784);
                            let _e786 = flags_3;
                            side_1 = (_e786 & 3u);
                            let _e788 = cosine_5;
                            let _e790 = (abs(_e788) > 0.00000001f);
                            phi_5134_ = _e790;
                            if _e790 {
                                let _e791 = side_1;
                                let _e793 = cosine_5;
                                phi_5134_ = ((_e791 != 0u) || (_e793 < 0f));
                            }
                            let _e797 = phi_5134_;
                            phi_5142_ = _e797;
                            if _e797 {
                                let _e798 = side_1;
                                let _e800 = cosine_5;
                                phi_5142_ = ((_e798 != 1u) || (_e800 > 0f));
                            }
                            let _e804 = phi_5142_;
                            if _e804 {
                                let _e807 = lamp.absorption[3u];
                                param_268 = u32(_e807);
                                let _e809 = ids_2;
                                param_269 = _e809;
                                let _e810 = bary;
                                param_270 = _e810;
                                let _e811 = PathEmissionu1vu3vf3_((&param_268), (&param_269), (&param_270));
                                emitted = _e811;
                                if (flags_3 & 16u) != 0u || lamp.coverageFlagsModel.w == 4 {
                                    var probe = TraceRay(vec4f(surface_14.position, 0),
                                                         vec4f(direction_6, distanceToLight));
                                    var sampleHit = TraceHit(distanceToLight, u_3, v_3, lightTriangle);
                                    let endpoint = vec4u((events.x & ~511u) | 256u, events.yzw);
                                    var sourceGroup: ClosureGroup;
                                    let lightFrame = pathGather(probe, sampleHit, endpoint, view_8,
                                                                minimumPdf, true, footprint, &sourceGroup);
                                    emitted = lightFrame.emission;
                                }
                                let _e814 = lamp.coverageFlagsModel[1u];
                                let _e817 = lamp.transmissionIorThin[3u];
                                let _e819 = ids_2;
                                param_271 = _e819;
                                let _e820 = bary;
                                param_272 = _e820;
                                let _e823 = source.geometricBits[3u];
                                param_273 = _e823;
                                param_274 = u32(_e817);
                                let _e824 = PathVertexColorvu3vf3u1u1_((&param_271), (&param_272), (&param_273), (&param_274));
                                alpha_3 = (_e814 * _e824.w);
                                let _e827 = alpha_3;
                                let _e830 = lamp.coverageFlagsModel[0u];
                                if (_e827 < _e830) {
                                    local_35 = 0f;
                                } else {
                                    let _e832 = flags_3;
                                    if ((_e832 & 8u) != 0u) {
                                        let _e835 = alpha_3;
                                        local_36 = clamp(_e835, 0f, 1f);
                                    } else {
                                        local_36 = 1f;
                                    }
                                    let _e837 = local_36;
                                    local_35 = _e837;
                                }
                                let _e838 = local_35;
                                opacity = _e838;
                                pdf_5 = emitted.w * select(distanceToLight*distanceToLight/abs(cosine_5),
                                                         projected.w, projected.w > 0);
                                let _e848 = pdf_5;
                                if (_e848 > 0f) {
                                    let _e850 = surface_14;
                                    param_275 = _e850;
                                    let _e851 = viewDirection;
                                    param_276 = _e851;
                                    let _e852 = direction_6;
                                    param_277 = _e852;
                                    let _e853 = pathEvaluateGroup(&group, (&param_275), (&param_276), (&param_277), (&param_278));
                                    let _e854 = param_278;
                                    bsdfPdf = _e854;
                                    response_3 = _e853;
                                    let _e855 = bounce;
                                    let _e856 = (*maxBounces);
                                    if (_e855 < _e856) {
                                        let _e858 = pdf_5;
                                        let _e859 = lightChoices;
                                        param_279 = (_e858 / f32(_e859));
                                        let _e862 = bsdfPdf;
                                        param_280 = _e862;
                                        let _e863 = PathMisWeightf1f1_((&param_279), (&param_280));
                                        local_37 = _e863;
                                    } else {
                                        local_37 = 1f;
                                    }
                                    let _e864 = local_37;
                                    weight_3 = _e864;
                                    let _e865 = surface_14;
                                    param_281 = _e865;
                                    let _e866 = direction_6;
                                    param_282 = _e866;
                                    let _e867 = PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_((&param_281), (&param_282));
                                    if _e867 {
                                        let _e869 = surface_14.front;
                                        if _e869 {
                                            let _e871 = surface_14.absorption;
                                            local_39 = _e871;
                                        } else {
                                            local_39 = vec3<f32>(0f, 0f, 0f);
                                        }
                                        let _e872 = local_39;
                                        local_38 = _e872;
                                    } else {
                                        let _e873 = absorption_2;
                                        local_38 = _e873;
                                    }
                                    let _e874 = local_38;
                                    medium_1 = _e874;
                                    let _e875 = throughput;
                                    let _e876 = response_3;
                                    let _e878 = medium_1;
                                    param_283 = _e878;
                                    let _e879 = distanceToLight;
                                    param_284 = _e879;
                                    let _e880 = PathTransmittancevf3f1_((&param_283), (&param_284));
                                    let _e882 = emitted;
                                    let _e885 = opacity;
                                    let _e886 = weight_3;
                                    let _e888 = lightChoices;
                                    let _e891 = pdf_5;
                                    direct = ((((_e875 * _e876) * _e880) * _e882.xyz) * (((_e885 * _e886) * f32(_e888)) / _e891));
                                    let _e894 = surface_14;
                                    param_285 = _e894;
                                    let _e895 = direction_6;
                                    param_286 = _e895;
                                    let _e896 = distanceToLight;
                                    param_287 = _e896;
                                    let _e897 = PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_((&param_285), (&param_286), (&param_287));
                                    shadow_1 = _e897;
                                }
                            }
                        }
                    } else {
                        let _e898 = (*rng_3);
                        param_288 = _e898;
                        let _e899 = uniformEnvironment_2;
                        param_289 = _e899;
                        let _e900 = PathSampleEnvironmentu1b1_((&param_288), (&param_289));
                        let _e901 = param_288;
                        (*rng_3) = _e901;
                        direction_7 = _e900;
                        let _e902 = direction_7;
                        param_290 = _e902;
                        let _e903 = uniformEnvironment_2;
                        param_291 = _e903;
                        let _e904 = PathEnvironmentPdfvf3b1_((&param_290), (&param_291));
                        pdf_6 = _e904;
                        let _e905 = pdf_6;
                        if (_e905 > 0f) {
                            let _e907 = surface_14;
                            param_292 = _e907;
                            let _e908 = viewDirection;
                            param_293 = _e908;
                            let _e909 = direction_7;
                            param_294 = _e909;
                            let _e910 = pathEvaluateGroup(&group, (&param_292), (&param_293), (&param_294), (&param_295));
                            let _e911 = param_295;
                            brdfPdf = _e911;
                            response_4 = _e910;
                            let _e912 = bounce;
                            let _e913 = (*maxBounces);
                            if (_e912 < _e913) {
                                let _e915 = pdf_6;
                                let _e916 = lightChoices;
                                param_296 = (_e915 / f32(_e916));
                                let _e919 = brdfPdf;
                                param_297 = _e919;
                                let _e920 = PathMisWeightf1f1_((&param_296), (&param_297));
                                local_40 = _e920;
                            } else {
                                local_40 = 1f;
                            }
                            let _e921 = local_40;
                            weight_4 = _e921;
                            let _e922 = surface_14;
                            param_298 = _e922;
                            let _e923 = direction_7;
                            param_299 = _e923;
                            let _e924 = PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_((&param_298), (&param_299));
                            if _e924 {
                                let _e926 = surface_14.front;
                                if _e926 {
                                    let _e928 = surface_14.absorption;
                                    local_42 = _e928;
                                } else {
                                    local_42 = vec3<f32>(0f, 0f, 0f);
                                }
                                let _e929 = local_42;
                                local_41 = _e929;
                            } else {
                                let _e930 = absorption_2;
                                local_41 = _e930;
                            }
                            let _e931 = local_41;
                            medium_2 = _e931;
                            let _e932 = throughput;
                            let _e933 = response_4;
                            let _e936 = medium_2;
                            param_300 = _e936;
                            param_301 = pathRayLimit;
                            let _e937 = PathTransmittancevf3f1_((&param_300), (&param_301));
                            param_302 = 0u;
                            let _e940 = (*view_8).environment;
                            param_303 = _e940;
                            let _e941 = direction_7;
                            param_304 = _e941;
                            param_305 = 0f;
                            let _e942 = PathRadiance(vec2<f32>((*view_8).curvature[0].w, (*view_8).curvature[1].w), (&param_302), (&param_303), (&param_304), (&param_305));
                            let _e944 = weight_4;
                            let _e945 = lightChoices;
                            let _e948 = pdf_6;
                            direct = ((((_e932 * _e933) * _e937) * _e942) * ((_e944 * f32(_e945)) / _e948));
                            let _e952 = surface_14;
                            param_306 = _e952;
                            let _e953 = direction_7;
                            param_307 = _e953;
                            param_308 = pathRayLimit;
                            let _e954 = PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_((&param_306), (&param_307), (&param_308));
                            shadow_1 = _e954;
                        }
                    }
                }
            }
            let _e955 = bounce;
            let _e956 = (*maxBounces);
            continues = (_e955 < _e956);
            let _e958 = continues;
            if _e958 {
                let _e961 = dispatch.sampling[3u];
                let _e963 = ((_e961 & 2u) != 0u);
                phi_5399_ = _e963;
                if _e963 {
                    let _e965 = surface_14.transmission;
                    phi_5399_ = (_e965 > 0f);
                }
                let _e968 = phi_5399_;
                phi_5409_ = _e968;
                if _e968 {
                    let _e969 = (*rng_3);
                    param_309 = _e969;
                    let _e970 = PathRandomu1_((&param_309));
                    let _e971 = param_309;
                    (*rng_3) = _e971;
                    let _e973 = surface_14.transmission;
                    phi_5409_ = (_e970 < _e973);
                }
                let _e976 = phi_5409_;
                dielectric = _e976;
                let _e977 = (*primaryScatter);
                variates_2 = _e977;
                let _e978 = bounce;
                if (_e978 > 0u) {
                    let _e980 = bounce;
                    if (_e980 == 1u) {
                        let _e982 = (*pixelSeed);
                        param_310 = (_e982 ^ 2496678331u);
                        let _e984 = PathPermuteu1_((&param_310));
                        let _e985 = (*absoluteSample);
                        local_43 = (f32(((_e984 + (_e985 * 1779033703u)) >> bitcast<u32>(8u))) * 0.000000059604645f);
                    } else {
                        let _e992 = (*rng_3);
                        param_311 = _e992;
                        let _e993 = PathRandomu1_((&param_311));
                        let _e994 = param_311;
                        (*rng_3) = _e994;
                        local_43 = _e993;
                    }
                    let _e995 = local_43;
                    variates_2[0u] = _e995;
                    let _e997 = (*rng_3);
                    param_312 = _e997;
                    let _e998 = PathRandomu1_((&param_312));
                    let _e999 = param_312;
                    (*rng_3) = _e999;
                    variates_2[1u] = _e998;
                    let _e1001 = (*rng_3);
                    param_313 = _e1001;
                    let _e1002 = PathRandomu1_((&param_313));
                    let _e1003 = param_313;
                    (*rng_3) = _e1003;
                    variates_2[2u] = _e1002;
                }
                var deltaGain = 1.0;
                if group.count != 0u {
                    deltaGain = pathPick(&group, &variates_2, &surface_14);
                    dielectric = surface_14.transmission > 0 && PathRandomu1_(rng_3) < surface_14.transmission;
                }
                var choseDiffuse = false;
                let _e1005 = dielectric;
                if _e1005 {
                    let _e1006 = surface_14;
                    param_314 = _e1006;
                    let _e1007 = viewDirection;
                    param_315 = _e1007;
                    let _e1008 = variates_2;
                    param_316 = _e1008;
                    let _e1009 = PathSampleDielectricstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3_((&param_314), (&param_315), (&param_316));
                    local_44 = _e1009;
                } else {
                    let _e1010 = surface_14;
                    param_317 = _e1010;
                    let _e1011 = viewDirection;
                    param_318 = _e1011;
                    let _e1012 = variates_2;
                    param_319 = _e1012;
                    let _e1013 = PathSampleReflectionstructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3vf3_(&param_317, &param_318, &param_319, &choseDiffuse);
                    local_44 = PathScatter(_e1013, vec3<f32>(1f, 1f, 1f), false);
                }
                let _e1015 = local_44;
                scatter = _e1015;
                let _e1017 = scatter.direction;
                next = _e1017;
                let _e1018 = next;
                let _e1019 = next;
                continues = (dot(_e1018, _e1019) > 0f);
                scatteringPdf = 0f;
                let _e1022 = continues;
                let _e1024 = scatter.delta;
                if (_e1022 && _e1024) {
                    let _e1027 = scatter.weight;
                    let _e1028 = throughput;
                    throughput = _e1028 * _e1027 * deltaGain;
                } else {
                    let _e1030 = continues;
                    if _e1030 {
                        let _e1031 = surface_14;
                        param_320 = _e1031;
                        let _e1032 = viewDirection;
                        param_321 = _e1032;
                        let _e1033 = next;
                        param_322 = _e1033;
                        let _e1034 = pathEvaluateGroup(&group, (&param_320), (&param_321), (&param_322), (&param_323));
                        let _e1035 = param_323;
                        pdf_7 = _e1035;
                        response_5 = _e1034;
                        let _e1036 = pdf_7;
                        continues = (_e1036 > 0f);
                        let _e1038 = continues;
                        if _e1038 {
                            let _e1039 = response_5;
                            let _e1040 = pdf_7;
                            let _e1043 = throughput;
                            throughput = (_e1043 * (_e1039 / vec3(_e1040)));
                            let _e1045 = pdf_7;
                            scatteringPdf = _e1045;
                            let _e1046 = minimumPdf;
                            let _e1047 = pdf_7;
                            minimumPdf = min(_e1046, _e1047);
                        }
                    }
                }
                let _e1049 = continues;
                let _e1050 = dielectric;
                let _e1051 = (_e1049 && _e1050);
                phi_5530_ = _e1051;
                if _e1051 {
                    let _e1052 = surface_14;
                    param_324 = _e1052;
                    let _e1053 = next;
                    param_325 = _e1053;
                    let _e1054 = PathCrossesVolumestructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3_((&param_324), (&param_325));
                    phi_5530_ = _e1054;
                }
                let _e1056 = phi_5530_;
                if _e1056 {
                    let _e1058 = surface_14.front;
                    if _e1058 {
                        let _e1060 = surface_14.absorption;
                        local_45 = _e1060;
                    } else {
                        local_45 = vec3<f32>(0f, 0f, 0f);
                    }
                    let _e1061 = local_45;
                    absorption_2 = _e1061;
                }
                let _e1075 = continues;
                if _e1075 {
                    let _e1077 = throughput[0u];
                    let _e1079 = throughput[1u];
                    let _e1081 = throughput[2u];
                    peak = max(_e1077, max(_e1079, _e1081));
                    let _e1084 = peak;
                    let _e1085 = (_e1084 > 0f);
                    phi_5579_ = _e1085;
                    if _e1085 {
                        let _e1086 = peak;
                        param_326 = _e1086;
                        let _e1087 = PathIsFinitef1_((&param_326));
                        phi_5579_ = _e1087;
                    }
                    let _e1089 = phi_5579_;
                    continues = _e1089;
                    let _e1090 = continues;
                    let _e1091 = bounce;
                    if (_e1090 && (_e1091 >= 3u)) {
                        let _e1094 = peak;
                        survive = sqrt(min(_e1094, 1.0));
                        let _e1098 = (*rng_3);
                        param_327 = _e1098;
                        let _e1099 = PathRandomu1_((&param_327));
                        let _e1100 = param_327;
                        (*rng_3) = _e1100;
                        let _e1101 = survive;
                        continues = (_e1099 < _e1101);
                        let _e1103 = survive;
                        let _e1104 = throughput;
                        throughput = (_e1104 / vec3(_e1103));
                    }
                    let transmit = surface_14.model == 5u || (dielectric && dot(surface_14.geometric, next) < 0);
                    events.x = (events.x & ~511u) | select(8u, 4u, choseDiffuse) |
                               select(0u, 16u, scatter.delta) | select(32u, 64u, transmit);
                    if transmit {
                        events.w++;
                    } else if choseDiffuse {
                        events.y++;
                    } else {
                        events.z++;
                    }
                    let _e1107 = next;
                    let _e1110 = surface_14;
                    param_328 = _e1110;
                    param_329 = normalize(_e1107);
                    param_330 = pathRayLimit;
                    let _e1111 = PathSpawnRaystructPathSurfacevf3vf3vf3vf3vf3f1f1u1vf3f1f1b1b1vf3vf41vf3f1_((&param_328), (&param_329), (&param_330));
                    (*ray_5) = _e1111;
                }
            }
            let _e1112 = direct;
            if any((_e1112 != vec3<f32>(0f, 0f, 0f))) {
                let _e1115 = shadow_1;
                param_331 = _e1115;
                let _e1116 = (*rng_3);
                param_332 = _e1116;
                var shadowFlags = 2u;
                let _e1117 = PathIntersectstructTraceRayvf4vf41u1_(&param_331, &param_332, &shadowFlags);
                let _e1118 = param_332;
                (*rng_3) = _e1118;
                blocker = _e1117.primitiveIndex;
                let _e1120 = blocker;
                let _e1122 = blocker;
                let _e1123 = lightTriangle;
                if ((_e1120 == 4294967295u) || (_e1122 == _e1123)) {
                    let _e1126 = direct;
                    let _e1127 = radiance;
                    radiance = (_e1127 + _e1126);
                }
            }
            let _e1129 = continues;
            if !(_e1129) {
                break;
            }
            continue;
        } else {
            break;
        }
        continuing {
            let _e1131 = bounce;
            bounce = (_e1131 + bitcast<u32>(1i));
        }
    }
    let _e1134 = radiance;
    let _e1135 = coverage;
    return vec4<f32>(_e1134.x, _e1134.y, _e1134.z, _e1135);
}

/*
 * Film data lives between the twelve directory words and the camera.
 * Pick a pattern per pixel before entering the loop over absolute samples.
 */
fn filmSequence(key: u32, dim: u32, span: u32) -> vec2u {
    var p = (((key ^ dim) * 61u) ^ (key >> 16u)) & 255u;
    p = (((p ^ (p >> 4u) ^ (key >> 8u)) * 63u) ^ (key >> 23u)) & 255u;
    p = ((p ^ (p >> 1u)) * ((key >> 27u) | 1u) * 59u) & 255u;
    p = ((p ^ (p >> 2u)) * 195u) & 255u;
    p = ((p ^ (p >> 2u)) * 223u) & 255u;
    let seed = (key ^ 61u ^ dim) * 9u;
    return vec2u((p ^ (p >> 5u)) * span, (seed ^ (seed >> 4u)) * 0x27d4eb2du);
}

fn filmPoint(sequence: vec2u, index: u32, span: u32, plane: u32) -> vec2f {
    var bits = reverseBits(index);
    bits ^= bits * 0x3d20adeau;
    bits = (bits + sequence.y) * ((sequence.y >> 16u) | 1u);
    bits ^= bits * 0x05526c56u;
    bits ^= bits * 0x53a22864u;
    let mask = span - 1u;
    let shuffled = (index & ~mask) | (reverseBits(bits) & mask);
    let entry = (sequence.x + shuffled) & (256u * span - 1u);
    let start = 16u + 2u * (entry + plane * span * 256u);
    return bitcast<vec2f>(vec2u(unnamed_2.sceneWords[start], unnamed_2.sceneWords[start + 1u]));
}

fn cameraRay(camera: ptr<function, PathView>, coord: vec2u, index: u32, span: u32,
             filterKey: vec2u, lensKey: vec2u) -> TraceRay {
    var jitter = vec2f(511.5 / 1022.0);
    var bits = vec2u(0);
    if span == 0u {
        var row = index;
        row ^= row >> 16u;
        row ^= (row >> 8u) & 0x00ff00ffu;
        row ^= (row >> 4u) & 0x0f0f0f0fu;
        row ^= (row >> 2u) & 0x33333333u;
        row ^= (row >> 1u) & 0x55555555u;
        bits = reverseBits(vec2u(index * 0x9e3779b9u, row * 0x85ebca6bu) + filterKey);
        jitter = vec2f(bits >> vec2u(8u)) * 0x1p-24f;
    } else {
        if index != 0u {
            jitter = filmPoint(filterKey, index, span, 0u);
        }
        jitter.y = 1.0 - jitter.y;
    }
    let corner = vec2f(coord);
    let lo = bitcast<vec2f>(bitcast<vec2u>(corner) + vec2u(1u));
    let hi = bitcast<vec2f>(bitcast<vec2u>(corner + 1.0) - vec2u(1u));
    let uv = clamp(corner + jitter, lo, hi) / vec2f(dispatch.frame.xy);
    let bounds = (*camera).bounds;
    let right = (*camera).rightOrtho;
    let up = (*camera).up.xyz;
    let offset = right.xyz * mix(bounds.x, bounds.y, uv.x) + up * mix(bounds.w, bounds.z, uv.y);
    let near = (*camera).eyeNear.w;
    let forward = (*camera).forwardFar;
    var origin = (*camera).eyeNear.xyz;
    if right.w > 0 {
        return TraceRay(vec4f(origin + offset, near), forward);
    }
    var point = forward.xyz * near + offset;
    if right.w < 0 {
        var square: vec2f;
        if span == 0u {
            var u = bits.x ^ 0xb5297a4du;
            var v = bits.y ^ 0x1b56c4e9u;
            square = vec2f(f32(PathPermuteu1_(&u) >> 8u), f32(PathPermuteu1_(&v) >> 8u)) / 8388608.0 - 1;
        } else {
            square = filmPoint(lensKey, index, span, 1u) * 2.0 - 1.0;
        }
        let alongX = abs(square.x) >= abs(square.y);
        let axes = select(square.yx, square, alongX);
        let ratio = axes.y / select(axes.x, 1.0, axes.x == 0);
        let phi = select(2.0 - ratio, ratio, alongX) * 0.7853981634;
        let lens = -right.w * axes.x * (right.xyz * cos(phi) + up * sin(phi));
        origin += lens;
        point -= lens * (near / (*camera).curvature[4].w);
    }
    let direction = normalize(point);
    let cosine = dot(direction, forward.xyz);
    return TraceRay(vec4f(origin, near / cosine), vec4f(direction, forward.w / cosine));
}

fn PathLoadView() -> PathView {
    var start_6: u32;
    var view_10: PathView;
    var param_333: u32;
    var param_334: u32;
    var param_335: u32;
    var param_336: u32;
    var param_337: u32;
    var param_338: u32;
    var param_339: u32;
    var i: u32;
    var param_340: u32;
    var i_1: u32;
    var param_341: u32;
    var param_342: u32;
    var param_343: u32;

    let _e148 = unnamed_2.sceneWords[0i];
    start_6 = _e148;
    let _e149 = start_6;
    param_333 = _e149;
    let _e150 = PathReadVectoru1_((&param_333));
    view_10.eyeNear = _e150;
    let _e152 = start_6;
    param_334 = (_e152 + 4u);
    let _e154 = PathReadVectoru1_((&param_334));
    view_10.forwardFar = _e154;
    let _e156 = start_6;
    param_335 = (_e156 + 8u);
    let _e158 = PathReadVectoru1_((&param_335));
    view_10.rightOrtho = _e158;
    let _e160 = start_6;
    param_336 = (_e160 + 12u);
    let _e162 = PathReadVectoru1_((&param_336));
    view_10.up = _e162;
    let _e164 = start_6;
    param_337 = (_e164 + 16u);
    let _e166 = PathReadVectoru1_((&param_337));
    view_10.bounds = _e166;
    let _e168 = start_6;
    param_338 = (_e168 + 20u);
    let _e170 = PathReadVectoru1_((&param_338));
    view_10.background = _e170;
    let _e172 = start_6;
    param_339 = (_e172 + 24u);
    let _e174 = PathReadVectoru1_((&param_339));
    view_10.ambient = _e174;
    i = 0u;
    loop {
        let _e176 = i;
        if (_e176 < 3u) {
            let _e178 = i;
            let _e179 = start_6;
            let _e181 = i;
            param_340 = ((_e179 + 28u) + (4u * _e181));
            let _e184 = PathReadVectoru1_((&param_340));
            view_10.gradient[_e178] = _e184;
            continue;
        } else {
            break;
        }
        continuing {
            let _e187 = i;
            i = (_e187 + bitcast<u32>(1i));
        }
    }
    i_1 = 0u;
    loop {
        let _e190 = i_1;
        if (_e190 < 5u) {
            let _e192 = i_1;
            let _e193 = start_6;
            let _e195 = i_1;
            param_341 = ((_e193 + 40u) + (4u * _e195));
            let _e198 = PathReadVectoru1_((&param_341));
            view_10.curvature[_e192] = _e198;
            continue;
        } else {
            break;
        }
        continuing {
            let _e201 = i_1;
            i_1 = (_e201 + bitcast<u32>(1i));
        }
    }
    let _e204 = start_6;
    param_342 = (_e204 + 60u);
    let _e206 = PathReadVectoru1_((&param_342));
    view_10.environment = _e206;
    let _e208 = start_6;
    param_343 = (_e208 + 64u);
    let _e210 = PathReadVectoru1_((&param_343));
    view_10.sky = _e210;
    let _e212 = view_10;
    return _e212;
}

fn main_1() {
    var index_13: u32;
    var pixel_3: u32;
    var view_11: PathView;
    var sum_1: vec4<f32>;
    var local_47: vec4<f32>;
    var pixelSeed_1: u32;
    var azimuthOffset: u32;
    var param_346: u32;
    var radiusOffset: u32;
    var param_347: u32;
    var lobeOffset: u32;
    var param_348: u32;
    var sampleIndex: u32;
    var absoluteSample_2: u32;
    var rng_4: u32;
    var azimuth_3: u32;
    var radius_3: u32;
    var lobe: u32;
    var primaryScatter_1: vec3<f32>;
    var ray_6: TraceRay;
    var param_354: TraceRay;
    var param_355: u32;
    var param_356: u32;
    var param_357: PathView;
    var param_358: u32;
    var param_359: u32;
    var param_360: vec3<f32>;
    var param_361: u32;

    let _e168 = gl_GlobalInvocationID_1[0u];
    index_13 = _e168;
    let _e169 = index_13;
    let _e172 = dispatch.tile[2u];
    if (_e169 >= _e172) {
        return;
    }
    let _e176 = dispatch.tile[0u];
    let _e177 = index_13;
    let _e180 = dispatch.tile[1u];
    let _e183 = index_13;
    let _e186 = dispatch.tile[1u];
    let _e190 = dispatch.frame[0u];
    pixel_3 = ((_e176 + (_e177 % _e180)) + ((_e183 / _e186) * _e190));
    let _e193 = PathLoadView();
    view_11 = _e193;
    let _e196 = dispatch.sampling[3u];
    if ((_e196 & 1u) != 0u) {
        local_47 = vec4<f32>(0f, 0f, 0f, 0f);
    } else {
        let _e199 = index_13;
        let _e202 = unnamed_3.sums[_e199];
        local_47 = _e202;
    }
    let _e203 = local_47;
    sum_1 = _e203;
    let _e206 = dispatch.frame[2u];
    let _e207 = pixel_3;
    pixelSeed_1 = (_e206 ^ (_e207 * 2654435769u));
    let coord = vec2u(pixel_3 % dispatch.frame.x, pixel_3 / dispatch.frame.x);
    let xy = vec2u(coord.x, dispatch.frame.y - 1u - coord.y);
    let pair = ((xy >> vec2u(1u)) ^ xy.yx) * 1103515245u;
    let key = (1103515245u * (pair.x ^ (pair.y >> 3u))) ^ dispatch.frame.z;
    let span = u32(bitcast<f32>(unnamed_2.sceneWords[12]));
    var filterKey: vec2u;
    var lensKey = vec2u(0u);
    if span == 0u {
        var u = pixelSeed_1 ^ 0x68bc21ebu;
        var v = pixelSeed_1 ^ 0xc2b2ae35u;
        filterKey = vec2u(PathPermuteu1_(&u), PathPermuteu1_(&v));
    } else {
        filterKey = filmSequence(key, 0u, span);
        if view_11.rightOrtho.w < 0 {
            lensKey = filmSequence(key, 1u, span);
        }
    }
    let _e217 = pixelSeed_1;
    param_346 = (_e217 ^ 1993882357u);
    let _e219 = PathPermuteu1_((&param_346));
    azimuthOffset = _e219;
    let _e220 = pixelSeed_1;
    param_347 = (_e220 ^ 458671337u);
    let _e222 = PathPermuteu1_((&param_347));
    radiusOffset = _e222;
    let _e223 = pixelSeed_1;
    param_348 = (_e223 ^ 3875765969u);
    let _e225 = PathPermuteu1_((&param_348));
    lobeOffset = _e225;
    sampleIndex = 0u;
    loop {
        let _e226 = sampleIndex;
        let _e229 = dispatch.sampling[1u];
        if (_e226 < _e229) {
            let _e233 = dispatch.sampling[0u];
            let _e234 = sampleIndex;
            absoluteSample_2 = (_e233 + _e234);
            let _e236 = pixelSeed_1;
            let _e237 = absoluteSample_2;
            rng_4 = (_e236 ^ (_e237 * 2246822507u));
            let _e240 = azimuthOffset;
            let _e241 = absoluteSample_2;
            azimuth_3 = (_e240 + (_e241 * 3242174889u));
            let _e244 = radiusOffset;
            let _e245 = absoluteSample_2;
            radius_3 = (_e244 + (_e245 * 2447445413u));
            let _e248 = lobeOffset;
            let _e249 = absoluteSample_2;
            lobe = (_e248 + (_e249 * 2654435769u));
            let _e252 = lobe;
            let _e256 = azimuth_3;
            let _e260 = radius_3;
            primaryScatter_1 = (vec3<f32>(f32((_e252 >> bitcast<u32>(8u))), f32((_e256 >> bitcast<u32>(8u))), f32((_e260 >> bitcast<u32>(8u)))) * 0.000000059604645f);
            ray_6 = cameraRay(&view_11, coord, absoluteSample_2, span, filterKey, lensKey);
            let _e274 = ray_6;
            param_354 = _e274;
            let _e277 = dispatch.frame[3u];
            param_355 = _e277;
            let _e280 = dispatch.sampling[2u];
            param_356 = _e280;
            let _e281 = view_11;
            param_357 = _e281;
            let _e282 = pixelSeed_1;
            param_358 = _e282;
            let _e283 = absoluteSample_2;
            param_359 = _e283;
            let _e284 = primaryScatter_1;
            param_360 = _e284;
            let _e285 = rng_4;
            param_361 = _e285;
            let _e286 = IntegrateVulkanPathstructTraceRayvf4vf41u1u1structPathViewvf4vf4vf4vf4vf4vf4vf4vf43vf45vf4vf41u1u1vf3u1_((&param_354), (&param_355), (&param_356), (&param_357), (&param_358), (&param_359), (&param_360), (&param_361));
            let _e287 = param_361;
            rng_4 = _e287;
            let _e288 = sum_1;
            sum_1 = (_e288 + _e286);
            continue;
        } else {
            break;
        }
        continuing {
            let _e290 = sampleIndex;
            sampleIndex = (_e290 + bitcast<u32>(1i));
        }
    }
    let _e293 = index_13;
    let _e294 = sum_1;
    unnamed_3.sums[_e293] = _e294;
    return;
}

@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) gl_GlobalInvocationID: vec3<u32>) {
    gl_GlobalInvocationID_1 = gl_GlobalInvocationID;
    main_1();
}
