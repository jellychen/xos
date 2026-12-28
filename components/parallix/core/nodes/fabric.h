/**
 * @file fabric.h
 * @brief Build device-resident segmented and ragged word arrays.
 */

#ifndef PARALLIX_CORE_NODES_FABRIC_H
#define PARALLIX_CORE_NODES_FABRIC_H

#include "atomic.h"

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Word range in a shared allocation. Array order defines logical order.
 */
struct FabricBucket {
    /**
     * @brief Physical starting word relative to the allocation.
     */
    std::uint32_t offset_;

    /**
     * @brief Number of consecutive words, including zero for empty segments.
     */
    std::uint32_t count_;
};

/**
 * @brief Encode disjoint or aliased segments in device order. Empty segments are preserved.
 * @param buckets Borrowed physical offsets and lengths in logical order.
 * @param capacity Number of words in the backing storage.
 * @return Pairs of exclusive logical end and physical start, shared by both Fabric layouts.
 * @throws std::invalid_argument For a segment outside storage or a 32-bit size overflow.
 */
[[nodiscard]] std::vector<std::uint32_t> PackFabric(
    std::span<const FabricBucket> buckets,
    std::uint32_t                 capacity);

/**
 * @brief Record a one-dimensional segmented view without copying its backing storage.
 * @param data Immutable table or mutable atomic word buffer.
 * @param buckets Table or atomic buffer of PackFabric pairs, stable during access.
 * @param type Scalar interpretation of each word.
 * @return Scoped view for indexed loads, stores and atomic updates.
 * @throws std::logic_error For invalid storage, scope or element type.
 */
[[nodiscard]] Value FabricArray(Value data, Value buckets, ScalarType type = ScalarType::U32);

/**
 * @brief Record a ragged array with one inner array per bucket.
 * @param data Immutable table or mutable atomic word buffer.
 * @param buckets Table or atomic buffer of PackFabric pairs, stable during access.
 * @param type Scalar interpretation of each word.
 * @return Scoped two-dimensional view supporting rows of independent lengths.
 * @throws std::logic_error For invalid storage, scope or element type.
 */
[[nodiscard]] Value FabricRows(Value data, Value buckets, ScalarType type = ScalarType::U32);

/**
 * @brief Redirect the outer axis through device-resident indices.
 * @param array Unmapped Fabric array or ragged array.
 * @param indices Table or atomic buffer of nonnegative indices, stable during access.
 * @return Scoped alias with one outer element per index, including repeated indices.
 * @throws std::logic_error For invalid bindings, inner rows, repeated mapping or expired scope.
 */
[[nodiscard]] Value IndexedFabricArray(Value array, Value indices);

}  // namespace XOS::Parallix

#endif
