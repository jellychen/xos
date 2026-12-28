/**
 * @file tile-access.h
 * @brief Identify shared tiles and lower shape-preserving operators.
 */

#ifndef PARALLIX_CORE_NODES_TILE_ACCESS_H
#define PARALLIX_CORE_NODES_TILE_ACCESS_H

#include "../ir/node.h"
#include "../ir/value.h"

#include <initializer_list>
#include <span>

namespace XOS::Parallix::Detail {

/**
 * @brief Update one logical element after a cooperative operation checked each dimension.
 * @param target Raw atomic binding or typed atomic array.
 * @param index Flat logical slot or the out-of-range sentinel.
 * @param value Contribution matching the destination format.
 * @return Previous scalar, or zero outside the view or physical allocation.
 * @throws std::logic_error For invalid storage or mismatched formats.
 */
[[nodiscard]] Value AddTileWord(Value target, Value index, Value value);

/**
 * @brief Replace all elements of a shared view from a packed register snapshot.
 * @param tile Mutable shared destination.
 * @param value Matching scalar expression per lane.
 * @throws std::logic_error For an invalid handle, type or divergent call.
 */
void WriteTileLanes(Value tile, Value value);

/**
 * @brief Gather directly from published shared storage without re-publishing a copy.
 * @param tile FP32 or U32 tile or alias.
 * @param index Packed logical coordinate within the view.
 * @return Selected value, or positive zero outside the logical extent.
 * @throws std::logic_error For invalid scope, index type or storage.
 */
[[nodiscard]] Value ExtractView(Value tile, Value index);

/**
 * @brief Exchange the axes and strides without moving shared words.
 * @param tile Rank-two shared tile.
 * @return Mutable alias with both axes reversed in order.
 * @throws std::invalid_argument For a rank other than two.
 * @throws std::logic_error For invalid graph scope.
 */
[[nodiscard]] Value TransposeView(Value tile);

/**
 * @brief Recognize a shared tile without confusing it with a tagged scalar.
 * @param value Candidate graph operand.
 * @return True for a shared tile or alias.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] bool IsTile(Value value);

/**
 * @brief Convert checked axis coordinates to a row-major lane.
 * @param tile Source of the logical shape.
 * @param coordinates One unsigned expression per axis.
 * @return A lane in range or the group size for an invalid coordinate.
 * @throws std::logic_error For a rank or type mismatch.
 */
[[nodiscard]] Value TileIndex(Value tile, std::span<const Value> coordinates);

/**
 * @brief Lower supported tile operators to scalar maps preserving logical shape.
 * @param op Operator requested by the C++ expression.
 * @param args One or two operands in evaluation order.
 * @return Independent shared tile.
 * @throws std::logic_error For unsupported operations or mismatched shapes.
 */
[[nodiscard]] Value TileOp(Op op, std::initializer_list<Value> args);

}  // namespace XOS::Parallix::Detail

#endif
