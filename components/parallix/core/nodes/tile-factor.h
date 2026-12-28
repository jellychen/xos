/**
 * @file tile-factor.h
 * @brief Factor and solve small systems over shared and distributed f32 tiles.
 */

#ifndef PARALLIX_CORE_NODES_TILE_FACTOR_H
#define PARALLIX_CORE_NODES_TILE_FACTOR_H

#include "tile.h"

#include <array>
#include <optional>

namespace XOS::Parallix {

/**
 * @brief Factor a square matrix with partial row pivoting.
 * @param matrix Square f32 tile of order 1 to 8, or a full 8 by 8 register matrix.
 * @return Packed unit-lower and upper factors, zero-based u32 swaps,
 * and the first one-based zero pivot or zero on success.
 * @details A shared input returns factors of the same shape, a pivot vector and a singleton
 * status tile. Register inputs return one factor per lane, pivots in the first eight lanes
 * and status replicated across the group.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
[[nodiscard]] std::array<Value, 3> TileLu(Value matrix);

/**
 * @brief Factor a square symmetric matrix with one- and two-row pivots.
 * @param matrix Square f32 tile of order 1 to 8, or a full 8 by 8 register matrix.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @return Packed triangular and block diagonal factors, swaps in lanes 0 through 7, and
 * the first one-based zero pivot on every lane, or zero on success. A coupled pivot p
 * occupies two consecutive words containing -(p+1) encoded in two's complement.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @details A shared input returns factors of the same shape, a pivot vector and a singleton
 * status tile. Register inputs return one factor per lane, pivots in the first eight lanes
 * and status replicated across the group.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
[[nodiscard]] std::array<Value, 3> TileLdlt(
    Value                matrix,
    std::optional<Value> upper = std::nullopt);

/**
 * @brief Compute a triangular Cholesky factor.
 * @param matrix Square positive-definite f32 matrix of order 1 to 8 or full register matrix.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @return The triangular factor with zeros outside the selected triangle.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
[[nodiscard]] Value TileCholesky(Value matrix, std::optional<Value> upper = std::nullopt);

/**
 * @brief Compute a triangular Cholesky factor in place.
 * @param matrix Symmetric positive-definite matrix, supplied as a square shared view or full f32
 * Local.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 * @param zeroOpposite Clear the unused triangle when true, otherwise preserve its values.
 */
void TileCholeskyInplace(
    Value                matrix,
    std::optional<Value> upper        = std::nullopt,
    bool                 zeroOpposite = true);

/**
 * @brief Solve one or more systems using a Cholesky factor.
 * @param matrix Square f32 factor of order 1 to 8 or full register matrix.
 * @param rhs Matching f32 vector, matrix of columns or full register tile.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @return The solution tile.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
[[nodiscard]] Value
TileCholeskySolve(Value matrix, Value rhs, std::optional<Value> upper = std::nullopt);

/**
 * @brief Solve one or more systems using a Cholesky factor in place.
 * @param matrix Square f32 factor of order 1 to 8 or full register matrix.
 * @param rhs Mutable f32 vector, matrix of columns or full Local register tile.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 * @details Shared views update all aliases. Read a Local result with Get().
 */
void TileCholeskySolveInplace(Value matrix, Value rhs, std::optional<Value> upper = std::nullopt);

/**
 * @brief Solve one or more systems using a lower-triangular factor.
 * @param matrix Lower-triangular matrix of order 1 to 8. A zero pivot preserves the residual.
 * @param rhs Matching f32 vector, matrix of columns or full register tile.
 * @return The solution tile.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
[[nodiscard]] Value TileLowerSolve(Value matrix, Value rhs);

/**
 * @brief Solve one or more systems using a lower-triangular factor in place.
 * @param matrix Lower-triangular matrix of order 1 to 8. A zero pivot preserves the residual.
 * @param rhs Mutable f32 vector, matrix of columns or full Local register tile.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 * @details Shared views update all aliases. Read a Local result with Get().
 */
void TileLowerSolveInplace(Value matrix, Value rhs);

/**
 * @brief Solve one or more systems using an upper-triangular factor.
 * @param matrix Upper-triangular matrix of order 1 to 8. A zero pivot preserves the residual.
 * @param rhs Matching f32 vector, matrix of columns or full register tile.
 * @return The solution tile.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
[[nodiscard]] Value TileUpperSolve(Value matrix, Value rhs);

/**
 * @brief Solve one or more systems using an upper-triangular factor in place.
 * @param matrix Upper-triangular matrix of order 1 to 8. A zero pivot preserves the residual.
 * @param rhs Mutable f32 vector, matrix of columns or full Local register tile.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 * @details Shared views update all aliases. Read a Local result with Get().
 */
void TileUpperSolveInplace(Value matrix, Value rhs);

}  // namespace XOS::Parallix

#endif
