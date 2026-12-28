/**
 * @file spatial-linear.cc
 * @brief Build angular-first twists and wrenches from shaped graph values.
 */

#include "linear.h"

#include "float16-access.h"
#include "integer-access.h"
#include "linear-access.h"
#include "rigid-access.h"

#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Validate the dimensions and precision of a spatial operand.
 * @param value Vector or matrix in the current graph.
 * @param rows Expected vector length or matrix height.
 * @param columns Matrix width, zero for a vector.
 * @return Floating components with checked dimensions.
 * @throws std::logic_error For a non-floating, mismatched or expired operand.
 */
Detail::LinearRef SpatialData(Value value, std::size_t rows, std::size_t columns = 0) {
    const auto data = Detail::ReadLinear(value);
    if (data->kind_ != Detail::LinearKind::PLAIN || data->rows_ != rows ||
        data->columns_ != columns || Detail::IsInteger(data->elements_.front())) {
        throw std::invalid_argument("Expected a floating spatial operand of the specified shape");
    }
    return data;
}

/**
 * @brief Apply a rigid frame change in motion or force coordinates.
 * @param pose Single-precision rigid transform.
 * @param value Source twist or wrench.
 * @param dual True to translate torque using the rotated force.
 * @return Spatial vector in the destination frame.
 * @throws std::logic_error For invalid operands or a precision mismatch.
 */
Value ChangeFrame(Value pose, Value value, bool dual) {
    const auto transform = Detail::ReadPose(pose);
    const auto rotation  = Detail::PackQuat(transform.rotation_);
    const auto p         = transform.translation_;
    const auto offset    = Vec({p.x_, p.y_, p.z_});
    const auto top = SpatialTop(value), bottom = SpatialBottom(value);
    const auto primary   = Rotate(rotation, dual ? bottom : top);
    const auto secondary = Rotate(rotation, dual ? top : bottom) + Cross(offset, primary);
    return dual ? Spatial(secondary, primary) : Spatial(primary, secondary);
}

}  // namespace

/**
 * @brief Concatenate angular and linear coordinates without changing precision.
 * @param top Three angular velocity or torque components.
 * @param bottom Three linear velocity or force components.
 * @return Six-vector with the angular part first.
 * @throws std::logic_error For invalid, non-floating or mixed operands.
 */
Value Spatial(Value top, Value bottom) {
    const auto  a = SpatialData(top, 3), b = SpatialData(bottom, 3);
    const auto& u = a->elements_;
    const auto& v = b->elements_;
    return Vec({u[0], u[1], u[2], v[0], v[1], v[2]});
}

/**
 * @brief Extract the angular or torque coordinates.
 * @param value Floating six-vector.
 * @return First three components.
 * @throws std::logic_error For an invalid six-vector or scope.
 */
Value SpatialTop(Value value) {
    const auto data = SpatialData(value, 6);
    return Vec(std::span(data->elements_).first(3));
}

/**
 * @brief Extract the linear or force coordinates.
 * @param value Floating six-vector.
 * @return Last three components.
 * @throws std::logic_error For an invalid six-vector or scope.
 */
Value SpatialBottom(Value value) {
    const auto data = SpatialData(value, 6);
    return Vec(std::span(data->elements_).last(3));
}

/**
 * @brief Pair two floating six-vectors in component order.
 * @param a First spatial vector.
 * @param b Second spatial vector.
 * @return Scalar inner product.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
Value SpatialDot(Value a, Value b) {
    (void)SpatialData(a, 6);
    (void)SpatialData(b, 6);
    return Dot(a, b);
}

/**
 * @brief Form the Lie bracket of two twists.
 * @param a First twist.
 * @param b Second twist.
 * @return Angular and linear cross terms.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
Value SpatialCross(Value a, Value b) {
    const auto wa = SpatialTop(a), va = SpatialBottom(a);
    const auto wb = SpatialTop(b), vb = SpatialBottom(b);
    return Spatial(Cross(wa, wb), Cross(va, wb) + Cross(wa, vb));
}

/**
 * @brief Compute the dual cross product of a twist with a wrench.
 * @param a Twist.
 * @param b Wrench.
 * @return Torque and force components.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
Value SpatialCrossDual(Value a, Value b) {
    const auto wa = SpatialTop(a), va = SpatialBottom(a);
    const auto wb = SpatialTop(b), vb = SpatialBottom(b);
    return Spatial(Cross(wa, wb) + Cross(va, vb), Cross(wa, vb));
}

/**
 * @brief Evaluate point velocity from a rigid motion.
 * @param twist Angular and linear velocity.
 * @param offset Displacement from the reference origin.
 * @return Velocity at the offset.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
Value VelocityAtPoint(Value twist, Value offset) {
    return SpatialBottom(twist) + Cross(SpatialTop(twist), offset);
}

/**
 * @brief Change the frame of a twist.
 * @param pose Transform from source to destination.
 * @param twist Angular and linear velocity.
 * @return Rotated and translated twist.
 * @throws std::logic_error For invalid single-precision operands.
 */
Value TransformTwist(Value pose, Value twist) {
    return ChangeFrame(pose, twist, false);
}

/**
 * @brief Change the frame of a wrench.
 * @param pose Transform from source to destination.
 * @param wrench Torque and force.
 * @return Rotated and translated wrench.
 * @throws std::logic_error For invalid single-precision operands.
 */
Value TransformWrench(Value pose, Value wrench) {
    return ChangeFrame(pose, wrench, true);
}

/**
 * @brief Place two three-by-three matrices into a six-by-six adjoint.
 * @param rotation Block shared by both diagonal positions.
 * @param coupling Lower-left block.
 * @return Matrix mapping twists between frames.
 * @throws std::logic_error For invalid inputs or a precision mismatch.
 */
Value SpatialAdjoint(Value rotation, Value coupling) {
    const auto         r = SpatialData(rotation, 3, 3), s = SpatialData(coupling, 3, 3);
    const auto         zero = Detail::FloatLike(r->elements_.front(), 0);
    std::vector<Value> values(36, zero);

    /*
     * Reuse each rotation component in both diagonal blocks so the
     * reverse pass sums both cotangents into the same scalar identity.
     */
    for (std::size_t i = 0; i < 9; ++i) {
        const auto index   = (i / 3) * 6 + i % 3;
        values[index]      = r->elements_[i];
        values[index + 18] = s->elements_[i];
        values[index + 21] = r->elements_[i];
    }
    return Mat(6, 6, values);
}

namespace Detail {

/**
 * @brief Resolve spatial constructors and aggregates before flat adapter expansion.
 * @param name Unqualified Warp function name.
 * @param args Graph operands in source order.
 * @return Shaped result for a matching overload, otherwise no value.
 * @throws std::logic_error For a mismatched shape, type or recording.
 */
std::optional<Value> TrySpatial(std::string_view name, std::span<const Value> args) {
    if (name == "spatial_vector") {
        if (args.empty()) {
            return Vec(6, Constant(0));
        }
        if (args.size() == 2) {
            return Spatial(args[0], args[1]);
        }
        if (args.size() == 6 && !IsInteger(args[0])) {
            return Vec(args);
        }
        throw std::invalid_argument("Expected two floating three-vectors or six scalars");
    }
    if (args.empty() || !IsLinear(args.front())) {
        return std::nullopt;
    }
    const auto a = args.front();
    if (args.size() == 1) {
        if (name == "spatial_top") {
            return SpatialTop(a);
        }
        if (name == "spatial_bottom") {
            return SpatialBottom(a);
        }
    }
    if (args.size() == 2) {
        const auto b = args[1];
        if (name == "spatial_dot") {
            return SpatialDot(a, b);
        }
        if (name == "spatial_cross") {
            return SpatialCross(a, b);
        }
        if (name == "spatial_cross_dual") {
            return SpatialCrossDual(a, b);
        }
        if (name == "spatial_adjoint") {
            return SpatialAdjoint(a, b);
        }
        if (name == "transform_twist") {
            return TransformTwist(a, b);
        }
        if (name == "transform_wrench") {
            return TransformWrench(a, b);
        }
        if (name == "velocity_at_point") {
            return VelocityAtPoint(a, b);
        }
    }
    return std::nullopt;
}

}  // namespace Detail
}  // namespace XOS::Parallix
