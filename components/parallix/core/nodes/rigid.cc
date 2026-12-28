/**
 * @file rigid.cc
 * @brief Record quaternion and rigid transform nodes as typed scalar aggregates.
 */

#include "rigid-access.h"

#include "float16-access.h"
#include "float64-access.h"
#include "integer-access.h"
#include "linear.h"
#include "../ir/recording.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace XOS::Parallix {
namespace {

/**
 * @brief Check the rank and kind before treating coordinates as a direction.
 * @param value Three-component vector.
 * @return Typed direction with the original scalar handles.
 * @throws std::invalid_argument For any other shape.
 */
Vector3 Direction(Value value) {
    const auto v = Detail::ReadLinear(value);
    if (v->kind_ != Detail::LinearKind::PLAIN || v->columns_ || v->rows_ != 3) {
        throw std::invalid_argument("Expected a three-component vector");
    }
    return {value[0], value[1], value[2]};
}

/**
 * @brief Convert a direction to the usual graph vector representation.
 * @param v Typed direction.
 * @return Vector with the original coordinates.
 * @throws std::logic_error For invalid operands.
 */
Value ComponentsOf(const Vector3& v) {
    return Vec({v.x_, v.y_, v.z_});
}

/**
 * @brief Apply a homogeneous transform with explicit position or direction weight.
 * @param matrix Four-by-four matrix, in row-major order.
 * @param vector Three source coordinates of matching precision.
 * @param point Include the translation column when true.
 * @return First three components of the homogeneous product.
 * @throws std::invalid_argument For mismatched operands.
 */
Value Homogeneous(Value matrix, Value vector, bool point) {
    const auto m = Detail::ReadLinear(matrix);
    if (m->rows_ != 4 || m->columns_ != 4) {
        throw std::invalid_argument("Expected a 4x4 transformation matrix");
    }
    const auto [x, y, z] = Direction(vector);
    const auto weight    = Detail::FloatLike(x, point ? 1 : 0);
    const auto result    = matrix * Vec({x, y, z, weight});
    return Vec({result[0], result[1], result[2]});
}

/**
 * @brief Preserve the adjoint of the original Warp local across a field write.
 * @param pose Original local state.
 * @param field Replacement translation or rotation.
 * @param rotation True if the field is a quaternion.
 * @return Updated immutable value with the local write's reverse rule.
 * @throws std::logic_error For invalid operands, precision or scope.
 */
Value WriteField(Value pose, Value field, bool rotation) {
    const auto source  = Detail::ReadPose(pose);
    const auto updated = rotation ? TransformSetRotation(source, Detail::ReadQuat(field))
                                  : TransformSetTranslation(source, Direction(field));
    auto       output  = Detail::PackPose(updated);

    /*
     * Unchanged coordinates alias their inputs. Give the outputs distinct
     * graph identities before registering a joint adjoint. The recorder
     * already copies each packed half and double component for this purpose.
     */
    if (!Detail::IsBinary16(output[0]) && !Detail::IsFloat64(output[0])) {
        const auto keep = UInt(0) < UInt(1);
        output          = Select(keep, output, output);
    }
    return Detail::Recording::Current().WithPullbacks(
        std::array{pose, field}, output, [=](Value seed) {
            const auto value = Detail::ReadPose(seed);
            const auto part =
                rotation ? Detail::PackQuat(value.rotation_) : ComponentsOf(value.translation_);
            return std::vector<Value>{seed, part};
        });
}

}  // namespace

/**
 * @brief Extract a rotation from a typed square matrix.
 * @param matrix Row-major 3x3 rotation or 4x4 affine matrix.
 * @return Normalized quaternion in the matrix precision.
 * @throws std::logic_error For invalid matrix dimensions, types or scope.
 */
Value MatrixToQuat(Value matrix) {
    const auto data = Detail::ReadLinear(matrix);
    const auto size = data->rows_;
    if ((size != 3 && size != 4) || data->columns_ != size) {
        throw std::invalid_argument("Expected a 3x3 or 4x4 rotation matrix");
    }
    /*
     * Ignore the entire homogeneous border in both directions.
     */
    const auto row = [&](std::size_t i) {
        const auto* v = data->elements_.data() + i * size;
        return Vector3{v[0], v[1], v[2]};
    };
    return Detail::PackQuat(QuatFromMatrix({row(0), row(1), row(2)}));
}

/**
 * @brief Build a quaternion from its xyzw coordinates without normalization.
 * @param x First imaginary coordinate.
 * @param y Second imaginary coordinate.
 * @param z Third imaginary coordinate.
 * @param w Real coordinate.
 * @return Quaternion supporting Hamilton products, rotations and gradients.
 * @throws std::logic_error For mixed precisions or operands other than f16, f32 or f64.
 */
Value Quat(Value x, Value y, Value z, Value w) {
    return Detail::PackLinear(4, 0, {x, y, z, w}, Detail::LinearKind::QUATERNION);
}

/**
 * @brief Build a quaternion from a three-vector and its real coordinate.
 * @param imaginary Three imaginary coordinates.
 * @param real Real coordinate.
 * @return Quaternion in xyzw order.
 * @throws std::logic_error For invalid operands or scope.
 */
Value Quat(Value imaginary, Value real) {
    return Detail::PackQuat({Direction(imaginary), real});
}

/**
 * @brief Combine a translation with a rotation.
 * @param translation Three-component position.
 * @param rotation Quaternion in xyzw order.
 * @return Transform supporting composition, inversion and gradients.
 * @throws std::logic_error For invalid operands or scope.
 */
Value Pose(Value translation, Value rotation) {
    return Detail::PackPose({Direction(translation), Detail::ReadQuat(rotation)});
}

/**
 * @brief Apply a quaternion to a three-vector.
 * @param rotation Quaternion in xyzw order.
 * @param point Three-component vector.
 * @return Rotated vector.
 * @throws std::logic_error For invalid operands or scope.
 */
Value Rotate(Value rotation, Value point) {
    return ComponentsOf(QuatRotate(Detail::ReadQuat(rotation), Direction(point)));
}

/**
 * @brief Apply a rigid transform or homogeneous matrix to a point without perspective division.
 * @param pose Transform created with Pose or a four-by-four matrix.
 * @param point Three-component vector.
 * @return Rotated and translated point.
 * @throws std::logic_error For invalid operands or scope.
 */
Value TransformPoint(Value pose, Value point) {
    if (Detail::ReadLinear(pose)->columns_) {
        return Homogeneous(pose, point, true);
    }
    return ComponentsOf(TransformPoint(Detail::ReadPose(pose), Direction(point)));
}

/**
 * @brief Apply only the linear part of a transform to a direction.
 * @param pose Rigid transform or a four-by-four matrix.
 * @param direction Three-vector of the same floating precision.
 * @return Transformed direction without translation.
 * @throws std::logic_error For unsupported shapes or incompatible operands.
 */
Value TransformVector(Value pose, Value direction) {
    if (Detail::ReadLinear(pose)->columns_) {
        return Homogeneous(pose, direction, false);
    }
    return ComponentsOf(TransformVector(Detail::ReadPose(pose), Direction(direction)));
}

/**
 * @brief Record a Warp local translation write, keeping the source adjoint.
 * @param pose Original transform.
 * @param translation Replacement three-vector of the same precision.
 * @return Updated transform. Assign it back to the local handle to keep the write.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value TransformSetTranslation(Value pose, Value translation) {
    return WriteField(pose, translation, false);
}

/**
 * @brief Record a Warp local rotation write, keeping the source adjoint.
 * @param pose Original transform.
 * @param rotation Replacement quaternion of the same precision.
 * @return Updated transform with the supplied quaternion, without normalization.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value TransformSetRotation(Value pose, Value rotation) {
    return WriteField(pose, rotation, true);
}

namespace Detail {

/**
 * @brief Check for an aggregate with rigid-body arithmetic.
 * @param value Candidate graph value.
 * @return True for a quaternion or transform.
 * @throws std::logic_error Outside an active recording.
 */
bool IsRigid(Value value) {
    return IsLinear(value) && ReadLinear(value)->kind_ != LinearKind::PLAIN;
}

/**
 * @brief Unpack a checked quaternion handle.
 * @param value Quaternion handle.
 * @return Four typed coordinates in xyzw order.
 * @throws std::logic_error For another type or recording.
 */
Quaternion ReadQuat(Value value) {
    const auto data = ReadLinear(value);
    if (data->kind_ != LinearKind::QUATERNION) {
        throw std::invalid_argument("Expected a quaternion");
    }
    const auto& v = data->elements_;
    return {
        {v[0], v[1], v[2]},
        v[3]
    };
}

/**
 * @brief Unpack a checked transform handle.
 * @param value Transform handle.
 * @return Typed translation and rotation.
 * @throws std::logic_error For another type or recording.
 */
Transform ReadPose(Value value) {
    const auto data = ReadLinear(value);
    if (data->kind_ != LinearKind::TRANSFORM) {
        throw std::invalid_argument("Expected a rigid transform");
    }
    const auto& v = data->elements_;
    return {
        {v[0], v[1], v[2]},
        {{v[3], v[4], v[5]}, v[6]}
    };
}

/**
 * @brief Preserve quaternion arithmetic when packing a result.
 * @param q Typed rotation.
 * @return Scoped quaternion.
 * @throws std::logic_error For invalid coordinates.
 */
Value PackQuat(const Quaternion& q) {
    return Quat(q.xyz_.x_, q.xyz_.y_, q.xyz_.z_, q.w_);
}

/**
 * @brief Preserve transform arithmetic when packing a result.
 * @param pose Typed transform.
 * @return Scoped transform with seven components.
 * @throws std::logic_error For invalid coordinates.
 */
Value PackPose(const Transform& pose) {
    const auto [p, q] = pose;
    return PackLinear(
        7, 0, {p.x_, p.y_, p.z_, q.xyz_.x_, q.xyz_.y_, q.xyz_.z_, q.w_}, LinearKind::TRANSFORM);
}

/**
 * @brief Compute a quaternion norm with a zero derivative at the origin.
 * @param value Quaternion handle.
 * @return Euclidean length.
 * @throws std::logic_error For invalid coordinates or recording.
 */
Value QuatLength(Value value) {
    /*
     * Half lengths accumulate in float. The reciprocal in the derivative
     * uses the rounded length and can exceed the half range on tiny inputs.
     */
    const bool half   = IsBinary16(value[0]);
    const auto widen  = [half](Value x) { return half ? Float(x) : x; };
    const auto q      = Quat(widen(value[0]), widen(value[1]), widen(value[2]), widen(value[3]));
    const auto norm   = Sqrt(Dot(q, q));
    const auto result = half ? Float16(norm) : norm;
    return Recording::Current().WithPullback(value, result, [=](Value seed) {
        const auto zero = FloatLike(norm, 0), one = FloatLike(norm, 1);
        const auto length = widen(result), g = widen(seed);
        const auto valid = zero < length, inv = one / Select(valid, length, one);
        const auto slope = [&](Value x) {
            const auto dx = Select(valid, x * inv * g, zero);
            return half ? Float16(dx) : dx;
        };
        return Quat(slope(q[0]), slope(q[1]), slope(q[2]), slope(q[3]));
    });
}

namespace {

/**
 * @brief Contract the translation and rotation groups independently.
 * @param a Source aggregate.
 * @param b Matching cotangent.
 * @return Scalar pairing in Warp accumulation order.
 * @throws std::logic_error For mismatched kinds.
 */
Value Pairing(Value a, Value b) {
    if (ReadLinear(a)->kind_ == LinearKind::QUATERNION) {
        return Dot(a, b);
    }
    const auto x = ReadPose(a), y = ReadPose(b);
    return Dot(x.translation_, y.translation_) + Dot(x.rotation_, y.rotation_);
}

/**
 * @brief Record both scalar operand orders and their joint derivative.
 * @param op Multiply or divide opcode.
 * @param shape Quaternion or transform.
 * @param scalar Scalar factor.
 * @param left True when the aggregate is the left operand.
 * @return Scaled result of the same algebraic kind.
 * @throws std::logic_error For unsupported scalar types or operations.
 */
Value Scale(Op op, Value shape, Value scalar, bool left) {
    const auto data  = ReadLinear(shape);
    const auto model = data->elements_.front();
    if (IsBinary16(model)) {
        CheckFloat16(model, scalar);
    } else if (IsFloat64(model)) {
        (void)Bits64(scalar);
    } else if (Recording::Current().Resolve(scalar).type_ != "f32") {
        throw std::invalid_argument("Rigid scaling needs a matching scalar");
    }
    if (op != Op::MUL && (op != Op::DIV || data->kind_ != LinearKind::QUATERNION)) {
        throw std::invalid_argument("Invalid rigid scale");
    }
    auto elements = data->elements_;
    for (auto& x : elements) {
        x = op == Op::MUL ? x * scalar : (left ? x / scalar : scalar / x);
    }
    const auto output = PackLinear(data->rows_, 0, std::move(elements), data->kind_);
    return Recording::Current().WithPullbacks(
        std::array{shape, Vec({scalar})}, output, [=](Value seed) {
            auto g  = Components(seed);
            auto ds = FloatLike(scalar, 0);
            if (op == Op::DIV && !left) {
                for (std::size_t i = 0; i < g.size(); ++i) {
                    const auto inv = FloatLike(scalar, 1) / data->elements_[i];
                    ds             = ds + g[i] * inv;
                    g[i]           = Detail::NativeNegate(scalar * g[i] * inv * inv);
                }
            } else {
                ds = Pairing(shape, seed);
                if (op == Op::DIV) {
                    ds = Detail::NativeNegate(ds) / (scalar * scalar);
                }
                for (auto& x : g) {
                    x = op == Op::MUL ? x * scalar : x / scalar;
                }
            }
            return std::vector<Value>{
                PackLinear(data->rows_, 0, std::move(g), data->kind_), Vec({ds})};
        });
}

}  // namespace

/**
 * @brief Resolve overloaded rigid products and scalar factors.
 * @param op Binary multiplication or division.
 * @param args Operands in source order.
 * @return Typed product or quotient.
 * @throws std::logic_error For unsupported operand pairs.
 */
Value RigidOp(Op op, std::span<const Value> args) {
    const auto a = args[0], b = args[1];
    if (!IsLinear(a) || !IsLinear(b)) {
        return IsRigid(a) ? Scale(op, a, b, true) : Scale(op, b, a, false);
    }
    if (op != Op::MUL) {
        throw std::invalid_argument("Division of rigid values is undefined");
    }
    if (ReadLinear(a)->kind_ == LinearKind::QUATERNION) {
        return PackQuat(ReadQuat(a) * ReadQuat(b));
    }
    return PackPose(ReadPose(a) * ReadPose(b));
}

/**
 * @brief Resolve Warp constructors and named rigid operations before flat adapters.
 * @param name Warp operation name.
 * @param args Operands in source order.
 * @return Typed result or no match for the next overload resolver.
 * @throws std::logic_error For invalid coordinates, shapes or scope.
 */
std::optional<Value> TryRigid(std::string_view name, std::span<const Value> args) {
    if (name == "quaternion") {
        if (args.empty()) {
            const auto zero = Constant(0);
            return Quat(zero, zero, zero, zero);
        }
        if (args.size() == 1) {
            return PackQuat(ReadQuat(args[0]));
        }
        if (args.size() == 2) {
            return Quat(args[0], args[1]);
        }
        if (args.size() == 4) {
            return Quat(args[0], args[1], args[2], args[3]);
        }
    }
    if (name == "transformation") {
        if (args.empty()) {
            return PackLinear(7, 0, std::vector<Value>(7, Constant(0)), LinearKind::TRANSFORM);
        }
        if (args.size() == 1) {
            const auto value = args.front();
            if (!IsLinear(value)) {
                return PackLinear(7, 0, std::vector<Value>(7, value), LinearKind::TRANSFORM);
            }
            if (ReadLinear(value)->kind_ == LinearKind::TRANSFORM) {
                return PackPose(ReadPose(value));
            }
            const auto p    = Direction(value);
            const auto zero = FloatLike(p.x_, 0), one = FloatLike(p.x_, 1);
            return PackPose({
                p, {{zero, zero, zero}, one}
            });
        }
        if (args.size() == 2) {
            return Pose(args[0], args[1]);
        }
        if (args.size() == 7) {
            return PackLinear(7, 0, {args.begin(), args.end()}, LinearKind::TRANSFORM);
        }
    }
    if (args.empty()) {
        if (name == "quat_identity") {
            return PackQuat(QuatIdentity());
        }
        if (name == "transform_identity") {
            return PackPose(TransformIdentity());
        }
        return std::nullopt;
    }
    const auto a = args.front();
    if (name == "quat_rpy" && args.size() == 3) {
        return PackQuat(QuatRpy(a, args[1], args[2]));
    }
    if (!IsLinear(a)) {
        return std::nullopt;
    }
    /*
     * The Euler and swing-twist functions in Warp's math module take
     * float32 only. A four-vector is not a quaternion, even if it has
     * the same width. Axis indices retain their signed integer inputs.
     */
    const auto single = [](Value shape) {
        const auto first = ReadLinear(shape)->elements_.front();
        if (IsFloat16(first) || IsFloat64(first) || IsInteger(first)) {
            throw std::invalid_argument("Expected float32 rotation coordinates");
        }
    };
    if ((name == "quat_from_euler" || name == "quat_to_euler") && args.size() == 4) {
        single(a);
        const auto axis = [](Value value) {
            if (IsInteger(value)) {
                if (IntegerTypeOf(value) != IntegerType::I32) {
                    throw std::invalid_argument("Expected a signed 32-bit axis index");
                }
                return LowWord(value);
            }
            if (Recording::Current().Resolve(value).type_ != "u32") {
                throw std::invalid_argument("Expected an integer axis index");
            }
            return value;
        };
        const auto i = axis(args[1]), j = axis(args[2]), k = axis(args[3]);
        if (name == "quat_from_euler") {
            return PackQuat(QuatFromEuler(Direction(a), i, j, k));
        }
        return ComponentsOf(QuatToEuler(ReadQuat(a), i, j, k));
    }
    if (name == "quat_to_rpy" && args.size() == 1) {
        single(a);
        return ComponentsOf(QuatToRpy(ReadQuat(a)));
    }
    if ((name == "quat_twist" || name == "quat_twist_angle" || name == "quat_twist_angle_signed") &&
        args.size() == 2) {
        single(a);
        single(args[1]);
        const auto axis = Direction(a);
        const auto q    = ReadQuat(args[1]);
        if (name == "quat_twist") {
            return PackQuat(QuatTwist(axis, q));
        }
        return name == "quat_twist_angle" ? QuatTwistAngle(axis, q) : QuatTwistAngleSigned(axis, q);
    }
    if (name == "transform_decompose" && args.size() == 1) {
        const auto data = ReadLinear(a);
        if (data->rows_ != 4 || data->columns_ != 4 || IsInteger(data->elements_.front())) {
            throw std::invalid_argument("Expected a floating 4x4 matrix for decomposition");
        }
        Matrix4 matrix;
        for (std::size_t row = 0; row < 4; ++row) {
            std::copy_n(data->elements_.begin() + row * 4, 4, matrix[row].begin());
        }
        const auto [p, q, s] = TransformDecompose(matrix);
        return Vec({p.x_, p.y_, p.z_, q.xyz_.x_, q.xyz_.y_, q.xyz_.z_, q.w_, s.x_, s.y_, s.z_});
    }
    if (name == "quat_slerp" && args.size() == 3) {
        return PackQuat(QuatSlerp(ReadQuat(a), ReadQuat(args[1]), args[2]));
    }
    if (name == "quat_to_axis_angle" && args.size() == 1) {
        const auto [axis, angle] = QuatToAxisAngle(ReadQuat(a));
        return Vec({axis.x_, axis.y_, axis.z_, angle});
    }
    /*
     * Preserve the 4x4 result shape for matrix consumers. Vector and
     * quaternion constructors verify the component precisions separately.
     */
    const auto affine = [](const Matrix4& matrix) {
        std::array<Value, 16> values;
        for (std::size_t i = 0; i < matrix.size(); ++i) {
            std::copy(matrix[i].begin(), matrix[i].end(), values.begin() + i * 4);
        }
        return Mat(4, 4, values);
    };
    /*
     * Warp still lists the original three-argument matrix constructor.
     * Its compiler rejects this signature and directs callers to the
     * named composition operation. Keep scalar matrix literals unchanged.
     */
    if (name == "matrix" && args.size() == 3 && IsLinear(args[1]) && IsLinear(args[2])) {
        (void)Direction(a);
        (void)ReadQuat(args[1]);
        (void)Direction(args[2]);
        throw std::invalid_argument(
            "The matrix(position, rotation, scale) constructor has been removed in favor of "
            "`wp.transform_compose()`.");
    }
    if (name == "transform_compose" && args.size() == 3) {
        return affine(TransformCompose(Direction(a), ReadQuat(args[1]), Direction(args[2])));
    }
    if (args.size() == 1) {
        if (name == "quat_from_matrix") {
            return MatrixToQuat(a);
        }
        if (name == "transform_from_matrix") {
            const auto data = ReadLinear(a);
            if (data->rows_ != 4 || data->columns_ != 4) {
                throw std::invalid_argument("Expected a 4x4 transformation matrix");
            }
            const auto& v = data->elements_;
            return Pose(Vec({v[3], v[7], v[11]}), MatrixToQuat(a));
        }
        if (name == "transform_to_matrix") {
            return affine(TransformToMatrix(ReadPose(a)));
        }
        if (name == "quat_inverse") {
            return PackQuat(QuatInverse(ReadQuat(a)));
        }
        if (name == "quat_to_matrix") {
            const auto [x, y, z] = QuatToMatrix(ReadQuat(a));
            return Mat({
                {x.x_, x.y_, x.z_},
                {y.x_, y.y_, y.z_},
                {z.x_, z.y_, z.z_}
            });
        }
        if (name == "transform_inverse") {
            return PackPose(TransformInverse(ReadPose(a)));
        }
        if (name == "transform_get_rotation") {
            return PackQuat(ReadPose(a).rotation_);
        }
        if (name == "transform_get_translation") {
            return ComponentsOf(ReadPose(a).translation_);
        }
    }
    if (args.size() == 2) {
        const auto b = args[1];
        if (name == "quat_rotate") {
            return Rotate(a, b);
        }
        if (name == "quat_rotate_inv") {
            return ComponentsOf(QuatRotateInv(ReadQuat(a), Direction(b)));
        }
        if (name == "quat_from_axis_angle") {
            return PackQuat(QuatFromAxisAngle(Direction(a), b));
        }
        if (name == "transform_multiply") {
            return PackPose(ReadPose(a) * ReadPose(b));
        }
        if (name == "transform_point") {
            return TransformPoint(a, b);
        }
        if (name == "transform_vector") {
            return TransformVector(a, b);
        }
        if (name == "transform_set_translation") {
            return TransformSetTranslation(a, b);
        }
        if (name == "transform_set_rotation") {
            return TransformSetRotation(a, b);
        }
    }
    return std::nullopt;
}

}  // namespace Detail
}  // namespace XOS::Parallix
