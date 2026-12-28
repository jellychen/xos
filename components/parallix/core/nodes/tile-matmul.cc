/**
 * @file tile-matmul.cc
 * @brief Contract two workgroup matrices with ordered fused products and seeded adjoints.
 */

#include "tile.h"

#include "linear-access.h"
#include "tile-access.h"
#include "tile-planes.h"
#include "tile-view.h"
#include "../dispatch.h"
#include "../ir/recording.h"

#include <array>
#include <optional>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Resolve a rank-two view or the implicit full register layout.
 * @param matrix Shared tile or one scalar per thread.
 * @return Logical rows and columns, checked before any shared writes.
 * @throws std::invalid_argument For complex tiles or incorrect rank.
 * @throws std::logic_error For invalid graph handles.
 */
TileShape MatrixShape(Value matrix) {
    /*
     * Warp registers vector pairs solely to issue a type error for
     * complex products. Never treat them as two independent real tiles.
     */
    const auto planes = Detail::PlanesOf(matrix);
    if (planes || Detail::IsLinear(matrix)) {
        const auto pair    = planes ? nullptr : Detail::ReadLinear(matrix);
        const auto rows    = planes ? planes->rows_ : pair->rows_;
        const auto columns = planes ? planes->columns_ : pair->columns_;
        if (rows == 2 && !columns) {
            throw std::invalid_argument(
                "tile_matmul() does not support complex tiles (vec2h, vec2f, vec2d). Complex "
                "matrix "
                "multiplication is not implemented; use real float tiles (float16, bfloat16, "
                "float32, or float64).");
        }
        throw std::invalid_argument("Expected a matrix tile");
    }
    if (!Detail::IsTile(matrix)) {
        return {8, 8};
    }
    const auto shape = TileShapeOf(matrix);
    if (shape.size() != 2) {
        throw std::invalid_argument("Expected a rank-two tile");
    }
    return shape;
}

/**
 * @brief Scale a dot product and accumulate into a fresh adjoint when requested.
 * @param value Scalar in the active recording.
 * @param scale Real coefficient, outside the differentiated operands.
 * @param gradient Add to a zeroed gradient array, including its positive zero sign.
 * @return Scaled value in FP32.
 * @throws std::logic_error For invalid coefficients or graph operations.
 */
Value Scale(Value value, float scale, bool gradient) {
    const auto result = scale == 1.f ? value : value * Constant(scale);
    return gradient ? result + Constant(0) : result;
}

/**
 * @brief Record a contiguous product using a pair of workgroup scratch planes.
 * @param a Left plane, captured before a possible destination write.
 * @param b Right plane, captured before a possible destination write.
 * @param m Logical output rows.
 * @param k Shared contraction dimension.
 * @param n Logical output columns.
 * @param alpha Product coefficient applied after the last fused step.
 * @param ta Address the first operand as a transpose.
 * @param tb Address the second operand as a transpose.
 * @param gradient Accumulate this result into a fresh input adjoint.
 * @return One distributed result lane, zero outside the output footprint.
 * @throws std::logic_error For invalid graph operands or divergent execution.
 */
Value Product(
    Value    a,
    Value    b,
    unsigned m,
    unsigned k,
    unsigned n,
    float    alpha,
    bool     ta       = false,
    bool     tb       = false,
    bool     gradient = false) {
    /*
     * The first two planes are reserved for temporary exchanges. Publish
     * both operands once, then all k iterations can run without a barrier.
     */
    auto& graph = Detail::Recording::Current();
    (void)graph.ReserveGroup(0);
    const auto lane    = TileLane();
    const auto barrier = [&] { graph.Append(Op::GROUP_BARRIER, "void", {}, 0); };
    const auto load    = [&](Value address) {
        return AsFloat(graph.Append(Op::GROUP_LOAD, "u32", std::array{address}, 0));
    };
    graph.Append(Op::GROUP_STORE, "void", std::array{lane, AsUInt(a)}, 0);
    graph.Append(Op::GROUP_STORE, "void", std::array{UInt(kGroupSize) + lane, AsUInt(b)}, 0);
    barrier();

    /*
     * Map idle lanes to a valid dot product so no speculative load can
     * cross a plane boundary. Use FP32 FMA in increasing inner order.
     */
    const auto live  = lane < UInt(m * n);
    const auto index = Select(live, lane, UInt(0));
    const auto row = index / UInt(n), col = index % UInt(n);
    const auto zero = Constant(0);
    auto       sum  = zero;
    for (unsigned j = 0; j < k; ++j) {
        const auto x = ta ? UInt(j * m) + row : row * UInt(k) + UInt(j);
        const auto y = tb ? col * UInt(k) + UInt(j) : UInt(j * n) + col;
        sum          = Fma(load(x), load(UInt(kGroupSize) + y), sum);
    }
    barrier();
    const auto result = Select(live, Scale(sum, alpha, gradient), zero);

    /*
     * Reverse a transpose by swapping operand order and transposing the
     * seed. Reuse the contraction rule so nested derivatives stay on device.
     */
    return graph.WithPullbacks(std::array{a, b}, result, [=](Value seed) {
        const auto da = ta ? Product(b, seed, k, n, m, alpha, tb, true, true)
                           : Product(seed, b, m, n, k, alpha, false, !tb, true);
        const auto db = tb ? Product(seed, a, n, m, k, alpha, true, ta, true)
                           : Product(a, seed, k, m, n, alpha, !ta, false, true);
        return std::vector<Value>{da, db};
    });
}

/**
 * @brief Check shapes, snapshot operands and optionally update an existing tile.
 * @param left Left input matrix.
 * @param right Right input matrix.
 * @param out Optional previous output or destination.
 * @param alpha Product multiplier.
 * @param beta Previous output multiplier. Both signs of zero bypass the read.
 * @param update Write into the supplied shared destination.
 * @return New product or the updated shared handle.
 * @throws std::logic_error For invalid dimensions, types, scope or capacity.
 */
Value Multiply(
    Value                left,
    Value                right,
    std::optional<Value> out,
    float                alpha,
    float                beta,
    bool                 update) {
    const auto      aShape = MatrixShape(left);
    const auto      bShape = MatrixShape(right);
    const TileShape shape{aShape[0], bShape[1]};
    if (aShape[1] != bShape[0] || shape[0] * shape[1] > static_cast<int>(kGroupSize) ||
        (out && MatrixShape(*out) != shape)) {
        throw std::invalid_argument("Incompatible tile_matmul dimensions");
    }
    if (update && (!out || !Detail::IsTile(*out))) {
        throw std::invalid_argument("In-place tile_matmul requires a shared destination");
    }

    /*
     * Capture every live source before writing through a possibly aliased
     * view. A zero beta must also accept a completely uninitialized tile.
     */
    const auto a = Tile(left), b = Tile(right);
    auto       result = Product(a, b, shape[0], aShape[1], shape[1], alpha);
    if (out && beta != 0.f) {
        const auto c        = Tile(*out);
        const auto combined = result + Scale(c, beta, false);
        result              = Detail::Recording::Current().WithPullbacks(
            std::array{result, c}, combined, [beta](Value seed) {
                return std::vector<Value>{seed, Scale(seed, beta, true)};
            });
    }
    if (update) {
        Detail::WriteTileLanes(*out, result);
        return *out;
    }
    const bool shared =
        Detail::IsTile(left) || Detail::IsTile(right) || (out && Detail::IsTile(*out));
    return shared ? TileFromLanes(shape, result) : result;
}

}  // namespace

/**
 * @brief Multiply two rectangular FP32 tiles or two distributed 8 by 8 matrices.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @return A new M by N tile, or a scalar per lane for two register matrices.
 * @throws std::logic_error For incompatible shapes, types or group participation.
 */
Value TileMatMul(Value left, Value right) {
    return Multiply(left, right, std::nullopt, 1, 0, false);
}

/**
 * @brief Scale a rectangular product after its last fused accumulation.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @param alpha Constant product multiplier.
 * @return A new FP32 result, preserving the input representation.
 * @throws std::logic_error For invalid operands, coefficients or execution scope.
 */
Value TileMatMul(Value left, Value right, float alpha) {
    return Multiply(left, right, std::nullopt, alpha, 0, false);
}

/**
 * @brief Add a matrix product to an accumulator without changing its storage.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @param accumulator Matrix of shape M by N.
 * @return A new FP32 result, independent of the accumulator.
 * @throws std::logic_error For invalid operands or execution scope.
 */
Value TileMatMul(Value left, Value right, Value accumulator) {
    return Multiply(left, right, accumulator, 1, 1, false);
}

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
Value TileMatMul(Value left, Value right, Value accumulator, float alpha, float beta) {
    return Multiply(left, right, accumulator, alpha, beta, false);
}

/**
 * @brief Write a scaled product plus the scaled old output to a shared tile.
 * @param left Matrix of shape M by K.
 * @param right Matrix of shape K by N.
 * @param out Shared FP32 matrix of shape M by N, possibly a view.
 * @param alpha Product coefficient.
 * @param beta Old output coefficient. Zero permits uninitialized output.
 * @throws std::logic_error For invalid operands, coefficients or execution scope.
 */
void TileMatMulInplace(Value left, Value right, Value out, float alpha, float beta) {
    (void)Multiply(left, right, out, alpha, beta, true);
}

}  // namespace XOS::Parallix
