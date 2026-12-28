/**
 * @file warp-tile.h
 * @brief Pass compile-time shapes, scalar types and functions to Warp tile calls.
 */

#ifndef PARALLIX_CORE_NODES_WARP_TILE_H
#define PARALLIX_CORE_NODES_WARP_TILE_H

#include "tile-view.h"
#include "warp-arguments.h"

namespace XOS::Parallix::Warp {

/**
 * @brief Pack a unary scalar function for tile_map.
 * @param operation Pure function. Captures must remain valid until the named call returns.
 * @return Opaque function scoped to the recording, expanded before device compilation.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value Function(const std::function<Value(Value)>& operation);

/**
 * @brief Pack a binary scalar function for tile_map or tile_reduce.
 * @param operation Pure function. Captures must remain valid until the named call returns.
 * @return Opaque function scoped to the recording, expanded before device compilation.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value Function(const std::function<Value(Value, Value)>& operation);

/**
 * @brief Retain a three-to-eight-operand callback for a variadic tile_map.
 * @param operation Pure scalar function on a temporary span in argument order.
 * @return Opaque function valid during this recording.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value TileFunction(const std::function<Value(std::span<const Value>)>& operation);

}  // namespace XOS::Parallix::Warp

#endif
