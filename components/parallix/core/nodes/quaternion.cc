/**
 * @file quaternion.cc
 * @brief Represent an xyzw quaternion with a three-component imaginary part.
 */

#include "quaternion.h"

#include "float16-access.h"
#include "float64-access.h"
#include "index.h"
#include "linear.h"
#include "scalar.h"
#include "../ir/recording.h"

#include <array>
#include <numbers>

namespace XOS::Parallix {
namespace {

/**
 * @brief Collect the coordinates of a typed quaternion for a joint reverse rule.
 * @param q Quaternion in xyzw order.
 * @return Four scalar references in one vector.
 * @throws std::logic_error For an invalid recording.
 */
Value Coordinates(const Quaternion& q) {
    return Vec({q.xyz_.x_, q.xyz_.y_, q.xyz_.z_, q.w_});
}

/**
 * @brief Collect three scalar coordinates without emitting arithmetic.
 * @param v Source vector.
 * @return Three scalar references.
 * @throws std::logic_error For an invalid recording.
 */
Value Coordinates(const Vector3& v) {
    return Vec({v.x_, v.y_, v.z_});
}

/**
 * @brief Contract the rotation Jacobian in Warp CPU accumulation order.
 * @param q Quaternion, including nonunit inputs.
 * @param p Original point.
 * @param g Output cotangent.
 * @param inverse Reverse the cross product in the forward rotation.
 * @return Quaternion and point gradients.
 * @throws std::logic_error For invalid handles.
 */
std::vector<Value> RotationGradient(const Quaternion& q, const Vector3& p, Value g, bool inverse) {
    const auto [x, y, z] = q.xyz_;
    const auto w         = q.w_;
    const auto [a, b, c] = p;
    const auto u = g[0], v = g[1], r = g[2];
    /*
     * Each pair is a term of the point/quaternion Jacobian. Keep the
     * distinct row orders for the two directions, including the diagonals.
     */
    const auto one = Detail::FloatLike(w, 1), two = Detail::FloatLike(w, 2),
               four = Detail::FloatLike(w, 4);
    const auto ax = a * x * two, ay = a * y * two, az = a * z * two, aw = a * w * two;
    const auto bx = b * x * two, by = b * y * two, bz = b * z * two, bw = b * w * two;
    const auto cx = c * x * two, cy = c * y * two, cz = c * z * two, cw = c * w * two;
    const auto dx = u * (cz + by + a * x * four), dy = v * (cz + ax + b * y * four),
               dz = r * (ax + by + c * z * four);
    const auto ww = w * w * two, wx = w * x * two, wy = w * y * two, wz = w * z * two;
    const auto xy = x * y * two, xz = x * z * two, yz = y * z * two;
    const auto da = u * (ww + x * x * two - one), db = v * (ww + y * y * two - one),
               dc = r * (ww + z * z * two - one);
    if (inverse) {
        return {
            Vec(
                {v * (cw + ay) + dx - r * (bw - az),
                 r * (aw + bz) + dy - u * (cw - bx),
                 u * (bw + cx) + dz - v * (aw - cy),
                 u * (bz + a * w * four - cy) + v * (cx + b * w * four - az) +
                     r * (ay - bx + c * w * four)}),
            Vec(
                {r * (wy + xz) + da - v * (wz - xy),
                 db + u * (wz + xy) - r * (wx - yz),
                 Detail::NativeNegate(u) * (wy - xz) + dc + v * (wx + yz)})};
    }
    return {
        Vec(
            {r * (bw + az) + dx + v * (ay - cw),
             dy + u * (bx + cw) - r * (aw - bz),
             v * (aw + cy) + dz - u * (bw - cx),
             u * (cy + a * w * four - bz) + v * (az + b * w * four - cx) +
                 r * (Detail::NativeNegate(ay) + bx + c * w * four)}),
        Vec(
            {v * (wz + xy) + da - r * (wy - xz),
             r * (wx + yz) - u * (wz - xy) + db,
             Detail::NativeNegate(v) * (wx - yz) + dc + u * (wy + xz)})};
}

/**
 * @brief Expand the rotation polynomial without assuming a unit norm.
 * @param q Rotation coordinates.
 * @param p Point in the source frame.
 * @param inverse Subtract the skew term for the inverse direction.
 * @return Transformed coordinates.
 * @throws std::logic_error For invalid handles or derivative groups.
 */
Vector3 RotatePoint(const Quaternion& q, const Vector3& p, bool inverse) {
    /*
     * Keep all products in the quaternion precision. In particular the
     * half cross product rounds before applying the real coordinate.
     */
    const auto one = Detail::FloatLike(q.w_, 1), two = Detail::FloatLike(q.w_, 2);
    const auto base    = p * (two * q.w_ * q.w_ - one) + q.xyz_ * (two * Dot(q.xyz_, p));
    const auto skew    = Cross(q.xyz_, p) * q.w_ * two;
    const auto result  = inverse ? base - skew : base + skew;
    const auto rotated = Detail::Recording::Current().WithPullbacks(
        std::array{Coordinates(q), Coordinates(p)}, Coordinates(result), [=](Value seed) {
            return RotationGradient(q, p, seed, inverse);
        });
    return {rotated[0], rotated[1], rotated[2]};
}

/**
 * @brief Record the Hamilton product, leaving the last four results contiguous.
 * @param a Left factor.
 * @param b Right factor.
 * @return Product in xyzw order.
 * @throws std::logic_error For invalid operands or scope.
 */
Quaternion Product(const Quaternion& a, const Quaternion& b) {
    const auto [x, y, z] = a.xyz_;
    const auto [u, v, r] = b.xyz_;
    const auto w = a.w_, s = b.w_;
    /*
     * Emit the four final subtractions together. Regrouping the terms
     * as a cross and a dot changes rounding for both product and gradient.
     */
    const auto i = w * u + s * x + y * r, j = w * v + s * y + z * u, k = w * r + s * z + x * v,
               l  = w * s - x * u - y * v;
    const auto ix = v * z, jy = r * x, kz = u * y, lw = z * r;
    return {
        {i - ix, j - jy, k - kz},
        l - lw
    };
}

/**
 * @brief Contract a Hamilton product with an arbitrary output cotangent.
 * @param a Left factor.
 * @param b Right factor.
 * @param seed Output cotangent.
 * @return Left and right factor gradients.
 * @throws std::logic_error For invalid operands or scope.
 */
std::array<Value, 2> ProductGradient(const Quaternion& a, const Quaternion& b, Value seed) {
    const auto [x, y, z] = a.xyz_;
    const auto [u, v, r] = b.xyz_;
    const auto w = a.w_, s = b.w_;
    const auto gx = seed[0], gy = seed[1], gz = seed[2], gw = seed[3];
    return std::array<Value, 2>{
        Vec(
            {s * gx - u * gw + v * gz - r * gy,
             s * gy - v * gw - u * gz + r * gx,
             s * gz + u * gy - v * gx - r * gw,
             s * gw + u * gx + v * gy + r * gz}),
        Vec(
            {w * gx - x * gw - y * gz + z * gy,
             w * gy - y * gw + x * gz - z * gx,
             w * gz - x * gy + y * gx - z * gw,
             w * gw + x * gx + y * gy + z * gz})};
}

}  // namespace

/**
 * @brief Construct the identity rotation.
 * @return Unit quaternion with zero imaginary part.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion QuatIdentity() {
    const auto zero = Constant(0);
    return {
        {zero, zero, zero},
        Constant(1)
    };
}

/**
 * @brief Conjugate a quaternion.
 * @param rotation Source quaternion.
 * @return Inverse for unit inputs.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion QuatInverse(const Quaternion& rotation) {
    /*
     * Aggregate negation flips the sign of both half zeros. The scalar
     * subtraction rule would turn either input zero into positive zero.
     */
    const auto v = -Coordinates(rotation.xyz_);
    return {
        {v[0], v[1], v[2]},
        rotation.w_
    };
}

/**
 * @brief Multiply two quaternions using the Hamilton product.
 * @param a Left quaternion.
 * @param b Right quaternion.
 * @return Composite applying b first.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion operator*(const Quaternion& a, const Quaternion& b) {
    const auto result  = Product(a, b);
    const auto product = Detail::Recording::Current().WithPullbacks(
        std::array{Coordinates(a), Coordinates(b)}, Coordinates(result), [=](Value seed) {
            const auto [left, right] = ProductGradient(a, b, seed);
            return std::vector<Value>{left, right};
        });
    return {
        {product[0], product[1], product[2]},
        product[3]
    };
}

/**
 * @brief Rotate a vector by a unit quaternion.
 * @param rotation Unit quaternion.
 * @param point Vector in the source frame.
 * @return Rotated vector.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 QuatRotate(const Quaternion& rotation, const Vector3& point) {
    return RotatePoint(rotation, point, false);
}

/**
 * @brief Undo a unit quaternion rotation.
 * @param rotation Unit quaternion.
 * @param point Vector in the destination frame.
 * @return Vector in the source frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 QuatRotateInv(const Quaternion& rotation, const Vector3& point) {
    return RotatePoint(rotation, point, true);
}

/**
 * @brief Rotate basis directions to construct a matrix.
 * @param rotation Unit quaternion.
 * @return Orthogonal matrix for a unit quaternion.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix3 QuatToMatrix(const Quaternion& rotation) {
    /*
     * Use a basis of the same type as the rotation, including for f64.
     */
    const auto    zero = Detail::FloatLike(rotation.w_, 0), one = Detail::FloatLike(rotation.w_, 1);
    const Matrix3 basis{
        { one, zero, zero},
        {zero,  one, zero},
        {zero, zero,  one}
    };
    /*
     * The reverse traversal must accumulate the three columns from x to z.
     * Function argument evaluation order varies across host compilers.
     */
    const auto z = QuatRotate(rotation, basis.z_);
    const auto y = QuatRotate(rotation, basis.y_);
    const auto x = QuatRotate(rotation, basis.x_);
    return MatrixFromColumns(x, y, z);
}

/**
 * @brief Compute the quaternion inner product.
 * @param a First quaternion.
 * @param b Second quaternion.
 * @return Four-component dot product.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value Dot(const Quaternion& a, const Quaternion& b) {
    return Dot(a.xyz_, b.xyz_) + a.w_ * b.w_;
}

/**
 * @brief Normalize a quaternion without dividing by zero.
 * @param rotation Input quaternion.
 * @return Unit quaternion or identity for a zero norm.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion Normalize(const Quaternion& rotation) {
    /*
     * The norm and its projection use binary32 intermediates for half
     * coordinates. Narrow only the result and each final input adjoint.
     */
    const bool half   = Detail::IsBinary16(rotation.w_);
    const auto widen  = [half](Value x) { return half ? Float(x) : x; };
    const auto finish = [half](Value x) { return half ? Float16(x) : x; };
    const auto q      = Coordinates(rotation);
    const auto wide   = Vec({widen(q[0]), widen(q[1]), widen(q[2]), widen(q[3])});
    const auto zero = Detail::FloatLike(wide[0], 0), one = Detail::FloatLike(wide[0], 1);
    const auto norm = Sqrt(Dot(wide, wide)), valid = zero < norm;
    const auto scale  = one / Select(valid, norm, one);
    const auto scaled = wide * scale;
    const auto unit   = Vec(
        {finish(Select(valid, scaled[0], zero)),
         finish(Select(valid, scaled[1], zero)),
         finish(Select(valid, scaled[2], zero)),
         finish(Select(valid, scaled[3], one))});
    const auto output = Detail::Recording::Current().WithPullback(q, unit, [=](Value seed) {
        const auto g = Vec({widen(seed[0]), widen(seed[1]), widen(seed[2]), widen(seed[3])});
        const auto projection = scale * scale * scale * Dot(wide, g);
        const auto slope      = [&](std::size_t i) {
            return finish(Select(valid, g[i] * scale - wide[i] * projection, zero));
        };
        return Vec({slope(0), slope(1), slope(2), slope(3)});
    });
    return {
        {output[0], output[1], output[2]},
        output[3]
    };
}

namespace {
/**
 * @brief Read one XYZ component selected by a device axis index.
 * @param v Source vector.
 * @param axis Unsigned index from zero to two.
 * @return Selected component.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value AxisComponent(const Vector3& v, Value axis) {
    return Select(axis < UInt(1), v.x_, Select(axis < UInt(2), v.y_, v.z_));
}
}

/**
 * @brief Recover a unit quaternion using the trace or the largest diagonal element.
 * @param m Row-major rotation matrix.
 * @return Normalized rotation in Warp sign convention.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion QuatFromMatrix(const Matrix3& m) {
    /*
     * Warp chooses the real component at trace zero. Strict comparisons
     * retain the first largest diagonal in a tie, including nonrotations.
     * Select the radicand before the square root to avoid invalid roots.
     */
    const auto a = m.x_.x_, b = m.y_.y_, c = m.z_.z_;
    const auto zero = Detail::FloatLike(a, 0), one = Detail::FloatLike(a, 1);
    const auto half  = Detail::FloatLike(a, 0.5f);
    const auto trace = (a + b) + c;
    const auto useW = zero <= trace, useY = a < b, useZ = Select(useY, b, a) < c;
    const auto pick = [=](Value x, Value y, Value z, Value w) {
        return Select(useW, w, Select(useZ, z, Select(useY, y, x)));
    };
    const auto root  = Sqrt(pick(a - (b + c), b - (c + a), c - (a + b), trace) + one);
    const auto pivot = half * root, h = half / root;

    /*
     * Keep the scaling before normalization. Removing the factor changes
     * rounding in the normalized coordinates and in the reverse projection.
     */
    const auto xy = m.x_.y_ + m.y_.x_, xz = m.z_.x_ + m.x_.z_, yz = m.y_.z_ + m.z_.y_;
    const auto wx = m.z_.y_ - m.y_.z_, wy = m.x_.z_ - m.z_.x_, wz = m.y_.x_ - m.x_.y_;
    const auto x = pick(zero, xy, xz, wx), y = pick(xy, zero, yz, wy);
    const auto z = pick(xz, yz, zero, wz), w = pick(wx, wy, wz, zero);
    /*
     * Materialize the four final selects consecutively so the reverse
     * pass can treat the unnormalized quaternion as one result.
     */
    const auto sx = x * h, sy = y * h, sz = z * h, sw = w * h;
    const auto axis = pick(UInt(0), UInt(1), UInt(2), UInt(3));
    const auto isX = axis < UInt(1), isY = (axis ^ UInt(1)) < UInt(1),
               isZ = (axis ^ UInt(2)) < UInt(1);
    const auto px = Select(isX, pivot, sx), py = Select(isY, pivot, sy);
    const auto pz = Select(isZ, pivot, sz), pw = Select(useW, pivot, sw);
    const auto basis  = Mat({
        {      a, m.x_.y_, m.x_.z_},
        {m.y_.x_,       b, m.y_.z_},
        {m.z_.x_, m.z_.y_,       c}
    });
    const auto raw    = Vec({px, py, pz, pw});
    const auto output = Detail::Recording::Current().WithPullback(basis, raw, [=](Value g) {
        /*
         * Differentiate the chosen square root and its reciprocal in
         * the original precision. All three diagonal columns are the
         * same signed contraction with the normalized adjoint.
         */
        const auto scale   = Detail::FloatLike(a, 2) * h * h * h;
        const auto primary = half * h;
        const auto dx = zero - scale * x, dy = zero - scale * y;
        const auto dz = zero - scale * z, dw = zero - scale * w;
        const auto sum      = Select(isX, primary, dx) * g[0] + Select(isY, primary, dy) * g[1] +
                              Select(isZ, primary, dz) * g[2] + Select(useW, primary, dw) * g[3];
        const auto negative = zero - sum;
        /*
         * Each off-diagonal pair shares a single nonzero coordinate.
         * Symmetric terms add and skew terms reverse sign on transpose.
         */
        const auto d10 = h * pick(g[1], g[0], g[3], g[2]);
        const auto d02 = h * pick(g[2], g[3], g[0], g[1]);
        const auto d21 = h * pick(g[3], g[2], g[1], g[0]);
        const auto d01 = pick(d10, d10, zero - d10, zero - d10);
        const auto d20 = pick(d02, zero - d02, d02, zero - d02);
        const auto d12 = pick(zero - d21, d21, d21, zero - d21);
        return Mat({
            {pick(sum,      negative,      negative,     sum),  d01,  d02},
            {     d10, pick(negative,           sum, negative, sum),  d12},
            {     d20,           d21, pick(negative, negative,  sum, sum)}
        });
    });
    return Normalize(
        Quaternion{
            {output[0], output[1], output[2]},
            output[3]
    });
}

/**
 * @brief Project a rotation onto a unit twist axis.
 * @param axis Unit twist axis.
 * @param q Source quaternion in xyzw order.
 * @return Normalized twist, or identity if the projection vanishes.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion QuatTwist(const Vector3& axis, const Quaternion& q) {
    /*
     * Vector scaling accumulates its scalar adjoint as a forward-order
     * dot product. Independent scalar multiplications reverse that order.
     */
    const auto direction = Coordinates(axis);
    const auto projected = Dot(Coordinates(q.xyz_), direction) * direction;
    return Normalize(
        Quaternion{
            {projected[0], projected[1], projected[2]},
            q.w_
    });
}

/**
 * @brief Measure unsigned twist without changing the quaternion hemisphere.
 * @param axis Unit twist axis.
 * @param q Source quaternion in xyzw order.
 * @return Angle in radians between zero and two pi.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value QuatTwistAngle(const Vector3& axis, const Quaternion& q) {
    return 2.0f * Atan2(Abs(Dot(axis, q.xyz_)), q.w_);
}

/**
 * @brief Measure twist retaining the projected direction.
 * @param axis Unit twist axis.
 * @param q Source quaternion in xyzw order.
 * @return Signed rotation angle in radians.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value QuatTwistAngleSigned(const Vector3& axis, const Quaternion& q) {
    return 2.0f * Atan2(Dot(axis, q.xyz_), q.w_);
}

/**
 * @brief Recover roll, pitch and yaw for a ZYX product.
 * @param q Source quaternion in xyzw order.
 * @return XYZ components in radians.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 QuatToRpy(const Quaternion& q) {
    const auto [x, y, z] = q.xyz_;
    const auto w         = q.w_;
    /*
     * Materialize the scalar products in the source order. Their
     * contributions to a shared input are added in reverse order.
     */
    const auto wx = w * x, yz = y * z, a = 2.0f * (wx + yz);
    const auto xx = x * x, yy = y * y, b = 1.0f - 2.0f * (xx + yy);
    const auto roll = Atan2(a, b);
    const auto wy = w * y, zx = z * x;
    const auto pitch = Asin(Min(Max(2.0f * (wy - zx), -1.0f), 1.0f));
    const auto wz = w * z, xy = x * y, c = 2.0f * (wz + xy);
    const auto yy2 = y * y, zz = z * z, d = 1.0f - 2.0f * (yy2 + zz);
    return {roll, pitch, Atan2(c, d)};
}

/**
 * @brief Compose Euler rotations about three axes indexed from zero to two.
 * @param angles Radians indexed by axis. A repeated axis reuses the same angle.
 * @param i First unsigned axis index.
 * @param j Middle unsigned axis distinct from both neighbors.
 * @param k Final unsigned axis index.
 * @return Product applying the first axis first.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion QuatFromEuler(const Vector3& angles, Value i, Value j, Value k) {
    /*
     * Each elemental rotation writes positive zeros on the other axes.
     * Scaling a basis vector by a negative sine would introduce -0.
     * Keep the three evaluations ordered when two axes read one angle.
     */
    const auto hi = AxisComponent(angles, i) * 0.5f, hj = AxisComponent(angles, j) * 0.5f,
               hk       = AxisComponent(angles, k) * 0.5f;
    const auto rotation = [](Value axis, Value c, Value s) {
        const auto component = [&](unsigned lane) {
            return Select((axis ^ UInt(lane)) < UInt(1), s, Constant(0));
        };
        return Quaternion{
            {component(0), component(1), component(2)},
            c
        };
    };
    const auto first = rotation(i, Cos(hi), Sin(hi)), middle = rotation(j, Cos(hj), Sin(hj));
    const auto ck = Cos(hk), sk = Sin(hk);
    const auto last   = rotation(k, ck, sk);
    const auto result = Product(last, Product(middle, first));
    /*
     * Warp CPU replays the first two elemental rotations with a shared
     * sine/cosine reduction. The terminal rotation uses independent calls.
     * Keep this distinction local to the Euler reverse pass.
     */
    const auto out = Detail::Recording::Current().WithPullback(
        Vec({hi, hj, hk}), Coordinates(result), [=](Value seed) {
            const auto [ci, si] = Detail::AnglePair(hi);
            const auto [cj, sj] = Detail::AnglePair(hj);
            const auto a = rotation(i, ci, si), b = rotation(j, cj, sj);
            const auto [gk, gba] = ProductGradient(last, b * a, seed);
            const auto [gj, gi]  = ProductGradient(b, a, gba);
            const auto slope     = [](Value g, Value axis, Value c, Value s) {
                return AxisComponent({g[0], g[1], g[2]}, axis) * c - g[3] * s;
            };
            return Vec({slope(gi, i, ci, si), slope(gj, j, cj, sj), slope(gk, k, ck, sk)});
        });
    return {
        {out[0], out[1], out[2]},
        out[3]
    };
}

/**
 * @brief Recover Euler angles using Warp axis indexing and singularity convention.
 * @param q Source quaternion in xyzw order.
 * @param i First unsigned axis index.
 * @param j Middle unsigned axis distinct from both neighbors.
 * @param k Final unsigned axis index.
 * @return Angles in XYZ slots. A repeated third axis uses the remaining slot.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 QuatToEuler(const Quaternion& q, Value i, Value j, Value k) {
    /*
     * Switch proper Euler orders to the unused third component for
     * extraction. The cyclic order controls the parity of that component.
     */
    const auto proper = (i ^ k) < UInt(1);
    const auto last   = Select(proper, UInt(3) - i - j, k);
    const auto cyclic = ((i + UInt(1)) % UInt(3) ^ j) < UInt(1);
    const auto parity = Select(cyclic, Constant(1), Constant(-1));
    const auto u = AxisComponent(q.xyz_, i), v = AxisComponent(q.xyz_, j),
               w = AxisComponent(q.xyz_, last) * parity;
    const auto a = Select(proper, q.w_, q.w_ - v), b = Select(proper, u, u + w);
    const auto c = Select(proper, v, v + q.w_), d = Select(proper, w, w - u);
    /*
     * The numerator and denominator use distinct squares. Sharing
     * them would add their weights before multiplying by each input.
     */
    const auto numerator   = 2.0f * (a * a + b * b);
    const auto denominator = a * a + b * b + c * c + d * d;
    const auto cosine      = numerator / denominator - 1.0f;
    const auto middle      = Acos(Min(Max(cosine, -1.0f), 1.0f));
    const auto sum = Atan2(b, a), difference = Atan2(d, c);
    /*
     * The first angle becomes zero at a pole. Only the sum or the
     * difference of the outer angles is observable there.
     */
    constexpr auto kPi   = std::numbers::pi_v<float>;
    const auto     north = middle < 1e-6f, south = Abs(middle - kPi) < 1e-6f;
    const auto     first = Select(north, Constant(0), Select(south, Constant(0), sum - difference));
    const auto     second = Select(proper, middle, middle - 0.5f * kPi);
    const auto     outer =
        Select(north, 2.0f * sum, Select(south, 2.0f * difference + 0.0f, sum + difference));
    const auto third = Select(proper, outer, outer * parity);
    const auto slot  = [&](Value axis) {
        return Select((axis ^ i) < UInt(1), first, Select((axis ^ j) < UInt(1), second, third));
    };
    return {slot(UInt(0)), slot(UInt(1)), slot(UInt(2))};
}

}  // namespace XOS::Parallix
