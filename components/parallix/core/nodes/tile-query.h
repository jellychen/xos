/**
 * @file tile-query.h
 * @brief Track block-wide spatial queries on a packed hierarchy.
 */

#ifndef PARALLIX_CORE_NODES_TILE_QUERY_H
#define PARALLIX_CORE_NODES_TILE_QUERY_H

#include "bvh-query.h"

namespace XOS::Parallix {

/**
 * @brief Traverse one query per workgroup. All active lanes must supply identical
 * arguments and advance the query in the same order. Copies share traversal state.
 */
struct TileQuery {
    /**
     * @brief Uniform predicate and next unexamined preorder node.
     */
    BvhQuery query_;

    /**
     * @brief True initially and until a batch returns no hits.
     */
    Value valid_;

    /**
     * @brief Number of active lanes, including a possible partial last block.
     */
    Value width_;
};

/**
 * @brief Start a workgroup query for overlapping boxes.
 * @param table Immutable hierarchy or a bound device tree.
 * @param lower Common minimum corner.
 * @param upper Common maximum corner.
 * @return A cursor shared logically by the active lanes.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
[[nodiscard]] TileQuery TileBvhQueryAabb(Value table, const Vector3& lower, const Vector3& upper);

/**
 * @brief Start a workgroup query for ray and box hits.
 * @param table Immutable hierarchy or a bound device tree.
 * @param origin Common ray origin.
 * @param direction Common nonzero displacement.
 * @return A cursor shared logically by the active lanes.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
[[nodiscard]] TileQuery
TileBvhQueryRay(Value table, const Vector3& origin, const Vector3& direction);

/**
 * @brief Start a workgroup query for overlapping face boxes.
 * @param table Immutable hierarchy or a bound device tree.
 * @param lower Common minimum corner.
 * @param upper Common maximum corner.
 * @return A cursor shared logically by the active lanes.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
[[nodiscard]] TileQuery TileMeshQueryAabb(Value table, const Vector3& lower, const Vector3& upper);

/**
 * @brief Advance to a batch of box candidates.
 * @param query Uniform workgroup cursor.
 * @return Original unsigned ID for this lane or UINT32_MAX for an empty slot.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
[[nodiscard]] Value TileBvhQueryNext(const TileQuery& query);

/**
 * @brief Advance to a batch of mesh faces.
 * @param query Uniform workgroup cursor.
 * @return Original unsigned ID for this lane or UINT32_MAX for an empty slot.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
[[nodiscard]] Value TileMeshQueryAabbNext(const TileQuery& query);

/**
 * @brief Read the workgroup continuation flag.
 * @param query Cursor created by a tiled BVH or mesh query.
 * @return True before the first batch or after a nonempty batch.
 * @throws std::logic_error For invalid graph operands, query kinds or scope.
 */
[[nodiscard]] Value TileQueryValid(const TileQuery& query);

}  // namespace XOS::Parallix

#endif
