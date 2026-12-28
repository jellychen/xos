/**
 * @file fabric-access.h
 * @brief Connect Fabric views to common array operations and atomic updates.
 */

#ifndef PARALLIX_CORE_NODES_FABRIC_ACCESS_H
#define PARALLIX_CORE_NODES_FABRIC_ACCESS_H

#include "fabric.h"

#include <tuple>

namespace XOS::Parallix::Detail {

/**
 * @brief Identify a Fabric handle before routing an array operation.
 * @param array Candidate handle.
 * @return True for segmented arrays and inner rows.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] bool IsFabric(Value array);

/**
 * @brief Identify a ragged outer array.
 * @param array Scoped Fabric handle.
 * @return True when one subscript yields another array.
 * @throws std::logic_error For an invalid handle.
 */
[[nodiscard]] bool HasFabricRows(Value array);

/**
 * @brief Create a scoped row alias, including an empty view for an invalid row.
 * @param array Ragged outer array.
 * @param index Integer row number.
 * @return Rank-one view of the selected bucket.
 * @throws std::logic_error For an invalid handle, rank or coordinate type.
 */
[[nodiscard]] Value FabricRow(Value array, Value index);

/**
 * @brief Read the leading extent or the length of an individual inner row.
 * @param array Scoped Fabric handle.
 * @return Number of accessible logical positions on the first axis.
 * @throws std::logic_error For an invalid handle.
 */
[[nodiscard]] Value FabricSize(Value array);

/**
 * @brief Check a root Fabric reduction without emitting a device address calculation.
 * @param array Mutable F32 segmented array or its indexed alias.
 * @param indices One matching integer coordinate for each logical axis.
 * @throws std::logic_error For an incompatible layout, read-only data or invalid operands.
 */
void CheckFabricAdjoint(Value array, std::span<const Value> indices);

/**
 * @brief Share exactly one address rule across reads, writes and atomic operations.
 * @param array Scoped Fabric handle.
 * @param indices One integer per axis, with the same representation.
 * @return Data binding, guarded physical offset and declared scalar type.
 * @throws std::logic_error For an invalid handle, rank or coordinate type.
 */
[[nodiscard]] std::tuple<Value, Value, ScalarType> FabricAddress(
    Value                  array,
    std::span<const Value> indices);

}  // namespace XOS::Parallix::Detail

#endif
