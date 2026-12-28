/**
 * @file tile-stack.h
 * @brief Build a bounded typed stack shared by the active lanes of one workgroup.
 */

#ifndef PARALLIX_CORE_NODES_TILE_STACK_H
#define PARALLIX_CORE_NODES_TILE_STACK_H

#include "element.h"
#include "tile.h"

namespace XOS::Parallix {

/**
 * @brief Allocate an empty scalar stack for each workgroup.
 * @param capacity Positive slot count, fixed at graph construction.
 * @param type Scalar format of each slot.
 * @return Opaque recording-local handle. Copies refer to the same storage.
 * @throws std::logic_error For divergent construction or invalid capacity.
 * @throws std::invalid_argument For an unknown scalar format.
 */
[[nodiscard]] Value TileStack(std::uint32_t capacity, ScalarType type = ScalarType::F32);

/**
 * @brief Push enabled values in ascending lane order, dropping excess elements.
 * @param stack Current stack handle.
 * @param value One scalar of the declared type per lane.
 * @param enabled Boolean contribution mask.
 * @return Assigned slot or UINT32_MAX for disabled or rejected contributions.
 * @throws std::logic_error For invalid operands or a divergent call.
 */
[[nodiscard]] Value TileStackPush(Value stack, Value value, Value enabled);

/**
 * @brief Pop the newest elements, at most one per active lane.
 * @param stack Current stack handle.
 * @return Value and original slot. Empty lanes receive zero and UINT32_MAX.
 * @throws std::logic_error For an invalid handle or a divergent call.
 */
[[nodiscard]] std::array<Value, 2> TileStackPop(Value stack);

/**
 * @brief Remove every element without reading or clearing stale storage.
 * @param stack Current stack handle.
 * @throws std::logic_error For an invalid handle or a divergent call.
 */
void TileStackClear(Value stack);

/**
 * @brief Read the current count, including from a lane-local conditional.
 * @param stack Current stack handle.
 * @return Number of valid elements in the stack.
 * @throws std::logic_error For an invalid or expired handle.
 */
[[nodiscard]] Value TileStackCount(Value stack);

}  // namespace XOS::Parallix

#endif
