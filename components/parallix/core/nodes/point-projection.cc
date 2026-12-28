/**
 * @file point-projection.cc
 * @brief Record closest-feature tests and seeded mesh coordinate derivatives.
 */

#include "point-projection.h"

#include "linear.h"
#include "scalar.h"
#include "../ir/recording.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Project a query onto the triangle's vertex, edge and interior regions.
 * @param point Query in mesh space.
 * @param a First corner.
 * @param b Second corner.
 * @param c Third corner.
 * @return Dot products and predicates in feature precedence order.
 * @throws std::logic_error For incompatible operands or recording scope.
 */
PointProjection
ProjectPoint(const Vector3& point, const Vector3& a, const Vector3& b, const Vector3& c) {
    /*
     * The strict ordering of all six tests determines both the selected
     * feature and the one-sided derivative on its boundary.
     */
    const auto zero = Constant(0);
    const auto ab = b - a, ac = c - a;
    const auto ap = point - a, bp = point - b, cp = point - c;
    const auto d1 = Dot(ab, ap), d2 = Dot(ac, ap);
    const auto d3 = Dot(ab, bp), d4 = Dot(ac, bp);
    const auto d5 = Dot(ab, cp), d6 = Dot(ac, cp);
    const auto vc = d1 * d4 - d3 * d2;
    const auto vb = d5 * d2 - d1 * d6;
    const auto va = d3 * d6 - d5 * d4;
    return {
        ab,
        ac,
        d1,
        d2,
        d3,
        d4,
        d5,
        d6,
        va,
        vb,
        vc,
        Max(d1, d2) <= zero,
        Max(NativeNegate(d3), d4 - d3) <= zero,
        zero <= Min(NativeNegate(vc), Min(d1, NativeNegate(d3))),
        Max(NativeNegate(d6), d5 - d6) <= zero,
        zero <= Min(NativeNegate(vb), Min(d2, NativeNegate(d6))),
        zero <= Min(NativeNegate(va), Min(d4 - d3, d5 - d6))};
}

/**
 * @brief Pull back the selected triangle coordinates without differentiating the BVH.
 * @param projection Region tests recomputed only for the winning triangle.
 * @param seed Weights of the first and second barycentric coordinates.
 * @return Derivative with respect to the query position.
 * @throws std::logic_error For incompatible operands or recording scope.
 */
Vector3 PointDerivative(const PointProjection& projection, Value seed) {
    /*
     * Differentiate the normalized face weights jointly. The reverse
     * accumulation visits the third coordinate before the second one.
     * Select evaluates inactive expressions too, so guard every divisor.
     */
    const auto& [ab, ac, d1, d2, d3, d4, d5, d6, va, vb, vc, atA, atB, onAB, atC, onAC, onBC] =
        projection;
    const auto zero = Constant(0), one = Constant(1);
    const auto safe = [&](Value x) { return Select(zero < Abs(x), x, one); };
    const auto sum  = safe(va + vb + vc);
    const auto inv  = one / sum;
    const auto dv = seed[1] - seed[0], dw = zero - seed[0];
    const auto da = zero - (dw * vc + dv * vb) * inv / sum;
    const auto db = dv * inv + da, dc = dw * inv + da;
    const auto faceC = ac * (d3 * da - d1 * db) + ab * (d2 * db - d4 * da);
    const auto faceB = ac * (d1 * dc - d5 * da) + ab * (d6 * da - d2 * dc);
    const auto faceA = ac * (d5 * db - d3 * dc) + ab * (d4 * dc - d6 * db);

    /*
     * Keep the two endpoint contributions separate. Replacing these
     * quotients by a simplified reciprocal changes the rounded gradient.
     */
    const auto edge = [&](Value numerator, Value divisor, Value adj, const Vector3& axis) {
        const auto den   = safe(divisor);
        const auto slope = adj * (numerator / den) / den;
        return axis * slope + axis * (adj / den - slope);
    };
    const auto edgeAB = edge(d1, d1 - d3, dv, ab);
    const auto edgeAC = edge(d2, d2 - d6, dw, ac);
    const auto left = d4 - d3, den = safe(left + (d5 - d6));
    const auto numerator = (zero - seed[1]) / den;
    const auto slope     = seed[1] * (left / den) / den;
    const auto edgeBC    = (ac * (zero - slope) + ab * slope) +
                           (ac * (slope + numerator) + ab * (zero - slope - numerator));

    /*
     * Vertex coordinates are locally constant. Select in reverse priority
     * so that every boundary follows the forward feature tests exactly.
     */
    const auto choose = [&](Value face, Value first, Value second, Value third) {
        auto result = Select(onBC, third, face);
        result      = Select(onAC, second, result);
        result      = Select(atC, zero, result);
        result      = Select(onAB, first, result);
        result      = Select(atB, zero, result);
        return zero + Select(atA, zero, result);
    };
    const auto face = faceC + faceB + faceA;
    return {
        choose(face.x_, edgeAB.x_, edgeAC.x_, edgeBC.x_),
        choose(face.y_, edgeAB.y_, edgeAC.y_, edgeBC.y_),
        choose(face.z_, edgeAB.z_, edgeAC.z_, edgeBC.z_)};
}

}  // namespace XOS::Parallix::Detail
