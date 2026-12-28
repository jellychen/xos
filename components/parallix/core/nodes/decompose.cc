/**
 * @file decompose.cc
 * @brief Record small real matrix decompositions using scalar nodes.
 */

#include "decompose-forward.h"

#include "float16-access.h"
#include "float64-access.h"

#include "index.h"
#include "scalar.h"
#include "../ir/kernel.h"

#include <array>
#include <limits>
#include <numbers>

namespace XOS::Parallix::Detail {

namespace {

/**
 * @brief Compute the Jacobi basis of a symmetric matrix with cyclic sweeps.
 * @param matrix Lower triangle of a real symmetric matrix.
 * @return Orthogonal basis with the same column convention as Warp's solver.
 * @throws std::logic_error For invalid graph operands.
 */
Matrix3 Basis(const Matrix3& matrix) {
    /*
     * Carry the six independent matrix elements and a unit quaternion.
     * Keep the sweeps in a device loop so each of the three planes
     * needs only one copy of its rotation instructions.
     */
    const auto model = matrix.x_.x_;
    const auto zero = FloatLike(model, 0), one = FloatLike(model, 1);
    const auto two   = FloatLike(model, 2);
    const auto gamma = IsFloat64(model) ? Float64(5.82842712474619) : FloatLike(model, 5.82842712f);
    const bool wide  = IsFloat64(model);
    const auto cStar = wide ? Float64(0.9238795325112867) : FloatLike(model, 0.92387953f);
    const auto sStar = wide ? Float64(0.3826834323650898) : FloatLike(model, 0.38268343f);
    const auto state = std::array{
        Local(matrix.x_.x_),
        Local(matrix.y_.x_),
        Local(matrix.y_.y_),
        Local(matrix.z_.x_),
        Local(matrix.z_.y_),
        Local(matrix.z_.z_),
        Local(zero),
        Local(zero),
        Local(zero),
        Local(one)};
    ForRange(UInt(wide ? 8 : 4), [&](Value) {
        std::array<Value, 6> lower{};
        std::array<Value, 4> q{};
        for (unsigned i = 0; i < 6; ++i) {
            lower[i] = state[i].Get();
        }
        for (unsigned i = 0; i < 4; ++i) {
            q[i] = state[6 + i].Get();
        }
        for (unsigned i = 0; i < 3; ++i) {
            const auto [xx, yx, yy, zx, zy, zz] = lower;
            const auto delta                    = two * (xx - yy);
            const auto norm                     = delta * delta + yx * yx;
            const auto useRatio                 = gamma * yx * yx < delta * delta;
            const auto inv                      = one / Sqrt(Select(useRatio, norm, one));
            const auto c                        = Select(useRatio, delta * inv, cStar);
            const auto s                        = Select(useRatio, yx * inv, sStar);
            const auto scale                    = c * c + s * s;
            const auto a                        = (c * c - s * s) / scale;
            const auto b                        = (two * s * c) / scale;
            const auto x                        = a * yx - b * xx;
            const auto y                        = a * yy - b * yx;

            /*
             * Relabel the axes cyclically after the similarity transform.
             * Three steps put every element back in its original slot.
             */
            lower = {
                a * y - b * x,
                a * zy - b * zx,
                zz,
                a * x + b * y,
                a * zx + b * zy,
                a * (a * xx + b * yx) + b * (a * yx + b * yy)};
            const auto j = (i + 1) % 3, k = (i + 2) % 3;
            const auto old = q;
            q[i]           = c * old[i] + s * old[j];
            q[j]           = c * old[j] - s * old[i];
            q[k]           = c * old[k] + s * old[3];
            q[3]           = c * old[3] - s * old[k];
        }
        for (unsigned i = 0; i < 6; ++i) {
            state[i].Set(lower[i]);
        }
        for (unsigned i = 0; i < 4; ++i) {
            state[i + 6].Set(q[i]);
        }
    });
    const auto x = state[6].Get(), y = state[7].Get(), z = state[8].Get(), w = state[9].Get();
    return {
        {one - two * (y * y + z * z),       two * (x * y - w * z),       two * (x * z + w * y)},
        {      two * (x * y + w * z), one - two * (x * x + z * z),       two * (y * z - w * x)},
        {      two * (x * z - w * y),       two * (y * z + w * x), one - two * (x * x + y * y)}
    };
}

/**
 * @brief Negate a basis component in a signed column swap.
 * @param x Component to reflect.
 * @return Sign-flipped value including negative zero.
 * @throws std::logic_error Outside a valid recording.
 */
Value Reflect(Value x) {
    /*
     * Half scalar negation subtracts from zero. A basis reflection
     * uses the native sign bit even when the displaced entry is zero.
     */
    return IsBinary16(x) ? AsFloat16(Bits16(x) ^ UInt(0x8000)) : NativeNegate(x);
}

/**
 * @brief Apply an orientation-preserving pair of row rotations.
 * @param r Working triangular factor.
 * @param i Pivot row.
 * @param j Row to eliminate.
 * @return Cosine and sine of the half angle for the cumulative orthogonal factor.
 * @throws std::logic_error For invalid graph operands.
 */
std::pair<Value, Value> Eliminate(std::array<Vector3, 3>& r, unsigned i, unsigned j) {
    /*
     * Keep the half angle for forming Q. Recursively rotating an identity
     * matrix changes both rounding and the signs of structural zeros.
     */
    const auto p = r[i], q = r[j];
    const auto x = i ? p.y_ : p.x_, y = i ? q.y_ : q.x_;
    const auto zero = FloatLike(x, 0), one = FloatLike(x, 1);
    const auto epsilon  = IsFloat64(x) ? Float64(1e-12) : FloatLike(x, 1e-6f);
    const auto length   = Sqrt(x * x + y * y);
    const auto large    = Abs(x) + Max(length, epsilon);
    const auto small    = Select(epsilon < length, y, zero);
    const auto negative = x < zero;
    const auto u = Select(negative, small, large), v = Select(negative, large, small);
    const auto scale = one / Sqrt(u * u + v * v);
    const auto c = u * scale, s = v * scale;
    const auto two = FloatLike(x, 2);
    const auto a = one - two * s * s, b = two * c * s;
    r[i] = p * a + q * b;
    r[j] = p * NativeNegate(b) + q * a;
    return {c, s};
}

/**
 * @brief Exchange two columns while retaining the basis orientation.
 * @param a First column.
 * @param b Second column.
 * @param swap Boolean comparison of their squared lengths.
 * @throws std::logic_error For invalid graph operands.
 */
void Order(Vector3& a, Vector3& b, Value swap) {
    /*
     * Negate the displaced column to keep the determinant positive.
     */
    const auto update = [&](Value& x, Value& y) {
        const auto old = x;
        x              = Select(swap, y, x);
        y              = Select(swap, Reflect(old), y);
    };
    update(a.x_, b.x_);
    update(a.y_, b.y_);
    update(a.z_, b.z_);
}

}  // namespace

/**
 * @brief Decompose a real 3 by 3 matrix with three Givens rotations.
 * @param matrix Row-major floating input.
 * @return Q and R such that Q R approximates the input. The final diagonal may be negative.
 * @throws std::logic_error For invalid graph operands.
 */
QrFactors ForwardQr3(const Matrix3& matrix) {
    /*
     * Apply rotations to clear the two entries below the first pivot,
     * then eliminate the last subdiagonal without revisiting the first column.
     */
    std::array r{matrix.x_, matrix.y_, matrix.z_};
    const auto [c1, s1] = Eliminate(r, 0, 1);
    const auto [c2, s2] = Eliminate(r, 0, 2);
    const auto [c3, s3] = Eliminate(r, 1, 2);

    /*
     * Expand the product in half angles. Use the same association for
     * each row as the reference, especially the two terms of Q[1,2].
     */
    const auto    one = FloatLike(s1, 1), two = FloatLike(s1, 2), four = FloatLike(s1, 4);
    const auto    minusTwo = FloatLike(s1, -2), minusEight = FloatLike(s1, -8);
    const auto    a = two * (s1 * s1) - one, b = two * (s2 * s2) - one, d = two * (s3 * s3) - one;
    const auto    h = one - two * (s2 * s2);
    const Matrix3 q{
        {            a * b,
         four * c2 * c3 * a * s2 * s3 + two * c1 * s1 * d,
         four * c1 * c3 * s1 * s3 - two * c2 * a * s2 * d                  },
        {two * c1 * s1 * h,
         minusEight * c1 * c2 * c3 * s1 * s2 * s3 + a * d,
         minusTwo * c3 * s3 + four * s1 * (c3 * s1 * s3 + c1 * c2 * s2 * d)},
        {    two * c2 * s2,             two * c3 * h * s3,            b * d}
    };
    return {
        q, Matrix3{r[0], r[1], r[2]}
    };
}

/**
 * @brief Compute the eigensystem of a real symmetric 3 by 3 matrix.
 * @param matrix Symmetric row-major floating input.
 * @return Eigenvectors as columns and corresponding unsorted eigenvalues.
 * @throws std::logic_error For invalid graph operands.
 */
EigenFactors ForwardEig3(const Matrix3& matrix) {
    /*
     * Extract the diagonal of the similarity transform without forming
     * its six off-diagonal entries.
     */
    const auto q    = Basis(matrix);
    const auto rows = Transpose(q) * matrix;
    const auto axes = Transpose(q);
    return {
        q, Vector3{Dot(rows.x_, axes.x_), Dot(rows.y_, axes.y_), Dot(rows.z_, axes.z_)}
    };
}

/**
 * @brief Compute a signed singular value decomposition of a real 3 by 3 matrix.
 * @param matrix Row-major floating input.
 * @return U, signed singular values in descending magnitude, and V, with A approximately U diag(s)
 * V transpose.
 * @throws std::logic_error For invalid graph operands.
 */
Svd3Factors ForwardSvd3(const Matrix3& matrix) {
    /*
     * Sort the projected columns by squared length. Apply each signed
     * swap to both bases before extracting the signed diagonal from QR.
     */
    const auto basis     = Basis(Transpose(matrix) * matrix);
    const auto projected = Transpose(matrix * basis);
    const auto right     = Transpose(basis);
    std::array b{projected.x_, projected.y_, projected.z_};
    std::array v{right.x_, right.y_, right.z_};
    std::array norms{Dot(b[0], b[0]), Dot(b[1], b[1]), Dot(b[2], b[2])};
    for (unsigned i = 0; i < 2; ++i) {
        for (unsigned j = i + 1; j < 3; ++j) {
            const auto swap = norms[i] < norms[j];
            Order(b[i], b[j], swap);
            Order(v[i], v[j], swap);
            const auto old = norms[i];
            norms[i]       = Select(swap, norms[j], old);
            norms[j]       = Select(swap, old, norms[j]);
        }
    }
    const auto [u, r] = ForwardQr3(MatrixFromColumns(b[0], b[1], b[2]));
    return {u, GetDiag(r), MatrixFromColumns(v[0], v[1], v[2])};
}

/**
 * @brief Compute the singular value decomposition of a real 2 by 2 matrix.
 * @param matrix Row-major floating input.
 * @return U, two nonnegative singular values in descending order, and V.
 * @throws std::logic_error For invalid graph operands.
 */
Svd2Factors ForwardSvd2(const Matrix2& matrix) {
    /*
     * Bound the fourth-order discriminant away from overflow. Normalize
     * tiny matrices before squaring so subnormal products do not erase rank.
     */
    const bool wide = IsFloat64(matrix[0][0]);
    const auto zero = FloatLike(matrix[0][0], 0), one = FloatLike(matrix[0][0], 1);
    const auto largest   = wide ? Float64(std::numeric_limits<double>::max())
                                : Constant(std::numeric_limits<float>::max());
    const auto threshold = wide ? Float64(1e-138) : Constant(1e-12f);
    const auto [x, y]    = matrix[0];
    const auto [z, w]    = matrix[1];
    const auto p = x * x + z * z, r = y * y + w * w, t = x * y + z * w;
    const auto trace = p + r, gap = p - r;
    const auto delta     = gap * gap + 4.0 * t * t;
    const auto magnitude = Max(Max(Abs(x), Abs(y)), Max(Abs(z), Abs(w)));
    const auto nonzero   = zero < magnitude;
    const auto normalize = Select(
        trace < threshold,
        magnitude,
        Select(largest < trace, magnitude, Select(largest < delta, magnitude, one)));
    const auto scale = Select(nonzero, normalize, one);
    const auto a = x / scale, b = y / scale, c = z / scale, d = w / scale;
    const auto xx = a * a + c * c, yy = b * b + d * d, xy = a * b + c * d;
    const auto total = xx + yy, diff = xx - yy;
    const auto disc     = diff * diff + 4.0 * xy * xy;
    const auto radius   = Sqrt(disc);
    const auto distinct = zero < disc;
    const auto first    = Sqrt(0.5 * (total + radius));
    const auto inv      = one / Select(nonzero, first, one);
    const auto second   = Sqrt(Max((total - radius) * 0.5, zero));

    /*
     * Use a fixed right basis for repeated singular values. A zero
     * matrix has two identity bases. Otherwise use A / sigma directly
     * to preserve the input signs and the diagonal's rounding.
     */
    const auto right = diff + radius - 2.0 * xy, down = diff - radius + 2.0 * xy;
    const auto norm   = right * right + down * down;
    const auto length = one / Sqrt(Select(zero < norm, norm, one));
    const auto half =
        wide ? Float64(std::numbers::sqrt2 * 0.5) : Constant(std::numbers::sqrt2_v<float> * 0.5f);
    const auto vx = Select(zero < norm, right * length, half),
               vy = Select(zero < norm, down * length, half);
    const auto ux = (a * vx + b * vy) * inv, uy = (c * vx + d * vy) * inv;
    const auto orientation = Sign(a * d - b * c);
    const auto entry       = [&](Value value, Value original, Value identity) {
        return Select(distinct, value, Select(nonzero, original * inv, identity));
    };
    const Matrix2 u{
        {{entry(ux, a, one), entry(NativeNegate(uy) * orientation, b, zero)},
         {entry(uy, c, zero), entry(ux * orientation, d, one)}}
    };
    const auto    diag = Select(distinct, vx, one);
    const Matrix2 v{
        {{diag, Select(distinct, NativeNegate(vy), zero)}, {Select(distinct, vy, zero), diag}}
    };
    return {
        u, Vector2{Select(distinct, one / inv, first) * scale, second * scale},
         v
    };
}

}  // namespace XOS::Parallix::Detail
