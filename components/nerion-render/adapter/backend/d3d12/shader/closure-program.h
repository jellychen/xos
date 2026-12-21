/**
 * @file closure-program.h
 * @brief Evaluate the D3D12 forward closure records using the existing material descriptor range.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_CLOSURE_PROGRAM_H
#define NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_CLOSURE_PROGRAM_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Shader Model 5 texture-backed graph interpreter. All addresses count float4 records.
 */
inline constexpr char kClosureProgram[] = R"hlsl(
#define NXR_RENDER_CLOSURE_PROGRAM 1

// Save a lobe and its incident light together. The spare components hold total
// scattering mass and the remaining fraction of the stratified variate.
bool OfferLobe(inout float4 lobe, inout float4 incoming, float3 tint, float3 light, float factor) {
    float energy = dot(abs(tint),float3(1.0/3.0,1.0/3.0,1.0/3.0));
    float added = energy * factor;
    if (added < 1e-5) return false;
    lobe.w += added;
    float chance = added / lobe.w;
    bool selected = incoming.w < chance;
    if (selected) {
        lobe.rgb = tint / energy;
        incoming = float4(light, incoming.w / chance);
    } else {
        incoming.w = (incoming.w - chance) / (1 - chance);
    }
    incoming.w = min(incoming.w, asfloat(0x3f7fffffu));
    return selected;
}

float3 ResolveLobe(float4 lobe, float4 incoming, bool twice = false) {
    return lobe.w > 0.0 ? NxrResolveDirect(lobe.rgb * lobe.w, incoming.rgb, twice) : 0.0;
}

uint ClosureBits(int2 pixel) {
    uint4 bytes = uint4(round(specularIntensityMap.Load(int3(pixel, 0)) * 255.0));
    return bytes.x | (bytes.y << 8u) | (bytes.z << 16u) | (bytes.w << 24u);
}

float4 ClosureRow(uint row) {
    int2 p = int2((row & 1023u) * 4u, row >> 10u);
    return asfloat(uint4(ClosureBits(p), ClosureBits(p + int2(1,0)),
                         ClosureBits(p + int2(2,0)), ClosureBits(p + int2(3,0))));
}

int WrapClosure(int coordinate, int length, uint mode) {
    if (!mode) return clamp(coordinate, 0, length - 1);
    int period = mode == 1u ? length : length * 2;
    int r = coordinate % period;
    if (r < 0) r += period;
    return r < length ? r : period - 1 - r;
}

float4 ClosureTap(uint slot, uint flags, int2 origin, int2 size, int2 p) {
    int3 texel = int3(origin + int2(WrapClosure(p.x, size.x, flags & 3u),
                                  WrapClosure(p.y, size.y, (flags >> 2u) & 3u)), 0);
    switch (slot) {
    case 0: return normalMap.Load(texel);
    case 1: return propertyMap.Load(texel);
    case 2: return occlusionMap.Load(texel);
    default: return emissiveMap.Load(texel);
    }
}

struct ClosureCoordinates {
    float3 cameraPosition;
    float3 worldPosition;
    float3 smoothNormal;
    float3 primitiveNormal;
    float3 incoming;
    float3 radial;
    float3 parametric;
    float3 wireDx, wireDy;
    float3 surfaceDx, surfaceDy;
    float4 layerColor;
    float layer;
    float4 uvTangent;
    float3 restPosition;
    float4 uv01;
    float4 uv23;
    float4 dx01;
    float4 dy01;
    float4 dx23;
    float4 dy23;
};

float2 ClosurePair(float4 a, float4 b, uint channel) {
    return channel == 0u ? a.xy : channel == 1u ? a.zw : channel == 2u ? b.xy : b.zw;
}

float4 ClosureMap(uint index, ClosureCoordinates fields, out float2 uv) {
    uv = 0.0;
    if (!index) return 1.0;
    uint4 binding = uint4(ClosureRow(index));
    float4 a = ClosureRow(index + 1);
    float4 b = ClosureRow(index + 2);
    float2x2 transform = float2x2(a.xy, b.xy);
    uv = mul(transform, ClosurePair(fields.uv01, fields.uv23, binding.y)) + float2(a.z,b.z);
    float2 dx = mul(transform, ClosurePair(fields.dx01, fields.dx23, binding.y));
    float2 dy = mul(transform, ClosurePair(fields.dy01, fields.dy23, binding.y));
    if (!binding.w) {
        switch (binding.x) {
        case 0: return normalMap.SampleGrad(normalSampler,uv,dx,dy);
        case 1: return propertyMap.SampleGrad(propertySampler,uv,dx,dy);
        case 2: return occlusionMap.SampleGrad(occlusionSampler,uv,dx,dy);
        default: return emissiveMap.SampleGrad(emissiveSampler,uv,dx,dy);
        }
    }
    float2 size = float2(a.w,b.w);
    int2 origin = int2(ClosureRow(index+3).xy);
    bool minify = max(dot(dx*size,dx*size),dot(dy*size,dy*size)) > 1.0;
    bool blend = (binding.z & (minify ? 16u : 32u)) != 0;
    float2 pixel = uv * size - (blend ? 0.5 : 0.0);
    int2 p = int2(floor(pixel));
    float4 result = ClosureTap(binding.x, binding.z, origin, int2(size), p);
    if (blend) {
        float4 x = ClosureTap(binding.x, binding.z, origin, int2(size), p+int2(1,0));
        float4 y = ClosureTap(binding.x, binding.z, origin, int2(size), p+int2(0,1));
        float4 xy = ClosureTap(binding.x, binding.z, origin, int2(size), p+int2(1,1));
        float2 t = frac(pixel);
        result = lerp(lerp(result,x,t.x),lerp(y,xy,t.x),t.y);
    }
    return result;
}

float ClosureInterface(float code, float cosine, float face) {
    if (code < 0) return code == -1.0 ? 0.0 : 1 - pow(cosine,-1-code);
    float eta = face > 0 ? code : rcp(code);
    float k = eta*eta - 1 + cosine*cosine;
    if (k <= 0.0) return 1.0;
    float2 v = float2(cosine, cosine * eta * eta);
    float2 r = (v - sqrt(k)) / (v + sqrt(k));
    return dot(r,r) * 0.5;
}

float3 ClosureSignal(uint first, uint count, float cosine, float face, float travel,
                     ClosureCoordinates fields) {
    float lane[16];
    float value = 0;
    [loop]
    for (uint pc = 0; pc < min(count,512u); ++pc) {
        float4 data = ClosureRow(first + pc);
        uint flags = uint(data.x);
        float a = data.y, b = data.z, c = data.w;
        if ((flags & 64u) != 0) a = lane[uint(a)];
        if ((flags & 128u) != 0) b = lane[uint(b)];
        if ((flags & 256u) != 0) c = lane[uint(c)];
        uint op = flags & 63u;
        switch (op) {
        case 1: case 2: case 3: value = a; break;
        case 4: value = a+b; break;
        case 5: value = a-b; break;
        case 6: value = a*b; break;
        case 7: value = b == 0 ? 0 : a/b; break;
        case 8: value = min(a,b); break;
        case 9: value = max(a,b); break;
        case 10: value = abs(a); break;
        case 11: value = sqrt(max(a,0)); break;
        case 12: value = float(a < b); break;
        case 13: value = float(a > b); break;
        case 51: value = ClosureInterface(a,b,face); break;
        case 14: value = ClosureInterface(a,cosine,face); break;
        case 15: value = mad(a,b,c); break;
        case 16:
            value = b == 0 ? 1 : a == 0 || (a < 0 && b != trunc(b)) ? 0 :
                pow(abs(a),b) * (a < 0 && fmod(b,2) != 0 ? -1 : 1);
            break;
        case 17: value = a > 0 && b > 0 && b != 1 ? log(a)/log(b) : 0; break;
        case 18: value = a > 0 ? rsqrt(a) : 0; break;
        case 19: value = exp(a); break;
        case 20: value = sign(a); break;
        case 21: value = float(a == b || abs(a-b) <= max(c,1.1920929e-7)); break;
        case 22: case 23: {
            float width = max(c-abs(a-b),0.0);
            float delta = width > 0 ? width*(width/c)*(width/c)/6 : 0;
            value = op == 22u ? min(a,b)-delta : max(a,b)+delta;
            break;
        }
        case 24: value = floor(a+0.5); break;
        case 25: value = floor(a); break;
        case 26: value = ceil(a); break;
        case 27: value = trunc(a); break;
        case 28: value = frac(a); break;
        case 29: value = b == 0 ? 0 : fmod(a,b); break;
        case 30: value = b == 0 ? 0 : a - b*floor(a/b); break;
        case 31: value = b == c ? c : a - floor((a-c)/(b-c))*(b-c); break;
        case 32: value = b == 0 ? 0 : floor(a/b)*b; break;
        case 33: value = b == 0 ? 0 : abs(frac((a-b)/(2*b))*2*b-b); break;
        case 34: value = sin(a); break;
        case 35: value = cos(a); break;
        case 36: value = tan(a); break;
        case 37: value = asin(clamp(a,-1,1)); break;
        case 38: value = acos(clamp(a,-1,1)); break;
        case 39: value = atan(a); break;
        case 40: value = a == 0 && b == 0 ? 0 : atan2(a,b); break;
        case 41: value = sinh(a); break;
        case 42: value = cosh(a); break;
        case 43: value = tanh(a); break;
        case 44: value = radians(a); break;
        case 45: value = degrees(a); break;
        case 46: return float3(a,b,c);
        case 47: value = a == 8 ? travel : float(a == 0); break;
        case 50: {
            uint component = (uint)a % 3u;
            if (a < 3) value = fields.worldPosition[component];
            else if (a < 6) value = fields.smoothNormal[component];
            else if (a < 9) value = fields.primitiveNormal[component];
            else if (a < 12) value = fields.incoming[component];
            else if (a == 12) value = float(face < 0);
            else if (a < 15) value = fields.parametric[(uint)a - 13u];
            else if (a == 15) {
                const float3 gx = fields.wireDx, gy = fields.wireDy;
                float3 band;
                if (b == 2) {
                    band = (3 * fields.parametric) / max(sqrt(gx * gx + gy * gy), 1.e-30);
                } else {
                    const float extent = length(fields.surfaceDx) + length(fields.surfaceDy);
                    const float rate = extent / max(length(gx) + length(gy), 1.e-30);
                    band = 2.0 * fields.parametric * (rate * (1.0 - fields.parametric));
                }
                value = b == 0 ? 0 : min(band.x, min(band.y, band.z));
            }
            else if (a < 19) {
                float3 perpendicular = cross(fields.radial,fields.smoothNormal);
                float3 direction = perpendicular * rsqrt(max(dot(perpendicular,perpendicular),1.e-20));
                value = cross(fields.smoothNormal,direction)[(uint)a - 16u];
            } else if (a == 31) {
                value = fields.restPosition[uint(b)];
            } else if (a >= 27) {
                value = fields.uvTangent[uint(a) - 27u];
            } else if (a >= 25) {
                value = fields.uv01[uint(a) - 25u];
            } else if (a >= 21) {
                bool present = fields.layer >= 2 && (b == 0 || fields.layer == b + 2);
                value = present ? fields.layerColor[uint(a) - 21u] : float(a == 24);
            } else value = a == 19 ? 0.5 : 0.0;
            break;
        }
        case 49:
            value = a < 3 ? fields.cameraPosition[min((uint)a, 2u)] / max(travel, 1e-30)
                          : (a == 3 ? abs(fields.cameraPosition.z) : travel);
            break;
        case 48: {
            float2 uv;
            value = ClosureMap(uint(a),fields,uv).r;
            break;
        }
        default: return 0;
        }
        if ((flags & 512u) != 0) value = saturate(value);
        lane[flags >> 10u] = value;
    }
    return value;
}

float3 ClosureGain(uint row, float3 n, float3 v, float face, float travel, ClosureCoordinates fields) {
    float4 control = ClosureRow(row);
    if (control.w == 0) return 1;
    float4 a = ClosureRow(row+1);
    float3 b = ClosureRow(row+2).rgb;
    if (control.w == -0.25) {
        float3 gain = ClosureSignal(row + uint(control.x),uint(control.y),abs(dot(n,v)),face,travel,fields);
        if (a.w == 0) return gain;
        return lerp(a.rgb,b,a.w > 0 ? saturate(gain) : gain);
    }
    float cosine = abs(dot(a.w != 0 ? Unit(control.xyz) : n,v));
    return lerp(a.rgb,b,ClosureInterface(control.w,cosine,face));
}
)hlsl";

}

#endif
