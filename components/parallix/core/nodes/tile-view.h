/**
 * @file tile-view.h
 * @brief Build mutable row-major tiles and strided aliases within a workgroup.
 */

#ifndef PARALLIX_CORE_NODES_TILE_VIEW_H
#define PARALLIX_CORE_NODES_TILE_VIEW_H

#include "element.h"
#include "tile.h"

#include <initializer_list>
#include <span>

namespace XOS::Parallix {

/**
 * @brief Logical axes of a workgroup tile.
 */
using TileShape = ArrayShape;

/**
 * @brief Element encoding of a workgroup tile.
 */
using TileType = ScalarType;

/**
 * @brief Materialize a per-lane result in fresh storage with a fixed shape.
 * @param shape One to five positive extents with at most 64 elements.
 * @param value Scalar, FP32 vector or FP32 matrix per lane. Only the logical lanes contribute.
 * @return New shared tile.
 * @throws std::logic_error For invalid operations or exhausted shared storage.
 */
[[nodiscard]] Value TileFromLanes(const TileShape& shape, Value value);

/**
 * @brief Allocate uninitialized shared storage for one workgroup.
 * @param shape One to five positive extents with at most 64 elements in total.
 * @param type Element representation.
 * @return Mutable handle. Assign every element before its first read.
 * @throws std::logic_error For invalid shape, type, capacity or recording scope.
 */
[[nodiscard]] Value TileEmpty(const TileShape& shape, TileType type = TileType::F32);

/**
 * @brief Fill a shaped tile from the designated workgroup lane.
 * @param shape One to five positive dimensions with a product up to 64.
 * @param value Floating value in each lane.
 * @param index Uniform unsigned lane to broadcast.
 * @return Shared tile containing the selected value in every element.
 * @throws std::logic_error For invalid shapes, types or nonuniform participation.
 */
[[nodiscard]] Value TileFromThread(const TileShape& shape, Value value, Value index);

/**
 * @brief Inspect the shape at recording time.
 * @param tile Shared tile or distributed register.
 * @return Logical dimensions. A register tile is a vector of 64 elements.
 * @throws std::logic_error For invalid tile operands.
 */
[[nodiscard]] TileShape TileShapeOf(Value tile);

/**
 * @brief Read a snapshot into consecutive lanes in logical order.
 * @param tile Shared tile, view or distributed register.
 * @return One scalar, vector or matrix per lane, padded with zeros after the final element.
 * @throws std::logic_error For invalid tile operands or divergent participation.
 */
[[nodiscard]] Value TileRead(Value tile);

/**
 * @brief Reinterpret a dense tile in row-major order without changing its element count.
 * @param tile Shared tile or distributed register promoted to a new shared allocation.
 * @param shape One to five dimensions. One dimension may be inferred using -1.
 * @return Mutable alias of the shared storage.
 * @throws std::logic_error For incompatible size, noncontiguous layout or invalid operands.
 */
[[nodiscard]] Value TileReshape(Value tile, const TileShape& shape);

/**
 * @brief Alias a strided window or index leading axes of a shared tile.
 * @param tile Source tile. A register input is promoted to new shared storage.
 * @param offset Nonnegative starting coordinates.
 * @param shape Output extents. Omit to index leading axes and retain the remaining axes.
 * @param step Optional nonzero signed steps for an explicit window.
 * @return Mutable alias, including reversed windows for negative steps.
 * @throws std::logic_error For rank, stride, bounds or scope errors.
 */
[[nodiscard]] Value TileView(
    Value            tile,
    const TileShape& offset,
    const TileShape& shape = {},
    const TileShape& step  = {});

/**
 * @brief Remove unit axes without changing the surviving strides.
 * @param tile Source tile. A register input is promoted to new shared storage.
 * @param axes Optional axes, counting negative indices from the end. Empty removes all unit axes.
 * @return Mutable alias of the input storage.
 * @throws std::logic_error For invalid axes, nonunit extents or invalid operands.
 */
[[nodiscard]] Value TileSqueeze(Value tile, const TileShape& axes = {});

/**
 * @brief Copy a tile into a checked destination window with snapshot semantics.
 * @param destination Mutable shared tile or alias.
 * @param source Tile of matching rank and element type.
 * @param offset Starting coordinates in the destination, defaulting to the origin.
 * @throws std::logic_error For invalid types, layouts, bounds or graph operations.
 */
void TileAssign(Value destination, Value source, const TileShape& offset = {});

/**
 * @brief Convert every tile element to the requested scalar representation.
 * @param tile Shared or register tile.
 * @param type Target type. Unsigned conversion uses ToUInt saturation.
 * @return Converted tile of the same shape, with independent shared storage for views.
 * @throws std::logic_error For invalid operands or unsupported types.
 */
[[nodiscard]] Value TileAsType(Value tile, TileType type);

/**
 * @brief Apply a pure unary expression to every element.
 * @param tile Input register or shared tile.
 * @param operation Scalar function called during recording.
 * @return Independent result of the same shape.
 * @throws std::logic_error For an empty callback, invalid result or invalid operands.
 */
[[nodiscard]] Value TileMap(Value tile, const std::function<Value(Value)>& operation);

/**
 * @brief Apply a pure binary expression element by element.
 * @param left First input tile.
 * @param right Second input of identical shape.
 * @param operation Scalar function called during recording.
 * @return Independent result of the same shape.
 * @throws std::logic_error For an empty callback, shape mismatch or invalid operands.
 */
[[nodiscard]] Value
TileMap(Value left, Value right, const std::function<Value(Value, Value)>& operation);

/**
 * @brief Apply a variadic map to three through eight tiles of identical shape.
 * @param tiles Input tiles in argument order, borrowed only during recording.
 * @param operation Scalar function invoked once with borrowed register snapshots.
 * @return Register result or independent shared tile when any argument is shared.
 * @throws std::logic_error For incompatible shapes, argument count, callback or result.
 */
[[nodiscard]] Value TileMap(
    std::span<const Value>                              tiles,
    const std::function<Value(std::span<const Value>)>& operation);

/**
 * @brief Apply an inline variadic map to three through eight tiles of identical shape.
 * @param tiles Input tiles in argument order, borrowed only during recording.
 * @param operation Scalar function invoked once with borrowed register snapshots.
 * @return Register result or independent shared tile when any argument is shared.
 * @throws std::logic_error For incompatible shapes, argument count, callback or result.
 */
[[nodiscard]] Value TileMap(
    std::initializer_list<Value>                        tiles,
    const std::function<Value(std::span<const Value>)>& operation);

/**
 * @brief Reduce one dimension of a tile without including padding.
 * @param tile Shared or register tile.
 * @param axis Zero-based axis in logical order.
 * @param combine Pure associative expression preserving the element type.
 * @return A shared tile with the reduced axis removed, or a one-element vector for rank one.
 * @throws std::logic_error For invalid axis, function, result type or tile operands.
 */
[[nodiscard]] Value
TileReduce(Value tile, int axis, const std::function<Value(Value, Value)>& combine);

/**
 * @brief Sum along an axis and propagate each output weight to its entire source line.
 * @param tile Shared or register tile.
 * @param axis Zero-based reduction dimension.
 * @return A shared tile with the axis removed.
 * @throws std::logic_error For an invalid axis, scope or storage type.
 */
[[nodiscard]] Value TileSum(Value tile, int axis);

/**
 * @brief Gather an element, matrix row or component by multidimensional coordinates.
 * @param tile Shared tile with matching rank.
 * @param coordinates Unsigned tile coordinates followed by optional element indices.
 * @return Selected element or zero outside the tile.
 * @throws std::logic_error For invalid rank, index type or recording scope.
 */
[[nodiscard]] Value TileExtract(Value tile, std::span<const Value> coordinates);

/**
 * @brief Gather a tile element or a component with inline coordinates.
 * @param tile Shared tile with scalar, vector or matrix elements.
 * @param coordinates Tile axes followed by an optional vector index or matrix row and column.
 * @return Selected value or zero outside the tile or element.
 * @throws std::logic_error For invalid rank, index type or recording scope.
 */
[[nodiscard]] inline Value TileExtract(Value tile, std::initializer_list<Value> coordinates) {
    return TileExtract(tile, std::span<const Value>(coordinates));
}

}  // namespace XOS::Parallix

#endif
