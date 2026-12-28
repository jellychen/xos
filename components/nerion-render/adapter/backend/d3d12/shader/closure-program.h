/**
 * @file closure-program.h
 * @brief Evaluate the D3D12 forward closure records using the existing material descriptor range.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_CLOSURE_PROGRAM_H
#define NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_CLOSURE_PROGRAM_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Bind graph images and decode Shader Model 5 material tables in float4 records.
 */
inline constexpr char kClosureBindings[] = R"hlsl(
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

/*
 * Bound generated coordinates before multiplication by the page extent.
 * The sampler still applies wrap independently to each bilinear tap.
 */
float ClosureAtlasAxis(float position, uint mode) {
    if (!isfinite(position)) return 0.0;
    return mode == 0u ? saturate(position) : fmod(position, mode == 1u ? 1.0 : 2.0);
}

/*
 * Explicit graph UVs already contain their transform. Zero gradients
 * select base-level magnification without derivatives in a varying loop.
 */
float4 ClosureMapAt(uint index, ClosureCoordinates fields, bool computed, inout float2 uv) {
    if (!index) return 1.0;
    uint4 binding = uint4(ClosureRow(index));
    float4 a = ClosureRow(index + 1);
    float4 b = ClosureRow(index + 2);
    float2 dx = 0.0, dy = 0.0;
    if (!computed) {
        float2x2 transform = float2x2(a.xy, b.xy);
        uv = mul(transform, ClosurePair(fields.uv01, fields.uv23, binding.y)) + float2(a.z,b.z);
        dx = mul(transform, ClosurePair(fields.dx01, fields.dx23, binding.y));
        dy = mul(transform, ClosurePair(fields.dy01, fields.dy23, binding.y));
    }
    if (!binding.w) {
        switch (binding.x) {
        case 0: return normalMap.SampleGrad(normalSampler,uv,dx,dy);
        case 1: return propertyMap.SampleGrad(propertySampler,uv,dx,dy);
        case 2: return occlusionMap.SampleGrad(occlusionSampler,uv,dx,dy);
        default: return emissiveMap.SampleGrad(emissiveSampler,uv,dx,dy);
        }
    }
    if (computed) {
        uv = float2(ClosureAtlasAxis(uv.x, binding.z & 3u),
                    ClosureAtlasAxis(uv.y, (binding.z >> 2u) & 3u));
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

float4 ClosureMap(uint index, ClosureCoordinates fields, out float2 uv) {
    uv = 0.0;
    return ClosureMapAt(index, fields, false, uv);
}
)hlsl";

/**
 * @brief Interpret a graph using the closure bindings and the camera-space visibility functions.
 */
inline constexpr char kClosureProgram[] = R"hlsl(
/*
 * Find the first interval whose upper angle reaches the query. Keep the
 * selected knot pair so the binary search needs no final texture fetch.
 * A value on a shared endpoint belongs to the interval on its left.
 */
uint ClosureIesInterval(uint page, int2 origin, int2 size, int2 axis,
                        uint count, float angle, out float fraction) {
    uint first = 0u, end = count;
    float2 knots = 0.0;
    [loop]
    while (first < end) {
        uint mid = (first + end) >> 1u;
        float4 pair = ClosureTap(page, 0u, origin, size, axis * int(mid + 1u));
        float2 bounds = mad(pair.ga, 1.0 / 4096.0, pair.rb);
        if (angle > bounds.y && mid + 1u < count) {
            first = mid + 1u;
        } else {
            end = mid;
            knots = bounds;
        }
    }
    fraction = knots.y > knots.x ? saturate((angle - knots.x) / (knots.y - knots.x)) : 0.0;
    return first;
}

/*
 * Original dimensions apply equally to standalone and packed views.
 * Coefficients take two rows per polar band and an axial grid has no padding.
 */
float ClosureIes(uint index, float azimuth, float polar) {
    uint page = uint(ClosureRow(index).x);
    int2 size = int2(ClosureRow(index + 1u).w, ClosureRow(index + 2u).w);
    int2 origin = int2(ClosureRow(index + 3u).xy);
    uint2 count = uint2(max(0, size.x - 4), size.y / 2);
    uint2 cell = 0u;
    float2 t = 0.0;
    [loop]
    for (uint i = count.x == 0u ? 1u : 0u; i < 2u; ++i) {
        int2 axis = i == 0u ? int2(1, 0) : int2(0, 1);
        float fraction;
        uint interval = ClosureIesInterval(page, origin, size, axis, i == 0u ? count.x : count.y,
                                           i == 0u ? azimuth : polar, fraction);
        cell = uint2(cell.y, interval);
        t = float2(t.y, fraction);
    }
    int2 start = int2(cell.x + 1u, 2u * cell.y + 1u);

    /*
     * Signed residuals recover each polynomial before Horner evaluation.
     * One rolled loop keeps the four resource choices out of duplicated
     * code. An axially symmetric profile needs just one coefficient pair.
     */
    float4 taps = 0.0;
    uint columns = count.x == 0u ? 1u : 4u;
    [loop]
    for (uint i = 0u; i < columns; ++i) {
        int2 p = start + int2(i, 0);
        float4 high = ClosureTap(page, 0u, origin, size, p);
        float4 low = ClosureTap(page, 0u, origin, size, p + int2(0, 1));
        float4 coeff = mad(low, 1.0 / 4096.0, high);
        float value = mad(t.y, mad(t.y, mad(t.y, coeff.a, coeff.b), coeff.g), coeff.r);
        taps = float4(taps.yzw, value);
    }
    float result = taps.w;
    if (count.x != 0u) {
        float slope = 0.5 * (taps.z - taps.x);
        float delta = taps.z - taps.y;
        float bend = mad(-2.0, delta, mad(0.5, taps.w - taps.y, slope));
        float inner = mad(t.x - 1.0, bend, delta - slope);
        result = mad(t.x, mad(t.x, inner, slope), taps.y);
    }
    return max(result, 0.0) * (1.0 / 2048.0);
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

/*
 * The shared program leaves each live output in its assigned lane. Legacy
 * programs return their last value and may reuse the same scratch space
 * because their material records never reference shared output lanes.
 */
float3 ClosureSignal(uint first, uint count, float cosine, float face, float travel,
                     ClosureCoordinates fields, inout float lane[16]) {
    float value = 0;
    float3 castPosition = 0;
    float3 castDirection = 0;
    float2 cachedRay = 0;
    float4 hit = float4(0, 0, 0, -1);
    bool selfHit = false;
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
        case 0: value = ClosureOctCode(float3(a, b, c)); break;
        case 52: {
            /*
             * Both staging operations resolve their three lanes before
             * the final row may reuse any of them. The cache covers misses.
             */
            if (flags & 512u) {
                bool firstRow = (flags >> 10u) == 0u;
                float3 inputVector = float3(a, b, c);
                if (any(inputVector != (firstRow ? castPosition : castDirection))) {
                    cachedRay = 0;
                }
                if (firstRow) {
                    castPosition = inputVector;
                } else {
                    castDirection = inputVector;
                }
                continue;
            }
            uint channel = uint(c) & 7u;
            bool localOnly = (uint(c) & 8u) != 0;
            float2 key = float2(localOnly ? -a : a, b);
            if (any(cachedRay != key)) {
                hit = CastClosureRay(uint(a), castPosition, castDirection, b,
                                     localOnly, fields, selfHit);
                cachedRay = key;
            }
            if (channel < 2u) {
                value = channel == 0u ? float(hit.w >= 0) : float(selfHit);
            } else if (channel == 2u) {
                value = hit.w < 0 ? b : hit.w;
            } else {
                value = hit[min(channel - 3u, 2u)];
            }
            break;
        }
        case 63: value = ClosureAmbient(uint(a), b, uint(c), fields); break;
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
        case 43: value = tanh(clamp(a, -10.0, 10.0)); break;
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
        case 48: case 58: case 59: case 60: case 61: case 62: {
            /*
             * Only a tagged red read carries photometric angles. Ordinary
             * image channels and fused RGBA instructions retain their UVs.
             */
            [branch]
            if (op == 58u && (flags & 512u) != 0u) {
                value = ClosureIes(uint(a), b, c);
                break;
            }
            bool computed = op != 48u;
            float2 uv = float2(b, c);

            /*
             * A tagged green instruction supplies a normalized curve
             * coordinate and a channel. The first row holds 257 knots.
             * The second stores the two endpoint tangents per channel.
             * Both cases share the ordinary image and atlas lookup.
             */
            bool curve = op == 59u && (flags & 512u) != 0u;
            bool tail = b < 0.0 || b > 1.0;
            if (curve) {
                float center = tail ? 2.0 * c + (b > 1.0 ? 1.5 : 0.5) : b * 256.0 + 0.5;
                uv = float2(center / 257.0, tail ? 0.75 : 0.25);
            }
            float4 rgba = ClosureMapAt(uint(a), fields, computed, uv);
            if (curve) {
                /*
                 * The tag selects the curve operation. Clear it before
                 * the common scalar write to preserve signed values and
                 * extrapolate without clipping either end of the curve.
                 */
                flags &= ~512u;
                if (tail) {
                    float slope = (rgba.y + rgba.z / 2048.0) * exp2(rgba.w);
                    value = rgba.x + (b - saturate(b)) * slope;
                } else {
                    value = rgba[uint(c)];
                }
                break;
            }

            /*
             * Both UV operands have been consumed, so the four consecutive
             * output lanes can alias them. Preserve the full sampled range.
             */
            if (op == 62u) {
                uint dst = flags >> 10u;
                lane[dst] = rgba.r;
                lane[dst + 1u] = rgba.g;
                lane[dst + 2u] = rgba.b;
                lane[dst + 3u] = rgba.a;
                continue;
            }
            value = rgba[computed ? op - 58u : uint(b)];
            break;
        }
        case 53: value = b == 0 ? 1 : (a > 0 ? pow(abs(a), b) : a); break;
        case 54: {
            /*
             * Neutral colors have a zero sector. Preserve the signed hue
             * offset for the later rotation when red is the dominant lane.
             */
            float peak = max(a, max(b, c));
            float span = peak - min(a, min(b, c));
            if (span == 0) {
                value = 0;
            } else if (peak == a) {
                value = (b - c) / span;
            } else if (peak == b) {
                value = 2 + (c - a) / span;
            } else {
                value = 4 + (a - b) / span;
            }
            break;
        }
        case 55: value = mad(saturate(abs(a - 3) - 1), b, c); break;
        case 56: value = mad(saturate(2 - abs(a - 2)), b, c); break;
        case 57: value = mad(saturate(2 - abs(a - 4)), b, c); break;
        default: return 0;
        }
        if ((flags & 512u) != 0) value = saturate(value);
        lane[flags >> 10u] = value;
    }
    return value;
}

float3 ClosureGain(uint row, float3 n, float3 v, float face, float travel,
                   ClosureCoordinates fields, inout float lane[16]) {
    float4 control = ClosureRow(row);
    if (control.w == 0) return 1;
    float4 a = ClosureRow(row+1);
    float3 b = ClosureRow(row+2).rgb;
    if (control.w == -0.375 || control.w == -0.25) {
        /*
         * Shared scalar outputs repeat the lane index in all three components.
         * Endpoint mapping still belongs to the individual material socket.
         */
        float3 gain;
        if (control.w == -0.375) {
            uint3 slots = uint3(control.xyz);
            gain = float3(lane[slots.x], lane[slots.y], lane[slots.z]);
        } else {
            gain = ClosureSignal(row + uint(control.x), uint(control.y), abs(dot(n, v)),
                                 face, travel, fields, lane);
        }
        if (a.w == 0) return gain;
        return lerp(a.rgb,b,a.w > 0 ? saturate(gain) : gain);
    }
    float cosine = abs(dot(a.w != 0 ? Unit(control.xyz) : n,v));
    return lerp(a.rgb,b,ClosureInterface(control.w,cosine,face));
}
)hlsl";

}

#endif
