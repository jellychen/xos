/**
 * @file mesh-point.cc
 * @brief Adapt point queries to the caller-owned output argument interface.
 */

#include "mesh-point.h"

#include "query.h"

namespace XOS::Parallix {
namespace {

/**
 * @brief Merge a complete query before publishing its output arguments.
 * @param result Snapshot of one traversal.
 * @param sign Optional signed classification, null for unsigned queries.
 * @param face Original unsigned primitive index.
 * @param u First vertex weight.
 * @param v Second vertex weight.
 * @return Boolean hit expression.
 * @throws std::logic_error For incompatible handles.
 */
Value Publish(const MeshPoint& result, Value* sign, Value& face, Value& u, Value& v) {
    /*
     * A miss preserves each caller-provided value and its gradient path.
     * Build all selections before changing any of the borrowed handles.
     */
    const auto id     = Select(result.hit_, result.face_, face);
    const auto first  = Select(result.hit_, result.u_, u);
    const auto second = Select(result.hit_, result.v_, v);
    if (sign) {
        *sign = Select(result.hit_, result.sign_, *sign);
    }
    face = id;
    u    = first;
    v    = second;
    return result.hit_;
}

}  // namespace

/**
 * @brief Find the closest point and classify an outward-oriented closed mesh by axis votes.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative exclusive upper distance.
 * @param sign Initialized signed classification, unchanged on a miss.
 * @param face Initialized unsigned face ID, unchanged on a miss.
 * @param u Initialized first weight, unchanged on a miss.
 * @param v Initialized second weight, unchanged on a miss.
 * @return True on a hit. Only hits update the output arguments.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value MeshQueryPoint(
    Value          table,
    const Vector3& point,
    Value          bound,
    Value&         sign,
    Value&         face,
    Value&         u,
    Value&         v) {
    return Publish(MeshQueryPoint(table, point, bound), &sign, face, u, v);
}

/**
 * @brief Find the nearest point strictly inside the distance bound.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative maximum distance.
 * @param face Initialized unsigned face ID, unchanged on a miss.
 * @param u Initialized first weight, unchanged on a miss.
 * @param v Initialized second weight, unchanged on a miss.
 * @return True on a hit. Only hits update the output arguments.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value MeshQueryPointNoSign(
    Value          table,
    const Vector3& point,
    Value          bound,
    Value&         face,
    Value&         u,
    Value&         v) {
    return Publish(MeshQueryPointNoSign(table, point, bound), nullptr, face, u, v);
}

/**
 * @brief Find the furthest point strictly outside the distance bound.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative minimum distance.
 * @param face Initialized unsigned face ID, unchanged on a miss.
 * @param u Initialized first weight, unchanged on a miss.
 * @param v Initialized second weight, unchanged on a miss.
 * @return True on a hit. Only hits update the output arguments.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value MeshQueryFurthestPointNoSign(
    Value          table,
    const Vector3& point,
    Value          bound,
    Value&         face,
    Value&         u,
    Value&         v) {
    return Publish(MeshQueryFurthestPointNoSign(table, point, bound), nullptr, face, u, v);
}

/**
 * @brief Classify the closest surface with angle-weighted incident normals.
 * @param table Packed mesh binding.
 * @param point Query position.
 * @param bound Exclusive distance limit.
 * @param sign Initialized signed classification, unchanged on a miss.
 * @param face Initialized unsigned face ID, unchanged on a miss.
 * @param u Initialized first weight, unchanged on a miss.
 * @param v Initialized second weight, unchanged on a miss.
 * @param epsilon Relative distance tolerance, defaulting to 0.001.
 * @param meanEdge Optional mean over all three edges of every triangle.
 * @return True on a hit. Only hits update the output arguments.
 * @throws std::logic_error For invalid graph expressions.
 */
Value MeshQueryPointSignNormal(
    Value                table,
    const Vector3&       point,
    Value                bound,
    Value&               sign,
    Value&               face,
    Value&               u,
    Value&               v,
    std::optional<Value> epsilon,
    std::optional<Value> meanEdge) {
    return Publish(
        MeshQueryPointSignNormal(table, point, bound, epsilon, meanEdge), &sign, face, u, v);
}

/**
 * @brief Classify a closed mesh with reproducible odd-intersection votes.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative exclusive upper distance.
 * @param sign Initialized signed classification, unchanged on a miss.
 * @param face Initialized unsigned face ID, unchanged on a miss.
 * @param u Initialized first weight, unchanged on a miss.
 * @param v Initialized second weight, unchanged on a miss.
 * @param samples Positive number of rays. Ties count as inside.
 * @param perturbation Nonnegative half-width of the random offset on each axis.
 * @return True on a hit. Only hits update the output arguments.
 * @throws std::logic_error For invalid operands or recording scope.
 * @throws std::invalid_argument For invalid ray sampling parameters.
 */
Value MeshQueryPointSignParity(
    Value          table,
    const Vector3& point,
    Value          bound,
    Value&         sign,
    Value&         face,
    Value&         u,
    Value&         v,
    std::uint32_t  samples,
    float          perturbation) {
    return Publish(
        MeshQueryPointSignParity(table, point, bound, samples, perturbation), &sign, face, u, v);
}

/**
 * @brief Classify a mesh using its signed, directly summed solid angles.
 * @param table Packed mesh binding.
 * @param point Query position.
 * @param bound Exclusive distance limit.
 * @param sign Initialized signed classification, unchanged on a miss.
 * @param face Initialized unsigned face ID, unchanged on a miss.
 * @param u Initialized first weight, unchanged on a miss.
 * @param v Initialized second weight, unchanged on a miss.
 * @param threshold Winding number above which the point is inside, defaulting to 0.5.
 * @return True on a hit. Only hits update the output arguments.
 * @throws std::logic_error For invalid graph expressions.
 */
Value MeshQueryPointSignWindingNumber(
    Value                table,
    const Vector3&       point,
    Value                bound,
    Value&               sign,
    Value&               face,
    Value&               u,
    Value&               v,
    std::optional<Value> threshold) {
    return Publish(
        MeshQueryPointSignWindingNumber(table, point, bound, threshold), &sign, face, u, v);
}

}  // namespace XOS::Parallix
