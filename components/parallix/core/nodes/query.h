/**
 * @file query.h
 * @brief Record stackless spatial queries using ordinary portable graph operations.
 */

#ifndef PARALLIX_CORE_NODES_QUERY_H
#define PARALLIX_CORE_NODES_QUERY_H

#include "bvh-query.h"
#include "index.h"
#include "mesh-view.h"
#include "mesh-point.h"
#include "tile-query.h"
#include "vector.h"

#include <functional>
#include <optional>

namespace XOS::Parallix {

/**
 * @brief Expose a snapshot of the nearest two-sided triangle intersection.
 */
struct RayHit {
    /**
     * @brief Whether a triangle was found.
     */
    Value hit_;

    /**
     * @brief Zero-based face or UINT32_MAX on miss.
     */
    Value face_;

    /**
     * @brief Ray parameter, or the maximum on miss.
     */
    Value t_;

    /**
     * @brief Barycentric weight of the first vertex.
     */
    Value u_;

    /**
     * @brief Barycentric weight of the second vertex.
     */
    Value v_;

    /**
     * @brief Unit geometric normal in winding order, or zero on miss.
     */
    Vector3 normal_;

    /**
     * @brief Signed projected triangle determinant, zero on a miss.
     */
    Value sign_;
};

/**
 * @brief Find a subtree root by sparse unsigned group bits.
 * @param table Packed hierarchy.
 * @param group Group ID expressed as a u32 word.
 * @return Unsigned root or UINT32_MAX for an absent group.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] Value BvhGetGroupRoot(Value table, Value group);

/**
 * @brief Find a face group in a packed mesh.
 * @param table Packed hierarchy.
 * @param group Group ID expressed as a u32 word.
 * @return Unsigned root or UINT32_MAX for an absent group.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] Value MeshGetGroupRoot(Value table, Value group);

/**
 * @brief Start a resumable query for closed box overlap.
 * @param table Packed hierarchy or device tree binding.
 * @param lower Lower query corner.
 * @param upper Upper query corner.
 * @param root Optional subtree root, UINT32_MAX selects the global root.
 * @return A cursor advanced by BvhQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] BvhQuery BvhQueryAabb(
    Value                table,
    const Vector3&       lower,
    const Vector3&       upper,
    std::optional<Value> root = std::nullopt);

/**
 * @brief Start a resumable query for ray and box intersection.
 * @param table Packed hierarchy or device tree binding.
 * @param start Ray or segment origin.
 * @param direction Ray displacement, not necessarily normalized.
 * @param root Optional subtree root, UINT32_MAX selects the global root.
 * @return A cursor advanced by BvhQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] BvhQuery BvhQueryRay(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    std::optional<Value> root = std::nullopt);

/**
 * @brief Start a resumable query for sphere and box contact.
 * @param table Packed hierarchy or device tree binding.
 * @param center Sphere center.
 * @param radius Sphere radius, clamped to zero when negative.
 * @param root Optional subtree root, UINT32_MAX selects the global root.
 * @return A cursor advanced by BvhQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] BvhQuery BvhQuerySphere(
    Value                table,
    const Vector3&       center,
    Value                radius,
    std::optional<Value> root = std::nullopt);

/**
 * @brief Start a resumable query for a conservative swept sphere test against inflated boxes.
 * @param table Packed hierarchy or device tree binding.
 * @param start Ray or segment origin.
 * @param direction Ray displacement, not necessarily normalized.
 * @param radius Sphere radius, clamped to zero when negative.
 * @param root Optional subtree root, UINT32_MAX selects the global root.
 * @return A cursor advanced by BvhQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] BvhQuery BvhQueryCapsule(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    Value                radius,
    std::optional<Value> root = std::nullopt);

/**
 * @brief Start a resumable query for face bounding box overlap.
 * @param table Packed hierarchy or device tree binding.
 * @param lower Lower query corner.
 * @param upper Upper query corner.
 * @return A cursor advanced by MeshQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] BvhQuery MeshQueryAabb(Value table, const Vector3& lower, const Vector3& upper);

/**
 * @brief Start a resumable query for sphere and triangle contact.
 * @param table Packed hierarchy or device tree binding.
 * @param center Sphere center.
 * @param radius Sphere radius, clamped to zero when negative.
 * @return A cursor advanced by MeshQueryNext.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] BvhQuery MeshQuerySphere(Value table, const Vector3& center, Value radius);

/**
 * @brief Resume traversal until the next match or exhaustion.
 * @param query Cursor captured before the loop.
 * @param id Unsigned local receiving a primitive or face ID only on a hit.
 * @param maxDistance Exclusive ray cutoff or inclusive capsule cutoff. Only decrease it during
 * traversal.
 * @return True for a match. Repeated calls after exhaustion remain false.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] Value
BvhQueryNext(const BvhQuery& query, Value id, std::optional<Value> maxDistance = std::nullopt);

/**
 * @brief Resume traversal until the next match or exhaustion.
 * @param query Cursor captured before the loop.
 * @param id Unsigned local receiving a primitive or face ID only on a hit.
 * @return True for a match. Repeated calls after exhaustion remain false.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] Value MeshQueryNext(const BvhQuery& query, Value id);

/**
 * @brief Resume traversal until the next match or exhaustion.
 * @param query Cursor captured before the loop.
 * @param id Unsigned local receiving a primitive or face ID only on a hit.
 * @return True for a match. Repeated calls after exhaustion remain false.
 * @throws std::logic_error For incompatible graph operands or query types.
 */
[[nodiscard]] Value MeshQueryAabbNext(const BvhQuery& query, Value id);

/**
 * @brief Visit all primitive boxes intersecting the ray interval [0, bound).
 * @param table Word table bound to Bvh::Words().
 * @param start Origin in mesh space.
 * @param direction Ray direction.
 * @param bound Nonnegative maximum ray parameter.
 * @param visit Builder receiving the original unsigned primitive ID inside the hit region.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void BvhQueryRay(
    Value                             table,
    const Vector3&                    start,
    const Vector3&                    direction,
    Value                             bound,
    const std::function<void(Value)>& visit);

/**
 * @brief Visit all boxes that overlap a closed query box.
 * @param table Word table bound to Bvh::Words().
 * @param lower Minimum corner.
 * @param upper Maximum corner.
 * @param visit Builder receiving the original unsigned primitive ID inside the hit region.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void BvhQueryAabb(
    Value                             table,
    const Vector3&                    lower,
    const Vector3&                    upper,
    const std::function<void(Value)>& visit);

/**
 * @brief Visit all boxes touching or overlapping a sphere.
 * @param table Word table bound to Bvh::Words().
 * @param center Sphere center.
 * @param radius Nonnegative radius.
 * @param visit Builder receiving the original unsigned primitive ID inside the hit region.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void BvhQuerySphere(
    Value                             table,
    const Vector3&                    center,
    Value                             radius,
    const std::function<void(Value)>& visit);

/**
 * @brief Find the closest triangle along a ray using the embedded mesh hierarchy.
 * @param table Word table bound to Bvh::Words().
 * @param start Origin in mesh space.
 * @param direction Ray direction.
 * @param bound Nonnegative maximum ray parameter.
 * @param root Optional subtree node. UINT32_MAX selects the whole tree.
 * @return Hit expressions valid in the current scope.
 * @details Grad and Gradients propagate t, u and v through the selected triangle
 * to the origin and direction. Misses, normals, signs and bounds contribute zero.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] RayHit MeshQueryRay(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    Value                bound,
    std::optional<Value> root = std::nullopt);

/**
 * @brief Update caller-supplied ray outputs on a hit, retaining all initial values on a miss.
 * @param table Mesh table or device BVH binding.
 * @param start Ray origin in mesh space.
 * @param direction Non-normalized ray direction.
 * @param bound Exclusive upper ray parameter.
 * @param t Initialized f32 hit parameter.
 * @param u Initialized f32 first vertex weight.
 * @param v Initialized f32 second vertex weight.
 * @param sign Initialized f32 signed determinant.
 * @param normal Initialized geometric normal.
 * @param face Initialized unsigned face index.
 * @param root Optional subtree node. UINT32_MAX selects the whole tree.
 * @return Boolean expression indicating a successful intersection.
 * @throws std::logic_error For incompatible operands or an invalid recording scope.
 */
[[nodiscard]] Value MeshQueryRay(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    Value                bound,
    Value&               t,
    Value&               u,
    Value&               v,
    Value&               sign,
    Vector3&             normal,
    Value&               face,
    std::optional<Value> root = std::nullopt);

/**
 * @brief Stop traversal on the first triangle with a ray parameter in [0, bound).
 * @param table Word table bound to a triangle hierarchy.
 * @param start Ray origin in mesh space.
 * @param direction Ray direction in mesh space.
 * @param bound Exclusive upper ray parameter.
 * @param root Optional subtree node. UINT32_MAX selects the whole tree.
 * @return A boolean occlusion result.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Value MeshQueryRayAnyHit(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    Value                bound,
    std::optional<Value> root = std::nullopt);

/**
 * @brief Count forward triangle intersections including hits at the origin.
 * @param table Word table bound to a triangle hierarchy.
 * @param start Ray origin in mesh space.
 * @param direction Ray direction in mesh space.
 * @param root Optional subtree node. UINT32_MAX selects the whole tree.
 * @return Unsigned number of triangle hits, counting coincident faces separately.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Value MeshQueryRayCountIntersections(
    Value                table,
    const Vector3&       start,
    const Vector3&       direction,
    std::optional<Value> root = std::nullopt);

/**
 * @brief Find the closest point and classify an outward-oriented closed mesh by axis votes.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative exclusive upper distance.
 * @return Closest sample with sign zero on a miss.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] MeshPoint MeshQueryPoint(Value table, const Vector3& point, Value bound);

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
[[nodiscard]] Value MeshQueryPoint(
    Value          table,
    const Vector3& point,
    Value          bound,
    Value&         sign,
    Value&         face,
    Value&         u,
    Value&         v);

/**
 * @brief Classify the closest surface with angle-weighted incident normals.
 * @param table Packed mesh binding.
 * @param point Query position.
 * @param bound Exclusive distance limit.
 * @param epsilon Relative distance tolerance, defaulting to 0.001.
 * @param meanEdge Optional mean over all three edges of every triangle.
 * @return Closest point with sign zero on a miss.
 * @throws std::logic_error For invalid graph expressions.
 */
[[nodiscard]] MeshPoint MeshQueryPointSignNormal(
    Value                table,
    const Vector3&       point,
    Value                bound,
    std::optional<Value> epsilon  = std::nullopt,
    std::optional<Value> meanEdge = std::nullopt);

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
[[nodiscard]] Value MeshQueryPointSignNormal(
    Value                table,
    const Vector3&       point,
    Value                bound,
    Value&               sign,
    Value&               face,
    Value&               u,
    Value&               v,
    std::optional<Value> epsilon  = std::nullopt,
    std::optional<Value> meanEdge = std::nullopt);

/**
 * @brief Classify a mesh using its signed, directly summed solid angles.
 * @param table Packed mesh binding.
 * @param point Query position.
 * @param bound Exclusive distance limit.
 * @param threshold Winding number above which the point is inside, defaulting to 0.5.
 * @return Closest point with sign zero on a miss.
 * @throws std::logic_error For invalid graph expressions.
 */
[[nodiscard]] MeshPoint MeshQueryPointSignWindingNumber(
    Value                table,
    const Vector3&       point,
    Value                bound,
    std::optional<Value> threshold = std::nullopt);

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
[[nodiscard]] Value MeshQueryPointSignWindingNumber(
    Value                table,
    const Vector3&       point,
    Value                bound,
    Value&               sign,
    Value&               face,
    Value&               u,
    Value&               v,
    std::optional<Value> threshold = std::nullopt);

/**
 * @brief Classify a closed mesh with reproducible odd-intersection votes.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative exclusive upper distance.
 * @param samples Positive number of rays. Ties count as inside.
 * @param perturbation Nonnegative half-width of the random offset on each axis.
 * @return Closest sample with sign zero on a miss.
 * @throws std::logic_error For invalid operands or recording scope.
 * @throws std::invalid_argument For invalid ray sampling parameters.
 */
[[nodiscard]] MeshPoint MeshQueryPointSignParity(
    Value          table,
    const Vector3& point,
    Value          bound,
    std::uint32_t  samples      = 1,
    float          perturbation = 0.1f);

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
[[nodiscard]] Value MeshQueryPointSignParity(
    Value          table,
    const Vector3& point,
    Value          bound,
    Value&         sign,
    Value&         face,
    Value&         u,
    Value&         v,
    std::uint32_t  samples      = 1,
    float          perturbation = 0.1f);

/**
 * @brief Find the nearest point strictly inside the distance bound.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative maximum distance.
 * @return Unsigned point query result.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] MeshPoint MeshQueryPointNoSign(Value table, const Vector3& point, Value bound);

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
[[nodiscard]] Value MeshQueryPointNoSign(
    Value          table,
    const Vector3& point,
    Value          bound,
    Value&         face,
    Value&         u,
    Value&         v);

/**
 * @brief Find the furthest point strictly outside the distance bound.
 * @param table Word table bound to a triangle hierarchy.
 * @param point Query position in mesh space.
 * @param bound Nonnegative minimum distance.
 * @return Unsigned point query result.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] MeshPoint
MeshQueryFurthestPointNoSign(Value table, const Vector3& point, Value bound);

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
[[nodiscard]] Value MeshQueryFurthestPointNoSign(
    Value          table,
    const Vector3& point,
    Value          bound,
    Value&         face,
    Value&         u,
    Value&         v);

/**
 * @brief Interpolate an embedded triangle using Warp vertex weights.
 * @param table Word table bound to a triangle hierarchy.
 * @param face Original triangle index.
 * @param u First vertex weight.
 * @param v Second vertex weight.
 * @return Interpolated position or zero for an invalid face.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Vector3 MeshEvalPosition(Value table, Value face, Value u, Value v);

/**
 * @brief Evaluate a winding-oriented unit normal.
 * @param table Word table bound to a triangle hierarchy.
 * @param face Original triangle index.
 * @return Unit normal or zero for an invalid or degenerate face.
 * @throws std::logic_error For invalid operands or recording scope.
 */
[[nodiscard]] Vector3 MeshEvalFaceNormal(Value table, Value face);

/**
 * @brief Visit triangles touching or intersecting a closed sphere.
 * @param table Word table bound to a triangle hierarchy.
 * @param center Sphere center.
 * @param radius Search radius clamped to zero.
 * @param visit Builder receiving each intersected face ID.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void MeshQuerySphere(
    Value                             table,
    const Vector3&                    center,
    Value                             radius,
    const std::function<void(Value)>& visit);

/**
 * @brief Return closest segment weights and distance with a joint endpoint pullback.
 * @param p First segment start.
 * @param q First segment end.
 * @param a Second segment start.
 * @param b Second segment end.
 * @param epsilon Nonnegative squared length threshold for point segments.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
[[nodiscard]] Vector3 ClosestPointEdgeEdge(
    const Vector3& p,
    const Vector3& q,
    const Vector3& a,
    const Vector3& b,
    Value          epsilon);

/**
 * @brief Recover the source vertex index for a triangle corner.
 * @param table Hierarchy bound to a packed table or DeviceBvh.
 * @param corner Flat face corner, equal to three times face ID plus local vertex.
 * @return Original vertex ID, implicit corner ID for triangle soup or UINT32_MAX for an invalid
 * corner.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value MeshGetIndex(Value table, Value corner);

/**
 * @brief Read the position associated with a face corner.
 * @param table Hierarchy bound to a packed table or DeviceBvh.
 * @param corner Flat face corner, equal to three times face ID plus local vertex.
 * @return Position or zero for an invalid corner.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 MeshGetPoint(Value table, Value corner);

/**
 * @brief Read the velocity associated with a face corner.
 * @param table Hierarchy bound to a packed table or DeviceBvh.
 * @param corner Flat face corner, equal to three times face ID plus local vertex.
 * @return Velocity or zero for missing attributes or an invalid corner.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 MeshGetVelocity(Value table, Value corner);

/**
 * @brief Interpolate the three corner velocities in Warp barycentric order.
 * @param table Hierarchy bound to a packed table or DeviceBvh.
 * @param face Original triangle ID.
 * @param u First corner weight.
 * @param v Second corner weight.
 * @return Velocity or zero for missing attributes or an invalid face.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Vector3 MeshEvalVelocity(Value table, Value face, Value u, Value v);

/**
 * @brief Borrow the embedded hierarchy without copying mesh storage.
 * @param mesh Packed mesh table or scene built on the device.
 * @return The same binding, usable by stackless BVH queries.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value MeshGetBvh(Value mesh);

/**
 * @brief Test two FP32 or two FP64 triangles for overlap, including coplanar contact.
 * @param a First vertex of the first triangle.
 * @param b Second vertex of the first triangle.
 * @param c Third vertex of the first triangle.
 * @param p First vertex of the second triangle.
 * @param q Second vertex of the second triangle.
 * @param r Third vertex of the second triangle.
 * @return Unsigned one on intersection and zero on separation.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value IntersectTriTri(
    const Vector3& a,
    const Vector3& b,
    const Vector3& c,
    const Vector3& p,
    const Vector3& q,
    const Vector3& r);

}  // namespace XOS::Parallix

#endif
