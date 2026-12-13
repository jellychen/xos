#version 450
layout(location=1) in float weight;
layout(location=0) out vec4 color;
layout(std430, set=0, binding=0) readonly buffer Pixels {
    uint words[];
};
layout(push_constant) uniform Settings {
    ivec4 crop;
    uvec4 rows;
    uvec4 draw;
    ivec4 adjustment;
    uvec4 channels;
    uvec4 planes;
};

/**
 * @brief Decode one native premultiplied ARGB pixel.
 * @param word Packed input.
 * @return RGBA components with byte precision.
 */
uvec4 unpackColor(uint word) {
    return (uvec4(word) >> uvec4(16, 8, 0, 24)) & 255u;
}

/**
 * @brief Scale channels with the same rounding used by the CPU compositor.
 * @param pixel Premultiplied color.
 * @param alpha Coverage or opacity byte.
 * @return Scaled components.
 */
uvec4 scaleColor(uvec4 pixel, uint alpha) {
    return (pixel * alpha + 127u) / 255u;
}

/**
 * @brief Add fixed-point pairs on devices with only 32-bit shader integers.
 * @param x First pair, low word first.
 * @param y Second pair.
 * @return Signed sum in two words.
 */
uvec2 AddFixed(uvec2 x, uvec2 y) {
    uint carry;
    uint lo = uaddCarry(x.x,y.x,carry);
    return uvec2(lo,x.y+y.y+carry);
}

/**
 * @brief Round a signed value to the nearest 53-bit significand.
 * @param x Integer part in units of two to the power minus 61.
 * @param tail Remainder class, zero for exact and two for a half.
 * @return Fixed-point value after nearest-even rounding.
 */
uvec2 RoundFixed(uvec2 x, uint tail) {
    uint high = int(x.y) < 0 ? ~x.y + uint(x.x == 0u) : x.y;
    uint bit = 1u << max(0,findMSB(high)-20);
    if (bit > 1u) {
        uint lost = x.x & (bit-1u);
        x.x -= lost;
        tail = lost < bit/2u ? 0u : lost == bit/2u && tail == 0u ? 2u : 3u;
    }
    bool up = tail > 2u || (tail == 2u && (x.x & bit) != 0u);
    return AddFixed(x,uvec2(up ? bit : 0u,0));
}

/**
 * @brief Compute a normalized byte ratio through short integer division.
 * @param numerator Byte component or one.
 * @param divisor Positive alpha byte.
 * @return Fraction on the 61-bit grid.
 */
uvec2 NormalizedByte(uint numerator, uint divisor) {
    uint scaled = numerator << 13;
    uint first = scaled/divisor;
    scaled = (scaled % divisor) << 16;
    uint high = (first << 16) | (scaled/divisor);
    scaled = (scaled % divisor) << 16;
    uint low = (scaled/divisor) << 16;
    scaled = (scaled % divisor) << 16;
    low |= scaled/divisor;
    uint residue = 2u*(scaled%divisor);
    return RoundFixed(uvec2(low,high),residue == divisor ? 2u : residue > divisor ? 3u : uint(residue > 0u));
}

/**
 * @brief Accumulate a matrix product with a single significand rounding.
 * @param x Signed row coefficient.
 * @param y Nonnegative normalized component.
 * @param sum Previous signed accumulator.
 * @return Rounded coefficient product plus sum.
 */
uvec2 MultiplyAdd(uvec2 x, uvec2 y, uvec2 sum) {
    bool negative = int(x.y) < 0;
    if (negative) x = AddFixed(~x,uvec2(1,0));
    uvec2 a,b,c,d;
    umulExtended(x.x,y.x,a.y,a.x);
    umulExtended(x.y,y.x,b.y,b.x);
    umulExtended(x.x,y.y,c.y,c.x);
    umulExtended(x.y,y.y,d.y,d.x);
    uint carry1,carry2;
    uint mid = uaddCarry(a.y,b.x,carry1);
    mid = uaddCarry(mid,c.x,carry2);
    d = AddFixed(d,AddFixed(uvec2(b.y,0),uvec2(c.y,0)));
    d = AddFixed(d,uvec2(carry1+carry2,0));
    uvec2 product = (d << 3) | (uvec2(mid,d.x) >> 29);
    uint fraction = mid & 0x1fffffffu;
    uint tail = fraction < 0x10000000u ? uint((fraction|a.x) != 0u) :
                fraction == 0x10000000u && a.x == 0u ? 2u : 3u;
    if (negative) {
        product = AddFixed(~product,uvec2(uint(tail == 0u),0));
        if (tail != 0u) tail = 4u-tail;
    }
    return RoundFixed(AddFixed(product,sum),tail);
}

/**
 * @brief Resolve a half-byte using the original row's fixed-point coefficients.
 * @param pixel Unadjusted RGBA sample.
 * @param row Output channel index.
 * @param guard Additional coefficient precision.
 * @param alpha Quantized opacity or 255 for alpha.
 * @return Rounded premultiplied channel.
 */
uint PreciseChannel(uvec4 pixel, uint row, uint guard, uint alpha) {
    uint offset = channels.y + 24u + 10u*row;
    uvec2 inverse = NormalizedByte(uint(pixel.a > 0u),max(pixel.a,1u));
    uvec2 sum = uvec2(0);
    for (uint i=0u; i<4u; ++i) {
        uint k = i < 2u ? 1u-i : i;
        uint addr = offset+2u*k;
        uvec2 component;
        if (k == 3u) {
            component = NormalizedByte(pixel.a,255u);
        } else {
            umulExtended(inverse.x,pixel[k],component.y,component.x);
            component.y += inverse.y*pixel[k];
            component = RoundFixed(component,0u);
        }
        sum = MultiplyAdd(uvec2(words[addr],words[addr+1]),component,sum);
    }
    sum = RoundFixed(AddFixed(sum,uvec2(words[offset+8],words[offset+9])),0u);
    if (int(sum.y) < 0) return 0u;
    if (guard != 0u) sum = (sum >> guard) | uvec2(sum.y << (32u-guard),0);
    if (sum.y >= 0x20000000u) return alpha;
    uvec2 weighted = MultiplyAdd(sum,NormalizedByte(alpha,255u),uvec2(0));
    uvec2 part = AddFixed(weighted,uvec2(128,0));
    part = (part >> 8) | uvec2(part.y << 24,0);
    return RoundFixed(AddFixed(AddFixed(weighted,~part),uvec2(1,0x100000)),0u).y >> 21;
}

/**
 * @brief Apply the selected pointwise filter before group opacity.
 * @param word Native premultiplied image or attachment sample.
 * @return Transformed RGBA bytes.
 */
uvec4 adjustColor(uint word) {
    if (channels.x == 0xffffffffu) {
        vec4 rgba = vec4(unpackColor(word));
        rgba.rgb /= max(1.0, rgba.a);
        rgba.a /= 255.0;
        vec4 outputColor;
        for (uint i = 0u; i < 4u; ++i) {
            uint base = channels.y + i * 4u;
            vec4 row = uintBitsToFloat(uvec4(words[base], words[base+1], words[base+2], words[base+3]));
            float bias = uintBitsToFloat(words[channels.y + 16u + i]);
            outputColor[i] = clamp(dot(row, rgba) + bias, 0.0, 1.0);
        }
        uvec4 bytes;
        uint alpha = 255u;
        for (int i=3; i>=0; --i) {
            float raw = outputColor[i]*float(alpha)+0.5;
            bytes[i] = uint(raw);
            uint guard = words[channels.y+20u+uint(i)];
            if (guard <= 8u && abs(raw-round(raw)) < 0.0002) {
                bytes[i] = PreciseChannel(unpackColor(word),uint(i),guard,alpha);
            }
            if (i == 3) alpha = bytes.a;
        }
        return bytes;
    }
    int a = int(word >> 24);
    ivec3 rgb = ivec3((uvec3(word) >> channels.xyz) & 255u);
    if (adjustment.w != 512) {
        int alpha = (a * adjustment.w + 256) >> 9;
        return uvec4(min((rgb * alpha + a / 2) / max(a, 1), ivec3(alpha)), alpha);
    }
    if (adjustment.y != 512 || adjustment.z != 0) {
        rgb = (rgb * adjustment.y + a * adjustment.z + 256) >> 9;
    } else if (adjustment.x < 0) {
        rgb = a - rgb;
    } else if (adjustment.x != 256) {
        int lum = 54 * rgb.r + 183 * rgb.g + 19 * rgb.b;
        rgb = (32768 + (256 - adjustment.x) * lum + rgb * (adjustment.x * 256)) >> 16;
    }
    return uvec4(clamp(rgb, ivec3(0), ivec3(a)), a);
}

/**
 * @brief Evaluate one source and destination overlap in straight RGB.
 * @param s Straight source.
 * @param d Straight destination.
 * @param op Screen through HSL luminosity.
 * @return Overlap before applying alpha.
 */
vec3 BlendOverlap(vec3 s, vec3 d, uint op) {
    if (op == 15u) return 1.0 - (1.0-s)*(1.0-d);
    if (op == 16u || op == 21u) {
        bvec3 dark = lessThanEqual(op == 16u ? d : s, vec3(0.5));
        return mix(1.0-2.0*(1.0-s)*(1.0-d), 2.0*s*d, dark);
    }
    if (op == 17u) return min(s,d);
    if (op == 18u) return max(s,d);
    if (op == 19u) return min(vec3(1),d/max(vec3(1e-12),1.0-s));
    if (op == 20u) return 1.0-min(vec3(1),(1.0-d)/max(vec3(1e-12),s));
    if (op == 22u) {
        vec3 curve = mix(((16.0*d-12.0)*d+4.0)*d,sqrt(d),greaterThan(d,vec3(0.25)));
        vec3 slope = mix(d*(1.0-d),curve-d,greaterThan(s,vec3(0.5)));
        return d+(2.0*s-1.0)*slope;
    }
    if (op == 23u) return abs(d-s);
    if (op == 24u) return s+d-2.0*s*d;
    vec3 hue = op == 26u || op == 28u ? d : s;
    if (op == 25u || op == 26u) {
        vec3 donor = op == 26u ? s : d;
        float saturation = max(donor.x,max(donor.y,donor.z))-min(donor.x,min(donor.y,donor.z));
        hue -= min(hue.x,min(hue.y,hue.z));
        hue *= saturation / max(max(hue.x,max(hue.y,hue.z)),1e-12);
    }
    const vec3 weights = vec3(0.30,0.59,0.11);
    float luma = dot(weights,op == 28u ? s : d);
    hue += luma-dot(weights,hue);
    float lowest = min(hue.x,min(hue.y,hue.z));
    float highest = max(hue.x,max(hue.y,hue.z));
    float gain = lowest < 0.0 ? luma/(luma-lowest) :
                 highest > 1.0 ? (1.0-luma)/(highest-luma) : 1.0;
    return luma + (hue-luma)*gain;
}

/**
 * @brief Composite artistic modes using their respective coverage and rounding rules.
 * @param src Premultiplied source bytes.
 * @param dst Stored destination bytes.
 * @param opacity Effective coverage.
 * @param op Artistic operator ordinal.
 * @return Quantized premultiplied color.
 */
uvec4 BlendArtistic(uvec4 src, uvec4 dst, uint opacity, uint op) {
    bool continuous = op == 19u || op == 20u || op == 22u || op >= 25u;
    uvec4 ink = continuous ? src : scaleColor(src,opacity);
    if (ink.a == 0u) return dst;
    vec3 mixed = BlendOverlap(vec3(ink.rgb)/float(ink.a),vec3(dst.rgb)/float(max(dst.a,1u)),op);
    if (!continuous) {
        uint alpha = ink.a + dst.a - (ink.a*dst.a + 127u)/255u;
        vec3 outer = vec3(ink.rgb*(255u-dst.a)+dst.rgb*(255u-ink.a));
        vec3 rgb = (outer+float(ink.a*dst.a)*mixed)/255.0;
        return uvec4(uvec3(clamp(rgb+0.5,0.0,float(alpha))),alpha);
    }
    const float unit = 1.0/255.0;
    vec4 s = (vec4(src)*unit)*(float(opacity)*unit);
    vec4 d = vec4(dst)*unit;
    float alpha = fma(d.a,1.0-s.a,s.a);
    vec3 rgb = s.rgb*(1.0-d.a)+d.rgb*(1.0-s.a)+mixed*(s.a*d.a);
    uint a = min(255u,uint(alpha*256.0));
    return uvec4(uvec3(clamp(rgb*256.0,0.0,float(a))),a);
}

/**
 * @brief Resolve Porter-Duff, additive, saturating and multiply operators.
 * @param src Original premultiplied layer pixel.
 * @param dst Parent pixel.
 * @param opacity Group opacity combined with geometry coverage.
 * @param op Integer blend operator.
 * @return Quantized result for one unblended store.
 */
uvec4 compose(uvec4 src, uvec4 dst, uint opacity, uint op) {
    uvec4 covered = scaleColor(src, opacity);
    if (op == 2u) return covered + scaleColor(dst, 255u - covered.a);
    if (op == 6u || opacity == 0u) return dst;
    if (op >= 15u) return BlendArtistic(src, dst, opacity, op);
    if (op == 0u) return scaleColor(dst, 255u - opacity);
    if (op == 1u) return covered + scaleColor(dst, 255u - opacity);
    if (op == 3u || op == 4u || op == 8u || op == 10u) {
        uvec4 full = op == 3u ? scaleColor(src, dst.a) :
                     op == 4u ? scaleColor(src, 255u - dst.a) : scaleColor(dst, src.a);
        if (op == 10u) full += scaleColor(src, 255u - dst.a);
        return scaleColor(full, opacity) + scaleColor(dst, 255u - opacity);
    }
    uvec4 outside = scaleColor(covered, 255u - dst.a);
    uvec4 under = scaleColor(dst, 255u - covered.a);
    if (op == 5u) return scaleColor(covered, dst.a) + under;
    if (op == 7u) return dst + outside;
    if (op == 9u) return under;
    if (op == 11u) return outside + under;
    if (op == 12u) return min(covered + dst, 255u);
    if (op == 13u) {
        if (src.a <= 255u - dst.a) return covered + dst;
        uint divisor = 255u * src.a;
        return dst + (src * ((255u - dst.a) * opacity) + divisor / 2u) / divisor;
    }
    return min(outside + under + (covered * dst + 127u) / 255u, 255u);
}

/**
 * @brief Resolve a signed texel index into a tightly packed buffer plane.
 * @param entry Initial word of the image.
 * @param xy Texel before extension.
 * @param extent Logical bitmap dimensions.
 * @param rule Transparent, padded, repeated or reflected extension.
 * @return RGBA bytes or transparent black.
 */
uvec4 FetchBitmap(uint entry, ivec2 xy, ivec2 extent, uint rule) {
    if (rule == 0u && any(greaterThanEqual(uvec2(xy), uvec2(extent)))) return uvec4(0);
    if (rule == 1u) xy = clamp(xy, ivec2(0), extent - 1);
    if (rule > 1u) {
        ivec2 period = rule == 2u ? extent : extent * 2;
        xy = (xy % period + period) % period;
        if (rule == 3u) xy = min(xy, period - xy - 1);
    }
    return unpackColor(words[entry + uint(xy.y) * uint(extent.x) + uint(xy.x)]);
}

/**
 * @brief Evaluate a transformed texture with its native rounding convention.
 * @param mode Source type, first word, extension and sampling filter.
 * @param size Original source dimensions.
 * @param uv Inverse-mapped device center.
 * @return Quantized premultiplied sample.
 */
uvec4 TextureValue(uvec4 mode, ivec2 size, vec2 uv) {
    uint rule = mode.x == 5u ? 1u : mode.z;
    if (rule > 1u) uv = mod(uv, vec2(size) * float(rule - 1u));
    else uv = clamp(uv, vec2(-1), vec2(size) + 1.0);
    if (mode.w == 0u) {
        ivec2 texel = ivec2(ceil(uv)) - 1;
        if (mode.x == 5u) texel = ivec2(floor(uv));
        if (mode.x == 4u) {
            if (rule == 0u && (any(lessThan(uv, vec2(0))) ||
                               any(greaterThanEqual(uv, vec2(size))))) return uvec4(0);
            texel = max(texel, ivec2(0));
        }
        return FetchBitmap(mode.y, texel, size, rule);
    }
    vec2 grid = uv - 0.5;
    ivec2 cell = ivec2(floor(grid));
    vec2 mixBy = fract(grid);
    uvec4 a = FetchBitmap(mode.y, cell, size, rule);
    uvec4 b = FetchBitmap(mode.y, cell + ivec2(1, 0), size, rule);
    uvec4 c = FetchBitmap(mode.y, cell + ivec2(0, 1), size, rule);
    uvec4 d = FetchBitmap(mode.y, cell + 1, size, rule);
    if (mode.x == 5u) {
        vec4 first = mix(vec4(a), vec4(b), mixBy.x);
        vec4 last = mix(vec4(c), vec4(d), mixBy.x);
        return uvec4(mix(first, last, mixBy.y) + 0.5);
    }
    uint unit = mode.x == 4u ? 2048u : 128u;
    uint bias = mode.x == 4u ? 2097151u : 0u;
    uvec2 f = uvec2(mixBy * float(unit));
    uvec4 row0 = a * (unit - f.x) + b * f.x;
    uvec4 row1 = c * (unit - f.x) + d * f.x;
    return (row0 * (unit - f.y) + row1 * f.y + bias) / (unit * unit);
}

/**
 * @brief Resolve a gradient parameter from its two defining triples.
 * @param kind Linear, radial or conic selector.
 * @param offset Displacement from the first center.
 * @param change Center displacement and radius delta.
 * @param initial First radius or angular origin.
 * @param t Output parameter before extension.
 * @return False when no valid radial solution exists.
 */
bool GradientPosition(uint kind, vec2 offset, vec3 change, float initial, out float t) {
    if (kind == 1u) {
        float length2 = dot(change.xy, change.xy);
        t = length2 > 0.0 ? dot(offset, change.xy) / length2 : 0.0;
    } else if (kind == 2u) {
        float a = dot(change.xy, change.xy) - change.z * change.z;
        float b = dot(offset, change.xy) + initial * change.z;
        float c = dot(offset, offset) - initial * initial;
        if (a == 0.0) {
            if (b == 0.0) return false;
            t = 0.5 * c / b;
        } else {
            float determinant = b * b - a * c;
            if (determinant < 0.0) return false;
            float q = b + (b < 0.0 ? -1.0 : 1.0) * sqrt(determinant);
            float x = q / a, y = q == 0.0 ? x : c / q;
            t = max(x, y);
            if (initial + t * change.z < 0.0) t = min(x, y);
        }
        if (initial + t * change.z < 0.0) return false;
    } else {
        float angle = offset.x == 0.0 ? sign(offset.y) * 1.57079632679 : atan(offset.y, offset.x);
        t = (angle - initial) / 6.28318530718;
    }
    return !(isinf(t) || isnan(t));
}

/**
 * @brief Add a fixed-point row term and retain a binary64 significand.
 * @param accum Previous sum in low and high words.
 * @param index Coefficient word index.
 * @param factor Twice the center coordinate, or one for translation.
 * @return Signed sum rounded to nearest with ties to even.
 */
uvec2 MapTerm(uvec2 accum, uint index, uint factor) {
    uint carry, product;
    umulExtended(words[index], factor, carry, product);
    uint low = product + accum.x;
    uint high = words[index + 1u] * factor + carry + accum.y + uint(low < product);
    uint magnitude = int(high) < 0 ? ~high + uint(low == 0u) : high;
    int discarded = findMSB(magnitude) - 20;
    if (discarded <= 0) return uvec2(low, high);
    uint unit = 1u << discarded;
    uint rounded = low + (unit >> 1) - 1u + ((low >> discarded) & 1u);
    return uvec2(rounded & ~(unit - 1u), high + uint(rounded < low));
}

/**
 * @brief Determine the side of a mask or pattern tap without optional device doubles.
 * @param base Bitmap descriptor word index.
 * @param axis Row of the affine map.
 * @param estimate Single-precision fallback for extreme transforms.
 * @param bits Fractional precision required by this sampler.
 * @param ceilTap True for nearest masks whose integral coordinates select the lower tap.
 * @return Mapped coordinate quantized to the selected grid.
 */
float MapTap(uint base, uint axis, float estimate, uint bits, bool ceilTap) {
    uint scale = (words[base + 19u] >> (8u * axis)) & 255u;
    if (scale == 0u) return estimate;
    uint row = base + 20u + 6u * axis;
    uvec2 center = uvec2(2.0 * gl_FragCoord.xy);
    uvec2 sum = MapTerm(uvec2(0), row + 2u, center.y);
    sum = MapTerm(sum, row, center.x);
    sum = MapTerm(sum, row + 4u, 1u);
    uint shift = scale - bits - 32u;
    int cell = int(sum.y) >> shift;
    bool remainder = sum.x != 0u || (sum.y & ((1u << shift) - 1u)) != 0u;
    return (float(cell) + (ceilTap && remainder ? 0.5 : 0.0)) / float(1u << bits);
}

/**
 * @brief Decode one descriptor from the packed source prefix.
 * @param base Word index for the primary source or its independent mask brush.
 * @return Premultiplied RGBA bytes.
 */
uvec4 PaintValue(uint base) {
    uvec4 mode = uvec4(words[base], words[base+1], words[base+2], words[base+3]);
    vec3 x = uintBitsToFloat(uvec3(words[base+4], words[base+5], words[base+6]));
    vec3 y = uintBitsToFloat(uvec3(words[base+8], words[base+9], words[base+10]));
    vec3 center = vec3(gl_FragCoord.xy, 1.0);
    vec2 point = vec2(dot(x, center), dot(y, center));
    if (any(isinf(point)) || any(isnan(point))) return uvec4(0);
    if (mode.x >= 4u) {
        if (mode.x == 6u || (mode.x == 4u && mode.w != 0u) || (mode.x == 5u && mode.w == 0u)) {
            uint bits = mode.w == 0u ? 0u : mode.x == 4u ? 11u : 7u;
            bool ceilTap = mode.x == 6u && mode.w == 0u;
            point.x = MapTap(base, 0u, point.x, bits, ceilTap);
            point.y = MapTap(base, 1u, point.y, bits, ceilTap);
        }
        return TextureValue(mode, ivec2(words[base+7], words[base+11]), point);
    }
    vec3 start = uintBitsToFloat(uvec3(words[base+12], words[base+13], words[base+14]));
    vec3 end = uintBitsToFloat(uvec3(words[base+16], words[base+17], words[base+18]));
    float t;
    if (mode.y == 0u || !GradientPosition(mode.x, point - start.xy, end - start, start.z, t)) {
        return uvec4(0);
    }
    if (mode.z == 0u && (t < 0.0 || t > 1.0)) return uvec4(0);
    if (mode.z == 2u) t = fract(t);
    if (mode.z == 3u) t = abs(t - 2.0 * round(t * 0.5));
    t = clamp(t, 0.0, 1.0);
    /*
     * Each stop spans two words. Skip equal offsets to keep the last color.
     */
    uint stops = base + 20u;
    uint low = 0u, high = mode.y;
    while (low < high) {
        uint mid = (low + high) >> 1;
        if (uintBitsToFloat(words[stops + 2u * mid]) > t) high = mid;
        else low = mid + 1u;
    }
    uint a = stops + 2u * (max(low, 1u) - 1u);
    uint b = stops + 2u * min(low, mode.y - 1u);
    float left = uintBitsToFloat(words[a]), right = uintBitsToFloat(words[b]);
    float f = right > left ? (t - left) / (right - left) : 0.0;
    vec4 value = mix(vec4(unpackColor(words[a+1])), vec4(unpackColor(words[b+1])), f);
    if (mode.w != 0u) value.rgb *= value.a / 255.0;
    return uvec4(value + 0.5);
}

/**
 * @brief Composite the image or tinted mask with independent clip and opacity rounding.
 */
void main() {
    uvec2 p = uvec2(gl_FragCoord.xy);
    uvec2 q = uvec2(ivec2(p) - crop.xy);
    if (draw.y < 128u && any(greaterThanEqual(q, uvec2(crop.zw)))) {
        discard;
    }
    uvec2 d = channels.w != 0u ? p : p - uvec2(max(crop.xy, ivec2(0)));
    uvec4 dst = unpackColor(rows.w != 0u ? draw.w : words[rows.z + d.y * rows.y + d.x]);
    uint clip = uint(round(weight));
    if (draw.y >= 64u) {
        bool separate = (draw.y & 32u) != 0u;
        uint alpha = draw.z;
        uvec4 tint = unpackColor(draw.x);
        if (draw.y >= 128u) {
            uvec4 value = PaintValue(0u);
            if (words[0] == 6u) {
                alpha = (alpha * value.a + 127u) / 255u;
                if (words[15] != 0u) tint = PaintValue(32u);
            } else {
                tint = value;
            }
        }
        if (!separate) alpha = (alpha * clip + 127u) / 255u;
        uvec4 ink = compose(tint, dst, alpha, draw.y & 31u);
        if (separate) ink = scaleColor(ink, clip) + scaleColor(dst, 255u - clip);
        color = vec4(ink) / 255.0;
        return;
    }
    uint word = words[planes.x + q.y * rows.x + q.x];
    uvec4 over;
    if (draw.y != 0u) {
        uint alpha = ((word >> 24) * draw.z + 127u) / 255u;
        over = compose(unpackColor(draw.x), dst, alpha, draw.y - 1u);
    } else {
        if (planes.w != 0u) {
            uvec4 original = unpackColor(words[q.y * uint(crop.z) + q.x]);
            uvec4 tint = scaleColor(unpackColor(planes.w), word >> 24);
            if ((planes.y | planes.z) != 0u) {
                vec2 fraction = uintBitsToFloat(planes.yz);
                uint index = planes.x + q.y * rows.x + q.x;
                uvec4 brush = unpackColor(planes.w);
                uvec4 b = scaleColor(brush, words[index+1] >> 24);
                uvec4 c = scaleColor(brush, words[index+rows.x] >> 24);
                uvec4 d = scaleColor(brush, words[index+rows.x+1] >> 24);
                vec4 first = mix(vec4(tint),vec4(b),fraction.x);
                vec4 last = mix(vec4(c),vec4(d),fraction.x);
                tint = uvec4(mix(first,last,fraction.y)+0.5);
            }
            uvec4 pixel = original + scaleColor(tint, 255u - original.a);
            word = pixel.b | (pixel.g << 8) | (pixel.r << 16) | (pixel.a << 24);
        }
        uvec4 src = adjustColor(word);
        clip = (clip * (draw.x >> 24) + 127u) / 255u;
        if (channels.w == 0u) {
            color = vec4(compose(src, dst, clip, draw.z)) / 255.0;
            return;
        }
        uvec4 background = unpackColor(words[planes.y + p.y * planes.z + p.x]);
        over = compose(src, background, 255u, draw.z);
    }
    color = vec4(scaleColor(over, clip) + scaleColor(dst, 255u - clip)) / 255.0;
}
