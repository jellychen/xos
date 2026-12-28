/**
 * @file warp-tile.cc
 * @brief Retain typed tile arguments for the lifetime of a graph recording.
 */

#include "warp-tile.h"

#include "../ir/recording.h"

namespace XOS::Parallix::Warp {

/**
 * @brief Pack a unary scalar function for tile_map.
 * @param operation Pure function. Captures must remain valid until the named call returns.
 * @return Opaque function scoped to the recording, expanded before device compilation.
 * @throws std::logic_error Outside a recording.
 */
Value Function(const std::function<Value(Value)>& operation) {
    return XOS::Parallix::Detail::Recording::Current().Keep(operation, UInt(0));
}

/**
 * @brief Pack a binary scalar function for tile_map or tile_reduce.
 * @param operation Pure function. Captures must remain valid until the named call returns.
 * @return Opaque function scoped to the recording, expanded before device compilation.
 * @throws std::logic_error Outside a recording.
 */
Value Function(const std::function<Value(Value, Value)>& operation) {
    return XOS::Parallix::Detail::Recording::Current().Keep(operation, UInt(0));
}

/**
 * @brief Retain a three-to-eight-operand callback for a variadic tile_map.
 * @param operation Pure scalar function on a temporary span in argument order.
 * @return Opaque function valid during this recording.
 * @throws std::logic_error Outside a recording.
 */
Value TileFunction(const std::function<Value(std::span<const Value>)>& operation) {
    return XOS::Parallix::Detail::Recording::Current().Keep(operation, UInt(0));
}

}  // namespace XOS::Parallix::Warp
