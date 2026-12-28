/**
 * @file hash-grid.h
 * @brief Record portable particle candidate iteration and spherical neighbor searches.
 */

#ifndef PARALLIX_CORE_NODES_HASH_GRID_H
#define PARALLIX_CORE_NODES_HASH_GRID_H

#include "element.h"
#include "index.h"
#include "vector.h"

#include <array>
#include <functional>

namespace XOS::Parallix {

/**
 * @brief Keep one lane's traversal state. Copies share the same mutable graph locals.
 */
struct GridQuery {
    /**
     * @brief Immutable packed grid.
     */
    Value table_;

    /**
     * @brief Physical dimensions.
     */
    std::array<Value, 3> dimensions_;

    /**
     * @brief Wrapped first cell on each axis.
     */
    std::array<Value, 3> start_;

    /**
     * @brief Number of distinct cells on each axis.
     */
    std::array<Value, 3> extent_;

    /**
     * @brief Number of buckets to visit.
     */
    Value limit_;

    /**
     * @brief Number of points.
     */
    Value count_;

    /**
     * @brief Start of the sorted ID array.
     */
    Value ids_;

    /**
     * @brief Requested group bits.
     */
    Value group_;

    /**
     * @brief All bits set when filtering by group, zero otherwise.
     */
    Value mask_;

    /**
     * @brief Local offset of the next cell.
     */
    Value bucket_;

    /**
     * @brief Local sorted ID offset.
     */
    Value cursor_;

    /**
     * @brief Local exclusive end of the current range.
     */
    Value end_;

    /**
     * @brief Static record layout used by every cursor advance.
     */
    ScalarType type_ = ScalarType::F32;

    /**
     * @brief Skip group searches entirely when no group argument was supplied.
     */
    bool filtered_ = false;
};

/**
 * @brief Map a cell-sorted slot back to its input point.
 * @param table Packed HashGrid table.
 * @param sorted Unsigned sorted slot.
 * @return Original ID, or UINT32_MAX outside the grid.
 * @throws std::logic_error For invalid graph types or scope.
 */
[[nodiscard]] Value HashGridPointId(Value table, Value sorted);

/**
 * @brief Load an original position from a packed grid.
 * @param table Packed HashGrid table.
 * @param id Original unsigned point ID.
 * @return Position, or the zero vector for an invalid ID.
 * @throws std::logic_error For invalid graph types or scope.
 */
[[nodiscard]] Vector3 HashGridPoint(Value table, Value id);

/**
 * @brief Read one position at the requested grid precision.
 * @param table Packed grid matching the requested element type.
 * @param id Original unsigned point ID.
 * @param type F16, F32 or F64 point encoding.
 * @return Three typed coordinates, or zeros on a format mismatch or invalid ID.
 * @throws std::logic_error For unsupported types or an invalid graph.
 */
[[nodiscard]] Vector3 HashGridPoint(Value table, Value id, ScalarType type);

/**
 * @brief Begin a cell candidate query without distance rejection.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @return A resumable lane-local cursor.
 * @throws std::logic_error For invalid graph types or scope.
 */
[[nodiscard]] GridQuery HashGridQuery(Value table, const Vector3& center, Value radius);

/**
 * @brief Begin a cell candidate query without distance rejection.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @param group Group ID as u32 bits. Ignored for an ungrouped grid.
 * @return A resumable lane-local cursor.
 * @throws std::logic_error For invalid graph types or scope.
 */
[[nodiscard]] GridQuery
HashGridQuery(Value table, const Vector3& center, Value radius, Value group);

/**
 * @brief Advance the query to the next matching candidate.
 * @param query Lane-local cursor returned by HashGridQuery.
 * @param id Writable u32 local. Unchanged when exhausted.
 * @return Boolean graph value indicating whether an ID was written.
 * @throws std::logic_error For invalid graph types or scope.
 */
[[nodiscard]] Value HashGridQueryNext(const GridQuery& query, Value id);

/**
 * @brief Visit original point IDs within the closed radius.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @param visit Synchronous graph builder receiving each matching original ID, including self.
 * @throws std::logic_error For invalid graph types or scope.
 */
void HashGridNeighbors(
    Value                             table,
    const Vector3&                    center,
    Value                             radius,
    const std::function<void(Value)>& visit);

/**
 * @brief Visit original point IDs within the closed radius.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @param group Group ID as u32 bits. Ignored for an ungrouped grid.
 * @param visit Synchronous graph builder receiving each matching original ID, including self.
 * @throws std::logic_error For invalid graph types or scope.
 */
void HashGridNeighbors(
    Value                             table,
    const Vector3&                    center,
    Value                             radius,
    Value                             group,
    const std::function<void(Value)>& visit);

}  // namespace XOS::Parallix

#endif
