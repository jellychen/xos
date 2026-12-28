/**
 * @file transform.cc
 * @brief Group a translation and a unit rotation into a rigid transform.
 */

#include "transform.h"

#include "float16-access.h"

namespace XOS::Parallix {

/**
 * @brief Create the identity rigid transform.
 * @return Zero translation with unit rotation.
 * @throws std::logic_error For invalid operand types or scope.
 */
Transform TransformIdentity() {
    const auto rotation = QuatIdentity();
    return {rotation.xyz_, rotation};
}

/**
 * @brief Rotate and translate a point.
 * @param pose Rigid transform.
 * @param point Local position.
 * @return Position in the destination frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 TransformPoint(const Transform& pose, const Vector3& point) {
    return QuatRotate(pose.rotation_, point) + pose.translation_;
}

/**
 * @brief Apply rotation to a free direction.
 * @param pose Rigid transform.
 * @param direction Local direction.
 * @return Direction in the destination frame.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 TransformVector(const Transform& pose, const Vector3& direction) {
    return QuatRotate(pose.rotation_, direction);
}

/**
 * @brief Reverse a rigid transform.
 * @param pose Transform with a unit quaternion.
 * @return Inverse translation and rotation.
 * @throws std::logic_error For invalid operand types or scope.
 */
Transform TransformInverse(const Transform& pose) {
    const auto inverse = QuatInverse(pose.rotation_);
    return {QuatRotate(inverse, pose.translation_) * Detail::FloatLike(inverse.w_, -1), inverse};
}

/**
 * @brief Compose rigid transforms.
 * @param a Left transform.
 * @param b Right transform.
 * @return Composite applying b first.
 * @throws std::logic_error For invalid operand types or scope.
 */
Transform operator*(const Transform& a, const Transform& b) {
    return {TransformPoint(a, b.translation_), a.rotation_ * b.rotation_};
}

/**
 * @brief Compose scale, rotation and translation in that application order.
 * @param position Translation column.
 * @param rotation Unit rotation.
 * @param scale Per-axis scale.
 * @return Homogeneous matrix with a final row of zero, zero, zero, one.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix4
TransformCompose(const Vector3& position, const Quaternion& rotation, const Vector3& scale) {
    const auto r   = QuatToMatrix(rotation);
    const auto row = [&](const Vector3& v, Value p) {
        const auto t = CwMul(v, scale);
        return std::array{t.x_, t.y_, t.z_, p};
    };
    const auto zero = Detail::FloatLike(rotation.w_, 0);
    return {
        row(r.x_, position.x_),
        row(r.y_, position.y_),
        row(r.z_, position.z_),
        std::array{zero, zero, zero, Detail::FloatLike(rotation.w_, 1)}
    };
}

/**
 * @brief Convert a rigid transform to a homogeneous matrix.
 * @param pose Source rigid transform.
 * @return Homogeneous matrix in row order.
 * @throws std::logic_error For invalid operand types or scope.
 */
Matrix4 TransformToMatrix(const Transform& pose) {
    const auto one = Detail::FloatLike(pose.rotation_.w_, 1);
    return TransformCompose(pose.translation_, pose.rotation_, {one, one, one});
}

/**
 * @brief Read the rigid transform without removing scale.
 * @param m Row-major affine matrix.
 * @return Translation and normalized quaternion.
 * @throws std::logic_error For invalid operand types or scope.
 */
Transform TransformFromMatrix(const Matrix4& m) {
    const auto row = [&](std::size_t i) { return Vector3{m[i][0], m[i][1], m[i][2]}; };
    return {
        {m[0][3], m[1][3], m[2][3]},
        QuatFromMatrix({ row(0),  row(1),  row(2)}
        )
    };
}

/**
 * @brief Separate translation, rotation and unsigned scale using column norms.
 * @param m Row-major affine matrix.
 * @return Translation, unit rotation and scale in Warp order.
 * @throws std::logic_error For invalid operand types or scope.
 */
AffineParts TransformDecompose(const Matrix4& m) {
    /*
     * Keep zero columns unchanged. Warp recovers nonnegative lengths
     * even for reflected or sheared bases.
     */
    const auto    column = [&](std::size_t i) { return Vector3{m[0][i], m[1][i], m[2][i]}; };
    const auto    x = column(0), y = column(1), z = column(2);
    const Vector3 scale{Length(x), Length(y), Length(z)};
    const auto    unit = [](const Vector3& v, Value size) {
        /*
         * Each division contributes directly to the scale cotangent,
         * starting from the user-supplied weight of that output.
         */
        const auto zero = Detail::FloatLike(size, 0), one = Detail::FloatLike(size, 1);
        const auto valid  = zero < size;
        const auto divide = [&](Value x) { return x / Select(valid, size, one); };
        return Vector3{divide(v.x_), divide(v.y_), divide(v.z_)};
    };
    const auto basis = MatrixFromColumns(unit(x, scale.x_), unit(y, scale.y_), unit(z, scale.z_));
    return {
        Vector3{m[0][3], m[1][3], m[2][3]},
        QuatFromMatrix(basis), scale
    };
}

/**
 * @brief Replace the rotation in an immutable graph value.
 * @param pose Source rigid transform.
 * @param rotation New orientation.
 * @return Updated transform retaining its translation.
 * @throws std::logic_error For invalid operand types or scope.
 */
Transform TransformSetRotation(const Transform& pose, const Quaternion& rotation) {
    return {pose.translation_, rotation};
}

/**
 * @brief Replace the translation in an immutable graph value.
 * @param pose Source rigid transform.
 * @param translation New offset.
 * @return Updated transform retaining its orientation.
 * @throws std::logic_error For invalid operand types or scope.
 */
Transform TransformSetTranslation(const Transform& pose, const Vector3& translation) {
    return {translation, pose.rotation_};
}

}  // namespace XOS::Parallix
