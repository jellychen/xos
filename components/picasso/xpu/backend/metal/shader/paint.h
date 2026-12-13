/**
 * @file paint.h
 * @brief Analytic device-space sampling and tile-local compositing for Metal.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_METAL_SHADER_PAINT_H
#define XOS_PICASSO_XPU_BACKEND_METAL_SHADER_PAINT_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Resolve continuous paint inputs at fragment centers using the solid stage's coverage.
 */
inline constexpr char kMetalPaint[] = R"msl(
#ifdef XOS_PICASSO_FETCH
/**
 * @brief Compute one separable or nonseparable blend in straight RGB.
 * @param s Source in the unit cube.
 * @param d Destination in the unit cube.
 * @param op BlendOperator ordinal from screen through luminosity.
 * @return Mixed straight color for the overlap term.
 */
inline float3 MixColor(float3 s, float3 d, uint op) {
    if (op == 15) return s + d - s * d;
    if (op == 16 || op == 21) {
        float3 h = op == 16 ? d : s;
        return select(1.0f - 2.0f * (1.0f - s) * (1.0f - d), 2.0f * s * d, h <= 0.5f);
    }
    if (op == 17) return min(s, d);
    if (op == 18) return max(s, d);
    if (op == 19) return min(1.0f, d / max(1.0f - s, 1e-12f));
    if (op == 20) return 1.0f - min(1.0f, (1.0f - d) / max(s, 1e-12f));
    if (op == 22) {
        float3 curve = select(sqrt(d), ((16.0f*d - 12.0f)*d + 4.0f)*d, d <= 0.25f);
        return select(d + (2.0f*s - 1.0f)*(curve - d), d - (1.0f - 2.0f*s)*d*(1.0f-d), s <= 0.5f);
    }
    if (op == 23) return abs(d - s);
    if (op == 24) return d + s - 2.0f * d * s;
    /*
     * Preserve hue by scaling every channel about the same luminosity.
     */
    float3 c = op == 26 || op == 28 ? d : s;
    if (op == 25 || op == 26) {
        float3 spread = op == 25 ? d : s;
        c = (c - min(c.x,min(c.y,c.z))) * ((max(spread.x,max(spread.y,spread.z)) -
            min(spread.x,min(spread.y,spread.z))) / max(max(c.x,max(c.y,c.z)) - min(c.x,min(c.y,c.z)), 1e-12f));
    }
    const float3 weights(0.30f, 0.59f, 0.11f);
    float lum = dot(op == 28 ? s : d, weights);
    c += lum - dot(c,weights);
    float lo = min(c.x,min(c.y,c.z)), hi = max(c.x,max(c.y,c.z));
    float factor = lo < 0 ? lum / (lum - lo) : hi > 1 ? (1.0f - lum) / (hi - lum) : 1.0f;
    return lum + (c - lum) * factor;
}

/**
 * @brief Measure RGB spread before unpremultiplication.
 * @param color Premultiplied RGB bytes represented exactly as floats.
 * @return Maximum channel minus minimum channel in byte units.
 */
inline float ColorRange(float3 color) {
    return max(color.x, max(color.y, color.z)) - min(color.x, min(color.y, color.z));
}

/**
 * @brief Recover nonseparable blend channels next to a byte boundary.
 * @param source Full premultiplied source in RGBA byte order.
 * @param dest Nontransparent destination in the same order.
 * @param op Hue, saturation, color or luminosity operator.
 * @return Straight RGB overlap rounded once to single precision.
 */
inline float3 RefineHsl(float4 source, float4 dest, uint op) {
    /*
     * Subtracting the common luminosity cancels any offset from setting
     * saturation. Keep the weighted differences integral until normalization.
     */
    const float3 weights(30, 59, 11);
    float4 base = op == 26 || op == 28 ? dest : source;
    float4 light = op == 28 ? source : dest;
    float2 lum = DividePair(float2(dot(light.rgb, weights), 0), float2(100 * light.a, 0));
    float3 distance = 100 * base.rgb - dot(base.rgb, weights);
    float denominator = 100 * base.a;
    if (op == 25 || op == 26) {
        float4 spread = op == 25 ? dest : source;
        distance *= ColorRange(spread.rgb);
        denominator = 100 * ColorRange(base.rgb) * spread.a;
        if (denominator == 0) return float3(lum.x);
    }

    /*
     * Clip the chroma to the smaller of its requested scale and the two
     * distances from the new luminosity to black and white.
     */
    float low = min(distance.x, min(distance.y, distance.z));
    float high = max(distance.x, max(distance.y, distance.z));
    float2 scale = DividePair(float2(1, 0), float2(denominator, 0));
    if (low < 0 && AddPair(lum, MultiplyPair(float2(low, 0), scale)).x < 0) {
        scale = DividePair(lum, float2(-low, 0));
    } else if (high > 0) {
        float2 headroom = AddPair(float2(1, 0), -lum);
        if (AddPair(headroom, -MultiplyPair(float2(high, 0), scale)).x < 0) {
            scale = DividePair(headroom, float2(high, 0));
        }
    }
    float3 result;
    for (uint i = 0; i < 3; ++i) {
        result[i] = AddPair(lum, MultiplyPair(float2(distance[i], 0), scale)).x;
    }
    return saturate(result);
}

/**
 * @brief Recover one separable overlap without losing the low bits of the input ratios.
 * @param src Source channel in byte units.
 * @param sa Positive source alpha byte.
 * @param dst Destination channel in byte units.
 * @param da Positive destination alpha byte.
 * @param op Dodge, burn or soft-light operator.
 * @return Straight overlap rounded to the working precision of the compositor.
 */
inline float RefineChannel(float src, float sa, float dst, float da, uint op) {
    /*
     * The products in dodge and burn are exact integers below 65536.
     * Resolve the black and white endpoint conventions before division.
     */
    if (op == 19) {
        if (dst == 0) return 0;
        float divisor = da * (sa - src);
        return dst * sa >= divisor ? 1.0f :
            DividePair(float2(dst * sa, 0), float2(divisor, 0)).x;
    }
    if (op == 20) {
        if (dst == da) return 1;
        float divisor = da * src;
        float numerator = divisor - (da - dst) * sa;
        return numerator <= 0 ? 0.0f :
            DividePair(float2(numerator, 0), float2(divisor, 0)).x;
    }
    float2 d = DividePair(float2(dst, 0), float2(da, 0));
    float2 strength = DividePair(float2(2 * src - sa, 0), float2(sa, 0));
    float2 change;
    if (2 * src <= sa) {
        change = MultiplyPair(d, AddPair(float2(1, 0), -d));
    } else if (4 * dst <= da) {
        change = MultiplyPair(d, AddPair(MultiplyPair(AddPair(16 * d, float2(-12, 0)), d),
                                         float2(3, 0)));
    } else {
        change = AddPair(RootPair(d), -d);
    }
    return AddPair(d, MultiplyPair(strength, change)).x;
}

/**
 * @brief Combine premultiplied colors with independently quantized shape coverage.
 * @param source Full-coverage source in RGBA byte units.
 * @param d Prior color in RGBA byte units.
 * @param weight Opacity times coverage in byte units.
 * @param op BlendOperator ordinal.
 * @return Premultiplied RGBA bytes.
 */
inline uint4 Composite(uint4 source, uint4 d, uint weight, uint op) {
#pragma clang fp contract(off)
    if (!weight || op == 6) return d;
    uint4 s = Modulate(source, weight);
    if (op == 0) return Modulate(d, 255u - weight);
    if (op == 1) return s + Modulate(d, 255u - weight);
    if (op == 2) return s + Modulate(d, 255u - s.a);
    if (op == 3 || op == 4 || op == 8 || op == 10) {
        uint4 full = op == 3 ? Modulate(source, d.a) :
                     op == 4 ? Modulate(source, 255u - d.a) :
                     op == 8 ? Modulate(d, source.a) :
                               Modulate(d, source.a) + Modulate(source, 255u - d.a);
        return Modulate(full,weight) + Modulate(d,255u - weight);
    }
    uint4 outerS = Modulate(s,255u - d.a);
    uint4 outerD = Modulate(d,255u - s.a);
    if (op == 5) return Modulate(s,d.a) + outerD;
    if (op == 7) return d + outerS;
    if (op == 9) return outerD;
    if (op == 11) return outerS + outerD;
    if (op == 12) return min(s + d,255u);
    if (op == 13) {
        /*
         * Saturate the full source first. Apply coverage to that increment
         * once, keeping its fractional part until the final byte rounding.
         */
        uint available = 255u - d.a;
        if (!available || !source.a) return d;
        if (source.a <= available) return d + s;
        uint divisor = 255u * source.a;
        return d + (source * (available * weight) + divisor / 2u) / divisor;
    }
    if (op == 14) return min(255u, outerS + outerD + (s*d + 127u)/255u);
    bool wide = op == 19 || op == 20 || op == 22 || op >= 25;
    if (wide) s = source;
    if (s.a == 0) return d;
    float3 mixColor = MixColor(float3(s.rgb) / float(s.a), float3(d.rgb) / float(max(d.a,1u)), op);
    if (wide) {
        /*
         * Match the raster compositor's rounded reciprocal and evaluation
         * order. A division here can shift the final truncated byte by one.
         */
        const float unit = 1.0f / 255.0f;
        float opacity = float(weight) * unit;
        float a = (float(s.a) * unit) * opacity;
        float b = float(d.a) * unit;
        uint alpha = min(255u, uint(fma(b, 1.0f - a, a) * 256.0f));
        float3 outerSource = (float3(s.rgb) * unit * opacity) * (1.0f - b);
        float3 outerDest = (float3(d.rgb) * unit) * (1.0f - a);
        float3 color = (outerSource + outerDest) + (a * b) * mixColor;
        /*
         * Only ambiguous truncations require the extra precision of the
         * straight-color calculation. Keep the final products in float.
         */
        float3 scaled = color * 256.0f;
        bool3 nearEdge = abs(scaled - round(scaled)) < 0.0005f;
        if (d.a && any(nearEdge)) {
            if (op >= 25) {
                mixColor = RefineHsl(float4(s), float4(d), op);
            } else {
                for (uint i = 0; i < 3; ++i) {
                    if (nearEdge[i]) mixColor[i] = RefineChannel(s[i], s.a, d[i], d.a, op);
                }
            }
            color = (outerSource + outerDest) + (a * b) * mixColor;
        }
        return uint4(uint3(clamp(color*256.0f,0.0f,float(alpha))),alpha);
    }
    uint alpha = s.a + d.a - (s.a*d.a + 127u)/255u;
    float3 color = (float3(s.rgb*(255u-d.a) + d.rgb*(255u-s.a)) + mixColor*float(s.a*d.a))/255.0f;
    return uint4(uint3(clamp(color + 0.5f,0.0f,float(alpha))),alpha);
}

/**
 * @brief Resolve a texel in clamp, transparent, repeat or mirror mode.
 * @param pixels Packed source bitmap.
 * @param p Integer texel coordinates.
 * @param size Positive dimensions.
 * @param mode ImageExtend index.
 * @return Premultiplied RGBA sample.
 */
inline uint4 FetchTap(device const uint* pixels, int2 p, int2 size, uint mode) {
    if (mode < 2) {
        if (mode == 0 && any(uint2(p) >= uint2(size))) return uint4(0);
        p = clamp(p,int2(0),size-1);
    } else {
        int2 period = mode == 2 ? size : size*2;
        p = ((p % period) + period) % period;
        if (mode == 3) p = min(p,period-1-p);
    }
    return Channels(pixels[uint(p.y)*uint(size.x)+uint(p.x)]);
}

/**
 * @brief Round a signed fixed-point accumulator to a binary64 significand.
 * @param value Signed coordinate with up to 62 significant bits.
 * @return Nearest representable value with ties to even, at the same scale.
 */
inline long RoundCoordinate(long value) {
    ulong bits = ulong(abs(value));
    uint shift = 11u - min(11u, uint(clz(bits)));
    if (!shift) return value;
    ulong halfStep = 1ul << (shift - 1);
    ulong units = (bits + halfStep - 1ul + ((bits >> shift) & 1ul)) >> shift;
    return value < 0 ? -long(units << shift) : long(units << shift);
}

/**
 * @brief Round a signed product plus an accumulator while preserving guard bits.
 * @param value Whole part of the product magnitude.
 * @param tail Remaining fraction in units of two to the power minus 61.
 * @param negative Sign of the product before adding the accumulator.
 * @param addend Signed accumulator on the same grid as the whole part.
 * @param remainder Unsigned fraction above the accumulator's floor, in units of two to the power minus 61.
 * @return Result rounded to nearest with ties to even.
 */
inline long RoundProduct(long value, ulong tail, bool negative, long addend, ulong remainder = 0) {
    if (negative) {
        value = -value - long(tail != 0);
        if (tail) tail = (1ul << 61) - tail;
    }
    tail += remainder;
    value += addend + long(tail >> 61);
    tail &= (1ul << 61) - 1ul;
    uint shift = 11u - min(11u, uint(clz(ulong(abs(value)))));
    long units = value >> shift;
    ulong residue = shift ? ulong(value) & ((1ul << shift) - 1ul) : tail;
    ulong midpoint = 1ul << (shift ? shift - 1 : 60u);
    bool up = residue > midpoint ||
              (residue == midpoint && ((shift && tail) || (units & 1l)));
    return (units + long(up)) * (1l << shift);
}

/**
 * @brief Multiply the binary64 significand by a doubled pixel center.
 * @param words Original coefficient in native low and high words.
 * @param twice Twice the horizontal or vertical sample coordinate.
 * @param scale Binary fractional bits retained for this axis.
 * @param addend Earlier term on the same grid.
 * @param remainder Low bits of the earlier term for a fused addition.
 * @return Signed fixed-point sum without a floating point conversion.
 */
inline long CoordinateTerm(uint2 words, uint twice, int scale, long addend = 0, ulong remainder = 0) {
    int exponent = int((words.y >> 20) & 2047u) - 1023;
    int shift = 53 - exponent - scale;
    if (shift >= 48) return RoundProduct(0, 0, false, addend, remainder);
    ulong m = (ulong((words.y & 1048575u) | 1048576u) << 32) | words.x;
    ulong product, fraction = 0;
    if (shift <= 0) {
        product = (m * twice) << uint(-shift);
    } else {
        ulong tail = (m & ((1ul << shift) - 1ul)) * twice;
        product = (m >> shift) * twice + (tail >> shift);
        fraction = (tail & ((1ul << shift) - 1ul)) << (61 - shift);
    }
    return RoundProduct(long(product), fraction, bool(words.y >> 31), addend, remainder);
}

/**
 * @brief Multiply two signed fixed-point values while preserving the high product bits.
 * @param x First factor in units of 2 to the power minus 61.
 * @param y Second factor in the same units.
 * @param addend Accumulator before rounding the product.
 * @return The fused result rounded once with the lower product bits retained.
 */
inline long ColorProduct(long x, long y, long addend = 0) {
    ulong a = ulong(abs(x)), b = ulong(abs(y));
    ulong hi = mulhi(a, b);
    ulong lo = a * b;
    long value = long((hi << 3) | (lo >> 61));
    ulong tail = lo & ((1ul << 61) - 1ul);
    return RoundProduct(value, tail, (x < 0) != (y < 0), addend);
}

/**
 * @brief Evaluate an inverse map in the same multiply-add order as the canvas transform.
 * @param row Encoded coefficients for one axis.
 * @param center Target sample position.
 * @param bits Number of working fractional bits for this coordinate range.
 * @return Mapped coordinate at the selected fixed-point scale.
 */
inline long PreciseCoordinate(constant uint2* row, float2 center, int bits) {
    /*
     * A small vertical term may decide which way the horizontal FMA rounds.
     * Normalize it independently and keep the discarded fraction through
     * the addition, even when the translation dominates both products.
     */
    int exponent = int((row[1].y >> 20) & 2047u) - 1023 + int(as_type<uint>(center.y) >> 23) - 127;
    int extra = clamp(60 - exponent - bits, 0, 31);
    long y = CoordinateTerm(row[1], uint(center.y * 2.0f), bits + extra);
    ulong remainder = (ulong(y) & ((1ul << extra) - 1ul)) << (61 - extra);
    long basis = CoordinateTerm(row[0], uint(center.x * 2.0f), bits, y >> extra, remainder);
    return CoordinateTerm(row[2], 2u, bits, basis);
}

/**
 * @brief Recover the subtexel fraction when a bilinear sum straddles a byte boundary.
 * @param row Original inverse coefficients for one axis.
 * @param basis Float copy used to select a safe arithmetic range.
 * @param center Target pixel center.
 * @param tap First sample, corrected when the fast mapping crossed a texel edge.
 * @param fraction Approximate subtexel position for very large transforms.
 * @return Interpolation factor in 61-bit fractional units, clamped to the selected pair.
 */
inline long Subtexel(constant uint2* row, float3 basis, float2 center, thread int& tap, float fraction) {
    float magnitude = max(1.0f, dot(abs(basis), float3(center, 1.0f)));
    if (magnitude > 1048576.0f) return long(fraction * 0x1p61f);
    int bits = 61 - int((as_type<uint>(magnitude) >> 23) & 255u) + 127;
    long position = PreciseCoordinate(row, center, bits) - (1l << (bits - 1));
    long units = 1l << bits;
    long rounded = RoundCoordinate(position);
    tap = int(rounded >> bits);
    long offset = rounded - long(tap) * units;
    return offset << (61 - bits);
}

/**
 * @brief Interpolate one normalized component with a single rounding.
 * @param a First premultiplied component divided by 256.
 * @param b Second component on the same scale.
 * @param fraction Position between samples in 61-bit fractional units.
 * @return Interpolated component before final byte quantization.
 */
inline long InterpolateByte(long a, long b, long fraction) {
    if (!b) return ColorProduct(a, RoundCoordinate((1l << 61) - fraction));
    return ColorProduct(RoundCoordinate(b - a), fraction, a);
}

/**
 * @brief Resolve ambiguous nearest taps and fixed-point interpolation boundaries.
 * @param row Original three affine coefficients.
 * @param basis Single-precision copy for the fast rejection bound.
 * @param center Fragment center in attachment coordinates.
 * @param mapped Approximate source coordinate.
 * @param image True for ordinary images with floor-based nearest sampling.
 * @param precision Fractional bits for bilinear filtering or zero for nearest.
 * @param period Positive extension period for repeat or reflection, zero otherwise.
 * @return Coordinate on the same side of the sampling boundary as the inverse map.
 */
inline float ResolveTapBoundary(constant uint2* row, float3 basis, float2 center,
                                float mapped, bool image, int precision, int period) {
    float magnitude = max(1.0f, dot(abs(basis), float3(center, 1.0f)));
    float scale = float(1 << precision);
    float knot = round(mapped * scale) / scale;
    if (abs(mapped - knot) > magnitude * 4e-7f || magnitude > 1048576.0f) return mapped;
    /*
     * Reserve the periodic translation only when the sample may wrap from
     * below zero. A large period would otherwise steal low significand bits
     * from an unrelated positive tap right at an integer boundary.
     */
    if (mapped <= magnitude * 4e-7f) {
        magnitude = max(magnitude, float(period));
    }
    int bits = 61 - int((as_type<uint>(magnitude) >> 23) & 255u) + 127;
    long exact = PreciseCoordinate(row, center, bits);
    long edge = long(knot * scale) * (1l << (bits - precision));
    /*
     * Negative periodic coordinates are reduced with a positive translation.
     * That final addition can promote a value just below a knot onto it.
     */
    if (period && exact < 0) {
        long unit = long(period) << bits;
        long originShift = (1l + (-exact) / unit) * unit;
        exact = RoundCoordinate(exact + originShift);
        edge += originShift;
    }
    if (precision) {
        /*
         * Host filtering subtracts the half-texel origin before flooring.
         * For the first tap even this subtraction can round onto a knot.
         */
        long halfTexel = 1l << (bits - 1);
        exact = RoundCoordinate(exact - halfTexel);
        edge -= halfTexel;
        if (exact < 0 && exact >= -2 * halfTexel) {
            exact = RoundCoordinate(exact + 2 * halfTexel);
            edge += 2 * halfTexel;
        }
    }
    if (precision || image) return exact < edge ? knot - 0.5f / scale : knot;
    return exact > edge ? knot + 0.00390625f : knot;
}

/**
 * @brief Map a continuous image sample onto pixel-center taps.
 * @param pixels Packed source bitmap.
 * @param p Mapped position in source pixel units.
 * @param size Positive bitmap size.
 * @param mode Source kind, operator, extension and filter.
 * @param paint Original affine uniform block for ambiguous interpolation ties.
 * @param center Fragment center before inverse mapping.
 * @return Sample before paint opacity.
 */
inline uint4 BitmapColor(device const uint* pixels, float2 p, int2 size, uint4 mode, constant uint4* paint, float2 center) {
    bool image = mode.x == 5;
    uint edge = image ? 1u : mode.z;
    if (mode.x == 4 && !mode.w) {
        if (!all(isfinite(p))) return uint4(0);
        if (edge == 0 && (any(p < 0) || any(p >= float2(size)))) return uint4(0);
        if (edge >= 2) {
            /*
             * Reducing the integral part first keeps exact multiples at
             * zero even if the hardware reciprocal rounds down.
             */
            int2 period = size * int(edge - 1);
            if (any(abs(p) >= 0x1p31f)) p = fmod(p, float2(period));
            int2 whole = int2(p);
            p = float2(whole % period) + (p - float2(whole));
            p = select(p, p + float2(period), p < 0);
        } else {
            p = clamp(p, float2(0), float2(size));
        }
        return FetchTap(pixels, max(int2(0), int2(ceil(p)) - 1), size, edge);
    }
    if (edge < 2) p = clamp(p, float2(-1.0f),float2(size)+1.0f);
    if (!mode.w) return FetchTap(pixels,int2(image ? floor(p) : ceil(p) - 1.0f),size,edge);
    p -= 0.5f;
    int2 k = int2(floor(p));
    float2 fraction = fract(p);
    uint4 a = FetchTap(pixels,k,size,edge);
    uint4 b = FetchTap(pixels,k+int2(1,0),size,edge);
    uint4 c = FetchTap(pixels,k+int2(0,1),size,edge);
    uint4 d = FetchTap(pixels,k+1,size,edge);
    if (image) {
        float4 top = mix(float4(a),float4(b),fraction.x);
        float4 bottom = mix(float4(c),float4(d),fraction.x);
        float4 value = mix(top,bottom,fraction.y) + 0.5f;
        uint4 result = uint4(value);
        /*
         * The inverse translation can nearly cancel the basis terms.
         * Bound the coordinate error before cancellation and propagate it
         * through both interpolation axes using the local byte differences.
         */
        float3 position(center, 1.0f);
        float dx = dot(abs(as_type<float4>(paint[2]).xyz), position);
        float dy = dot(abs(as_type<float4>(paint[3]).xyz), position);
        float4 spanX = max(abs(float4(a) - float4(b)), abs(float4(c) - float4(d)));
        float4 spanY = max(abs(float4(a) - float4(c)), abs(float4(b) - float4(d)));
        bool4 ties = abs(value - round(value)) <= 0.0001f + 3e-7f * (spanX * dx + spanY * dy);
        if (any(ties)) {
            constant uint2* rows = reinterpret_cast<constant uint2*>(paint + 6);
            int left = k.x, topRow = k.y;
            long x = Subtexel(rows, as_type<float4>(paint[2]).xyz, center, left, fraction.x);
            long y = Subtexel(rows + 3, as_type<float4>(paint[3]).xyz, center, topRow, fraction.y);
            if (any(k != int2(left, topRow))) {
                k = int2(left, topRow);
                a = FetchTap(pixels,k,size,edge);
                b = FetchTap(pixels,k+int2(1,0),size,edge);
                c = FetchTap(pixels,k+int2(0,1),size,edge);
                d = FetchTap(pixels,k+1,size,edge);
            }
            for (uint i = 0; i < 4; ++i) {
                if (ties[i]) {
                    long upper = InterpolateByte(long(a[i]) << 53, long(b[i]) << 53, x);
                    long lower = InterpolateByte(long(c[i]) << 53, long(d[i]) << 53, x);
                    long sample = InterpolateByte(upper, lower, y);
                    result[i] = uint(RoundCoordinate(sample + (1l << 52)) >> 53);
                }
            }
        }
        return result;
    }
    uint bits = mode.x == 4 ? 11u : 7u;
    uint scale = 1u << bits;
    uint bias = mode.x == 4 ? scale * scale / 2 - 1 : 0;
    uint2 f = uint2(fraction * float(scale));
    uint4 top = a * (scale - f.x) + b * f.x;
    uint4 bottom = c * (scale - f.x) + d * f.x;
    return (top * (scale - f.y) + bottom * f.y + bias) >> (2 * bits);
}

/**
 * @brief Resolve a linear, two-circle or angular gradient at a sample center.
 * @param stops Pairs of float position bits and ARGB colors in increasing offset order.
 * @param count Number of available pairs.
 * @param p Mapped sample position.
 * @param paint Source descriptors including endpoint and mapping residuals.
 * @param center Pixel center in the attachment.
 * @return Premultiplied gradient sample.
 */
inline uint4 GradientColor(device const uint2* stops,uint count,float2 p,
                           constant uint4* paint, float2 center) {
    uint4 mode = paint[0];
    float4 from = as_type<float4>(paint[4]), to = as_type<float4>(paint[5]);
    if (!count) return uint4(0);
    float2 v = p - from.xy;
    float2 delta = to.xy - from.xy;
    float t = 0;
    if (mode.x == 1) {
        float length2 = dot(delta,delta);
        if (length2 != 0) t = dot(v,delta) / length2;
    } else if (mode.x == 2) {
        float dr = to.z - from.z;
        float a = dot(delta,delta) - dr*dr;
        float b = dot(v,delta) + from.z*dr;
        float c = dot(v,v) - from.z*from.z;
        if (a == 0) {
            if (b == 0) return uint4(0);
            t = c/(2.0f*b);
        } else {
            float disc = fma(-a,c,b*b);
            if (disc < 0) return uint4(0);
            float q = b + copysign(sqrt(disc),b);
            float first = q/a, second = q == 0 ? first : c/q;
            t = max(first,second);
            if (from.z+t*dr < 0) t = min(first,second);
        }
        if (from.z+t*dr < 0) return uint4(0);
    } else {
        float angle = all(v == float2(0)) ? 0.0f : atan2(v.y,v.x);
        t = (angle - from.z) / 6.283185307179586f;
    }
    /*
     * A discontinuous repeat or transparent edge needs the side of the
     * original coordinate even if the approximate color is far from a tie.
     */
    float error = 2e-6f * max(1.0f, abs(t));
    if (!isfinite(t) || (mode.z == 0 && min(abs(t), abs(t - 1)) <= error) ||
        (mode.z == 2 && abs(t - round(t)) <= error)) {
        return RefineGradient(stops, count, paint, center);
    }
    if (mode.z == 0 && (t<0 || t>1)) return uint4(0);
    bool padded = mode.z == 1 && (t < -error || t > 1 + error);
    if (mode.z == 2) t = fract(t);
    if (mode.z == 3) t = abs(t-2.0f*round(t*0.5f));
    t = clamp(t,0.0f,1.0f);
    /*
     * The upper bound selects the last stop at a repeated position.
     */
    uint lo=0, hi=count;
    while (lo < hi) {
        uint mid = lo + ((hi-lo)>>1);
        if (as_type<float>(stops[mid].x) <= t) lo = mid+1;
        else hi = mid;
    }
    uint2 left = stops[lo ? lo-1 : 0], right = stops[min(lo,count-1)];
    float a=as_type<float>(left.x), b=as_type<float>(right.x);
    float4 color = mix(float4(Channels(left.y)),float4(Channels(right.y)),b>a ? (t-a)/(b-a) : 0.0f);
    if (mode.w) color.rgb *= color.a / 255.0f;
    float margin = b > a ? 0.0001f + error * 512.0f / (b - a) : 0.0001f;
    if (!padded && (min(abs(t - a), abs(t - b)) <= error ||
                    any(abs(fract(color) - 0.5f) <= margin))) {
        return RefineGradient(stops, count, paint, center);
    }
    return uint4(color+0.5f);
}

/**
 * @brief Match the host sampler's separate finite and fused periodic transforms.
 * @param paint Device-to-pattern mapping in the paint descriptor.
 * @param center Pixel center in device coordinates.
 * @return Source coordinates before tile extension.
 */
inline float2 NearestPattern(constant uint4* paint, float2 center) {
#pragma clang fp contract(off)
    float3 x = as_type<float4>(paint[2]).xyz, y = as_type<float4>(paint[3]).xyz;
    if (paint[0].z < 2) {
        return float2(center.x * x.x + (center.y * x.y + x.z),
                      center.x * y.x + (center.y * y.y + y.z));
    }
    return float2(fma(center.x, x.x, fma(center.y, x.y, x.z)),
                  fma(center.x, y.x, fma(center.y, y.y, y.z)));
}

/**
 * @brief Sample and blend a paint once per covered fragment in painter order.
 * @param input Position and geometric coverage.
 * @param data Bitmap bytes or gradient stop records.
 * @param layout Bitmap dimensions in the final two components.
 * @param paint Twelve four-word vectors matching the host descriptor.
 * @param colors Gradient stops or pattern samples for an independent mask tint.
 * @param brush Tint mapping and extension settings.
 * @param previous Prior destination fetched from the color tile.
 * @return Composed color for storage in the single-sample attachment.
 */
fragment half4 PaintOver(Varying input [[stage_in]], device const uint* data [[buffer(0)]],
                          constant int4& layout [[buffer(1)]],constant uint4* paint [[buffer(2)]],
                          device const uint* colors [[buffer(3)]],
                          constant uint4* brush [[buffer(4)]],
                          half4 previous [[color(0)]]) {
    uint4 mode = paint[0], ink = paint[1];
    float3 p(input.position.xy,1.0f);
    float2 mapped(dot(as_type<float4>(paint[2]).xyz,p),dot(as_type<float4>(paint[3]).xyz,p));
    uint4 source = Channels(ink.x);
    uint weight = ink.y;
    if (mode.x >= 4) {
        if (mode.x == 4 && !mode.w) {
            mapped = NearestPattern(paint, p.xy);
        } else if (!mode.w || mode.x != 5) {
            constant uint2* rows = reinterpret_cast<constant uint2*>(paint + 6);
            int2 period = mode.z >= 2 ? layout.zw * int(mode.z - 1) : int2(0);
            int precision = !mode.w ? 0 : (mode.x == 4 ? 11 : 7);
            mapped.x = ResolveTapBoundary(rows, as_type<float4>(paint[2]).xyz, p.xy,
                                           mapped.x, mode.x == 5, precision, period.x);
            mapped.y = ResolveTapBoundary(rows + 3, as_type<float4>(paint[3]).xyz, p.xy,
                                           mapped.y, mode.x == 5, precision, period.y);
        }
        uint4 sample = BitmapColor(data,mapped,layout.zw,mode,paint,p.xy);
        if (mode.x == 6) weight = (weight * sample.a + 127u) / 255u;
        else source = sample;
    } else if (mode.x != 0) {
        source = GradientColor(reinterpret_cast<device const uint2*>(data),ink.z,mapped,paint,p.xy);
    }
    if (mode.x == 6 && ink.z) {
        float2 uv(dot(as_type<float4>(brush[2]).xyz,p), dot(as_type<float4>(brush[3]).xyz,p));
        if (brush[0].x == 4) {
            int2 size = int2(brush[1].xy);
            if (!brush[0].w) {
                uv = NearestPattern(brush, p.xy);
            } else {
                int2 period = brush[0].z >= 2 ? size * int(brush[0].z - 1) : int2(0);
                constant uint2* rows = reinterpret_cast<constant uint2*>(brush + 6);
                uv.x = ResolveTapBoundary(rows, as_type<float4>(brush[2]).xyz, p.xy,
                                          uv.x, false, 11, period.x);
                uv.y = ResolveTapBoundary(rows + 3, as_type<float4>(brush[3]).xyz, p.xy,
                                          uv.y, false, 11, period.y);
            }
            source = BitmapColor(colors, uv, size, brush[0], brush, p.xy);
        } else {
            source = GradientColor(reinterpret_cast<device const uint2*>(colors), brush[1].z,
                                   uv, brush, p.xy);
        }
    }
    uint4 d = uint4(round(float4(previous)*255.0f));
    uint coverage = uint(round(input.coverage));
    if (!ink.w) weight = (weight*coverage + 127u)/255u;
    uint4 result = Composite(source,d,weight,mode.y);
    if (ink.w) result = Modulate(result,coverage)+Modulate(d,255u-coverage);
    return half4(result)/255.0h;
}
#endif
)msl";

}

#endif
