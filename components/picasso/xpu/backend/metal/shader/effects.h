/**
 * @file effects.h
 * @brief Integer Metal layer filters compiled after the shared vertex stage.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_METAL_SHADER_EFFECTS_H
#define XOS_PICASSO_XPU_BACKEND_METAL_SHADER_EFFECTS_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Keep packed native-order samples through all three averages on each axis.
 * @details Every lane reaches every barrier, including lanes beyond a short final tile.
 */
inline constexpr char kMetalEffects[] = R"msl(
/**
 * @brief Convert a private render target into packed premultiplied filter samples.
 * @param layer Resolved RGBA values in top-down order.
 * @param pixels Native BGRA output without row alignment padding.
 * @param region Signed source origin followed by the padded output extent.
 * @param p Candidate texel in the rounded work grid.
 */
kernel void PackLayer(texture2d<float, access::read> layer [[texture(0)]],
                      device uchar4* pixels [[buffer(0)]],
                      constant int4& region [[buffer(1)]],
                      uint2 p [[thread_position_in_grid]]) {
    if (all(p < uint2(region.zw))) {
        uint2 q = uint2(int2(p) + region.xy);
        uchar4 pixel(0);
        if (q.x < layer.get_width() && q.y < layer.get_height()) {
            pixel = uchar4(round(layer.read(q).bgra * 255.0f));
        }
        pixels[p.y * uint(region.z) + p.x] = pixel;
    }
}

/**
 * @brief Read an edge-extended BGRA word from one row or column.
 * @param source Axis origin inside the packed input.
 * @param i Coordinate relative to the origin, possibly in either halo.
 * @param extent Logical length of this axis.
 * @param stride Distance between adjacent samples in pixels.
 * @param edge Low bit selects replication. Higher bits encode the signed shadow shift.
 * @return Input bytes extended to four unsigned lanes.
 */
inline ushort4 LoadSample(device const uchar4* source, int i, uint extent, uint stride,
                          uint edge) {
    i -= as_type<int>(edge) >> 1;
    uint index = uint(clamp(i, 0, int(extent) - 1));
    return (edge & 1u) || uint(i) < extent ? ushort4(source[index * stride]) : ushort4(0);
}

/**
 * @brief Apply one symmetric Gaussian convolution with independent byte rounding.
 * @param source Packed premultiplied input.
 * @param result Distinct output plane with the same pitch.
 * @param layout Visible width, height, row stride and axis selector.
 * @param radii First component contains support, last contains edge and displacement.
 * @param taps Center and positive offsets in three little-endian fractional limbs.
 * @param p Candidate output pixel, including any dispatch padding.
 */
kernel void GaussianAxis(device const uchar4* source [[buffer(0)]],
                         device uchar4* result [[buffer(1)]],
                         constant uint4& layout [[buffer(2)]],
                         constant uint4& radii [[buffer(3)]],
                         constant uint4* taps [[buffer(4)]],
                         uint2 p [[thread_position_in_grid]]) {
    if (any(p >= layout.xy)) {
        return;
    }
    bool vertical = layout.w != 0;
    uint extent = vertical ? layout.y : layout.x;
    uint stride = vertical ? layout.z : 1u;
    int center = int(vertical ? p.y : p.x);
    device const uchar4* row = source + (vertical ? p.x : p.y * layout.z);
    uint4 value = uint4(LoadSample(row, center, extent, stride, radii.w));
    uint4 low = taps[0].x * value;
    uint4 middle = taps[0].y * value;
    uint4 high = taps[0].z * value;
    /*
     * At most 257 samples of value 255 multiply any limb by 65535.
     * The 32-bit partial sums also have room for the incoming carry.
     */
    for (uint i = 1; i <= radii.x; ++i) {
        uint4 pair = uint4(LoadSample(row, center - int(i), extent, stride, radii.w))
                   + uint4(LoadSample(row, center + int(i), extent, stride, radii.w));
        low += taps[i].x * pair;
        middle += taps[i].y * pair;
        high += taps[i].z * pair;
    }
    middle += low >> 16;
    high += middle >> 16;
    result[p.y * layout.z + p.x] = uchar4((high + 32768u) >> 16);
}

#if defined(XOS_PICASSO_SIMD_SCAN)
/**
 * @brief Read a packed sample from one physical line.
 * @param source Native BGRA plane.
 * @param origin Unused for an already packed plane.
 * @param layout Dimensions, pitch and axis.
 * @param line Physical row or column.
 * @param p Logical sample coordinate before the shadow offset.
 * @param edge Packed shift and replication flag.
 * @return Four byte values widened for accumulation.
 */
inline ushort4 ReadStrip(device const uchar4* source, int2 origin, uint4 layout,
                         uint line, int p, uint edge) {
    bool vertical = layout.w != 0;
    uint base = vertical ? line : line * layout.z;
    return LoadSample(source + base, p, vertical ? layout.y : layout.x,
                      vertical ? layout.z : 1u, edge);
}

/**
 * @brief Sample the attachment directly, including transparent padding around a retained crop.
 * @param source Single-sample input texture.
 * @param origin Signed texture position of the first logical pixel.
 * @param layout Logical dimensions, pitch and axis.
 * @param line Logical row or column.
 * @param p Sample coordinate in that line before the shadow offset.
 * @param edge Packed shift and replication flag.
 * @return Native BGRA values rounded exactly as in PackLayer.
 */
inline ushort4 ReadStrip(texture2d<float, access::read> source, int2 origin, uint4 layout,
                         uint line, int p, uint edge) {
    bool vertical = layout.w != 0;
    uint extent = vertical ? layout.y : layout.x;
    p -= as_type<int>(edge) >> 1;
    if (edge & 1u) {
        p = clamp(p, 0, int(extent) - 1);
    } else if (uint(p) >= extent) {
        return ushort4(0);
    }
    uint2 q = uint2(origin + (vertical ? int2(line, p) : int2(p, line)));
    if (q.x >= source.get_width() || q.y >= source.get_height()) {
        return ushort4(0);
    }
    return ushort4(round(source.read(q).bgra * 255.0f));
}

/**
 * @brief Filter one strip per SIMD group, retaining intermediate pixels in registers.
 * @tparam N Number of adjacent input pixels held by each SIMD lane.
 * @tparam Input Packed plane or single-sample input texture.
 * @param source Input for the current axis.
 * @param origin Attachment offset for a texture, zero for a packed plane.
 * @param result Distinct output for this axis.
 * @param layout Width, height, pitch in pixels and vertical flag.
 * @param radii Three window radii followed by the encoded edge rule and sample offset.
 * @param lane SIMD lane owning adjacent samples.
 * @param group Output strip and physical row or column.
 * @details A full SIMD group owns 128 or 256 input pixels including both halos.
 */
template <uint N, typename Input>
inline void FilterStrip(Input source, int2 origin, device uchar4* result, uint4 layout,
                        uint4 radii, uint lane, uint2 group) {
    bool vertical = layout.w != 0;
    uint extent = vertical ? layout.y : layout.x;
    uint stride = vertical ? layout.z : 1;
    uint base = vertical ? group.x : group.y * layout.z;
    uint halo = radii.x + radii.y + radii.z;
    uint tile = 32 * N - 2 * halo;
    uint start = (vertical ? group.y : group.x) * tile;
    uint index = lane * N;
    ushort4 colors[N];
    uint different = 0;
    #pragma unroll
    for (uint i = 0; i < N; ++i) {
        int p = int(start + index + i) - int(halo);
        colors[i] = ReadStrip(source, origin, layout, vertical ? group.x : group.y, p, radii.w);
        different |= as_type<uint>(uchar4(colors[i])) ^ as_type<uint>(uchar4(colors[0]));
    }
    /*
     * A strip with constant extended input survives all three rounded averages.
     * Test the halo too, including transparent samples beyond the crop.
     */
    uint value = as_type<uint>(uchar4(colors[0]));
    if (!simd_all((different | (value ^ simd_broadcast_first(value))) == 0)) {
        #pragma unroll
        for (uint pass = 0; pass < 3; ++pass) {
            ushort4 total(0);
            #pragma unroll
            for (uint i = 0; i < N; ++i) {
                total += colors[i];
                colors[i] = total;
            }
            /*
             * Each prefix contains at most 256 bytes per channel. The low
             * half can never carry into its neighbor during the packed scan.
             */
            ushort4 offset = as_type<ushort4>(simd_prefix_exclusive_sum(as_type<uint2>(total)));
            uint taps = radii[pass] * 2 + 1;
            float scale = 1.0f / float(taps);
            uint distance = taps / N;
            uint remainder = taps % N;
            ushort4 low[N];
            #pragma unroll
            for (uint i = 0; i < N; ++i) {
                colors[i] += offset;
                /*
                 * A sliding window ends at this prefix. Route each earlier
                 * prefix to its consumer, borrowing a lane across a carry.
                 */
                uint delta = distance + uint(i + remainder >= N);
                ushort4 prev = simd_shuffle_up(colors[i], ushort(delta));
                low[i] = lane >= delta ? prev : ushort4(0);
            }
            #pragma unroll
            for (uint i = 0; i < N; ++i) {
                /*
                 * Odd window widths give only two or four possible source
                 * registers. Constant indices avoid a thread-local array spill.
                 */
                ushort4 earlier = (remainder & 2u) ? low[(i + N - 3) % N] : low[(i + N - 1) % N];
                if (N == 8 && (remainder & 4u)) {
                    earlier = (remainder & 2u) ? low[(i + N - 7) % N] : low[(i + N - 5) % N];
                }
                ushort4 sum = colors[i] - earlier;
                colors[i] = ushort4(float4(sum) * scale + 0.5f);
            }
        }
    }
    /*
     * Each average ends at the current sample. The first twice-halo
     * samples have incomplete windows. Unsigned subtraction excludes
     * that prefix as well as the final partial strip beyond the viewport.
     */
    #pragma unroll
    for (uint i = 0; i < N; ++i) {
        uint x = index + i - 2 * halo;
        if (x < tile && start + x < extent) {
            result[base + (start + x) * stride] = uchar4(colors[i]);
        }
    }
}

/**
 * @brief Run the register strip variant selected by the combined halo.
 * @tparam Input Packed plane or private input texture.
 * @param source Input samples.
 * @param origin Signed attachment offset, zero for packed pixels.
 * @param result Filtered output with matching pitch.
 * @param layout Dimensions, pitch and axis.
 * @param radii Box radii followed by the encoded edge rule and sample offset.
 * @param lane Lane within the full SIMD group.
 * @param group Physical tile coordinate.
 * @param line One of four independent strips in this threadgroup.
 */
template <typename Input>
inline void RunStrip(Input source, int2 origin, device uchar4* result, uint4 layout,
                     uint4 radii, uint lane, uint line, uint2 group) {
    if (layout.w != 0) {
        group.x = group.x * 4 + line;
        if (group.x >= layout.x) {
            return;
        }
    } else {
        group.y = group.y * 4 + line;
        if (group.y >= layout.y) {
            return;
        }
    }
    if (radii.x + radii.y + radii.z <= 32) {
        FilterStrip<4>(source, origin, result, layout, radii, lane, group);
    } else {
        FilterStrip<8>(source, origin, result, layout, radii, lane, group);
    }
}

/**
 * @brief Filter packed pixels from an upload, capture or previous axis.
 * @param source Native input samples.
 * @param result Filtered output with matching pitch.
 * @param layout Dimensions, pitch and axis.
 * @param radii Box radii followed by the encoded edge rule and sample offset.
 * @param lane Lane within the full SIMD group.
 * @param group Physical tile coordinate.
 * @param line One of four independent strips in this threadgroup.
 */
kernel void BlurStrip(device const uchar4* source [[buffer(0)]],
                      device uchar4* result [[buffer(1)]],
                      constant uint4& layout [[buffer(2)]],
                      constant uint4& radii [[buffer(3)]],
                      uint lane [[thread_index_in_simdgroup]],
                      uint line [[simdgroup_index_in_threadgroup]],
                      uint2 group [[threadgroup_position_in_grid]]) {
    RunStrip(source, int2(0), result, layout, radii, lane, line, group);
}

/**
 * @brief Combine texture capture and the first active box filter.
 * @param source Private input attachment.
 * @param origin Signed texture position corresponding to logical pixel zero.
 * @param result Filtered output with matching pitch.
 * @param layout Dimensions, pitch and axis.
 * @param radii Box radii followed by the encoded edge rule and sample offset.
 * @param lane Lane within the full SIMD group.
 * @param group Physical tile coordinate.
 * @param line One of four independent strips in this threadgroup.
 */
kernel void BlurAttachment(texture2d<float, access::read> source [[texture(0)]],
                      constant int2& origin [[buffer(0)]],
                      device uchar4* result [[buffer(1)]],
                      constant uint4& layout [[buffer(2)]],
                      constant uint4& radii [[buffer(3)]],
                      uint lane [[thread_index_in_simdgroup]],
                      uint line [[simdgroup_index_in_threadgroup]],
                      uint2 group [[threadgroup_position_in_grid]]) {
    RunStrip(source, origin, result, layout, radii, lane, line, group);
}
#endif

/**
 * @brief Normalize one difference of modular prefix sums.
 * @param prefix Exclusive sum table in native BGRA order.
 * @param i First sample in the moving window.
 * @param taps Odd width of one window.
 * @return Rounded premultiplied byte channels.
 */
inline ushort4 Mean(threadgroup const ushort4* prefix, uint i, uint taps) {
    /*
     * Although the cumulative sum can wrap, every difference fits in 16 bits.
     * The odd denominator excludes halfway cases in float normalization.
     */
    ushort4 sum = prefix[i + taps] - prefix[i];
    return ushort4(float4(sum) * (1.0f / float(taps)) + 0.5f);
}

/**
 * @brief Build one local prefix table per pass and resolve adjacent windows by subtraction.
 * @param source Packed BGRA input with optional row padding.
 * @param result Disjoint output using the same pitch.
 * @param layout Width, height, pitch in words and vertical-axis flag.
 * @param radii Three half-widths followed by the encoded edge rule and sample offset.
 * @param simdWidth Native subgroup width when the SIMD scan variant is compiled.
 * @param lane Local index among 128 cooperating threads.
 * @param group Tile coordinates in physical image order.
 * @details The optional SIMD implementation derives its lane count from the running device.
 */
kernel void BlurAxis(device const uchar4* source [[buffer(0)]],
                     device uchar4* result [[buffer(1)]],
                     constant uint4& layout [[buffer(2)]],
                     constant uint4& radii [[buffer(3)]],
#if defined(XOS_PICASSO_SIMD_SCAN)
                     uint simdWidth [[threads_per_simdgroup]],
#endif
                     uint lane [[thread_index_in_threadgroup]],
                     uint2 group [[threadgroup_position_in_grid]]) {
    /*
     * Each lane owns at most three successive samples. A separate prefix for
     * every group of eight lanes avoids any assumption about SIMD group width.
     */
    threadgroup ushort4 prefix[513];
#if !defined(XOS_PICASSO_SIMD_SCAN)
    threadgroup ushort4 sums[128];
#endif
    threadgroup ushort4 blocks[128];
    bool vertical = layout.w != 0;
    uint extent = vertical ? layout.y : layout.x;
    uint start = (vertical ? group.y : group.x) * 128;
    uint base = vertical ? group.x : group.y * layout.z;
    uint stride = vertical ? layout.z : 1;
    uint count = min(128u, extent - start);
    uint halo = radii.x + radii.y + radii.z;
    uint length = count + 2 * halo;
    uint taps = 1;
    if (lane == 0) {
        prefix[0] = ushort4(0);
    }

    /*
     * The first barrier finishes every previous table read before its storage
     * is reused. The final barrier publishes the new table to all lanes.
     */
    for (uint pass = 0; pass < 3; ++pass) {
        uint items = (length + 127) / 128;
        uint i = lane * items;
        ushort4 a(0), b(0), c(0), d(0);
        if (pass == 0) {
            int p = int(start + i) - int(halo);
            a = LoadSample(source + base, p, extent, stride, radii.w);
            if (items > 1) {
                b = LoadSample(source + base, p + 1, extent, stride, radii.w);
            }
            if (items > 2) {
                c = LoadSample(source + base, p + 2, extent, stride, radii.w);
            }
            if (items > 3) {
                d = LoadSample(source + base, p + 3, extent, stride, radii.w);
            }
        } else {
            if (i < length) {
                a = Mean(prefix, i, taps);
            }
            if (items > 1 && i + 1 < length) {
                b = Mean(prefix, i + 1, taps);
            }
            if (items > 2 && i + 2 < length) {
                c = Mean(prefix, i + 2, taps);
            }
            if (items > 3 && i + 3 < length) {
                d = Mean(prefix, i + 3, taps);
            }
        }
#if defined(XOS_PICASSO_SIMD_SCAN)
        /*
         * Only the last lane publishes its total. Each subgroup then reads
         * earlier totals after the shared barrier. The final subgroup can
         * be short if the execution width does not divide the tile size.
         */
        ushort4 value = a + b + c + d;
        ushort4 offset = ushort4(simd_prefix_exclusive_sum(uint4(value)));
        if ((lane + 1) % simdWidth == 0 || lane == 127) {
            blocks[lane / simdWidth] = offset + value;
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        for (uint j = 0; j < lane / simdWidth; ++j) {
            offset += blocks[j];
        }
#else
        sums[lane] = a + b + c + d;
        threadgroup_barrier(mem_flags::mem_threadgroup);
        if (lane < 16) {
            ushort4 total(0);
            for (uint j = 0; j < 8; ++j) {
                total += sums[lane * 8 + j];
            }
            blocks[lane] = total;
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        ushort4 offset(0);
        for (uint j = 0; j < lane / 8; ++j) {
            offset += blocks[j];
        }
        for (uint j = lane & ~7u; j < lane; ++j) {
            offset += sums[j];
        }
#endif
        prefix[i + 1] = offset + a;
        if (items > 1) {
            prefix[i + 2] = offset + a + b;
        }
        if (items > 2) {
            prefix[i + 3] = offset + a + b + c;
        }
        if (items > 3) {
            prefix[i + 4] = offset + a + b + c + d;
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
        taps = radii[pass] * 2 + 1;
        length -= taps - 1;
    }
    if (lane < count) {
        result[base + (start + lane) * stride] = uchar4(Mean(prefix, lane, taps));
    }
}

#ifdef XOS_PICASSO_FETCH
/**
 * @brief Quantize a normalized byte fraction on the binary64 grid.
 * @param numerator Byte or the constant one for a reciprocal.
 * @param denominator Positive byte divisor.
 * @return Fraction scaled by two to the power 61.
 */
inline long ColorFraction(uint numerator, uint denominator) {
    uint shift = uint(clz(max(numerator, 1u))) - uint(clz(denominator));
    uint bits = 52u + shift + uint((numerator << shift) < denominator);
    ulong dividend = ulong(numerator) << bits;
    ulong quotient = (dividend + denominator / 2u) / denominator;
    return long(quotient << (61u - bits));
}

/**
 * @brief Resolve color values at a half-byte using the original matrix coefficients.
 * @param pixel Original BGRA source bytes.
 * @param opacity Quantized alpha multiplier, or 255 for the alpha row.
 * @param row Five signed matrix coefficients in fixed-point form.
 * @param guard Additional fractional bits reserved for this matrix row.
 * @return Rounded premultiplied channel.
 */
inline uint ResolveColorTie(uchar4 pixel, uint opacity, constant long* row, uint guard) {
    long scale = pixel.a ? ColorFraction(1u, pixel.a) : 0;
    long r = RoundCoordinate(scale * pixel.z);
    long g = RoundCoordinate(scale * pixel.y);
    long b = RoundCoordinate(scale * pixel.x);
    long a = ColorFraction(pixel.a, 255u);
    long sum = ColorProduct(row[1], g);
    sum = ColorProduct(row[0], r, sum);
    sum = ColorProduct(row[2], b, sum);
    sum = ColorProduct(row[3], a, sum);
    sum = clamp(RoundCoordinate(sum + row[4]) >> guard, 0l, 1l << 61);
    long weighted = ColorProduct(sum, ColorFraction(opacity, 255u));
    long value = RoundCoordinate(weighted - ((weighted + 128l) >> 8) + (1l << 52));
    return uint(value >> 53);
}
#endif

/**
 * @brief Apply a fixed-point color filter after blurring.
 * @param pixel Premultiplied BGRA components in native byte order.
 * @param effect Saturation, crop, channel shifts, RGB gain and bias, and alpha multiplier.
 * @return Premultiplied channels clamped to the filtered alpha.
 */
inline uint4 Adjust(uchar4 pixel, constant int* effect) {
    if (effect[12]) {
        float4 straight(float3(pixel.zyx) / max(1.0f, float(pixel.w)), float(pixel.w) / 255.0f);
        float4 result;
        for (uint i = 0; i < 4; ++i) {
            constant int* row = effect + 13 + i * 5;
            float4 weights = as_type<float4>(int4(row[0], row[1], row[2], row[3]));
            result[i] = saturate(dot(weights, straight) + as_type<float>(row[4]));
        }
        uint4 bytes;
        uint opacity = 255;
        for (int i = 3; i >= 0; --i) {
            float value = result[i] * float(opacity) + 0.5f;
            bytes[i] = uint(value);
#ifdef XOS_PICASSO_FETCH
            if ((effect[33] & (1 << i)) && abs(value - round(value)) < 0.0002f) {
                constant long* rows = reinterpret_cast<constant long*>(effect + 34);
                uint guard = (uint(effect[33]) >> (4 + 4 * i)) & 15u;
                bytes[i] = ResolveColorTie(pixel, opacity, rows + 5 * i, guard);
            }
#endif
            if (i == 3) opacity = bytes[i];
        }
        return bytes.bgra;
    }
    int factor = effect[0];
    uint packed = as_type<uint>(pixel);
    uint3 shifts(effect[4], effect[5], effect[6]);
    int3 color = int3((uint3(packed) >> shifts) & 255u);
    if (effect[9] != 512) {
        uint alpha = uint(pixel.w);
        uint opacity = (alpha * uint(effect[9]) + 256u) >> 9;
        uint3 scaled = (uint3(color) * opacity + alpha / 2u) / max(alpha, 1u);
        return uint4(min(scaled, uint3(opacity)), opacity);
    } else if (effect[7] != 512 || effect[8] != 0) {
        int offset = int(pixel.w) * effect[8] + 256;
        color = clamp((color * effect[7] + offset) >> 9, int3(0), int3(pixel.w));
    } else if (factor < 0) {
        color = int(pixel.w) - color;
    } else if (factor != 256) {
        int lum = 19 * color.x + 183 * color.y + 54 * color.z;
        int base = 32768 + (256 - factor) * lum;
        color = clamp((base + color * (factor * 256)) >> 16, int3(0), int3(pixel.w));
    }
    return uint4(uint3(color), pixel.w);
}

/**
 * @brief Quantize one image pass, or pad and composite a translated shadow.
 * @param pixels Packed BGRA samples for the current pass.
 * @param mask One extra row and column for the bilinear neighborhood.
 * @param effect Copied color uniforms and premultiplied shadow tint.
 * @param layout Source dimensions, phase, blur flag and split inverse translation.
 * @param p Destination within the dispatched grid.
 */
kernel void FilterImage(device uchar4* pixels [[buffer(0)]],
                        device uchar4* mask [[buffer(1)]],
                        constant int* effect [[buffer(2)]],
                        constant int* layout [[buffer(3)]],
                        uint2 p [[thread_position_in_grid]]) {
    uint2 size(layout[0], layout[1]);
    uint stride = size.x + 1;
    uint index = p.y * stride + p.x;
    if (layout[2] == 1) {
        if (all(p <= size)) {
            int2 q = int2(p);
            if (!layout[3]) {
                q -= int2(layout[4], layout[5]);
            }
            mask[index] = all(uint2(q) < size) ? pixels[uint(q.y) * size.x + uint(q.x)] : uchar4(0);
        }
        return;
    }
    if (any(p >= size)) {
        return;
    }
    uint i = p.y * size.x + p.x;
    if (layout[2] == 0) {
        pixels[i] = uchar4(Adjust(pixels[i], effect));
        return;
    }
    uint4 tint = uint4(as_type<uchar4>(effect[10]));
    float2 f = as_type<float2>(int2(layout[6], layout[7]));
    float4 a = mix(float4(Modulate(tint, mask[index].w)),
                   float4(Modulate(tint, mask[index + 1].w)), f.x);
    float4 b = mix(float4(Modulate(tint, mask[index + stride].w)),
                   float4(Modulate(tint, mask[index + stride + 1].w)), f.x);
    uint4 color = uint4(pixels[i]);
    uint4 shadow = uint4(mix(a, b, f.y) + 0.5f);
    pixels[i] = uchar4(color + Modulate(shadow, 255u - color.w));
}

/**
 * @brief Apply clip and group opacity to the filtered source before source-over.
 * @param input Device position and integrated coverage.
 * @param pixels Foreground in native byte order.
 * @param layout Layer origin and extent.
 * @param effect Color adjustment and optional backdrop offset and pitch.
 * @param destination Current attachment when framebuffer fetch is enabled.
 * @return Quantized foreground or final composed pixel in normalized RGBA order.
 */
fragment half4 RestoreLayer(Varying input [[stage_in]],
                            device const uchar4* pixels [[buffer(0)]],
                            constant int4& layout [[buffer(1)]],
                            constant int* effect [[buffer(2)]]
#ifdef XOS_PICASSO_FETCH
                            , half4 destination [[color(0)]]
#endif
                            ) {
    uint2 p = uint2(int2(input.position.xy) - layout.xy);
    /*
     * Geometry limits the restore to the layer crop. A smaller retained
     * plane supplies transparent black outside its bounds. Color adjustments
     * and destination-dependent operators still apply to those samples.
     */
    uchar4 pixel(0);
    if (all(p < uint2(layout.zw))) pixel = pixels[p.y * uint(layout.z) + p.x];
    uint4 color = Adjust(pixel, effect);
    uint opacity = (uint(round(input.coverage)) * (input.color >> 24) + 127u) / 255u;
    uint4 source = Modulate(color.bgra, opacity);
#ifdef XOS_PICASSO_FETCH
    if (effect[11] != 2) {
        uint4 before = uint4(round(float4(destination) * 255.0f));
        return half4(Composite(color.bgra,before,opacity,uint(effect[11]))) / 255.0h;
    }
    return SourceOver(source, destination);
#else
    return half4(source) / 255.0h;
#endif
}

/**
 * @brief Read premultiplied color directly from the input attachment.
 * @param input Device position and integrated coverage.
 * @param layer Child color texture in device coordinates.
 * @param layout Layer origin and extent.
 * @param effect Color adjustment and optional backdrop offset and pitch.
 * @param destination Current attachment when framebuffer fetch is enabled.
 * @return Quantized foreground or final composed pixel in normalized RGBA order.
 */
fragment half4 RestoreTexture(Varying input [[stage_in]],
                            texture2d<float, access::read> layer [[texture(0)]],
                            constant int4& layout [[buffer(1)]],
                            constant int* effect [[buffer(2)]]
#ifdef XOS_PICASSO_FETCH
                            , half4 destination [[color(0)]]
#endif
                            ) {
    uint2 p = uint2(int2(input.position.xy) - layout.xy);
    if (any(p >= uint2(layout.zw))) {
        discard_fragment();
    }
    uint4 color = Adjust(uchar4(round(layer.read(p).bgra * 255.0f)), effect);
    uint opacity = (uint(round(input.coverage)) * (input.color >> 24) + 127u) / 255u;
    uint4 source = Modulate(color.bgra, opacity);
#ifdef XOS_PICASSO_FETCH
    if (effect[11] != 2) {
        uint4 before = uint4(round(float4(destination) * 255.0f));
        return half4(Composite(color.bgra,before,opacity,uint(effect[11]))) / 255.0h;
    }
    return SourceOver(source, destination);
#else
    return half4(source) / 255.0h;
#endif
}

/**
 * @brief Tint a translated alpha mask, place the foreground above it and then adjust color.
 * @param input Device position and final opacity.
 * @param mask Blurred native pixels, possibly retained with extra support.
 * @param layout Mask origin and extent in parent coordinates.
 * @param effect Color transform and premultiplied shadow tint.
 * @param pixels Unfiltered BGRA image.
 * @param source Original placement defining the final crop.
 * @param destination Existing parent when framebuffer fetch is available.
 */
fragment half4 RestoreShadow(Varying input [[stage_in]],
                             device const uchar4* mask [[buffer(0)]],
                             constant int4& layout [[buffer(1)]],
                             constant int* effect [[buffer(2)]],
                             device const uchar4* pixels [[buffer(3)]],
                             constant int4& source [[buffer(4)]]
#ifdef XOS_PICASSO_FETCH
                             , half4 destination [[color(0)]]
#endif
                             ) {
    uint2 p = uint2(int2(input.position.xy) - source.xy);
    if (any(p >= uint2(source.zw))) {
        discard_fragment();
    }
    uint4 color = uint4(pixels[p.y * uint(source.z) + p.x]);
    uint2 q = uint2(int2(input.position.xy) - layout.xy);
    if (all(q < uint2(layout.zw))) {
        uint alpha = mask[q.y * uint(layout.z) + q.x].w;
        uint4 tint = Modulate(uint4(as_type<uchar4>(effect[10])), alpha);
        color += Modulate(tint, 255u - color.w);
    }
    uint opacity = (uint(round(input.coverage)) * (input.color >> 24) + 127u) / 255u;
    uint4 result = Modulate(Adjust(uchar4(color), effect).bgra, opacity);
#ifdef XOS_PICASSO_FETCH
    return SourceOver(result, destination);
#else
    return half4(result) / 255.0h;
#endif
}

/**
 * @brief Compose the isolated foreground over its blurred backdrop before interpolation.
 * @param input Device position and integrated coverage.
 * @param pixels Tightly packed foreground, unused for a transparent clear.
 * @param layout Layer origin and extent.
 * @param effect Color transform, crop, pitch and transparent-clear flag.
 * @param original Captured parent on devices without tile color access.
 * @param destination Existing parent pixel when framebuffer fetch is available.
 * @param blurred Filtered capture including its halo.
 * @return Final pixel for an unblended attachment store.
 */
fragment half4 RestoreBackdrop(Varying input [[stage_in]],
                               device const uchar4* pixels [[buffer(0)]],
                               constant int4& layout [[buffer(1)]],
                               constant int* effect [[buffer(2)]],
#ifdef XOS_PICASSO_FETCH
                               half4 destination [[color(0)]],
#else
                               device const uchar4* original [[buffer(3)]],
#endif
                               device const uchar4* blurred [[buffer(4)]]) {
    uint2 p = uint2(int2(input.position.xy) - layout.xy);
    if (any(p >= uint2(layout.zw))) {
        discard_fragment();
    }
    uint index = (p.y + uint(effect[2])) * uint(effect[3]) + p.x + uint(effect[1]);
    uint4 color = uint4(blurred[index]);
    bool empty = effect[74] != 0;
    if (!empty || effect[12] || effect[11] != 2) {
        uchar4 pixel = empty ? uchar4(0) : pixels[p.y * uint(layout.z) + p.x];
        uint4 front = Adjust(pixel, effect);
#ifdef XOS_PICASSO_FETCH
        color = Composite(front.bgra, color.bgra, 255u, uint(effect[11])).bgra;
#else
        color = front + (color * (255 - front.a) + 127) / 255;
#endif
    }
    uint opacity = (uint(round(input.coverage)) * (input.color >> 24) + 127u) / 255u;
    if (opacity == 255u) {
        return half4(color.bgra) / 255.0h;
    }
#ifdef XOS_PICASSO_FETCH
    uint4 before = uint4(round(float4(destination.bgra) * 255.0f));
#else
    uint4 before = uint4(original[index]);
#endif
    uint4 value = (color * opacity + 127) / 255 + (before * (255 - opacity) + 127) / 255;
    return half4(value.bgra) / 255.0h;
}
)msl";

}

#endif
