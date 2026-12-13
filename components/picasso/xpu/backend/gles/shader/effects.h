/**
 * @file effects.h
 * @brief Integer GLES 3 fragment passes for isolated foregrounds.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_GLES_SHADER_EFFECTS_H
#define XOS_PICASSO_XPU_BACKEND_GLES_SHADER_EFFECTS_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Separate pointwise composition and separable blur with byte-accurate intermediate stores.
 * @details Source and destination coordinates increase from the first row of the Picasso image.
 */
inline constexpr char kGlesEffects[] = R"glsl(#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
in float weight;
out vec4 result;
uniform sampler2D sourceImage;
uniform sampler2D parentImage;
uniform sampler2D auxiliaryImage;
uniform ivec4 operation;
uniform ivec4 crop;
uniform ivec4 adjustment;
uniform ivec4 channels;
uniform ivec4 shadowOffset;
uniform uvec4 coefficients[129];

/**
 * @brief Extend the logical input only on the first pass of a blur axis.
 * @param p Source coordinate in the visible subset of a retained texture.
 * @return Premultiplied RGBA channel values.
 */
uvec4 samplePixel(ivec2 p) {
    if (operation.w == 0 && (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, crop.zw)))) {
        return uvec4(0);
    }
    p = clamp(p, ivec2(0), crop.zw - 1);
    return uvec4(round(texelFetch(sourceImage, p, 0) * 255.0));
}

/**
 * @brief Apply an odd moving average or a symmetric discrete convolution.
 * @param p Input center after accounting for the remaining halo.
 * @return Rounded RGBA sample for the next pass.
 */
uvec4 filterAxis(ivec2 p) {
    ivec2 stepAxis = operation.y == 0 ? ivec2(1, 0) : ivec2(0, 1);
    int radius = operation.z;
    uvec4 center = samplePixel(p);
    if (operation.x == 1) {
        uvec4 sum = center;
        for (int i = 1; i <= radius; ++i) {
            sum += samplePixel(p - stepAxis * i) + samplePixel(p + stepAxis * i);
        }
        return (sum + uint(radius)) / uint(2 * radius + 1);
    }
    /*
     * Each limb fits in 32 bits even for 257 fully opaque input samples.
     * Delay propagation of fractional carries until all pairs have contributed.
     */
    uvec4 low = center * coefficients[0].x;
    uvec4 middle = center * coefficients[0].y;
    uvec4 high = center * coefficients[0].z;
    for (int i = 1; i <= radius; ++i) {
        uvec4 pair = samplePixel(p - stepAxis * i) + samplePixel(p + stepAxis * i);
        low += pair * coefficients[i].x;
        middle += pair * coefficients[i].y;
        high += pair * coefficients[i].z;
    }
    middle += low >> 16;
    high += middle >> 16;
    return (high + 32768u) >> 16;
}

/**
 * @brief Unsigned 32 by 32 bit multiplication using ES 3.0 half words.
 * @param a First factor.
 * @param b Second factor.
 * @return Product in low and high words.
 */
uvec2 FullProduct(uint a, uint b) {
    uint low = (a & 65535u)*(b & 65535u);
    uint x = (a >> 16)*(b & 65535u) + (low >> 16);
    uint y = (b >> 16)*(a & 65535u) + (x & 65535u);
    return uvec2(a*b, (a >> 16)*(b >> 16) + (x >> 16) + (y >> 16));
}

/**
 * @brief Add two signed fixed-point words including carry.
 * @param a Left operand.
 * @param b Right operand.
 * @return Two's complement sum.
 */
uvec2 AddPair(uvec2 a, uvec2 b) {
    uvec2 sum = a+b;
    sum.y += uint(sum.x < a.x);
    return sum;
}

/**
 * @brief Recover the nearest binary64 result of an accumulated product.
 * @param whole Signed floor in units of two to the power minus 61.
 * @param residue Fractional comparison code, zero for exact, one below half, two at half, three above.
 * @return Rounded fixed-point pair.
 */
uvec2 RoundPair(uvec2 whole, uint residue) {
    uint mag = int(whole.y) < 0 ? ~whole.y + uint(whole.x == 0u) : whole.y;
    uint exponent = (floatBitsToUint(float(max(mag,1u))) >> 23) - 127u;
    if ((1u << exponent) > mag) --exponent;
    uint stepSize = 1u << (max(20u,exponent) - 20u);
    if (stepSize > 1u) {
        uint lower = whole.x & (stepSize-1u);
        residue = lower < stepSize/2u ? 0u : lower > stepSize/2u || residue != 0u ? 3u : 2u;
        whole.x -= lower;
    }
    if (residue > 2u || (residue == 2u && (whole.x & stepSize) != 0u)) {
        whole = AddPair(whole,uvec2(stepSize,0));
    }
    return whole;
}

/**
 * @brief Evaluate a signed coefficient times a normalized component plus a running sum.
 * @param coefficient Signed coefficient pair.
 * @param value Nonnegative component.
 * @param prior Previous accumulator.
 * @return Rounded product sum on the 61-bit fractional grid.
 */
uvec2 ColorTerm(uvec2 coefficient, uvec2 value, uvec2 prior) {
    bool negative = int(coefficient.y) < 0;
    uvec2 m = negative ? AddPair(~coefficient,uvec2(1,0)) : coefficient;
    uvec2 low = FullProduct(m.x,value.x);
    uvec2 high = FullProduct(m.y,value.y);
    uvec2 left = FullProduct(m.x,value.y);
    uvec2 right = FullProduct(m.y,value.x);
    uvec2 middle = AddPair(uvec2(low.y,high.x),left);
    high.y += uint(middle.y < left.y || (middle.y == left.y && middle.x < left.x));
    uvec2 next = AddPair(middle,right);
    high.y += uint(next.y < right.y || (next.y == right.y && next.x < right.x));
    uvec2 whole = (uvec2(next.y, high.y) << 3) | (next >> 29);
    uint fraction = next.x & 0x1fffffffu;
    uint residue = fraction >= 0x10000000u ? (fraction == 0x10000000u && low.x == 0u ? 2u : 3u)
                                           : uint((fraction | low.x) != 0u);
    if (negative) {
        whole = AddPair(~whole,uvec2(uint(residue == 0u),0));
        if (residue != 0u) residue = 4u-residue;
    }
    return RoundPair(AddPair(whole,prior),residue);
}

/**
 * @brief Divide two small integers without losing the low significand bits.
 * @param n Numerator at most the denominator.
 * @param d Nonzero byte divisor.
 * @return Normalized 61-bit fraction.
 */
uvec2 ByteFraction(uint n, uint d) {
    uint part = n << 13;
    uint hi = part/d;
    part = (part%d) << 16;
    hi = (hi << 16) | (part/d);
    part = (part%d) << 16;
    uint lo = part/d;
    part = (part%d) << 16;
    lo = (lo << 16) | (part/d);
    uint rest = 2u*(part%d);
    return RoundPair(uvec2(lo,hi),rest > d ? 3u : rest == d ? 2u : uint(rest != 0u));
}

/**
 * @brief Load one signed matrix element.
 * @param index Row-major coefficient number.
 * @return Two words of the original scaled coefficient.
 */
uvec2 MatrixPair(int index) {
    uvec4 entry = coefficients[6+index/2];
    return (index & 1) == 0 ? entry.xy : entry.zw;
}

/**
 * @brief Resolve a near-half channel in the CPU matrix's arithmetic order.
 * @param pixel Premultiplied RGBA bytes.
 * @param row Matrix row index.
 * @param opacity Previously rounded output alpha, or 255 for the alpha row.
 * @param guard Extra fractional bits for the selected row.
 * @return Rounded byte.
 */
uint ResolveChannel(uvec4 pixel, int row, uint opacity, uint guard) {
    int first = row*5;
    uvec2 scale = ByteFraction(uint(pixel.a != 0u),max(pixel.a,1u));
    uvec2 sum = uvec2(0);
    for (int i=0; i<4; ++i) {
        int k = i < 2 ? 1-i : i;
        uvec2 component = k == 3 ? ByteFraction(pixel.a,255u) :
            RoundPair(AddPair(FullProduct(scale.x,pixel[k]),uvec2(0,scale.y*pixel[k])),0u);
        sum = ColorTerm(MatrixPair(first+k),component,sum);
    }
    sum = RoundPair(AddPair(sum,MatrixPair(first+4)),0u);
    if (int(sum.y) < 0) return 0u;
    if (guard != 0u) sum = (sum >> guard) | uvec2(sum.y << (32u-guard),0);
    if (sum.y >= 0x20000000u) return opacity;
    uvec2 weighted = ColorTerm(sum,ByteFraction(opacity,255u),uvec2(0));
    uvec2 part = AddPair(weighted,uvec2(128,0));
    part = (part >> 8) | uvec2(part.y << 24,0);
    uvec2 rounded = AddPair(AddPair(weighted,~part),uvec2(1,0x100000));
    return RoundPair(rounded,0u).y >> 21;
}

/**
 * @brief Resolve channel selection and premultiplied color arithmetic before layer opacity.
 * @param pixel Rounded source in RGBA order.
 * @return Color clamped to its transformed alpha.
 */
uvec4 adjustColor(uvec4 pixel) {
    if (channels.x < 0) {
        vec4 rgba = vec4(vec3(pixel.rgb) / max(1.0, float(pixel.a)), float(pixel.a) / 255.0);
        vec4 value = uintBitsToFloat(coefficients[4]);
        for (int row = 0; row < 4; ++row) {
            value[row] += dot(rgba, uintBitsToFloat(coefficients[row]));
        }
        value = clamp(value, 0.0, 1.0);
        uvec4 bytes;
        uint opacity = 255u;
        for (int i = 3; i >= 0; --i) {
            float rounded = value[i] * float(opacity) + 0.5;
            bytes[i] = uint(rounded);
            uint guard = coefficients[5][i];
            if (guard <= 8u && abs(rounded-round(rounded)) < 0.0002) {
                bytes[i] = ResolveChannel(pixel,i,opacity,guard);
            }
            if (i == 3) opacity = bytes.a;
        }
        return bytes;
    }
    uint word = (pixel.a << 24) | (pixel.r << 16) | (pixel.g << 8) | pixel.b;
    ivec3 color = ivec3((uvec3(word) >> uvec3(channels.zyx)) & 255u);
    if (adjustment.w != 512) {
        uint alpha = (pixel.a * uint(adjustment.w) + 256u) >> 9;
        uvec3 rgb = (uvec3(color) * alpha + pixel.a / 2u) / max(pixel.a, 1u);
        return uvec4(min(rgb, uvec3(alpha)), alpha);
    }
    int alpha = int(pixel.a);
    int factor = adjustment.x;
    if (adjustment.y != 512 || adjustment.z != 0) {
        color = (color * adjustment.y + alpha * adjustment.z + 256) >> 9;
    } else if (factor < 0) {
        color = alpha - color;
    } else if (factor != 256) {
        int lum = 54 * color.r + 183 * color.g + 19 * color.b;
        color = (32768 + (256 - factor) * lum + color * (factor * 256)) >> 16;
    }
    return uvec4(clamp(color, ivec3(0), ivec3(alpha)), pixel.a);
}

/**
 * @brief Multiply each color component by a normalized byte.
 * @param color Premultiplied input.
 * @param amount Weight in the closed interval from zero to 255.
 * @return Premultiplied byte result.
 */
uvec4 modulate(uvec4 color, uint amount) {
    return (color * amount + 127u) / 255u;
}

/**
 * @brief Evaluate artistic operations in straight RGB.
 * @param s Straight foreground.
 * @param d Straight background.
 * @param op Screen through luminosity.
 * @return Color of the overlap before compositing.
 */
vec3 ArtisticColor(vec3 s, vec3 d, int op) {
    if (op == 15) return s + d - s*d;
    if (op == 16 || op == 21) {
        vec3 pivot = op == 16 ? d : s;
        return mix(1.0 - 2.0*(1.0-s)*(1.0-d), 2.0*s*d, lessThanEqual(pivot,vec3(0.5)));
    }
    if (op == 17) return min(s,d);
    if (op == 18) return max(s,d);
    if (op == 19) return min(vec3(1), d/max(1.0-s,vec3(1e-12)));
    if (op == 20) return 1.0-min(vec3(1),(1.0-d)/max(s,vec3(1e-12)));
    if (op == 22) {
        vec3 curve = mix(sqrt(d), ((16.0*d-12.0)*d+4.0)*d, lessThanEqual(d,vec3(0.25)));
        return d + (2.0*s-1.0)*mix(curve-d,d*(1.0-d),lessThanEqual(s,vec3(0.5)));
    }
    if (op == 23) return abs(s-d);
    if (op == 24) return s+d-2.0*s*d;
    /*
     * Transfer saturation before luminosity, then clip all components
     * around the same luma to preserve the selected hue.
     */
    vec3 c = op == 26 || op == 28 ? d : s;
    if (op <= 26) {
        vec3 donor = op == 25 ? d : s;
        float span = max(donor.r,max(donor.g,donor.b))-min(donor.r,min(donor.g,donor.b));
        float low = min(c.r,min(c.g,c.b));
        c = (c-low)*(span/max(max(c.r,max(c.g,c.b))-low,1e-12));
    }
    const vec3 luma = vec3(0.30,0.59,0.11);
    float target = dot(op == 28 ? s : d,luma);
    c += target-dot(c,luma);
    float low = min(c.r,min(c.g,c.b)), high = max(c.r,max(c.g,c.b));
    if (low < 0.0) return target+(c-target)*(target/(target-low));
    if (high > 1.0) return target+(c-target)*((1.0-target)/(high-target));
    return c;
}

/**
 * @brief Combine artistic overlap with both nonoverlapping regions.
 * @param src Uncovered source bytes.
 * @param dst Destination bytes.
 * @param amount Coverage byte.
 * @param op Artistic operation.
 * @return Quantized premultiplied channels.
 */
uvec4 ArtisticBlend(uvec4 src, uvec4 dst, uint amount, int op) {
    bool wide = op == 19 || op == 20 || op == 22 || op >= 25;
    uvec4 s = wide ? src : modulate(src,amount);
    if (s.a == 0u) return dst;
    vec3 overlap = ArtisticColor(vec3(s.rgb)/float(s.a),vec3(dst.rgb)/float(max(dst.a,1u)),op);
    if (wide) {
        const float unit = 1.0 / 255.0;
        vec4 front = (vec4(s)*unit)*(float(amount)*unit);
        vec4 back = vec4(dst)*unit;
        float a = front.a + back.a*(1.0-front.a);
        vec3 rgb = front.rgb*(1.0-back.a)+back.rgb*(1.0-front.a)+(front.a*back.a)*overlap;
        uint alpha = min(255u,uint(a*256.0));
        return uvec4(uvec3(clamp(rgb*256.0,0.0,float(alpha))),alpha);
    }
    uint alpha = s.a + dst.a - (s.a*dst.a+127u)/255u;
    uvec3 outside = s.rgb*(255u-dst.a)+dst.rgb*(255u-s.a);
    vec3 rgb = (vec3(outside)+overlap*float(s.a*dst.a))/255.0;
    return uvec4(uvec3(clamp(rgb+0.5,0.0,float(alpha))),alpha);
}

/**
 * @brief Apply the selected integer layer operator with its coverage convention.
 * @param source Foreground after color adjustment.
 * @param parent Unfiltered or blurred background.
 * @param alpha Combined opacity and coverage.
 * @param mode Integer blend operator.
 * @return RGBA bytes for the complete group.
 */
uvec4 blendLayer(uvec4 source, uvec4 parent, uint alpha, int mode) {
    uvec4 ink = modulate(source, alpha);
    if (mode == 2) return ink + modulate(parent, 255u - ink.a);
    if (mode == 6 || alpha == 0u) return parent;
    if (mode >= 15) return ArtisticBlend(source, parent, alpha, mode);
    if (mode == 0) return modulate(parent, 255u - alpha);
    if (mode == 1) return ink + modulate(parent, 255u - alpha);
    if (mode == 3 || mode == 4 || mode == 8 || mode == 10) {
        uvec4 inside = modulate(parent, source.a);
        if (mode == 3) inside = modulate(source, parent.a);
        if (mode == 4) inside = modulate(source, 255u - parent.a);
        if (mode == 10) inside += modulate(source, 255u - parent.a);
        return modulate(inside, alpha) + modulate(parent, 255u - alpha);
    }
    if (mode == 12) return min(ink + parent, 255u);
    if (mode == 13) {
        uint room = 255u - parent.a;
        if (room >= source.a) return parent + ink;
        uint denominator = source.a * 255u;
        return parent + (source * (room * alpha) + denominator / 2u) / denominator;
    }
    uvec4 srcOutside = modulate(ink, 255u - parent.a);
    uvec4 dstOutside = modulate(parent, 255u - ink.a);
    if (mode == 5) return modulate(ink, parent.a) + dstOutside;
    if (mode == 7) return srcOutside + parent;
    if (mode == 9) return dstOutside;
    if (mode == 11) return srcOutside + dstOutside;
    return min(srcOutside + dstOutside + (ink * parent + 127u) / 255u, 255u);
}

/**
 * @brief Fetch one extended texel from the primary or mask tint texture.
 * @param coord Integer position before extension.
 * @param size Logical bitmap extent, independent of cached texture allocation.
 * @param edge Transparent, clamp, repeat or reflect.
 * @param auxiliary Select the independent pattern sampler.
 * @return Premultiplied RGBA bytes.
 */
uvec4 ReadTexel(ivec2 coord, ivec2 size, uint edge, bool auxiliary) {
    if (edge < 2u) {
        if (edge == 0u && any(greaterThanEqual(uvec2(coord), uvec2(size)))) return uvec4(0);
        coord = clamp(coord, ivec2(0), size - 1);
    } else {
        ivec2 period = size * int(edge - 1u);
        coord = (coord % period + period) % period;
        if (edge == 3u) coord = min(coord, period - 1 - coord);
    }
    vec4 texel = auxiliary ? texelFetch(auxiliaryImage, coord, 0) : texelFetch(sourceImage, coord, 0);
    return uvec4(round(texel * 255.0));
}

/**
 * @brief Apply independent image, pattern and mask sampling conventions.
 * @param uv Source coordinate in pixel units.
 * @param size Logical width and height.
 * @param mode Kind, payload offset, extension and filter.
 * @param auxiliary Select the mask tint.
 * @return Rounded premultiplied channels.
 */
uvec4 SampleBitmap(vec2 uv, ivec2 size, uvec4 mode, bool auxiliary) {
    bool bitmap = mode.x == 5u;
    uint edge = bitmap ? 1u : mode.z;
    if (edge >= 2u) {
        uv = mod(uv, vec2(size) * float(edge - 1u));
    } else if (edge == 0u && mode.x == 4u && mode.w == 0u) {
        if (any(lessThan(uv, vec2(0))) || any(greaterThanEqual(uv, vec2(size)))) return uvec4(0);
    } else {
        uv = clamp(uv, vec2(-1), vec2(size) + 1.0);
    }
    if (mode.w == 0u) {
        ivec2 q = ivec2(bitmap ? floor(uv) : ceil(uv) - 1.0);
        if (mode.x == 4u) q = max(q, ivec2(0));
        return ReadTexel(q, size, edge, auxiliary);
    }
    vec2 grid = uv - 0.5;
    ivec2 k = ivec2(floor(grid));
    vec2 t = fract(grid);
    uvec4 a = ReadTexel(k, size, edge, auxiliary);
    uvec4 b = ReadTexel(k + ivec2(1, 0), size, edge, auxiliary);
    uvec4 c = ReadTexel(k + ivec2(0, 1), size, edge, auxiliary);
    uvec4 d = ReadTexel(k + 1, size, edge, auxiliary);
    if (bitmap) {
        vec4 upper = mix(vec4(a), vec4(b), t.x);
        vec4 lower = mix(vec4(c), vec4(d), t.x);
        return uvec4(mix(upper, lower, t.y) + 0.5);
    }
    /*
     * Pattern taps use eleven fractional bits and round half down.
     * Mask alpha uses seven fractional bits and truncates the final byte.
     */
    uint bits = mode.x == 4u ? 11u : 7u;
    uint unit = 1u << bits;
    uint bias = mode.x == 4u ? unit * unit / 2u - 1u : 0u;
    uvec2 f = uvec2(t * float(unit));
    uvec4 top = a * (unit - f.x) + b * f.x;
    uvec4 bottom = c * (unit - f.x) + d * f.x;
    return (top * (unit - f.y) + bottom * f.y + bias) >> (bits * 2u);
}

/**
 * @brief Load one offset and packed color pair from the shared uniform array.
 * @param first First four-word vector of the sorted stops.
 * @param index Zero-based stop index.
 * @return IEEE offset and ARGB word.
 */
uvec2 ReadStop(int first, int index) {
    uvec4 pair = coefficients[first + index / 2];
    return (index & 1) == 0 ? pair.xy : pair.zw;
}

/**
 * @brief Multiply a two-word coefficient by a doubled center using ES 3.0 arithmetic.
 * @param pair Signed low and high coefficient words.
 * @param factor Odd center numerator below 65536.
 * @return Fixed-point product including carry from the low half.
 */
uvec2 CenterProduct(uvec2 pair, uint factor) {
    uint bottom = (pair.x & 65535u) * factor;
    uint upper = (pair.x >> 16) * factor + (bottom >> 16);
    return uvec2((upper << 16) | (bottom & 65535u), pair.y * factor + (upper >> 16));
}

/**
 * @brief Add signed limb pairs and round the result to 53 significant bits.
 * @param a First term on the axis grid.
 * @param b Second term on the same grid.
 * @return Rounded two's complement sum.
 */
uvec2 SumCoordinate(uvec2 a, uvec2 b) {
    uvec2 total = a + b;
    total.y += uint(total.x < a.x);
    uint magnitude = int(total.y) >= 0 ? total.y : ~total.y + uint(total.x == 0u);
    if (magnitude < 2097152u) return total;
    uint power = (floatBitsToUint(float(magnitude)) >> 23) - 127u;
    if ((1u << power) > magnitude) --power;
    uint stepSize = 1u << (power - 20u);
    uint bias = stepSize / 2u - 1u + uint((total.x & stepSize) != 0u);
    uint low = total.x + bias;
    return uvec2(low & ~(stepSize - 1u), total.y + uint(low < total.x));
}

/**
 * @brief Recover a discontinuous tap selection at an inverse-map boundary.
 * @param base First uniform vector of the bitmap descriptor.
 * @param axis Horizontal or vertical row index.
 * @param estimate Float coordinate used away from boundaries.
 * @param precisionBits Seven for mask alpha, eleven for patterns or zero for nearest.
 * @param upper Choose the preceding tap at an exact nearest mask boundary.
 * @return Corrected source coordinate on the requested sampling grid.
 */
float ResolveGrid(int base, int axis, float estimate, uint precisionBits, bool upper) {
    uint bits = (coefficients[base + 4].w >> uint(axis * 8)) & 255u;
    if (bits == 0u) return estimate;
    int row = base + 5;
    uvec2 x = axis == 0 ? coefficients[row].xy : coefficients[row+1].zw;
    uvec2 y = axis == 0 ? coefficients[row].zw : coefficients[row+2].xy;
    uvec2 t = axis == 0 ? coefficients[row+1].xy : coefficients[row+2].zw;
    uvec2 center = uvec2(gl_FragCoord.xy * 2.0);
    uvec2 linearPart = SumCoordinate(CenterProduct(x, center.x),
                                     SumCoordinate(CenterProduct(y, center.y), uvec2(0)));
    uvec2 value = SumCoordinate(linearPart, t);
    uint shift = bits - 32u - precisionBits;
    int whole = int(value.y) >> shift;
    bool extra = (value.x | (value.y & ((1u << shift) - 1u))) != 0u;
    return (float(whole) + (upper && extra ? 0.5 : 0.0)) / float(1u << precisionBits);
}

/**
 * @brief Map a pixel center into one source and evaluate its color.
 * @param base First uniform vector of the source.
 * @return RGBA bytes after extension and interpolation.
 */
uvec4 EvaluatePaint(int base) {
    uvec4 mode = coefficients[base];
    uvec4 x = coefficients[base + 1], y = coefficients[base + 2];
    vec3 p = vec3(gl_FragCoord.xy, 1.0);
    vec2 uv = vec2(dot(uintBitsToFloat(x.xyz), p), dot(uintBitsToFloat(y.xyz), p));
    if (any(isnan(uv)) || any(isinf(uv))) return uvec4(0);
    if (mode.x >= 4u) {
        if (mode.x == 6u || (mode.x == 4u && mode.w != 0u) || (mode.x == 5u && mode.w == 0u)) {
            uint bits = mode.w == 0u ? 0u : mode.x == 6u ? 7u : 11u;
            bool upper = mode.x == 6u && mode.w == 0u;
            uv.x = ResolveGrid(base, 0, uv.x, bits, upper);
            uv.y = ResolveGrid(base, 1, uv.y, bits, upper);
        }
        return SampleBitmap(uv, ivec2(x.w, y.w), mode, base != 0);
    }
    if (mode.y == 0u) return uvec4(0);
    vec3 start = uintBitsToFloat(coefficients[base + 3].xyz);
    vec3 delta = uintBitsToFloat(coefficients[base + 4].xyz) - start;
    vec2 v = uv - start.xy;
    float t;
    if (mode.x == 1u) {
        float square = dot(delta.xy, delta.xy);
        t = square == 0.0 ? 0.0 : dot(v, delta.xy) / square;
    } else if (mode.x == 2u) {
        float a = dot(delta.xy, delta.xy) - delta.z * delta.z;
        float b = dot(v, delta.xy) + start.z * delta.z;
        float c = dot(v, v) - start.z * start.z;
        if (a == 0.0) {
            if (b == 0.0) return uvec4(0);
            t = c / (2.0 * b);
        } else {
            float disc = b * b - a * c;
            if (disc < 0.0) return uvec4(0);
            float q = b + (b < 0.0 ? -sqrt(disc) : sqrt(disc));
            vec2 roots = vec2(q / a, q == 0.0 ? 0.0 : c / q);
            t = max(roots.x, roots.y);
            if (start.z + t * delta.z < 0.0) t = min(roots.x, roots.y);
        }
        if (start.z + t * delta.z < 0.0) return uvec4(0);
    } else {
        float angle = v.x == 0.0 ? sign(v.y) * 1.57079632679 : atan(v.y, v.x);
        t = (angle - start.z) / 6.28318530718;
    }
    if (isnan(t) || isinf(t) || (mode.z == 0u && (t < 0.0 || t > 1.0))) return uvec4(0);
    if (mode.z == 2u) t = fract(t);
    if (mode.z == 3u) t = abs(t - 2.0 * round(t * 0.5));
    t = clamp(t, 0.0, 1.0);
    /*
     * Upper bound chooses the last color at a discontinuous stop.
     */
    int lo = 0, hi = int(mode.y);
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (uintBitsToFloat(ReadStop(base + 5, mid).x) <= t) lo = mid + 1;
        else hi = mid;
    }
    uvec2 l = ReadStop(base + 5, max(lo - 1, 0));
    uvec2 r = ReadStop(base + 5, min(lo, int(mode.y) - 1));
    float a = uintBitsToFloat(l.x), b = uintBitsToFloat(r.x);
    uvec4 shift = uvec4(16, 8, 0, 24);
    vec4 left = vec4((uvec4(l.y) >> shift) & 255u);
    vec4 right = vec4((uvec4(r.y) >> shift) & 255u);
    vec4 value = mix(left, right, b > a ? (t - a) / (b - a) : 0.0);
    if (mode.w != 0u) value.rgb *= value.a / 255.0;
    return uvec4(value + 0.5);
}

/**
 * @brief Store one intermediate sample or compose a cropped foreground over the saved parent.
 */
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 q = p - crop.xy;
    if (operation.x != 0) {
        result = vec4(filterAxis(q)) / 255.0;
        return;
    }
    if (operation.y < 128 && (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, crop.zw)))) {
        discard;
    }
    if (operation.y >= 64) {
        uvec4 brush = (uvec4(uint(operation.z)) >> uvec4(16, 8, 0, 24)) & 255u;
        uvec4 dst = uvec4(round(texelFetch(parentImage, p, 0) * 255.0));
        uint clip = uint(round(weight));
        uint alpha = uint(operation.w);
        if (operation.y >= 128) {
            uvec4 sampled = EvaluatePaint(0);
            if (coefficients[0].x == 6u) {
                alpha = (alpha * sampled.a + 127u) / 255u;
                if (coefficients[3].w != 0u) brush = EvaluatePaint(8);
            } else {
                brush = sampled;
            }
        }
        bool separate = (operation.y & 32) != 0;
        if (!separate) alpha = (alpha * clip + 127u) / 255u;
        uvec4 over = blendLayer(brush, dst, alpha, operation.y & 31);
        if (separate) over = (over * clip + 127u) / 255u + (dst * (255u - clip) + 127u) / 255u;
        result = vec4(over) / 255.0;
        return;
    }
    uvec4 source = samplePixel(q);
    if (operation.y >= 3) {
        /*
         * Mask alpha scales the premultiplied brush first. Apply the path
         * coverage only after compositing that brush over the saved target.
         */
        uvec4 brush = (uvec4(uint(operation.z)) >> uvec4(16, 8, 0, 24)) & 255u;
        uint alpha = (source.a * uint(operation.w) + 127u) / 255u;
        uvec4 dst = uvec4(round(texelFetch(parentImage, p, 0) * 255.0));
        uvec4 over = blendLayer(brush, dst, alpha, operation.y - 3);
        uint clip = uint(round(weight));
        result = vec4((over * clip + 127u) / 255u
                    + (dst * (255u - clip) + 127u) / 255u) / 255.0;
        return;
    }
    if (operation.y == 2) {
        /*
         * Shadow color is supplied in premultiplied native ARGB order.
         * Modulate by blurred alpha before composing the unshifted foreground.
         */
        uvec4 original = uvec4(round(texelFetch(auxiliaryImage, q, 0) * 255.0));
        uvec4 shadow = (uvec4(uint(channels.w)) >> uvec4(16, 8, 0, 24)) & 255u;
        vec2 fraction = intBitsToFloat(shadowOffset.xy);
        uvec4 tint = shadow;
        shadow = modulate(tint,source.a);
        if (any(notEqual(fraction,vec2(0)))) {
            uint b = uint(round(texelFetch(sourceImage,q+ivec2(1,0),0).a*255.0));
            uint c = uint(round(texelFetch(sourceImage,q+ivec2(0,1),0).a*255.0));
            uint d = uint(round(texelFetch(sourceImage,q+1,0).a*255.0));
            vec4 top = mix(vec4(shadow),vec4(modulate(tint,b)),fraction.x);
            vec4 bottom = mix(vec4(modulate(tint,c)),vec4(modulate(tint,d)),fraction.x);
            shadow = uvec4(mix(top,bottom,fraction.y)+0.5);
        }
        source = original + (shadow * (255u - original.a) + 127u) / 255u;
    }
    uint opacity = (uint(round(weight)) * uint(operation.w) + 127u) / 255u;
    source = adjustColor(source);
    uvec4 before = uvec4(round(texelFetch(parentImage, p, 0) * 255.0));
    if (operation.y == 1) {
        /*
         * Interpolate once between the original and the complete filtered group.
         */
        uvec4 blurred = uvec4(round(texelFetch(auxiliaryImage, p, 0) * 255.0));
        source = blendLayer(source, blurred, 255u, operation.z);
        result = vec4((source * opacity + 127u) / 255u
                    + (before * (255u - opacity) + 127u) / 255u) / 255.0;
        return;
    }
    result = vec4(blendLayer(source, before, opacity, operation.z)) / 255.0;
}
)glsl";

}

#endif
