/**
 * @file boolean.h
 * @brief Combines regularized solids and planar regions with explicit empty results.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BOOLEAN_BOOLEAN_H
#define TS_SOLID_BOOLEAN_BOOLEAN_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Material selection rule applied to two immutable operands.
 */
enum class BoolOp {
    /**
     * @brief Keep material of either operand.
     */
    UNION,
    /**
     * @brief Remove the second operand from the first.
     */
    CUT,
    /**
     * @brief Keep material common to both operands.
     */
    INTERSECT
};

/**
 * @brief Computes a regularized solid operation with one closed body per connected component.
 * @param a First solid, borrowed for the call.
 * @param b Second solid, borrowed for the call.
 * @param op Set operation on the material interiors.
 * @return Checked components, an empty vector for no material, or no value on failure or stop.
 * @details Supports planar solids, coaxial linear walls and round tools crossing entire disks
 * on planar seats. An edge-only or point-only union,
 * a cavity requiring nested shells or an unresolved intersection cannot be published.
 */
[[nodiscard]] std::optional<std::vector<Body>> Boolean(const Body& a, const Body& b, BoolOp op);

/**
 * @brief Reduces a nonempty family of closed solids in deterministic spatial order.
 * @param bodies Immutable operands in source order.
 * @return One checked body per component or no value on failure or cancellation.
 */
[[nodiscard]] std::optional<std::vector<Body>> UnionAll(std::span<const Body> bodies);

/**
 * @brief Combines coplanar straight-edged regions, including holes and separate islands.
 * @param a First region and coordinate frame for the result.
 * @param b Second region in any orthonormal frame on the same plane.
 * @param op Set operation on the area interiors.
 * @return Owned regions, an empty vector for no area or no value for unsafe boundaries.
 */
[[nodiscard]] std::optional<std::vector<Region>>
RegionBoolean(const Region& a, const Region& b, BoolOp op);

}

#endif
