/**
 * @file tile-pivot.h
 * @brief Factor small matrices with pivoting and differentiate the packed results.
 */

#ifndef PARALLIX_CORE_NODES_TILE_PIVOT_H
#define PARALLIX_CORE_NODES_TILE_PIVOT_H

#include "../ir/value.h"

#include <array>

namespace XOS::Parallix::Detail {

/**
 * @brief Factor an entire matrix using a shared snapshot per pivot.
 * @param matrix One f32 element per lane.
 * @param order Validated matrix order from one through eight.
 * @param symmetric Select Bunch-Kaufman LDLT instead of partial-pivot LU.
 * @param upper Read the upper triangle for symmetric inputs.
 * @return Packed matrix, encoded row swaps and first singular pivot status.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
[[nodiscard]] std::array<Value, 3>
TilePivot(Value matrix, unsigned order, bool symmetric, bool upper);

}  // namespace XOS::Parallix::Detail

#endif
