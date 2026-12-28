/**
 * @file edge.cc
 * @brief Record closest segment pairs and their joint endpoint derivatives.
 */

#include "query.h"

#include "linear.h"
#include "../ir/recording.h"

#include <array>
#include <vector>

namespace XOS::Parallix {

namespace {

/**
 * @brief Evaluate a determinant with compensation for both rounded products.
 * @param x First factor of the positive term.
 * @param y Second factor of the positive term.
 * @param u First factor of the subtracted product.
 * @param v Second factor of the subtracted product.
 * @return Compensated difference x*y - u*v.
 * @throws std::logic_error For incompatible operands.
 */
Value ProductDifference(Value x, Value y, Value u, Value v) {
    const auto rounded = u * v;
    const auto main    = Fma(x, y, Detail::NativeNegate(rounded));
    return main + Fma(Detail::NativeNegate(u), v, rounded);
}

}  // namespace

/**
 * @brief Return the two closest segment weights followed by their distance.
 * @param p First segment start.
 * @param q First segment end.
 * @param a Second segment start.
 * @param b Second segment end.
 * @param epsilon Nonnegative squared length threshold for point segments.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
Vector3 ClosestPointEdgeEdge(
    const Vector3& p,
    const Vector3& q,
    const Vector3& a,
    const Vector3& b,
    Value          epsilon) {
    /*
     * Solve for s on the first line and project back onto the second.
     * The closest point may move again when the second weight is clipped.
     * Keep all inactive denominators safe for eager evaluation.
     */
    using Detail::NativeNegate;
    const auto u = q - p, v = b - a, r = p - a;
    const auto uu = Dot(u, u), vv = Dot(v, v), uv = Dot(u, v), ur = Dot(u, r), vr = Dot(v, r);
    const auto zero = Constant(0), one = Constant(1);
    const auto clamp   = [=](Value x) { return Min(Max(zero, x), one); };
    const auto activeU = epsilon < uu, activeV = epsilon < vv;
    const auto safeU = Select(activeU, uu, one), safeV = Select(activeV, vv, one);
    const auto det      = ProductDifference(uu, vv, uv, uv);
    const auto positive = zero < det, denominator = Select(positive, det, one);
    const auto initial   = Select(positive, ProductDifference(uv, vr, ur, vv) / denominator, zero);
    const auto projected = (uv * clamp(initial) + vr) / safeV;
    const auto before = projected < zero, after = one < projected;
    const auto fromA = NativeNegate(ur) / safeU, fromB = (uv - ur) / safeU;
    const auto rawS = Select(activeV, Select(before, fromA, Select(after, fromB, initial)), fromA);
    const auto rawT = vr / safeV;
    const auto s    = Select(activeU, clamp(rawS), zero);
    const auto t    = Select(
        activeV,
        Select(activeU, Select(before, zero, Select(after, one, projected)), clamp(rawT)),
        zero);
    const auto delta    = (a + v * t) - (p + u * s);
    const auto distance = Length(delta);

    /*
     * Freeze the three outputs consecutively so a single pullback sees all
     * incoming weights. Epsilon only controls the choice of feature.
     */
    const auto       pack = [](const Vector3& x) { return Vec({x.x_, x.y_, x.z_}); };
    const std::array inputs{pack(p), pack(q), pack(a), pack(b)};
    const auto       outputs = Vec({s * one, t * one, distance * one});
    const auto       result =
        Detail::Recording::Current().WithPullbacks(inputs, outputs, [=](Value seed) {
            /*
             * A coincident pair has zero distance derivative. Gradients of the
             * two interpolation weights are still meaningful at a crossing.
             */
            const auto    nonzero = zero < distance;
            const auto    scale   = Select(nonzero, seed[2] / Select(nonzero, distance, one), zero);
            const auto    right   = delta * scale;
            const Vector3 left{
                NativeNegate(right.x_), NativeNegate(right.y_), NativeNegate(right.z_)};
            const auto ds = Dot(u, left) + seed[0], dt = Dot(v, right) + seed[1];
            const auto bounded = [=](Value x, Value weight) {
                return Select(zero <= x, Select(x < one, weight, zero), zero);
            };

            /*
             * Only the interior projection couples the two weights. Warp keeps
             * the forward solution for nearly parallel edges but treats its first
             * coordinate as constant when differentiating the small determinant.
             */
            const auto interior = [=](Value x) {
                return Select(
                    activeU,
                    Select(activeV, Select(before, zero, Select(after, zero, x)), zero),
                    zero);
            };
            const auto coupled = interior(dt);
            const auto stable  = 1.e-6f * uu * vv < det;
            const auto propagated =
                Select(stable, interior(bounded(initial, ds + dt * uv / safeV)), zero);
            const auto dNumerator = propagated / denominator;
            const auto dDet       = NativeNegate(propagated) * initial / denominator;

            /*
             * Point projections and clipped endpoints solve a one-dimensional
             * problem. Include the lower clamp boundary and exclude the upper
             * boundary, matching the tie rules for max(0,x) and min(x,1).
             */
            const auto directS = Select(activeU, bounded(rawS, ds), zero);
            const auto atB     = Select(activeV, Select(after, directS, zero), zero);
            const auto simpleS = Select(activeV, Select(before, directS, atB), directS);
            const auto simpleT = Select(activeU, zero, Select(activeV, bounded(rawT, dt), zero));
            const auto duu     = NativeNegate(simpleS) * rawS / safeU + dDet * vv;
            const auto dvv     = NativeNegate(simpleT) * rawT / safeV +
                                 NativeNegate(coupled) * t / safeV - dNumerator * ur + dDet * uu;
            const auto duv = atB / safeU + coupled * s / safeV + dNumerator * vr - 2.f * dDet * uv;
            const auto dur = NativeNegate(simpleS) / safeU - dNumerator * vv;
            const auto dvr = simpleT / safeV + coupled / safeV + dNumerator * uv;

            /*
             * Accumulate each dot-product adjoint before distributing the
             * direction and offset derivatives back to the four endpoints.
             */
            const Vector3 origin{zero, zero, zero};
            const auto    du = origin + left * s + (u * (2.f * duu) + v * duv + r * dur);
            const auto    dv = origin + right * t + (v * (2.f * dvv) + u * duv + r * dvr);
            const auto    dr = origin + (u * dur + v * dvr);
            return std::vector<Value>{
                pack(origin + left - du + dr),
                pack(origin + du),
                pack(origin + right - dv - dr),
                pack(origin + dv)};
        });
    return {result[0], result[1], result[2]};
}

}  // namespace XOS::Parallix
