/**
 * @file tile-factor.cc
 * @brief Distribute each matrix and its right-hand sides over one workgroup.
 */

#include "tile-factor.h"
#include "scalar.h"
#include "tile-access.h"
#include "tile-pivot.h"
#include "tile-view.h"

#include "../dispatch.h"
#include "../ir/recording.h"

#include <array>
#include <stdexcept>

namespace XOS::Parallix {

namespace {

/**
 * @brief Number of rows and columns per workgroup.
 */
constexpr std::uint32_t kSide = 8;
static_assert(kGroupSize == kSide * kSide);

/**
 * @brief Validate a compile-time triangle selector.
 * @param upper Optional unsigned literal. Zero selects lower and one selects upper.
 * @return True for an upper-triangular factor.
 * @throws std::invalid_argument For a dynamic or invalid selector.
 * @throws std::logic_error For a foreign graph expression.
 */
bool UseUpper(std::optional<Value> upper) {
    if (!upper) {
        return false;
    }
    const auto& mode = Detail::Recording::Current().Resolve(*upper);
    if (mode.op_ != Op::UINT || mode.data_ > 1) {
        throw std::invalid_argument(
            "Triangle selection requires UInt(0) for lower or UInt(1) for upper");
    }
    return mode.data_ == 1;
}

/**
 * @brief Resolve the legacy full register matrix or a shaped square view.
 * @param matrix Shared matrix or one f32 register per lane.
 * @return Matrix order from one through eight.
 * @throws std::logic_error For an invalid rank, shape or recording.
 */
unsigned Order(Value matrix) {
    if (!Detail::IsTile(matrix)) {
        return kSide;
    }
    const auto shape = TileShapeOf(matrix);
    if (shape.size() != 2 || shape[0] != shape[1] || shape[0] > static_cast<int>(kSide)) {
        throw std::invalid_argument("Expected a square factor with at most eight rows");
    }
    return static_cast<unsigned>(shape[0]);
}

/**
 * @brief Check both vector and multiple-column right-hand sides.
 * @param rhs Shared view or full register matrix.
 * @param side Validated matrix order.
 * @return Number of independent systems in the group.
 * @throws std::logic_error For incompatible rank, shape or recording.
 */
unsigned Columns(Value rhs, unsigned side) {
    if (!Detail::IsTile(rhs)) {
        if (side != kSide) {
            throw std::invalid_argument("A register RHS requires an 8 by 8 factor");
        }
        return kSide;
    }
    const auto shape = TileShapeOf(rhs);
    if (shape.size() > 2 || shape[0] != static_cast<int>(side)) {
        throw std::invalid_argument("Expected a vector or matrix with one row per factor row");
    }
    return shape.size() == 1 ? 1u : static_cast<unsigned>(shape[1]);
}

/**
 * @brief Publish packed results using the layout of the corresponding operand.
 * @param operand Input matrix or right-hand side.
 * @param value One scalar result per lane.
 * @return Fresh shared tile for a shaped operand, otherwise the register result.
 * @throws std::logic_error For invalid scalar operands or insufficient shared storage.
 */
Value Publish(Value operand, Value value) {
    return Detail::IsTile(operand) ? TileFromLanes(TileShapeOf(operand), value) : value;
}

/**
 * @brief Read an in-place operand once before the first exchange.
 * @param target Shared tile or mutable register.
 * @return Packed snapshot.
 * @throws std::logic_error For an invalid target or scope.
 */
Value ReadTarget(Value target) {
    return Detail::IsTile(target) ? Tile(target) : Tile(target.Get());
}

/**
 * @brief Publish a completed in-place operation without allocating another shared tile.
 * @param target Mutable register or shared view.
 * @param value Packed result.
 * @throws std::logic_error For an invalid target or scope.
 */
void Replace(Value target, Value value) {
    if (Detail::IsTile(target)) {
        Detail::WriteTileLanes(target, value);
    } else {
        target.Set(value);
    }
}

/**
 * @brief Exchange one triangular column with each row and column of the trailing block.
 * @param matrix Distributed positive-definite input.
 * @param upper Read and write the upper triangle when true.
 * @param side Dimension of the packed square matrix.
 * @return One factor element in the selected triangle, zero elsewhere.
 * @throws std::logic_error For invalid graph operands or divergent participation.
 */
Value Factor(Value matrix, bool upper, unsigned side) {
    /*
     * Map upper storage to logical lower coordinates without moving the tile.
     * Ignore the opposite triangle before performing any arithmetic.
     */
    const auto lane   = TileLane();
    const auto row    = upper ? lane % UInt(side) : lane / UInt(side);
    const auto column = upper ? lane / UInt(side) : lane % UInt(side);
    const auto zero   = Constant(0);
    auto       work   = Select(column <= row, matrix, zero);

    /*
     * Updating trailing entries in pivot order preserves scalar subtraction
     * order. A pivot takes one broadcast and at most two peer reads.
     */
    for (std::uint32_t k = 0; k < side; ++k) {
        const auto pivot    = Sqrt(TileExtract(work, UInt(k * (side + 1))));
        const auto diagonal = (row ^ UInt(k)) < UInt(1);
        const auto current  = (column ^ UInt(k)) < UInt(1);
        if (k + 1 == side) {
            work = Select(current, Select(diagonal, pivot, zero), work);
            break;
        }
        const auto scaled = work * (1.0f / pivot);
        const auto entry  = [&](Value i) {
            const auto index = upper ? UInt(k * side) + i : i * UInt(side) + UInt(k);
            return TileExtract(scaled, index);
        };
        const auto a    = entry(row);
        const auto b    = entry(column);
        const auto next = Select(UInt(k) < column, work - a * b, work);
        work            = Select(current, Select(diagonal, pivot, scaled), next);
    }
    return Select(column <= row, work, zero);
}

/**
 * @brief Solve a triangular system with independent right-hand sides.
 * @param matrix Row-major coefficient tile with a nonzero diagonal.
 * @param rhs Right-hand side tile, one system per column.
 * @param backward Solve from the last row to the first when true.
 * @param transpose Read the coefficient matrix in transposed order when true.
 * @param side Order of the triangular factor.
 * @param columns Number of right-hand sides.
 * @return Solution columns stored in the same layout as the input.
 * @throws std::logic_error For invalid graph operands or divergent participation.
 */
Value Substitute(
    Value    matrix,
    Value    rhs,
    bool     backward,
    bool     transpose,
    unsigned side,
    unsigned columns) {
    /*
     * Every column uses the diagonal of its row. The scalar Warp fallback
     * leaves the residual unchanged if an input pivot is exactly zero.
     */
    const auto lane     = TileLane();
    const auto row      = lane / UInt(columns);
    const auto column   = lane % UInt(columns);
    const auto diagonal = TileExtract(matrix, row * UInt(side + 1));
    const auto divisor =
        Select((AsUInt(diagonal) & UInt(0x7fffffffu)) < UInt(1), Constant(1), diagonal);
    auto                     residual = rhs;
    auto                     result   = rhs;
    std::array<Value, kSide> contributions{};

    /*
     * Forward substitution immediately consumes each completed row.
     * Backward substitution retains products in registers so each row
     * subtracts them in ascending column order, matching the CPU oracle.
     */
    for (std::uint32_t step = 0; step < side; ++step) {
        const auto k = backward ? side - 1 - step : step;
        if (backward) {
            residual = rhs;
            for (auto j = k + 1; j < side; ++j) {
                residual = residual - contributions[j];
            }
        }
        const auto value = residual / divisor;
        result           = Select((row ^ UInt(k)) < UInt(1), value, result);
        if (step + 1 < side) {
            const auto index       = transpose ? UInt(k * side) + row : row * UInt(side) + UInt(k);
            const auto coefficient = TileExtract(matrix, index);
            const auto solved      = TileExtract(value, UInt(k * columns) + column);
            const auto product     = coefficient * solved;
            if (backward) {
                contributions[k] = product;
            } else {
                residual = residual - product;
            }
        }
    }
    return result;
}

/**
 * @brief Differentiate the selected triangle of a symmetric Cholesky factorization.
 * @param factor Forward snapshot in the user-selected orientation.
 * @param seed Packed cotangent of the factor.
 * @param upper True for an upper factor.
 * @param side Order of the factor.
 * @return Cotangent on the original stored triangle, zero elsewhere.
 * @throws std::logic_error For invalid group participation or operands.
 */
Value FactorGradient(Value factor, Value seed, bool upper, unsigned side) {
    const auto lane     = TileLane();
    const auto row      = lane / UInt(side);
    const auto col      = lane % UInt(side);
    const auto stored   = upper ? row <= col : col <= row;
    const auto reversed = col * UInt(side) + row;
    auto       sum      = Constant(0);
    /*
     * Form L^T dL or dU U^T. Mirror the stored triangle before the two
     * transposed solves. The intermediate transpose fixes rounding order.
     */
    for (unsigned k = 0; k < side; ++k) {
        const auto left  = upper ? TileExtract(seed, row * UInt(side) + UInt(k))
                                 : TileExtract(factor, UInt(k * side) + row);
        const auto right = upper ? TileExtract(factor, col * UInt(side) + UInt(k))
                                 : TileExtract(seed, UInt(k * side) + col);
        sum              = sum + left * right;
    }
    const auto symmetric = Select(stored, sum, TileExtract(sum, reversed));
    const auto first     = Substitute(factor, symmetric, true, !upper, side, side);
    const auto second = Substitute(factor, TileExtract(first, reversed), true, !upper, side, side);
    const auto scale  = Select((row ^ col) < UInt(1), Constant(0.5f), Constant(1));
    return Select(stored, Constant(0) + scale * second, Constant(0));
}

/**
 * @brief Build a lower solve and its joint matrix and RHS reverse rule.
 * @param matrix Packed lower triangular factor.
 * @param rhs Packed right-hand sides.
 * @param side Order of the factor.
 * @param columns Number of right-hand sides.
 * @return Solution in row-major order.
 * @throws std::logic_error For invalid register snapshots or group participation.
 */
Value Lower(Value matrix, Value rhs, unsigned side, unsigned columns) {
    const auto solved = Substitute(matrix, rhs, false, false, side, columns);
    return Detail::Recording::Current().WithPullbacks(
        std::array{matrix, rhs}, solved, [=](Value seed) {
            /*
             * L^T W = dX. The coefficient gradient is -tril(W X^T).
             * Accumulate columns in source order, including vector RHS.
             */
            const auto w   = Substitute(matrix, seed, true, true, side, columns);
            const auto row = TileLane() / UInt(side);
            const auto col = TileLane() % UInt(side);
            auto       sum = Constant(0);
            for (unsigned k = 0; k < columns; ++k) {
                const auto left  = TileExtract(w, row * UInt(columns) + UInt(k));
                const auto right = TileExtract(solved, col * UInt(columns) + UInt(k));
                sum              = sum + left * right;
            }
            const auto zero = Constant(0);
            return std::vector<Value>{Select(col <= row, zero - sum, zero), zero + w};
        });
}

/**
 * @brief Preserve the register interface or return three independently shaped shared tiles.
 * @param matrix Original shaped input or one scalar per lane.
 * @param symmetric Select block LDLT instead of row-pivoted LU.
 * @param upper Read the upper triangle for symmetric inputs.
 * @return Packed factors, signed pivot words and singularity status.
 * @throws std::logic_error For invalid shapes, divergent access or exhausted shared storage.
 */
std::array<Value, 3> PivotFactor(Value matrix, bool symmetric, bool upper) {
    const auto side   = Order(matrix);
    const auto result = Detail::TilePivot(Tile(matrix), side, symmetric, upper);
    if (!Detail::IsTile(matrix)) {
        return result;
    }
    return {
        Publish(matrix, result[0]),
        TileFromLanes({static_cast<int>(side)}, result[1]),
        TileFromLanes({1}, result[2])};
}

}  // namespace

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
std::array<Value, 3> TileLu(Value matrix) {
    return PivotFactor(matrix, false, false);
}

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
std::array<Value, 3> TileLdlt(Value matrix, std::optional<Value> upper) {
    return PivotFactor(matrix, true, UseUpper(upper));
}

/**
 * @brief Compute a triangular Cholesky factor.
 * @param matrix Square positive-definite f32 matrix of order 1 to 8 or full register matrix.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @return The triangular factor with zeros outside the selected triangle.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
Value TileCholesky(Value matrix, std::optional<Value> upper) {
    const auto side       = Order(matrix);
    const auto transposed = UseUpper(upper);
    const auto input      = Tile(matrix);
    const auto result     = Factor(input, transposed, side);
    const auto output     = Detail::Recording::Current().WithPullback(
        input, result, [=](Value seed) { return FactorGradient(result, seed, transposed, side); });
    return Publish(matrix, output);
}

/**
 * @brief Compute a triangular Cholesky factor in place.
 * @param matrix Symmetric positive-definite matrix, supplied as a square shared view or full f32
 * Local.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 * @param zeroOpposite Clear the unused triangle when true, otherwise preserve its values.
 */
void TileCholeskyInplace(Value matrix, std::optional<Value> upper, bool zeroOpposite) {
    const auto side       = Order(matrix);
    const auto transposed = UseUpper(upper);
    const auto input      = ReadTarget(matrix);
    auto       result     = Factor(input, transposed, side);
    if (!zeroOpposite) {
        const auto row = TileLane() / UInt(side);
        const auto col = TileLane() % UInt(side);
        result         = Select(transposed ? row <= col : col <= row, result, input);
    }
    Replace(matrix, result);
}

/**
 * @brief Solve one or more systems using a Cholesky factor.
 * @param matrix Square f32 factor of order 1 to 8 or full register matrix.
 * @param rhs Matching f32 vector, matrix of columns or full register tile.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @return The solution tile.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
Value TileCholeskySolve(Value matrix, Value rhs, std::optional<Value> upper) {
    const auto side         = Order(matrix);
    const auto columns      = Columns(rhs, side);
    const auto transposed   = UseUpper(upper);
    const auto input        = Tile(matrix);
    const auto intermediate = Substitute(input, Tile(rhs), false, transposed, side, columns);
    return Publish(rhs, Substitute(input, intermediate, true, !transposed, side, columns));
}

/**
 * @brief Solve one or more systems using a Cholesky factor in place.
 * @param matrix Square f32 factor of order 1 to 8 or full register matrix.
 * @param rhs Mutable f32 vector, matrix of columns or full Local register tile.
 * @param upper Optional UInt(1) for upper storage. The default is lower storage.
 * @throws std::invalid_argument For a dynamic or unsupported triangle selector.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 * @details Shared views update all aliases. Read a Local result with Get().
 */
void TileCholeskySolveInplace(Value matrix, Value rhs, std::optional<Value> upper) {
    const auto side         = Order(matrix);
    const auto columns      = Columns(rhs, side);
    const auto transposed   = UseUpper(upper);
    const auto input        = Tile(matrix);
    const auto intermediate = Substitute(input, ReadTarget(rhs), false, transposed, side, columns);
    Replace(rhs, Substitute(input, intermediate, true, !transposed, side, columns));
}

/**
 * @brief Solve one or more systems using a lower-triangular factor.
 * @param matrix Lower-triangular matrix of order 1 to 8. A zero pivot preserves the residual.
 * @param rhs Matching f32 vector, matrix of columns or full register tile.
 * @return The solution tile.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
Value TileLowerSolve(Value matrix, Value rhs) {
    const auto side    = Order(matrix);
    const auto columns = Columns(rhs, side);
    return Publish(rhs, Lower(Tile(matrix), Tile(rhs), side, columns));
}

/**
 * @brief Solve one or more systems using a lower-triangular factor in place.
 * @param matrix Lower-triangular matrix of order 1 to 8. A zero pivot preserves the residual.
 * @param rhs Mutable f32 vector, matrix of columns or full Local register tile.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 * @details Shared views update all aliases. Read a Local result with Get().
 */
void TileLowerSolveInplace(Value matrix, Value rhs) {
    const auto side    = Order(matrix);
    const auto columns = Columns(rhs, side);
    Replace(rhs, Substitute(Tile(matrix), ReadTarget(rhs), false, false, side, columns));
}

/**
 * @brief Solve one or more systems using an upper-triangular factor.
 * @param matrix Upper-triangular matrix of order 1 to 8. A zero pivot preserves the residual.
 * @param rhs Matching f32 vector, matrix of columns or full register tile.
 * @return The solution tile.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
Value TileUpperSolve(Value matrix, Value rhs) {
    const auto side    = Order(matrix);
    const auto columns = Columns(rhs, side);
    return Publish(rhs, Substitute(Tile(matrix), Tile(rhs), true, false, side, columns));
}

/**
 * @brief Solve one or more systems using an upper-triangular factor in place.
 * @param matrix Upper-triangular matrix of order 1 to 8. A zero pivot preserves the residual.
 * @param rhs Mutable f32 vector, matrix of columns or full Local register tile.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 * @details Shared views update all aliases. Read a Local result with Get().
 */
void TileUpperSolveInplace(Value matrix, Value rhs) {
    const auto side    = Order(matrix);
    const auto columns = Columns(rhs, side);
    Replace(rhs, Substitute(Tile(matrix), ReadTarget(rhs), true, false, side, columns));
}

}  // namespace XOS::Parallix
