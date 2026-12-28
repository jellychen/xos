/**
 * @file vector.cc
 * @brief Expand vector mathematics without adding backend-specific opcodes.
 */

#include "vector.h"

#include "../ir/recording.h"
#include "float16-access.h"
#include "float64-access.h"
#include "index.h"
#include "linear.h"
#include "scalar.h"

#include <stdexcept>
#include <array>

namespace XOS::Parallix {

namespace {
/**
 * @brief Pick the first finite or infinite extremum, skipping NaNs.
 * @param v Source vector.
 * @param maximum Choose the largest component when true.
 * @return Unsigned component index, zero when all entries are NaNs.
 * @throws std::logic_error For invalid operands.
 */
Value ExtremeIndex(const Vector3& v, bool maximum) {
    const std::array components{v.x_, v.y_, v.z_};
    auto             best = v.x_, index = UInt(0);
    for (std::uint32_t i = 1; i < components.size(); ++i) {
        const auto x       = components[i];
        const auto better  = maximum ? best < x : x < best;
        const auto replace = Select(
            IsNan(x), UInt(0), Select(IsNan(best), UInt(1), Select(better, UInt(1), UInt(0))));
        best  = Select(UInt(0) < replace, x, best);
        index = Select(UInt(0) < replace, UInt(i), index);
    }
    return index;
}
}

/**
 * @brief Read three consecutive columns from a two-dimensional input.
 * @param array Read-only float matrix.
 * @param row Unsigned row index.
 * @param column First column, leaving room for two more indices.
 * @return Three scalar expressions, with zero for missing elements.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Vector3 LoadVector3(Value array, Value row, std::uint32_t column) {
    if (column > UINT32_MAX - 2) {
        throw std::invalid_argument("Vector column index overflow");
    }
    return {
        At(array, {row, UInt(column)}),
        At(array, {row, UInt(column + 1)}),
        At(array, {row, UInt(column + 2)})};
}

/**
 * @brief Group three matching f16, f32 or f64 scalars without imposing a storage layout.
 * @param x First scalar.
 * @param y Second scalar.
 * @param z Third scalar.
 * @return A checked vector of three handles.
 * @throws std::logic_error For invalid scalar handles.
 */
Vector3 MakeVector(Value x, Value y, Value z) {
    auto& context = Detail::Recording::Current();
    /*
     * A half or double is a typed object, not an f32 node index. Check
     * precision before consulting the executable scalar instruction stream.
     */
    const auto precision = [&](Value component) {
        if (Detail::IsFloat64(component)) {
            (void)Bits64(component);
            return 64;
        }
        if (Detail::IsBinary16(component)) {
            (void)Bits16(component);
            return 16;
        }
        if (!context.IsObject(component) && context.Resolve(component).type_ == "f32") {
            return 32;
        }
        throw std::logic_error("Vector components must be f16, f32 or f64");
    };
    const auto width = precision(x);
    if (precision(y) != width || precision(z) != width) {
        throw std::logic_error("Vector component precision mismatch");
    }
    return {x, y, z};
}

/**
 * @brief Add corresponding components.
 * @param left Left vector.
 * @param right Right vector.
 * @return Component sums.
 * @throws std::logic_error For invalid scalar handles.
 */
Vector3 operator+(const Vector3& left, const Vector3& right) {
    return {left.x_ + right.x_, left.y_ + right.y_, left.z_ + right.z_};
}

/**
 * @brief Subtract corresponding components.
 * @param left Left vector.
 * @param right Right vector.
 * @return Component differences.
 * @throws std::logic_error For invalid scalar handles.
 */
Vector3 operator-(const Vector3& left, const Vector3& right) {
    return {left.x_ - right.x_, left.y_ - right.y_, left.z_ - right.z_};
}

/**
 * @brief Scale each vector component.
 * @param vector Source vector.
 * @param scale Shared scalar factor.
 * @return Scaled vector.
 * @throws std::logic_error For invalid scalar handles.
 */
Vector3 operator*(const Vector3& vector, Value scale) {
    return {vector.x_ * scale, vector.y_ * scale, vector.z_ * scale};
}

/**
 * @brief Compute a three-component dot product.
 * @param left Left vector.
 * @param right Right vector.
 * @return Sum of componentwise products.
 * @throws std::logic_error For invalid scalar handles.
 */
Value Dot(const Vector3& left, const Vector3& right) {
    return left.x_ * right.x_ + left.y_ * right.y_ + left.z_ * right.z_;
}

/**
 * @brief Compute Euclidean length.
 * @param vector Source vector.
 * @return Nonnegative scalar length.
 * @throws std::logic_error For invalid scalar handles.
 */
Value Length(const Vector3& vector) {
    return Sqrt(Dot(vector, vector));
}

/**
 * @brief Compute the right-handed cross product.
 * @param left Left vector.
 * @param right Right vector.
 * @return Perpendicular vector or zero.
 * @throws std::logic_error For invalid scalar handles.
 */
Vector3 Cross(const Vector3& left, const Vector3& right) {
    return {
        left.y_ * right.z_ - left.z_ * right.y_,
        left.z_ * right.x_ - left.x_ * right.z_,
        left.x_ * right.y_ - left.y_ * right.x_};
}

/**
 * @brief Normalize a vector using a safe divisor for zero length.
 * @param vector Source vector.
 * @return Unit direction or zero.
 * @throws std::logic_error For invalid scalar handles.
 */
Vector3 Normalize(const Vector3& vector) {
    /*
     * Select is eager. Guard the denominator before computing its reciprocal.
     */
    const auto length      = Length(vector);
    const auto zero        = Constant(0);
    const auto valid       = zero < length;
    const auto denominator = Select(valid, length, Constant(1));

    /*
     * Select the constant branch at the origin so the derivative is zero.
     */
    return {
        Select(valid, vector.x_ / denominator, zero),
        Select(valid, vector.y_ / denominator, zero),
        Select(valid, vector.z_ / denominator, zero)};
}

/**
 * @brief Multiply corresponding vector components.
 * @param a Input vector.
 * @param b Second input vector.
 * @return Recorded vector.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 CwMul(const Vector3& a, const Vector3& b) {
    return {a.x_ * b.x_, a.y_ * b.y_, a.z_ * b.z_};
}

/**
 * @brief Divide corresponding vector components.
 * @param a Input vector.
 * @param b Second input vector.
 * @return Recorded vector.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 CwDiv(const Vector3& a, const Vector3& b) {
    return {a.x_ / b.x_, a.y_ / b.y_, a.z_ / b.z_};
}

/**
 * @brief Compute squared Euclidean length.
 * @param a Input vector.
 * @return Recorded scalar.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value LengthSquared(const Vector3& a) {
    return Dot(a, a);
}

/**
 * @brief Sum absolute components.
 * @param a Input vector.
 * @return Recorded scalar.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value NormL1(const Vector3& a) {
    return Abs(a.x_) + Abs(a.y_) + Abs(a.z_);
}

/**
 * @brief Use quadratic loss near zero and linear loss beyond the threshold.
 * @param a Input vector.
 * @param delta Positive smoothing threshold.
 * @return Recorded scalar.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value NormHuber(const Vector3& a, Value delta) {
    return NormHuber(Vec({a.x_, a.y_, a.z_}), delta);
}

/**
 * @brief Evaluate the smooth magnitude with Warp scaling.
 * @param a Input vector.
 * @param delta Positive smoothing threshold.
 * @return Recorded scalar.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value NormPseudoHuber(const Vector3& a, Value delta) {
    return NormPseudoHuber(Vec({a.x_, a.y_, a.z_}), delta);
}

/**
 * @brief Scale by the reciprocal smooth magnitude.
 * @param a Input vector.
 * @param delta Positive smoothing threshold.
 * @return Recorded vector.
 * @throws std::logic_error For invalid operand types or scope.
 */
Vector3 SmoothNormalize(const Vector3& a, Value delta) {
    /*
     * Share the vector division pullback so the adjoint of the scalar
     * divisor uses the same ordered dot product as the generic operation.
     */
    const auto result = SmoothNormalize(Vec({a.x_, a.y_, a.z_}), delta);
    return {result[0], result[1], result[2]};
}

/**
 * @brief Return the first minimum index, skipping NaNs.
 * @param v Input components.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
Value ArgMin(const Vector3& v) {
    return ExtremeIndex(v, false);
}

/**
 * @brief Return the first maximum index, skipping NaNs.
 * @param v Input components.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
Value ArgMax(const Vector3& v) {
    return ExtremeIndex(v, true);
}

}  // namespace XOS::Parallix
