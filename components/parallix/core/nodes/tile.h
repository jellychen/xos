/**
 * @file tile.h
 * @brief Process 64 f32 elements per workgroup. Tail loads supply zero and stores skip padding.
 */

#ifndef PARALLIX_CORE_NODES_TILE_H
#define PARALLIX_CORE_NODES_TILE_H

#include "index.h"
#include "../ir/kernel.h"

#include <array>

namespace XOS::Parallix {

/**
 * @brief Identify the current thread within a flat workgroup.
 * @return Unsigned index within the current block, starting at zero.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileLane();

/**
 * @brief Evaluate an ordered butterfly reduction.
 * @param value Register or shared f32 or u32 tile. Padding is excluded.
 * @param combine Pure associative binary operation on two elements.
 * @return One scalar result replicated to every lane.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileReduce(Value value, const std::function<Value(Value, Value)>& combine);

/**
 * @brief Collect one floating register per lane or read a shared tile snapshot.
 * @param value Floating value supplied by the current lane.
 * @return Current distributed element.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value Tile(Value value);

/**
 * @brief Return the element owned by this lane.
 * @param value One f32 element or unsigned query ID per lane.
 * @return Per-thread value with its original type.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value Untile(Value value);

/**
 * @brief Load the current block of 64 consecutive logical elements.
 * @param input Read-only float binding with a linear or strided layout.
 * @return Lane element or zero beyond the end of the input view.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileLoad(Value input);

/**
 * @brief Store one distributed element per lane, skipping padding on short views.
 * @param output Writable float binding.
 * @param value One f32 element per lane.
 * @throws std::logic_error For invalid graph operations.
 */
void TileStore(Value output, Value value);

/**
 * @brief Gather by absolute array indices or by group-relative tile indices.
 * @param input Read-only float binding or floating tile snapshot.
 * @param index Absolute array index or group-local lane index.
 * @return Lane element or zero for an out-of-bounds index.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileLoadIndexed(Value input, Value index);

/**
 * @brief Fill a distributed tile with positive zero.
 * @return Zero in every lane.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileZeros();

/**
 * @brief Fill a distributed tile with one.
 * @return One in every lane.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileOnes();

/**
 * @brief Replicate a uniform value throughout a tile.
 * @param value Scalar literal or launch parameter.
 * @return The same element in every lane.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileFull(Value value);

/**
 * @brief Generate the unit range from zero through 63.
 * @return Block-local index as a floating value.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileArange();

/**
 * @brief Read a lane from a complete tile. Each caller can choose a different index.
 * @param value One f32 element per lane.
 * @param index Unsigned block-local lane index.
 * @return Selected element or zero for an invalid lane.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileExtract(Value value, Value index);

/**
 * @brief Fill a tile from a specified thread within each workgroup.
 * @param value Floating value supplied by the current lane.
 * @param index Unsigned block-local lane index.
 * @return Selected thread value replicated for a uniform index.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileFromThread(Value value, Value index);

/**
 * @brief Broadcast the first element of a singleton tile to 64 lanes.
 * @param value Singleton tile stored in lane zero.
 * @return The first lane value in the entire workgroup.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileBroadcast(Value value);

/**
 * @brief Compute the tile sum in a fixed binary tree.
 * @param value One f32 element per lane.
 * @return Reduction result replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileSum(Value value);

/**
 * @brief Compute the inclusive prefix sum in six communication rounds.
 * @param value One f32 element per lane.
 * @return Prefix through the current element.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileScanInclusive(Value value);

/**
 * @brief Compute the tile minimum in a fixed binary tree.
 * @param value One f32 element per lane.
 * @return Reduction result replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileMin(Value value);

/**
 * @brief Compute the inclusive prefix minimum in six communication rounds.
 * @param value One f32 element per lane.
 * @return Prefix through the current element.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileScanMinInclusive(Value value);

/**
 * @brief Compute the tile maximum in a fixed binary tree.
 * @param value One f32 element per lane.
 * @return Reduction result replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileMax(Value value);

/**
 * @brief Compute the inclusive prefix maximum in six communication rounds.
 * @param value One f32 element per lane.
 * @return Prefix through the current element.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileScanMaxInclusive(Value value);

/**
 * @brief Compute the exclusive prefix sum.
 * @param value One f32 element per lane.
 * @return Sum of preceding elements, zero at the first lane.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileScanExclusive(Value value);

/**
 * @brief Find the first index of the tile minimum.
 * @param value One f32 element per lane.
 * @return Unsigned local index replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileArgMin(Value value);

/**
 * @brief Find the first index of the tile maximum.
 * @param value One f32 element per lane.
 * @return Unsigned local index replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileArgMax(Value value);

/**
 * @brief Contract the corresponding elements of two tiles.
 * @param left One f32 element per lane.
 * @param right One f32 element per lane.
 * @return Floating dot product replicated throughout the group.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileDot(Value left, Value right);

/**
 * @brief Add a scaled source tile to a destination tile.
 * @param alpha Scalar multiplier.
 * @param source One f32 element per lane.
 * @param destination Previous destination element.
 * @return Updated destination, leaving the input handle unchanged.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileAxpy(Value alpha, Value source, Value destination);

/**
 * @brief Transpose a shared matrix view or a distributed square matrix.
 * @param value Rank-two shared tile or row-major 8 by 8 register tile.
 * @return Mutable transposed alias for shared storage or a transposed lane snapshot.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileTranspose(Value value);

/**
 * @brief Multiply two rectangular FP32 tiles or two distributed 8 by 8 matrices.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @return A new M by N tile, or a scalar per lane for two register matrices.
 * @throws std::logic_error For incompatible shapes, types or group participation.
 */
[[nodiscard]] Value TileMatMul(Value left, Value right);

/**
 * @brief Scale a rectangular product after its last fused accumulation.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @param alpha Constant product multiplier.
 * @return A new FP32 result, preserving the input representation.
 * @throws std::logic_error For invalid operands, coefficients or execution scope.
 */
[[nodiscard]] Value TileMatMul(Value left, Value right, float alpha);

/**
 * @brief Add a matrix product to an accumulator without changing its storage.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @param accumulator Matrix of shape M by N.
 * @return A new FP32 result, independent of the accumulator.
 * @throws std::logic_error For invalid operands or execution scope.
 */
[[nodiscard]] Value TileMatMul(Value left, Value right, Value accumulator);

/**
 * @brief Combine a scaled matrix product and a scaled accumulator.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @param accumulator Matrix of shape M by N.
 * @param alpha Product coefficient.
 * @param beta Accumulator coefficient. Zero skips the accumulator read.
 * @return A new FP32 result without modifying the supplied matrices.
 * @throws std::logic_error For invalid operands, coefficients or execution scope.
 */
[[nodiscard]] Value TileMatMul(Value left, Value right, Value accumulator, float alpha, float beta);

/**
 * @brief Write a scaled product plus the scaled old output to a shared tile.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @param out Shared FP32 matrix of shape M by N, possibly a view.
 * @param alpha Product coefficient.
 * @param beta Old output coefficient. Zero permits uninitialized output.
 * @throws std::logic_error For invalid operands, coefficients or execution scope.
 */
void TileMatMulInplace(Value left, Value right, Value out, float alpha = 1, float beta = 1);

/**
 * @brief Add the first eight elements of a vector tile to the diagonal.
 * @param matrix Row-major 8 by 8 matrix.
 * @param diagonal Distributed vector containing the eight adjustments.
 * @return Updated matrix element.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Value TileDiagAdd(Value matrix, Value diagonal);

/**
 * @brief Sort finite keys and their payloads with a bitonic network.
 * @param keys Distributed floating keys.
 * @param values Payload paired with each key.
 * @return Sorted key and payload at the current lane.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::array<Value, 2> TileSort(Value keys, Value values);

}  // namespace XOS::Parallix

#endif
