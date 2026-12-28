/**
 * @file point-projection.h
 * @brief Share triangle feature classification between point queries and their pullbacks.
 */

#ifndef PARALLIX_CORE_NODES_POINT_PROJECTION_H
#define PARALLIX_CORE_NODES_POINT_PROJECTION_H

#include "vector.h"

#include <array>

namespace XOS::Parallix::Detail {

/**
 * @brief Retain the projections and ordered region tests for one triangle.
 */
struct PointProjection {
    /**
     * @brief Edges from the first vertex, in winding order.
     */
    Vector3 ab_, ac_;

    /**
     * @brief Dot products of AB and AC with offsets from each vertex.
     */
    Value d1_, d2_, d3_, d4_, d5_, d6_;

    /**
     * @brief Unnormalized barycentric area ratios for A, B and C.
     */
    Value va_, vb_, vc_;

    /**
     * @brief First matching region wins, ordered A, B, AB, C, AC, BC, then interior.
     */
    Value at_a_, at_b_, on_ab_, at_c_, on_ac_, on_bc_;
};

/**
 * @brief Project a query onto the triangle's vertex, edge and interior regions.
 * @param point Query in mesh space.
 * @param a First corner.
 * @param b Second corner.
 * @param c Third corner.
 * @return Dot products and predicates in feature precedence order.
 * @throws std::logic_error For incompatible operands or recording scope.
 */
[[nodiscard]] PointProjection
ProjectPoint(const Vector3& point, const Vector3& a, const Vector3& b, const Vector3& c);

/**
 * @brief Pull back the selected triangle coordinates without differentiating the BVH.
 * @param projection Region tests recomputed only for the winning triangle.
 * @param seed Weights of the first and second barycentric coordinates.
 * @return Derivative with respect to the query position.
 * @throws std::logic_error For incompatible operands or recording scope.
 */
[[nodiscard]] Vector3 PointDerivative(const PointProjection& projection, Value seed);

}  // namespace XOS::Parallix::Detail

#endif
