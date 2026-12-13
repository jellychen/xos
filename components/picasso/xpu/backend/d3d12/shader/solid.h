/**
 * @file solid.h
 * @brief Shader Model 5 strip expansion for the D3D12 graphics pipeline.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_D3D12_SHADER_SOLID_H
#define XOS_PICASSO_XPU_BACKEND_D3D12_SHADER_SOLID_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Expand instanced vertices and interpolate the premultiplied coverage ramp.
 */
inline constexpr char kD3D12Solid[] = R"hlsl(
/**
 * @brief Interpolated strip attributes shared by both fragment entry points.
 */
struct Varying {
    /**
     * @brief Clip position converted to window coordinates during rasterization.
     */
    float4 position : SV_Position;
    /**
     * @brief Premultiplied source bytes before applying coverage.
     */
    nointerpolation float4 color : COLOR;
    /**
     * @brief Independent coverage in byte units for sampled composition.
     */
    float weight : TEXCOORD0;
};

/**
 * @brief Select one corner of an instanced strip.
 * @param x Horizontal clip coordinates.
 * @param y Vertical clip coordinates.
 * @param words Packed tint and four coverage bytes.
 * @param corner Strip vertex index.
 * @return Position and coverage attributes.
 */
Varying Expand(float4 x : XCOORD, float4 y : YCOORD, uint2 words : DATA,
               uint corner : SV_VertexID) {
    Varying output;
    output.position = float4(x[corner], y[corner], 0, 1);
    uint4 tint = (words.xxxx >> uint4(16, 8, 0, 24)) & 255u;
    float coverage = (words.y >> (corner * 8u)) & 255u;
    output.weight = coverage;
    output.color = float4(tint);
    return output;
}

/**
 * @brief Emit the interpolated solid paint.
 * @param input Rasterized strip attributes.
 * @return Premultiplied normalized color.
 */
float4 Shade(Varying input) : SV_Target {
    return floor((input.color * round(input.weight) + 127.0) / 255.0) / 255.0;
}

/**
 * @brief Native premultiplied pixels and an optional destination snapshot.
 */
ByteAddressBuffer pixels : register(t0);

/**
 * @brief Six vectors matching SamplePlan in the root constants.
 */
cbuffer Sampling : register(b0) {
    /**
     * @brief Source origin and logical size.
     */
    int4 crop;
    /**
     * @brief Pitches, parent offset and clear selector.
     */
    uint4 rows;
    /**
     * @brief Tint, mask selector, mask opacity or layer operator, and parent clear.
     */
    uint4 draw;
    /**
     * @brief Saturation, gain, bias and alpha multiplier.
     */
    int4 adjustment;
    /**
     * @brief Channel offsets and unfiltered backdrop flag.
     */
    uint4 channels;
    /**
     * @brief Filtered source and backdrop locations, backdrop pitch and shadow tint.
     */
    uint4 planes;
};

/**
 * @brief Decode one native ARGB word into RGBA bytes.
 * @param word Packed source pixel.
 * @return Premultiplied RGBA values.
 */
uint4 Decode(uint word) {
    return (word.xxxx >> uint4(16, 8, 0, 24)) & 255u;
}

/**
 * @brief Apply one opacity byte and quantize all channels.
 * @param value Premultiplied pixel.
 * @param alpha Coverage byte.
 * @return Rounded scaled pixel.
 */
uint4 Scale(uint4 value, uint alpha) {
    return (value * alpha + 127u) / 255u;
}

/**
 * @brief Form an exact two-word product from 16-bit factors.
 * @param x Left factor.
 * @param y Right factor.
 * @return Low and high product words.
 */
uint2 MultiplyWords(uint x, uint y) {
    uint bottom = (x & 65535u)*(y & 65535u);
    uint mid = (x >> 16)*(y & 65535u)+(bottom >> 16);
    uint crossTerm = (x & 65535u)*(y >> 16)+(mid & 65535u);
    return uint2(x*y,(x >> 16)*(y >> 16)+(mid >> 16)+(crossTerm >> 16));
}

/**
 * @brief Add signed fixed-point pairs.
 * @param a Left operand.
 * @param b Right operand.
 * @return Two's complement sum.
 */
uint2 SumWords(uint2 a, uint2 b) {
    uint2 total = a+b;
    total.y += uint(total.x < b.x);
    return total;
}

/**
 * @brief Round a signed accumulator to a 53-bit significand.
 * @param value Signed floor on the fixed-point grid.
 * @param tail Zero for exact or one, two, three for below, at or above a half.
 * @return Rounded pair with the original scale.
 */
uint2 RoundWords(uint2 value, uint tail) {
    uint magnitude = int(value.y) < 0 ? ~value.y + uint(!value.x) : value.y;
    uint shift = magnitude < 2097152u ? 0u : firstbithigh(magnitude)-20u;
    uint stepSize = 1u << shift;
    if (shift) {
        uint rest = value.x & (stepSize-1u);
        value.x -= rest;
        tail = rest < stepSize/2u ? 0u : (rest == stepSize/2u && !tail ? 2u : 3u);
    }
    uint correction = tail == 3u || (tail == 2u && (value.x & stepSize) != 0u) ? stepSize : 0u;
    return SumWords(value,uint2(correction,0));
}

/**
 * @brief Divide normalized bytes in successive 16-bit digits.
 * @param n Byte numerator.
 * @param d Positive byte denominator.
 * @return Ratio scaled by two to the power 61.
 */
uint2 RatioWords(uint n, uint d) {
    uint rest = n << 13;
    uint2 value = uint2(rest/d,0);
    [unroll] for (int i=0; i<3; ++i) {
        rest = (rest % d) << 16;
        value = (value << 16) | uint2(rest/d,value.x >> 16);
    }
    uint r = 2u*(rest % d);
    return RoundWords(value,r > d ? 3u : r == d ? 2u : uint(r != 0u));
}

/**
 * @brief Multiply a signed coefficient by a component and accumulate before rounding.
 * @param x Row coefficient.
 * @param y Nonnegative component.
 * @param sum Previous sum.
 * @return Signed rounded fixed-point pair.
 */
uint2 ColorProduct(uint2 x, uint2 y, uint2 sum) {
    bool negative = int(x.y) < 0;
    if (negative) x = SumWords(~x,uint2(1,0));
    uint2 low = MultiplyWords(x.x,y.x);
    uint2 a = MultiplyWords(x.x,y.y);
    uint2 b = MultiplyWords(x.y,y.x);
    uint2 high = MultiplyWords(x.y,y.y);
    uint mid = low.y+a.x;
    high = SumWords(high,uint2(a.y,0));
    high = SumWords(high,uint2(b.y,0));
    high = SumWords(high,uint2(uint(mid < low.y)+uint(mid+b.x < mid),0));
    mid += b.x;
    uint2 value = (high << 3) | (uint2(mid,high.x) >> 29);
    uint part = mid & 0x1fffffffu;
    uint tail = part < 0x10000000u ? uint((part|low.x) != 0u) :
                (part == 0x10000000u && !low.x ? 2u : 3u);
    if (negative) {
        value = SumWords(~value,uint2(uint(!tail),0));
        if (tail) tail = 4u-tail;
    }
    return RoundWords(SumWords(value,sum),tail);
}

/**
 * @brief Resolve an ambiguous channel after converting the input to straight color.
 * @param pixel Source bytes in RGBA order.
 * @param row Address of five signed coefficient pairs.
 * @param opacity Rounded alpha or 255 for the alpha row.
 * @param guard Additional fractional precision in this row.
 * @return One premultiplied byte.
 */
uint ResolveMatrix(uint4 pixel, uint row, uint opacity, uint guard) {
    uint2 reciprocal = RatioWords(uint(pixel.a != 0u),max(pixel.a,1u));
    uint2 sum = uint2(0,0);
    [loop] for (uint i=0; i<4u; ++i) {
        uint k = i < 2u ? 1u-i : i;
        uint2 value = MultiplyWords(reciprocal.x,pixel[k]);
        value.y += reciprocal.y*pixel[k];
        value = k == 3u ? RatioWords(pixel.a,255u) : RoundWords(value,0u);
        sum = ColorProduct(pixels.Load2(row+k*8u),value,sum);
    }
    sum = RoundWords(SumWords(sum,pixels.Load2(row+32u)),0u);
    if (int(sum.y) < 0) return 0u;
    if (guard) sum = (sum >> guard) | uint2(sum.y << (32u-guard),0);
    if (sum.y >= 0x20000000u) return opacity;
    uint2 scaled = ColorProduct(sum,RatioWords(opacity,255u),uint2(0,0));
    uint2 correction = SumWords(scaled,uint2(128,0));
    correction = (correction >> 8) | uint2(correction.y << 24,0);
    uint2 biased = SumWords(SumWords(scaled,~correction),uint2(1,0x100000));
    return RoundWords(biased,0u).y >> 21;
}

/**
 * @brief Adjust premultiplied color before group composition.
 * @param word Native image or child pixel.
 * @return Quantized adjusted RGBA.
 */
uint4 Adjust(uint word) {
    [branch] if (channels.x == 0xffffffffu) {
        float4 rgba = float4(Decode(word));
        rgba.rgb /= max(rgba.a, 1.0);
        rgba.a /= 255.0;
        uint address = channels.y * 4u;
        float4 value = asfloat(pixels.Load4(address + 64u));
        [unroll] for (uint i = 0; i < 4u; ++i) {
            value[i] += dot(rgba, asfloat(pixels.Load4(address + i * 16u)));
        }
        value = saturate(value);
        uint opacity = 255u;
        uint4 result = 0;
        [loop] for (int row=3; row>=0; --row) {
            float channel = value[row]*float(opacity)+0.5;
            uint guard = pixels.Load(address+80u+uint(row)*4u);
            result[row] = uint(channel);
            [branch] if (guard <= 8u && abs(channel-round(channel)) < 0.0002) {
                result[row] = ResolveMatrix(Decode(word),address+96u+uint(row)*40u,opacity,guard);
            }
            if (row == 3) opacity = result.a;
        }
        return result;
    }
    int a = int(word >> 24);
    int3 rgb = int3((word.xxx >> channels.xyz) & 255u);
    if (adjustment.w != 512) {
        int alpha = (a * adjustment.w + 256) >> 9;
        return uint4(min((rgb * alpha + a / 2) / max(a, 1), alpha), alpha);
    }
    if (adjustment.y != 512 || adjustment.z != 0) {
        rgb = (rgb * adjustment.y + a * adjustment.z + 256) >> 9;
    } else if (adjustment.x < 0) {
        rgb = a - rgb;
    } else if (adjustment.x != 256) {
        int lum = 54 * rgb.r + 183 * rgb.g + 19 * rgb.b;
        rgb = (32768 + (256 - adjustment.x) * lum + rgb * (adjustment.x * 256)) >> 16;
    }
    return uint4(clamp(rgb, 0, a), a);
}

/**
 * @brief Resolve straight RGB overlap for component and HSL operations.
 * @param src Unassociated source color.
 * @param dst Unassociated destination color.
 * @param op Blend operator ordinal.
 * @return Normalized mixed channels.
 */
float3 MixPaint(float3 src, float3 dst, uint op) {
    if (op == 15u) return src + dst - src * dst;
    if (op == 16u || op == 21u) {
        float3 threshold = op == 16u ? dst : src;
        float3 dark = 2.0 * src * dst;
        float3 light = 1.0 - 2.0 * (1.0-src) * (1.0-dst);
        return lerp(dark, light, float3(threshold > 0.5));
    }
    if (op == 17u) return min(src,dst);
    if (op == 18u) return max(src,dst);
    if (op == 19u) return saturate(dst / max(1e-12,1.0-src));
    if (op == 20u) return 1.0 - saturate((1.0-dst)/max(src,1e-12));
    if (op == 22u) {
        float3 cubic = ((16.0*dst - 12.0)*dst + 4.0)*dst;
        float3 curve = lerp(cubic, sqrt(dst), float3(dst > 0.25));
        float3 slope = lerp(dst*(1.0-dst), curve-dst, float3(src > 0.5));
        return dst + (2.0*src-1.0)*slope;
    }
    if (op == 23u) return abs(src-dst);
    if (op == 24u) return src+dst-2.0*src*dst;
    float3 result = op == 26u || op == 28u ? dst : src;
    if (op <= 26u) {
        float3 donor = op == 25u ? dst : src;
        float span = max(donor.x,max(donor.y,donor.z)) - min(donor.x,min(donor.y,donor.z));
        result -= min(result.r,min(result.g,result.b));
        result *= span / max(1e-12,max(result.r,max(result.g,result.b)));
    }
    const float3 luminosity = float3(0.30,0.59,0.11);
    float target = dot(op == 28u ? src : dst, luminosity);
    result += target - dot(result, luminosity);
    float lo = min(result.x,min(result.y,result.z)), hi = max(result.x,max(result.y,result.z));
    if (lo < 0.0) return target + (result-target)*(target/(target-lo));
    if (hi > 1.0) return target + (result-target)*((1.0-target)/(hi-target));
    return result;
}

/**
 * @brief Combine overlap and outside contributions using operator-specific precision.
 * @param source Original source bytes.
 * @param back Previous target pixel.
 * @param amount Geometric coverage or layer opacity.
 * @param op Artistic blend mode.
 * @return Premultiplied result.
 */
uint4 CompositePaint(uint4 source, uint4 back, uint amount, uint op) {
    bool wide = op == 19u || op == 20u || op == 22u || op >= 25u;
    uint4 front = wide ? source : Scale(source,amount);
    if (!front.a) return back;
    float3 mixValue = MixPaint(float3(front.rgb)/float(front.a),
                               float3(back.rgb)/float(max(1u,back.a)),op);
    if (wide) {
        const float unit = 1.0/255.0;
        float4 src = (float4(front)*unit)*(float(amount)*unit);
        float4 dst = float4(back)*unit;
        uint alpha = min(255u, uint((src.a + dst.a*(1.0-src.a))*256.0));
        float3 outside = src.rgb*(1.0-dst.a) + dst.rgb*(1.0-src.a);
        float3 value = outside + (src.a*dst.a)*mixValue;
        return uint4(uint3(clamp(value*256.0,0.0,float(alpha))),alpha);
    }
    uint alpha = front.a + back.a - (front.a*back.a+127u)/255u;
    float3 outside = float3(front.rgb*(255u-back.a)+back.rgb*(255u-front.a));
    float3 value = (outside + mixValue*float(front.a*back.a))/255.0;
    return uint4(uint3(clamp(value+0.5,0.0,float(alpha))),alpha);
}

/**
 * @brief Composite a pointwise layer with the requested integer operator.
 * @param front Unscaled RGBA source.
 * @param back Destination or saved backdrop.
 * @param amount Effective coverage byte.
 * @param mode Integer blend operator.
 * @return Premultiplied channels for the unblended target.
 */
uint4 BlendLayer(uint4 front, uint4 back, uint amount, uint mode) {
    uint4 ink = Scale(front, amount);
    if (mode == 2u) return ink + Scale(back, 255u - ink.a);
    if (amount == 0u || mode == 6u) return back;
    if (mode >= 15u) return CompositePaint(front, back, amount, mode);
    uint4 uncovered = Scale(back, 255u - amount);
    if (mode == 0u) return uncovered;
    if (mode == 1u) return uncovered + ink;
    if (mode == 3u) return uncovered + Scale(Scale(front, back.a), amount);
    if (mode == 4u) return uncovered + Scale(Scale(front, 255u - back.a), amount);
    if (mode == 8u) return uncovered + Scale(Scale(back, front.a), amount);
    if (mode == 10u) {
        uint4 full = Scale(back, front.a) + Scale(front, 255u - back.a);
        return uncovered + Scale(full, amount);
    }
    uint available = 255u - back.a;
    uint4 outside = Scale(ink, available);
    uint4 residual = Scale(back, 255u - ink.a);
    if (mode == 5u) return Scale(ink, back.a) + residual;
    if (mode == 7u) return back + outside;
    if (mode == 9u) return residual;
    if (mode == 11u) return outside + residual;
    if (mode == 12u) return min(back + ink, 255u);
    if (mode == 13u) {
        if (front.a <= available) return back + ink;
        uint divisor = 255u * front.a;
        return back + (front * (available * amount) + divisor / 2u) / divisor;
    }
    return min(outside + residual + (ink * back + 127u) / 255u, 255u);
}

/**
 * @brief Load an extended tap from the raw texture payload.
 * @param base First bitmap word.
 * @param p Signed integer texel.
 * @param size Bitmap bounds.
 * @param pitch Physical stride in words, including device row padding.
 * @param edge Extension mode.
 * @return Native color expanded to RGBA bytes.
 */
uint4 ReadTap(uint base, int2 p, int2 size, uint pitch, uint edge) {
    if (edge == 0u && any(uint2(p) >= uint2(size))) return 0;
    if (edge < 2u) {
        p = clamp(p, 0, size - 1);
    } else {
        int2 lengthXY = size * int(edge - 1u);
        p = (p % lengthXY + lengthXY) % lengthXY;
        if (edge == 3u) p = min(p, lengthXY - 1 - p);
    }
    return Decode(pixels.Load(4u * (base + uint(p.y) * pitch + uint(p.x))));
}

/**
 * @brief Resolve transformed image color or mask alpha from the selected filter.
 * @param source Kind, bitmap word address, extension and interpolation.
 * @param size Logical bitmap extent.
 * @param position Center transformed to source coordinates.
 * @return Quantized source bytes.
 */
uint4 SampleBitmap(uint4 source, int2 size, float2 position) {
    uint pitch = source.x == 4u ? uint(size.x) : rows.x;
    uint edge = source.x == 5u ? 1u : source.z;
    if (edge >= 2u) {
        float2 period = float2(size) * float(edge - 1u);
        position = fmod(position, period);
        position += float2(position.x < 0 ? period.x : 0, position.y < 0 ? period.y : 0);
    } else {
        position = clamp(position, -1.0, float2(size) + 1.0);
    }
    if (source.w == 0u) {
        int2 coord = int2(ceil(position)) - 1;
        if (source.x == 5u) coord = int2(floor(position));
        if (source.x == 4u) {
            if (edge == 0u && (any(position < 0.0) || any(position >= float2(size)))) return 0;
            coord = max(coord, 0);
        }
        return ReadTap(source.y, coord, size, pitch, edge);
    }
    float2 grid = position - 0.5;
    int2 origin = int2(floor(grid));
    float2 t = frac(grid);
    uint4 tl = ReadTap(source.y, origin, size, pitch, edge);
    uint4 tr = ReadTap(source.y, origin + int2(1,0), size, pitch, edge);
    uint4 bl = ReadTap(source.y, origin + int2(0,1), size, pitch, edge);
    uint4 br = ReadTap(source.y, origin + 1, size, pitch, edge);
    if (source.x == 5u) {
        float4 upper = lerp(float4(tl), float4(tr), t.x);
        float4 lower = lerp(float4(bl), float4(br), t.x);
        return uint4(lerp(upper, lower, t.y) + 0.5);
    }
    uint bits = source.x == 4u ? 11u : 7u;
    uint scale = 1u << bits;
    uint bias = source.x == 4u ? scale * scale / 2u - 1u : 0u;
    uint2 f = uint2(t * float(scale));
    uint4 upperBytes = tl * (scale - f.x) + tr * f.x;
    uint4 lowerBytes = bl * (scale - f.x) + br * f.x;
    return (upperBytes * (scale - f.y) + lowerBytes * f.y + bias) >> (2u * bits);
}

/**
 * @brief Resolve the last stop at equal positions and interpolate toward the next stop.
 * @param address First stop byte address.
 * @param count Number of offset and color pairs.
 * @param t Extended parameter in the unit interval.
 * @param straight Whether the stops contain unassociated colors.
 * @return Premultiplied RGBA bytes.
 */
uint4 StopColor(uint address, uint count, float t, bool straight) {
    uint low = 0, high = count;
    [loop] while (low < high) {
        uint mid = (low + high) / 2u;
        if (asfloat(pixels.Load(address + 8u * mid)) <= t) low = mid + 1u;
        else high = mid;
    }
    uint2 l = pixels.Load2(address + 8u * (max(1u, low) - 1u));
    uint2 r = pixels.Load2(address + 8u * min(count - 1u, low));
    float a = asfloat(l.x), b = asfloat(r.x);
    float amount = b > a ? (t - a) / (b - a) : 0.0;
    float4 rgba = lerp(float4(Decode(l.y)), float4(Decode(r.y)), amount);
    if (straight) rgba.rgb *= rgba.a / 255.0;
    return uint4(rgba + 0.5);
}

/**
 * @brief Multiply an affine coefficient by an odd sample numerator and accumulate.
 * @param value Previous low and high words.
 * @param address Coefficient byte address.
 * @param factor Doubled pixel center, or one for the origin.
 * @return Two signed limbs after rounding to 53 significant bits.
 */
uint2 AddCoordinate(uint2 value, uint address, uint factor) {
    uint2 pair = pixels.Load2(address);
    uint lo = (pair.x & 65535u) * factor;
    uint hi = (pair.x >> 16) * factor + (lo >> 16);
    uint low = ((hi << 16) | (lo & 65535u)) + value.x;
    uint high = pair.y * factor + (hi >> 16) + value.y + uint(low < value.x);
    uint magnitude = int(high) < 0 ? ~high + uint(low == 0u) : high;
    if (magnitude < 2097152u) return uint2(low, high);
    uint shift = firstbithigh(magnitude) - 20u;
    uint unit = 1u << shift;
    uint adjusted = low + unit / 2u - 1u + ((low >> shift) & 1u);
    return uint2(adjusted & ~(unit - 1u), high + uint(adjusted < low));
}

/**
 * @brief Recover the correct tap at a rounded inverse-coordinate boundary.
 * @param address Descriptor byte address.
 * @param axis Transform row number.
 * @param center Doubled device-space center.
 * @param estimate Float fallback for coordinates outside the limb range.
 * @param bits Number of fractional tap bits.
 * @param preceding Select the preceding texel for exact mask boundaries.
 * @return Coordinate reduced to the sampling grid.
 */
float ResolveCoordinate(uint address, uint axis, uint2 center, float estimate,
                        uint bits, bool preceding) {
    uint scale = (pixels.Load(address + 76u) >> (8u * axis)) & 255u;
    if (scale == 0u) return estimate;
    uint row = address + 80u + 24u * axis;
    uint2 value = AddCoordinate(uint2(0, 0), row + 8u, center.y);
    value = AddCoordinate(value, row, center.x);
    value = AddCoordinate(value, row + 16u, 1u);
    uint shift = scale - 32u - bits;
    float tap = float(int(value.y) >> shift);
    if (preceding && (value.x != 0u || (value.y & ((1u << shift) - 1u)) != 0u)) tap += 0.5;
    return tap / float(1u << bits);
}

/**
 * @brief Evaluate a primary or secondary descriptor at one device pixel center.
 * @param address Byte address in the packed paint prefix.
 * @param center Rasterizer sample center in the current attachment.
 * @return Premultiplied color or transparent black outside the gradient domain.
 */
uint4 PaintValue(uint address, float2 center) {
    uint4 mode = pixels.Load4(address);
    uint4 x = pixels.Load4(address + 16u);
    uint4 y = pixels.Load4(address + 32u);
    float3 p = float3(center, 1.0);
    float2 uv = float2(dot(asfloat(x.xyz), p), dot(asfloat(y.xyz), p));
    if (!all(isfinite(uv))) return 0;
    [branch] if (mode.x >= 4u) {
        if (mode.x == 6u || (mode.x == 5u && mode.w == 0u) || (mode.x == 4u && mode.w != 0u)) {
            uint bits = mode.w == 0u ? 0u : mode.x == 6u ? 7u : 11u;
            bool preceding = mode.x == 6u && mode.w == 0u;
            uint2 twice = uint2(center * 2.0);
            uv.x = ResolveCoordinate(address, 0u, twice, uv.x, bits, preceding);
            uv.y = ResolveCoordinate(address, 1u, twice, uv.y, bits, preceding);
        }
        return SampleBitmap(mode, int2(x.w, y.w), uv);
    }
    if (mode.y == 0u) return 0;
    float3 start = asfloat(pixels.Load3(address + 48u));
    float3 delta = asfloat(pixels.Load3(address + 64u)) - start;
    float2 v = uv - start.xy;
    float t = 0;
    if (mode.x == 1u) {
        float norm = dot(delta.xy, delta.xy);
        if (norm > 0.0) t = dot(v, delta.xy) / norm;
    } else if (mode.x == 2u) {
        float a = dot(delta.xy, delta.xy) - delta.z * delta.z;
        float b = dot(v, delta.xy) + start.z * delta.z;
        float c = dot(v, v) - start.z * start.z;
        if (a == 0.0) {
            if (b == 0.0) return 0;
            t = c / (2.0 * b);
        } else {
            float disc = b * b - a * c;
            if (disc < 0.0) return 0;
            float q = b + (b < 0.0 ? -sqrt(disc) : sqrt(disc));
            float first = q / a, second = q == 0.0 ? first : c / q;
            t = max(first, second);
            if (start.z + delta.z * t < 0.0) t = min(first, second);
        }
        if (start.z + delta.z * t < 0.0) return 0;
    } else {
        float angle = all(v == 0.0) ? 0.0 : atan2(v.y, v.x);
        t = (angle - start.z) / 6.28318530718;
    }
    if (!isfinite(t) || (mode.z == 0u && (t < 0.0 || t > 1.0))) return 0;
    if (mode.z == 2u) t = frac(t);
    if (mode.z == 3u) t = abs(t - 2.0 * round(0.5 * t));
    return StopColor(address + 80u, mode.y, saturate(t), mode.w != 0u);
}

/**
 * @brief Blend one aligned image, tinted mask or isolated layer.
 * @param input Device position and interpolated geometry coverage.
 * @return Final normalized color for an unblended store.
 */
float4 SampleSource(Varying input) : SV_Target {
    uint2 p = uint2(input.position.xy);
    uint2 q = uint2(int2(p) - crop.xy);
    if (draw.y < 128u && any(q >= uint2(crop.zw))) {
        discard;
    }
    uint4 dst = Decode(draw.w);
    [branch] if (rows.w == 0u) {
        uint2 d = channels.w != 0u ? p : p - uint2(max(crop.xy, 0));
        dst = Decode(pixels.Load(4u * (rows.z + d.y * rows.y + d.x)));
    }
    uint coverage = uint(round(input.weight));
    [branch] if (draw.y >= 64u) {
        bool separate = (draw.y & 32u) != 0u;
        uint alpha = draw.z;
        uint4 brush = Decode(draw.x);
        [branch] if (draw.y >= 128u) {
            uint4 paint = PaintValue(0u, input.position.xy);
            if (pixels.Load(0u) == 6u) {
                alpha = (alpha * paint.a + 127u) / 255u;
                [branch] if (pixels.Load(60u) != 0u) brush = PaintValue(128u, input.position.xy);
            } else {
                brush = paint;
            }
        }
        if (!separate) alpha = (alpha * coverage + 127u) / 255u;
        uint4 ink = BlendLayer(brush, dst, alpha, draw.y & 31u);
        if (separate) ink = Scale(ink, coverage) + Scale(dst, 255u - coverage);
        return float4(ink) / 255.0;
    }
    uint word = pixels.Load(4u * (planes.x + q.y * rows.x + q.x));
    uint4 over;
    if (draw.y != 0u) {
        uint alpha = ((word >> 24) * draw.z + 127u) / 255u;
        over = BlendLayer(Decode(draw.x), dst, alpha, draw.y - 1u);
    } else {
        if (planes.w != 0u) {
            uint4 original = Decode(pixels.Load(4u * (q.y * (draw.x & 0xffffffu) + q.x)));
            uint4 tint = Scale(Decode(planes.w), word >> 24);
            [branch] if ((planes.y | planes.z) != 0u) {
                float2 fraction = asfloat(planes.yz);
                uint address = 4u * (planes.x + q.y * rows.x + q.x);
                uint2 lower = pixels.Load2(address + 4u * rows.x);
                uint4 brush = Decode(planes.w);
                uint4 b = Scale(brush,pixels.Load(address + 4u) >> 24);
                uint4 c = Scale(brush,lower.x >> 24), d = Scale(brush,lower.y >> 24);
                float4 top = lerp(float4(tint),float4(b),fraction.x);
                float4 bottom = lerp(float4(c),float4(d),fraction.x);
                tint = uint4(lerp(top,bottom,fraction.y)+0.5);
            }
            uint4 pixel = original + Scale(tint, 255u - original.a);
            word = pixel.b | (pixel.g << 8) | (pixel.r << 16) | (pixel.a << 24);
        }
        uint4 src = Adjust(word);
        coverage = (coverage * (draw.x >> 24) + 127u) / 255u;
        if (channels.w == 0u) {
            return float4(BlendLayer(src, dst, coverage, draw.z)) / 255.0;
        }
        uint4 background = Decode(pixels.Load(4u * (planes.y + p.y * planes.z + p.x)));
        over = BlendLayer(src, background, 255u, draw.z);
    }
    return float4(Scale(over, coverage) + Scale(dst, 255u - coverage)) / 255.0;
}
)hlsl";

}

#endif
