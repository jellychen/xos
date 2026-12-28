/**
 * @file tile-write.h
 * @brief Route indexed stores, atomic additions and workgroup scatter operations.
 */

#ifndef PARALLIX_CORE_NODES_TILE_WRITE_H
#define PARALLIX_CORE_NODES_TILE_WRITE_H

#include "atomic.h"
#include "tile.h"

#include <initializer_list>
#include <optional>
#include <span>

namespace XOS::Parallix {

/**
 * @brief Gather a local tile by signed lane indices with Python-style negative indexing.
 * @param tile One f32 per lane.
 * @param index Signed index in two's complement representation.
 * @return Selected value, or zero outside the range [-64, 63].
 * @throws std::logic_error For invalid operands or divergent control flow.
 */
[[nodiscard]] Value TileSliceIndexed(Value tile, Value index);

/**
 * @brief Add active contributions to a shared tile in lane order.
 * @param tile Current f32 elements.
 * @param index Unsigned workgroup destination, ignored when out of range.
 * @param value One f32 contribution per lane.
 * @param enabled Boolean contribution mask.
 * @return New distributed elements. The input handle remains unchanged.
 * @throws std::logic_error For invalid operands or divergent control flow.
 */
[[nodiscard]] Value TileScatterAdd(Value tile, Value index, Value value, Value enabled);

/**
 * @brief Assign active contributions to distinct shared tile elements.
 * @param tile Current f32 elements.
 * @param index Unsigned workgroup destination, ignored when out of range.
 * @param value One f32 contribution per lane.
 * @param enabled Boolean write mask.
 * @return New distributed elements. The input handle remains unchanged.
 * @throws std::logic_error For invalid operands or divergent control flow.
 */
[[nodiscard]] Value TileScatterMasked(Value tile, Value index, Value value, Value enabled);

/**
 * @brief Scatter into a zero-filled group-local destination before a tile store.
 * @param index Distinct unsigned destination for each lane.
 * @param value One input element per lane.
 * @return A distributed register tile with a gather as its pullback.
 * @throws std::logic_error For invalid operands or nonuniform participation.
 */
[[nodiscard]] Value TileStoreIndexed(Value index, Value value);

/**
 * @brief Address a multidimensional scatter without flattening invalid coordinates.
 * @param tile Target tile.
 * @param coordinates Unsigned graph indices, one per axis.
 * @param value One contribution per lane.
 * @param enabled Whether the lane writes a contribution.
 * @return Updated distributed register tile.
 * @throws std::logic_error For invalid shapes or nonuniform participation.
 */
[[nodiscard]] Value
TileScatterAdd(Value tile, std::span<const Value> coordinates, Value value, Value enabled);

/**
 * @brief Address a multidimensional scatter without flattening invalid coordinates.
 * @param tile Target tile.
 * @param coordinates Unsigned graph indices, one per axis.
 * @param value One contribution per lane.
 * @param enabled Whether the lane writes a contribution.
 * @return Updated distributed register tile.
 * @throws std::logic_error For invalid shapes or nonuniform participation.
 */
[[nodiscard]] Value
TileScatterMasked(Value tile, std::span<const Value> coordinates, Value value, Value enabled);

/**
 * @brief Store distributed f32 or u32 values to independent absolute word addresses.
 * @param target AtomicBuffer receiving one word per element.
 * @param index Signed index encoded as a word. Use a distinct destination per active lane.
 * @param value Value to store, preserving the original bits.
 * @param offset Optional signed origin in words. Out-of-range writes are ignored.
 * @throws std::logic_error For invalid operands or divergent control flow.
 */
void TileStoreIndexed(
    Value                target,
    Value                index,
    Value                value,
    std::optional<Value> offset = std::nullopt);

/**
 * @brief Atomically add a tile using a scalar or tuple origin.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param value Shared tile or a distributed scalar.
 * @param offset Signed word, Tuple of words or implicit zero origin.
 * @param boundsCheck False permits elimination of provably redundant checks.
 * @return Original values with the source shape, zero at clipped coordinates.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
[[nodiscard]] Value TileAtomicAdd(
    Value                target,
    Value                value,
    std::optional<Value> offset      = std::nullopt,
    bool                 boundsCheck = true);

/**
 * @brief Atomically add a tile at per-axis signed origins.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param value Shared tile or a distributed scalar.
 * @param offsets Borrowed coordinates, empty for a zero origin.
 * @param boundsCheck False permits elimination of provably redundant checks.
 * @return Original values with the source shape, zero at clipped coordinates.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
[[nodiscard]] Value
TileAtomicAdd(Value target, Value value, std::span<const Value> offsets, bool boundsCheck = true);

/**
 * @brief Atomically add a tile at per-axis signed origins.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param value Shared tile or a distributed scalar.
 * @param offsets Inline coordinates, empty for a zero origin.
 * @param boundsCheck False permits elimination of provably redundant checks.
 * @return Original values with the source shape, zero at clipped coordinates.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
[[nodiscard]] inline Value TileAtomicAdd(
    Value                        target,
    Value                        value,
    std::initializer_list<Value> offsets,
    bool                         boundsCheck = true) {
    return TileAtomicAdd(target, value, std::span<const Value>(offsets), boundsCheck);
}

/**
 * @brief Atomically scatter a tile with a scalar or tuple origin.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param index One signed word per position of the selected axis.
 * @param value Shared tile or a distributed scalar.
 * @param offset Signed word, Tuple of words or implicit zero origin.
 * @param axis Remapped dimension, counting from zero.
 * @return Previous values in source order. Conflicting lanes may arrive in any order.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
[[nodiscard]] Value TileAtomicAddIndexed(
    Value                target,
    Value                index,
    Value                value,
    std::optional<Value> offset = std::nullopt,
    unsigned             axis   = 0);

/**
 * @brief Atomically scatter a tile by remapping one axis before applying the offset.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param index One signed word per position of the selected axis.
 * @param value Shared tile or a distributed scalar.
 * @param offsets Borrowed coordinates, empty for a zero origin.
 * @param axis Remapped dimension, counting from zero.
 * @return Previous values in source order. Conflicting lanes may arrive in any order.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
[[nodiscard]] Value TileAtomicAddIndexed(
    Value                  target,
    Value                  index,
    Value                  value,
    std::span<const Value> offsets,
    unsigned               axis = 0);

/**
 * @brief Atomically scatter a tile by remapping one axis before applying the offset.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param index One signed word per position of the selected axis.
 * @param value Shared tile or a distributed scalar.
 * @param offsets Inline coordinates, empty for a zero origin.
 * @param axis Remapped dimension, counting from zero.
 * @return Previous values in source order. Conflicting lanes may arrive in any order.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
[[nodiscard]] inline Value TileAtomicAddIndexed(
    Value                        target,
    Value                        index,
    Value                        value,
    std::initializer_list<Value> offsets,
    unsigned                     axis = 0) {
    return TileAtomicAddIndexed(target, index, value, std::span<const Value>(offsets), axis);
}

/**
 * @brief Gather a completed atomic sum's destination gradients without replaying its writes.
 * @param seeds Floating array of destination weights with the original destination shape.
 * @param value Original source tile or distributed floating scalar.
 * @param offsets Borrowed forward coordinates, empty for a zero origin.
 * @return Source weight per lane for Grad(value, input, weight). Old values have zero weight.
 * @throws std::logic_error For incorrect types, shapes or recording scope.
 */
[[nodiscard]] Value
TileAtomicAddGrad(Value seeds, Value value, std::span<const Value> offsets = {});

/**
 * @brief Gather a completed atomic sum's destination gradients without replaying its writes.
 * @param seeds Floating array of destination weights with the original destination shape.
 * @param value Original source tile or distributed floating scalar.
 * @param offsets Inline forward coordinates, empty for a zero origin.
 * @return Source weight per lane for Grad(value, input, weight). Old values have zero weight.
 * @throws std::logic_error For incorrect types, shapes or recording scope.
 */
[[nodiscard]] inline Value
TileAtomicAddGrad(Value seeds, Value value, std::initializer_list<Value> offsets) {
    return TileAtomicAddGrad(seeds, value, std::span<const Value>(offsets));
}

/**
 * @brief Gather indexed atomic weights. Every contributor receives the destination weight.
 * @param seeds Floating array of destination weights with the original destination shape.
 * @param index Original signed index tile.
 * @param value Original source tile or distributed floating scalar.
 * @param offsets Borrowed forward coordinates, empty for a zero origin.
 * @param axis Remapped dimension, counting from zero.
 * @return Source weight per lane for Grad(value, input, weight). Clipped lanes receive zero.
 * @throws std::logic_error For incorrect types, shapes or recording scope.
 */
[[nodiscard]] Value TileAtomicAddIndexedGrad(
    Value                  seeds,
    Value                  index,
    Value                  value,
    std::span<const Value> offsets = {},
    unsigned               axis    = 0);

/**
 * @brief Gather indexed atomic weights. Every contributor receives the destination weight.
 * @param seeds Floating array of destination weights with the original destination shape.
 * @param index Original signed index tile.
 * @param value Original source tile or distributed floating scalar.
 * @param offsets Inline forward coordinates, empty for a zero origin.
 * @param axis Remapped dimension, counting from zero.
 * @return Source weight per lane for Grad(value, input, weight). Clipped lanes receive zero.
 * @throws std::logic_error For incorrect types, shapes or recording scope.
 */
[[nodiscard]] inline Value TileAtomicAddIndexedGrad(
    Value                        seeds,
    Value                        index,
    Value                        value,
    std::initializer_list<Value> offsets,
    unsigned                     axis = 0) {
    return TileAtomicAddIndexedGrad(seeds, index, value, std::span<const Value>(offsets), axis);
}

namespace Detail {

/**
 * @brief Accumulate the transpose of an arbitrary lane gather in source order.
 * @param index Unsigned local source selected by this lane during the forward gather.
 * @param seed Output adjoint, already masked at the root of the reverse traversal.
 * @return Sum of all contributions targeting the current lane.
 * @throws std::logic_error For invalid operands or nonuniform group participation.
 */
[[nodiscard]] Value TileGatherAdjoint(Value index, Value seed);

}  // namespace Detail
}  // namespace XOS::Parallix

#endif
