/**
 * @file gradient.h
 * @brief Compensated gradient evaluation for ambiguous fragment colors on Metal.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_METAL_SHADER_GRADIENT_H
#define XOS_PICASSO_XPU_BACKEND_METAL_SHADER_GRADIENT_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Resolve rounding boundaries using a leading float and its signed residual.
 * @details Compile with reassociation disabled. The two components of each pair
 * represent a single real number and must remain separate until byte conversion.
 */
inline constexpr char kMetalGradient[] = R"msl(
#ifdef XOS_PICASSO_FETCH
/**
 * @brief Recover the low bits of a rounded sum even when the leading terms cancel.
 * @param a First value and residual.
 * @param b Second value and residual.
 * @return Normalized sum and error.
 */
inline float2 AddPair(float2 a, float2 b) {
    float sum = a.x + b.x;
    float tail = sum - a.x;
    float error = ((a.x - (sum - tail)) + (b.x - tail)) + (a.y + b.y);
    float high = sum + error;
    return float2(high, (sum - high) + error);
}

/**
 * @brief Accumulate the residual of a product with a fused multiply-add.
 * @param a First factor.
 * @param b Second factor.
 * @return Normalized product and error.
 */
inline float2 MultiplyPair(float2 a, float2 b) {
    float product = a.x * b.x;
    float error = fma(a.x, b.x, -product) + (a.x * b.y + a.y * b.x);
    float high = product + error;
    return float2(high, (product - high) + error);
}

/**
 * @brief Refine a single-precision quotient using the remainder.
 * @param a Numerator.
 * @param b Nonzero denominator.
 * @return Quotient with one correction term.
 */
inline float2 DividePair(float2 a, float2 b) {
    float q = a.x / b.x;
    float correction = (fma(-q, b.x, a.x) + (a.y - q * b.y)) / b.x;
    return AddPair(float2(q, 0), float2(correction, 0));
}

/**
 * @brief Correct a square root by evaluating the residual of its square.
 * @param a Nonnegative radicand.
 * @return Nonnegative root and residual.
 */
inline float2 RootPair(float2 a) {
    if (a.x <= 0) return float2(0);
    float root = sqrt(a.x);
    return AddPair(float2(root, 0), float2((fma(-root, root, a.x) + a.y) / (2 * root), 0));
}

/**
 * @brief Map one fragment coordinate without discarding affine coefficient residuals.
 * @param paint Uniform block containing the original inverse transform.
 * @param center Untransformed fragment center.
 * @param axis Zero for x or one for y.
 * @return Source-space position along the selected axis.
 */
inline float2 GradientAxis(constant uint4* paint, float2 center, uint axis) {
    float3 row = as_type<float4>(paint[2 + axis]).xyz;
    constant float* low = reinterpret_cast<constant float*>(paint + 9) + 3 * axis;
    float2 x = MultiplyPair(float2(row.x, low[0]), float2(center.x, 0));
    float2 y = MultiplyPair(float2(row.y, low[1]), float2(center.y, 0));
    return AddPair(AddPair(x, y), float2(row.z, low[2]));
}

/**
 * @brief Evaluate the clockwise angle in radians using a reduced arctangent.
 * @param x Horizontal displacement from the center.
 * @param y Vertical displacement from the center.
 * @return Signed angle in the closed interval from minus pi to pi.
 */
inline float2 GradientAngle(float2 x, float2 y) {
    const float2 pi = float2(3.141592653589793f, -8.742278000372485e-8f);
    if (x.x == 0 && y.x == 0) return float2(0);
    bool swap = abs(y.x) > abs(x.x);
    float2 u = x.x < 0 ? -x : x;
    float2 v = y.x < 0 ? -y : y;
    float2 t = swap ? DividePair(u, v) : DividePair(v, u);
    /*
     * Two half-angle reductions bound the argument by tan(pi/16).
     * The neglected term of the odd series is then below 4e-14 radians.
     */
    for (uint i = 0; i < 2; ++i) {
        float2 radius = RootPair(AddPair(float2(1, 0), MultiplyPair(t, t)));
        t = DividePair(t, AddPair(float2(1, 0), radius));
    }
    float2 square = MultiplyPair(t, t);
    float2 series = float2(1.0f / 17, 0);
    for (int i = 15; i >= 3; i -= 2) {
        series = AddPair(DividePair(float2(1, 0), float2(float(i), 0)),
                         -MultiplyPair(square, series));
    }
    float2 angle = 4 * AddPair(t, -MultiplyPair(MultiplyPair(t, square), series));
    if (swap) angle = AddPair(0.5f * pi, -angle);
    if (x.x < 0) angle = AddPair(pi, -angle);
    return y.x < 0 ? -angle : angle;
}

/**
 * @brief Solve for the gradient parameter using the original endpoint and transform data.
 * @param paint Uniform block with inverse map, endpoints and residuals.
 * @param center Device pixel center.
 * @return Unextended parameter or a nonfinite value for an invisible cone.
 */
inline float2 GradientParameter(constant uint4* paint, float2 center) {
    constant float* low = reinterpret_cast<constant float*>(paint + 9) + 6;
    float3 from = as_type<float4>(paint[4]).xyz, to = as_type<float4>(paint[5]).xyz;
    float2 ox(from.x, low[0]), oy(from.y, low[1]), r(from.z, low[2]);
    float2 x = AddPair(GradientAxis(paint, center, 0), -ox);
    float2 y = AddPair(GradientAxis(paint, center, 1), -oy);
    if (paint[0].x == 3) {
        return DividePair(AddPair(GradientAngle(x, y), -r),
                          float2(6.283185307179586f, -1.748455600074497e-7f));
    }
    float2 dx = AddPair(float2(to.x, low[3]), -ox);
    float2 dy = AddPair(float2(to.y, low[4]), -oy);
    float2 a = AddPair(MultiplyPair(dx, dx), MultiplyPair(dy, dy));
    float2 b = AddPair(MultiplyPair(x, dx), MultiplyPair(y, dy));
    if (paint[0].x == 1) return a.x == 0 ? float2(0) : DividePair(b, a);
    /*
     * Use the larger admissible root. The product of roots recovers the
     * smaller solution without subtracting nearly equal magnitudes.
     */
    float2 dr = AddPair(float2(to.z, low[5]), -r);
    a = AddPair(a, -MultiplyPair(dr, dr));
    b = AddPair(b, MultiplyPair(r, dr));
    float2 c = AddPair(AddPair(MultiplyPair(x, x), MultiplyPair(y, y)), -MultiplyPair(r, r));
    float2 t;
    if (a.x == 0) {
        if (b.x == 0) return float2(NAN);
        t = DividePair(c, 2 * b);
    } else {
        float2 disc = AddPair(MultiplyPair(b, b), -MultiplyPair(a, c));
        if (disc.x < 0) return float2(NAN);
        float2 root = RootPair(disc);
        float2 q = AddPair(b, b.x < 0 ? -root : root);
        float2 first = DividePair(q, a);
        float2 second = q.x == 0 ? first : DividePair(c, q);
        bool later = AddPair(first, -second).x >= 0;
        t = later ? first : second;
        if (AddPair(r, MultiplyPair(t, dr)).x < 0) t = later ? second : first;
    }
    /*
     * A rounded reciprocal or square root can leave a residual even on an
     * exact circle. Only accept an integer when it solves the original
     * equation. A nearby point on the other side must keep its residual.
     */
    if (t.y != 0 && t.x == round(t.x)) {
        float2 boundary(t.x, 0);
        float2 linear = AddPair(MultiplyPair(a, boundary), -2 * b);
        float2 residual = AddPair(MultiplyPair(linear, boundary), c);
        if (all(residual == float2(0))) t = boundary;
    }
    return AddPair(r, MultiplyPair(t, dr)).x >= 0 ? t : float2(NAN);
}

/**
 * @brief Resolve a sample next to a half-byte or a discontinuous stop.
 * @param stops Sorted offset and color pairs followed by offset residuals.
 * @param count Number of stops, at least one.
 * @param paint Gradient uniforms.
 * @param center Device pixel center.
 * @return Rounded premultiplied RGBA channels.
 */
inline uint4 RefineGradient(device const uint2* stops, uint count, constant uint4* paint, float2 center) {
    float2 t = GradientParameter(paint, center);
    if (!isfinite(t.x)) return uint4(0);
    uint extend = paint[0].z;
    if (extend == 2) {
        t = AddPair(t, float2(-floor(t.x), 0));
        if (t.x < 0) t = AddPair(t, float2(1, 0));
    } else if (extend == 3) {
        t = AddPair(t, float2(-2 * round(t.x * 0.5f), 0));
        if (t.x < 0) t = -t;
        if (AddPair(t, float2(-1, 0)).x > 0) t = AddPair(float2(2, 0), -t);
    } else if (t.x < 0 || AddPair(t, float2(-1, 0)).x > 0) {
        if (extend == 0) return uint4(0);
        t = float2(clamp(t.x, 0.0f, 1.0f), 0);
    }
    device const float* low = reinterpret_cast<device const float*>(stops + count);
    uint lo = 0, hi = count;
    while (lo < hi) {
        uint mid = lo + ((hi - lo) >> 1);
        float2 offset(as_type<float>(stops[mid].x), low[mid]);
        if (AddPair(t, -offset).x >= 0) lo = mid + 1;
        else hi = mid;
    }
    uint left = lo ? lo - 1 : 0, right = min(lo, count - 1);
    float2 a(as_type<float>(stops[left].x), low[left]);
    float2 b(as_type<float>(stops[right].x), low[right]);
    float2 w = left == right ? float2(0) : DividePair(AddPair(t, -a), AddPair(b, -a));
    float4 start = float4(Channels(stops[left].y));
    float4 delta = float4(Channels(stops[right].y)) - start;
    float2 alpha = AddPair(float2(start.a, 0), MultiplyPair(float2(delta.a, 0), w));
    uint4 result;
    for (uint i = 0; i < 4; ++i) {
        float2 value = AddPair(float2(start[i], 0), MultiplyPair(float2(delta[i], 0), w));
        if (i != 3 && paint[0].w) value = DividePair(MultiplyPair(value, alpha), float2(255, 0));
        float edge = floor(value.x) + 0.5f;
        result[i] = uint(floor(value.x)) + uint(AddPair(value, float2(-edge, 0)).x >= 0);
    }
    return result;
}
#endif
)msl";

}

#endif
