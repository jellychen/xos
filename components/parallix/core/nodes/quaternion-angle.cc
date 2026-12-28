/**
 * @file quaternion-angle.cc
 * @brief Record typed rotation conversions, spherical interpolation and joint reverse rules.
 */

#include "quaternion.h"

#include "float16-access.h"
#include "float64-access.h"
#include "float64.h"
#include "index.h"
#include "linear.h"
#include "scalar.h"
#include "../ir/recording.h"

#include <array>
#include <tuple>

namespace XOS::Parallix {
namespace {

/**
 * @brief Four xyzw components or three axis coordinates followed by an angle.
 */
using Four = std::array<Value, 4>;
/**
 * @brief Four derivative vectors, stored as rows for extraction and columns for products.
 */
using Jacobian = std::array<Four, 4>;
using Detail::FloatLike;
using Detail::NativeNegate;

/**
 * @brief Expose rotation coordinates in contraction order.
 * @param q Quaternion in xyzw order.
 * @return Four scalar handles.
 */
Four Components(const Quaternion& q) noexcept {
    return {q.xyz_.x_, q.xyz_.y_, q.xyz_.z_, q.w_};
}

/**
 * @brief Recover the typed result of a joint rotation rule.
 * @param v Vector of four recorded components.
 * @return Quaternion in xyzw order.
 * @throws std::logic_error For invalid vector handles.
 */
Quaternion Rotation(Value v) {
    return {
        {v[0], v[1], v[2]},
        v[3]
    };
}

/**
 * @brief Create one contiguous group for the four cotangents.
 * @param values Final results in xyzw or axis-angle order.
 * @return Coordinates with their original bit patterns.
 * @throws std::logic_error For an invalid recording or mixed precisions.
 */
Value Group(Four values) {
    /*
     * Packed precisions are already copied by WithPullback. For float,
     * issue the final bitcasts in sequence without touching signed zeros.
     */
    if (!Detail::IsBinary16(values[0]) && !Detail::IsFloat64(values[0])) {
        for (auto& v : values) {
            v = AsUInt(v);
        }
        for (auto& v : values) {
            v = AsFloat(v);
        }
    }
    return Vec(values);
}

/**
 * @brief Contract a column with a cotangent in quaternion precision.
 * @param a Left coordinates.
 * @param b Right coordinates.
 * @return Sum of products accumulated from x to w.
 * @throws std::logic_error For incompatible operands.
 */
Value Contract(const Four& a, const Four& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
}

/**
 * @brief Differentiate the shortest signed axis and unsigned angle together.
 * @param q Source quaternion, including nonunit rotations.
 * @param length Length of the imaginary part in the input precision.
 * @return Rows for axis x, y, z and angle, with columns in xyzw order.
 * @throws std::logic_error For incompatible operands.
 */
Jacobian AxisRows(const Four& q, Value length) {
    const auto zero = FloatLike(length, 0), one = FloatLike(length, 1);
    const auto flip  = Select(q[3] < zero, FloatLike(length, -1), one);
    const auto valid = zero < length;
    const auto inv   = one / Select(valid, length, one);
    const auto c     = flip * (inv * inv * inv);
    const auto d = FloatLike(length, 2) * flip / Select(valid, length * length + q[3] * q[3], one);
    const auto neg = NativeNegate(c), scale = d * inv;
    /*
     * Warp 1.20.1 returns a zero input adjoint at zero imaginary
     * length. Guard the divisions even on predicated devices.
     */
    Jacobian rows;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto j = (i + 1) % 3, k = (i + 2) % 3;
        rows[i][i] = Select(valid, c * (q[j] * q[j] + q[k] * q[k]), zero);
        rows[i][j] = Select(valid, neg * q[i] * q[j], zero);
        rows[i][k] = Select(valid, neg * q[i] * q[k], zero);
        rows[i][3] = zero;
        rows[3][i] = Select(valid, scale * q[i] * q[3], zero);
    }
    rows[3][3] = Select(valid, NativeNegate(d) * length, zero);
    return rows;
}

/**
 * @brief Extract the shorter arc and retain the norm for the reverse pass.
 * @param q Quaternion in xyzw order.
 * @param length Recorded norm of the imaginary part.
 * @return Signed unit axis and angle in radians.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
AxisAngle Extract(const Quaternion& q, Value& length) {
    const auto [x, y, z] = q.xyz_;
    const auto v         = Vec({x, y, z});
    const auto flip      = Select(q.w_ < FloatLike(x, 0), FloatLike(x, -1), FloatLike(x, 1));
    const auto axis      = Normalize(v) * flip;
    length               = Length(v);
    return {
        {axis[0], axis[1], axis[2]},
        FloatLike(x, 2) * Atan2(length, Abs(q.w_))
    };
}

}  // namespace

/**
 * @brief Construct a rotation without renormalizing its axis.
 * @param axis Direction in the angle precision.
 * @param angle Rotation angle in radians.
 * @return Quaternion in xyzw order.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion QuatFromAxisAngle(const Vector3& axis, Value angle) {
    const auto [x, y, z] = axis;
    const auto h = FloatLike(angle, 0.5f), a = angle * h;
    const auto [c, s] = Detail::AnglePair(a);
    const auto output = Group({x * s, y * s, z * s, c});
    return Rotation(
        Detail::Recording::Current().WithPullback(Vec({x, y, z, angle}), output, [=](Value seed) {
            const auto g    = Components(Rotation(seed));
            const auto da   = Contract({x * c * h, y * c * h, z * c * h, NativeNegate(s) * h}, g);
            const auto zero = FloatLike(angle, 0);
            return Vec({zero + g[0] * s, zero + g[1] * s, zero + g[2] * s, zero + da});
        }));
}

/**
 * @brief Apply intrinsic yaw, pitch and roll as a ZYX product.
 * @param roll X angle in radians.
 * @param pitch Y angle in radians.
 * @param yaw Z angle in radians.
 * @return Unit rotation quaternion.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion QuatRpy(Value roll, Value pitch, Value yaw) {
    const auto h = FloatLike(roll, 0.5f);
    const auto r = roll * h, p = pitch * h, a = yaw * h;
    const auto [cr, sr] = Detail::AnglePair(r);
    const auto [cp, sp] = Detail::AnglePair(p);
    const auto [cy, sy] = Detail::AnglePair(a);
    const auto cc = cy * cr, cs = cy * sr, sc = sy * cr, ss = sy * sr;
    const auto x = cs * cp - sc * sp, y = cc * sp + ss * cp, z = sc * cp - cs * sp,
               w      = cc * cp + ss * sp;
    const auto output = Group({x, y, z, w});
    return Rotation(
        Detail::Recording::Current().WithPullback(Vec({roll, pitch, yaw}), output, [=](Value seed) {
            /*
             * Pitch differentiates the middle factor. Apply the half scale
             * before the products to retain binary16 rounding at each step.
             */
            const auto g = Components(Rotation(seed));
            const auto n = NativeNegate(h), zero = FloatLike(h, 0);
            const auto dr = Contract({h * w, h * z, n * y, n * x}, g);
            const auto dp = Contract(
                {n * cy * sr * sp - h * sy * cr * cp,
                 h * cy * cr * cp - h * sy * sr * sp,
                 n * sy * cr * sp - h * cy * sr * cp,
                 n * cy * cr * sp + h * sy * sr * cp},
                g);
            const auto dy = Contract({n * y, h * x, h * w, n * z}, g);
            return Vec({zero + dr, zero + dp, zero + dy});
        }));
}

/**
 * @brief Extract the shortest rotation as axis and angle.
 * @param q Source quaternion in xyzw order.
 * @return Axis followed by angle in radians. The identity has a zero axis.
 * @throws std::logic_error For invalid operand types or scope.
 */
AxisAngle QuatToAxisAngle(const Quaternion& q) {
    Value length;
    const auto [axis, angle] = Extract(q, length);
    const auto input         = Components(q);
    const auto output        = Group({axis.x_, axis.y_, axis.z_, angle});
    const auto v = Detail::Recording::Current().WithPullback(Vec(input), output, [=](Value seed) {
        const auto g     = Components(Rotation(seed));
        const auto rows  = AxisRows(input, length);
        const auto zero  = FloatLike(length, 0);
        const auto slope = [&](std::size_t i) {
            return zero + Contract({rows[0][i], rows[1][i], rows[2][i], rows[3][i]}, g);
        };
        return Vec({slope(0), slope(1), slope(2), zero + rows[3][3] * g[3]});
    });
    return {
        {v[0], v[1], v[2]},
        v[3]
    };
}

/**
 * @brief Write both axis-angle results to local node handles.
 * @param q Source quaternion.
 * @param axis Destination for the signed direction.
 * @param angle Destination for the angle in radians.
 * @throws std::logic_error For invalid operand types or scope.
 */
void QuatToAxisAngle(const Quaternion& q, Vector3& axis, Value& angle) {
    std::tie(axis, angle) = QuatToAxisAngle(q);
}

/**
 * @brief Interpolate by scaling the shortest relative rotation.
 * @param a First quaternion.
 * @param b Second quaternion.
 * @param t Fraction along the arc, allowing extrapolation.
 * @return Product of the first rotation and the scaled increment.
 * @throws std::logic_error For invalid operand types or scope.
 */
Quaternion QuatSlerp(const Quaternion& a, const Quaternion& b, Value t) {
    /*
     * Scale the actual relative angle even for nearby endpoints.
     * Normalizing an affine blend would change nonunit inputs and
     * replace the derivatives with a different near-identity rule.
     */
    const auto inc = QuatInverse(a) * b;
    Value      length;
    const auto [axis, angle] = Extract(inc, length);
    const auto step          = QuatFromAxisAngle(axis, angle * t);
    const auto result        = a * step;
    const auto [x, y, z, w]  = Components(a);
    const auto [u, v, r, s]  = Components(b);
    const auto input         = Vec({x, y, z, w, u, v, r, s, t});
    const auto output        = Group(Components(result));
    return Rotation(Detail::Recording::Current().WithPullback(input, output, [=](Value seed) {
        const auto g    = Components(Rotation(seed));
        const auto zero = FloatLike(t, 0), half = FloatLike(t, 0.5f);
        const auto angleHalf = angle * half;
        const auto dt        = Contract(Components(result * Quaternion{axis * angleHalf, zero}), g);
        /*
         * Columns of conjugate(a) * b with respect to each endpoint.
         * The direct term in d(a * step) is the same left product without
         * conjugation, so the first three columns have opposite signs.
         */
        const auto left = [](const Four& q, bool conjugate) {
            const auto [i, j, k, l] = q;
            const auto sign         = conjugate ? FloatLike(i, -1) : FloatLike(i, 1);
            const auto a = i * sign, b = j * sign, c = k * sign, d = l * sign;
            return Jacobian{
                {{d, NativeNegate(c), b, NativeNegate(a)},
                 {c, d, NativeNegate(a), NativeNegate(b)},
                 {NativeNegate(b), a, d, NativeNegate(c)},
                 q}
            };
        };
        const auto     da = left(Components(b), true), direct = left(Components(step), false);
        const Jacobian db{
            {{w, NativeNegate(z), y, x},
             {z, w, NativeNegate(x), y},
             {NativeNegate(y), x, w, z},
             {NativeNegate(x), NativeNegate(y), NativeNegate(z), w}}
        };
        const auto rows = AxisRows(Components(inc), length);
        /*
         * The native endpoint derivative starts with a double literal.
         * For float inputs only the angle term and final addition widen.
         * The axis derivative times sine still rounds in input precision.
         */
        const bool promote      = !Detail::IsBinary16(t) && !Detail::IsFloat64(t);
        const auto wide         = [=](Value value) { return promote ? Float64(value) : value; };
        const auto narrow       = [=](Value value) { return promote ? Float(value) : value; };
        const auto [cosine, sn] = Detail::AnglePair(angleHalf * t);
        const auto       cs     = wide(cosine);
        const auto       factor = wide(half) * wide(t), neg = NativeNegate(factor), sine = wide(sn);
        const std::array scaled{
            factor * wide(axis.x_), factor * wide(axis.y_), factor * wide(axis.z_)};
        /*
         * The first endpoint adds its direct product column. The
         * second endpoint only influences the relative rotation.
         */
        const auto slope = [&](const Four& column, const Four* extra) {
            const auto theta = wide(Contract(rows[3], column));
            const auto part  = [&](std::size_t i) {
                return narrow(scaled[i] * theta * cs + wide(Contract(rows[i], column) * sn));
            };
            const Quaternion delta{
                {part(0), part(1), part(2)},
                narrow(neg * theta * sine)
            };
            auto gradient = Components(a * delta);
            if (extra) {
                for (std::size_t j = 0; j < 4; ++j) {
                    gradient[j] = (*extra)[j] + gradient[j];
                }
            }
            return zero + Contract(gradient, g);
        };
        std::array<Value, 9> gradients;
        for (std::size_t i = 0; i < 4; ++i) {
            gradients[i]     = slope(da[i], &direct[i]);
            gradients[i + 4] = slope(db[i], nullptr);
        }
        gradients[8] = zero + dt;
        return Vec(gradients);
    }));
}

}  // namespace XOS::Parallix
