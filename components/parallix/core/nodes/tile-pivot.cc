/**
 * @file tile-pivot.cc
 * @brief Factor small matrices with pivoting and differentiate the packed results.
 */

#include "tile-pivot.h"
#include "scalar.h"
#include "tile.h"

#include "../dispatch.h"
#include "../ir/recording.h"

namespace XOS::Parallix::Detail {

namespace {

/**
 * @brief Select a harmless divisor in unused branches of the graph.
 * @param x Candidate divisor.
 * @return One for a zero input, otherwise the given divisor.
 * @throws std::logic_error For invalid graph operands.
 */
Value Divisor(Value x) {
    return Select(0.0f < Abs(x), x, Constant(1));
}

/**
 * @brief Solve the coupled rows of a symmetric pivot block.
 * @param a First diagonal.
 * @param b Off-diagonal.
 * @param c Second diagonal.
 * @param x First entry of the right-hand side.
 * @param y Second entry of the right-hand side.
 * @return The two multipliers of the block.
 * @throws std::logic_error For invalid graph operands.
 */
std::array<Value, 2> SolveBlock(Value a, Value b, Value c, Value x, Value y) {
    /*
     * Eliminate with the larger leading coefficient. Scale each difference
     * separately so neither the numerator nor the denominator overflows.
     * The order also matters when the two scales are subsequently undone.
     */
    const auto first = Abs(b) <= Abs(a);
    const auto pivot = Select(first, a, b);
    const auto ratio = Select(first, b, a) / pivot;
    const auto half = Constant(0.5f), one = Constant(1);
    const auto large       = one < Max(Abs(x), Abs(y));
    const auto scaled      = one < Max(Abs(b), Abs(c));
    const auto top         = Select(large, half, one);
    const auto bottom      = Select(scaled, half, one);
    const auto numerator   = Select(first, y, x) * top - ratio * (Select(first, x, y) * top);
    const auto denominator = Select(first, c, b) * bottom - ratio * (Select(first, b, c) * bottom);
    const auto quotient    = numerator / denominator;
    const auto second =
        quotient * Select(large, Select(scaled, one, Constant(2)), Select(scaled, half, one));
    const auto other = Select(Abs(c) <= Abs(b), y / b - (c / b) * second, (y - c * second) / b);
    return {Select(first, x / pivot - ratio * second, other), second};
}

/**
 * @brief Prefer the explicit two by two inverse for ordinary forward pivots.
 * @param a First diagonal.
 * @param b Off-diagonal.
 * @param c Second diagonal.
 * @param x First right-hand side entry.
 * @param y Second right-hand side entry.
 * @return Two pivot multipliers with overflow-safe elimination when needed.
 * @throws std::logic_error For invalid graph operands.
 */
std::array<Value, 2> MultiplyBlock(Value a, Value b, Value c, Value x, Value y) {
    const auto det        = a * c - b * b;
    const auto reciprocal = 1.0f / Divisor(det);
    const auto d0 = c * reciprocal, d1 = a * reciprocal;
    const auto cross = Detail::NativeNegate(b) * reciprocal;
    const auto zero = Constant(0), one = Constant(1);
    const auto finite = Select(
        IsFinite(det),
        Select(IsFinite(d0), Select(IsFinite(d1), Select(IsFinite(cross), one, zero), zero), zero),
        zero);
    const auto direct   = zero < Select(zero < Abs(det), finite, zero);
    const auto fallback = SolveBlock(a, b, c, x, y);
    return {
        Select(direct, x * d0 + y * cross, fallback[0]),
        Select(direct, x * cross + y * d1, fallback[1])};
}

/**
 * @brief Differentiate the packed factors with the selected pivot sequence held fixed.
 * @param factors Snapshot of the packed forward result.
 * @param pivots Zero-based swaps or duplicated negative block codes.
 * @param seed Cotangent per stored element.
 * @param order Number of rows and columns.
 * @param symmetric Use symmetric one- and two-row pivots.
 * @param upper Interpret the stored triangle as upper.
 * @return Gradient in the original matrix order.
 * @throws std::logic_error For invalid or nonuniform group operations.
 */
Value PivotGradient(
    Value    factors,
    Value    pivots,
    Value    seed,
    unsigned order,
    bool     symmetric,
    bool     upper) {
    auto& graph = Recording::Current();
    graph.RequireGroup();
    const auto lane = TileLane(), side = UInt(order);
    const auto valid = lane < UInt(order * order);
    const auto zero = UInt(0), one = UInt(1), empty = Constant(0);
    const auto index = Select(valid, lane, zero);
    const auto row = index / side, col = index % side;
    const auto equal   = [&](Value x, Value y) { return (x ^ y) < one; };
    const auto barrier = [&] { graph.Append(Op::GROUP_BARRIER, "void", {}, 0); };
    const auto load    = [&](Value address) {
        return graph.Append(Op::GROUP_LOAD, "u32", std::array{address}, 0);
    };
    const auto store = [&](Value address, Value word) {
        graph.Append(Op::GROUP_STORE, "void", std::array{address, word}, 0);
    };
    /*
     * Replay each swap on the original coordinates to find the final gather
     * indices. Only the leading code of a two-row block triggers a swap.
     * A bit per starting row distinguishes consecutive identical pivot codes.
     */
    barrier();
    store(lane, pivots);
    barrier();
    auto sourceRow = row, sourceCol = col, pairs = zero, skip = zero;
    for (unsigned k = 0; k < order; ++k) {
        const auto code   = load(UInt(k));
        const auto paired = symmetric ? code >> UInt(31) : zero;
        const auto first  = UInt(k);
        const auto target = symmetric ? first + paired : first;
        const auto pivot  = symmetric ? Select(paired < one, code, zero - code - one) : code;
        const auto swap   = [&](Value coordinate) {
            const auto moved = Select(
                equal(coordinate, target),
                pivot,
                Select(equal(coordinate, pivot), target, coordinate));
            return symmetric ? Select(skip < one, moved, coordinate) : moved;
        };
        sourceRow = swap(sourceRow);
        if (symmetric) {
            sourceCol = swap(sourceCol);
            skip      = Select(skip < one, paired, zero);
            pairs     = pairs | (skip << first);
        }
    }
    const auto begins = [&](Value i) { return (pairs >> i) & one; };
    const auto block  = [&](Value i) { return i - (((pairs << one) >> i) & one); };

    /*
     * Use the two reserved exchange planes. Keep coefficients immutable
     * while the second plane transitions from seed to product to solution.
     * Padding writes only to unused words, including for transposed views.
     */
    const auto offset  = UInt(kGroupSize);
    const auto address = upper ? Select(valid, col * side + row, lane) : lane;
    barrier();
    store(address, AsUInt(factors));
    store(offset + address, AsUInt(seed));
    barrier();
    const auto a       = [&](Value i, Value j) { return AsFloat(load(i * side + j)); };
    const auto at      = [&](Value i, Value j) { return AsFloat(load(offset + i * side + j)); };
    const auto publish = [&](Value value) {
        barrier();
        store(offset + lane, AsUInt(value));
        barrier();
    };

    /*
     * The strictly lower part uses L^T times the factor cotangent.
     * LU uses the other half for the product with U^T. LDLT first
     * divides by each diagonal block, then mirrors its lower triangle.
     */
    const auto input = at(row, col);
    auto       lower = input, top = empty;
    const auto current = symmetric ? block(row) : row;
    for (unsigned k = 0; k < order; ++k) {
        const auto j     = UInt(k);
        const auto below = symmetric ? current < block(j) : row < j;
        lower            = Select(below, lower + a(j, row) * at(j, col), lower);
        if (!symmetric) {
            top = Select(col <= j, top + at(row, j) * a(col, j), top);
        }
    }
    auto work = Select(col < row, lower, top);
    if (symmetric) {
        publish(lower);
        const auto first  = block(col);
        const auto single = begins(first) < one;
        const auto second = Select(single, first, first + one);
        const auto solved = SolveBlock(
            a(first, first), a(second, first), a(second, second), at(row, first), at(row, second));
        const auto scaled =
            Select(single, lower / a(col, col), Select(equal(first, col), solved[0], solved[1]));
        const auto entry = Select(
            equal(row, col), Constant(2) * input, Select(equal(current, first), input, scaled));
        publish(entry);
        work = Select(row < col, at(col, row), entry);
    }

    /*
     * Solve on the left with L^T and on the right with U^T or L.
     * Rows finish in descending order, but each dot product subtracts
     * contributions in ascending order to preserve the CPU rounding.
     */
    for (bool right : {false, true}) {
        const auto           axis = right ? col : row;
        std::array<Value, 8> terms{};
        for (unsigned k = order; k-- > 0;) {
            const auto j     = UInt(k);
            auto       value = work;
            for (unsigned m = k + 1; m < order; ++m) {
                const auto residual = value - terms[m];
                value =
                    symmetric && m == k + 1 ? Select(begins(j) < one, residual, value) : residual;
            }
            if (right && !symmetric) {
                value = value / a(j, j);
            }
            work = Select(equal(axis, j), value, work);
            if (k != 0) {
                publish(work);
                const auto coefficient = right && !symmetric ? a(axis, j) : a(j, axis);
                terms[k]               = coefficient * (right ? at(row, j) : at(j, col));
            }
        }
    }
    publish(work);
    auto result = at(sourceRow, sourceCol);
    if (symmetric) {
        const auto mirrored = at(sourceCol, sourceRow);
        const auto sum      = Select(equal(row, col), result, result + mirrored);
        result              = Select(upper ? row <= col : col <= row, Constant(0.5f) * sum, empty);
    }
    barrier();
    return Select(valid, empty + result, empty);
}

}  // namespace

/**
 * @brief Factor an entire matrix using a shared snapshot per pivot.
 * @param matrix One f32 element per lane.
 * @param order Validated matrix order from one through eight.
 * @param symmetric Select Bunch-Kaufman LDLT instead of partial-pivot LU.
 * @param upper Read the upper triangle for symmetric inputs.
 * @return Packed matrix, encoded row swaps and first singular pivot status.
 * @throws std::logic_error For invalid graph operations or divergent participation.
 */
std::array<Value, 3> TilePivot(Value matrix, unsigned order, bool symmetric, bool upper) {
    /*
     * Each lane owns a row-major entry. Upper input is transposed
     * logically so symmetric reads always address the stored lower half.
     */
    auto& recording = Detail::Recording::Current();
    (void)recording.ReserveGroup(0);
    const auto lane = TileLane(), side = UInt(order);
    const auto valid = lane < UInt(order * order);
    const auto local = Select(valid, lane, UInt(0));
    const auto r     = upper ? local % side : local / side;
    const auto c     = upper ? local / side : local % side;
    const auto zero = UInt(0), one = UInt(1), empty = Constant(0);
    auto       work   = matrix;
    auto       pivots = zero, info = zero, skip = zero;
    const auto equal = [&](Value x, Value y) { return (x ^ y) < one; };
    const auto load  = [&](Value i, Value j) {
        return AsFloat(recording.Append(Op::GROUP_LOAD, "u32", std::array{i * side + j}, 0));
    };
    const auto read = [&](Value i, Value j) {
        if (!symmetric) {
            return load(i, j);
        }
        const auto transpose = i < j;
        return load(Select(transpose, j, i), Select(transpose, i, j));
    };
    const auto address = upper ? Select(valid, r * side + c, lane) : lane;

    /*
     * The snapshot stays immutable until all lanes have read it. A paired
     * pivot masks the next update without skipping its group barriers.
     */
    for (std::uint32_t k = 0; k < order; ++k) {
        const auto index = UInt(k);
        recording.Append(Op::GROUP_STORE, "void", std::array{address, AsUInt(work)}, 0);
        recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
        const auto diagonal = Abs(load(index, index));
        auto       largest  = symmetric ? empty : diagonal;
        auto       pivot    = index;
        for (auto i = k + 1; i < order; ++i) {
            const auto candidate = Abs(load(UInt(i), index));
            pivot                = Select(largest < candidate, UInt(i), pivot);
            largest              = Max(largest, candidate);
        }
        const auto active  = skip < one;
        const auto missing = Max(diagonal, largest) <= empty;
        const auto error   = Select(missing, UInt(k + 1), zero);
        info               = Select(active, Select(info < one, error, info), info);

        /*
         * Test the off-diagonal maximum against the pivot row before
         * deciding whether to move a single row or take a coupled block.
         */
        if (k + 1 == order) {
            pivots = Select(active, Select(equal(lane, index), index, pivots), pivots);
            recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
            break;
        }
        auto pair = zero;
        if (symmetric) {
            const auto alpha  = Constant(0.6403882032022076f);
            auto       rowMax = largest;
            for (auto j = k + 1; j < order; ++j) {
                const auto value = Select(equal(pivot, UInt(j)), empty, Abs(read(pivot, UInt(j))));
                rowMax           = Max(rowMax, value);
            }
            const auto threshold = alpha * largest;
            const auto ratio     = threshold * (largest / Divisor(rowMax));
            const auto chosen    = Select(diagonal < ratio, pivot, index);
            pivot = Select(diagonal <= empty, pivot, Select(diagonal < threshold, chosen, index));
            pair  = Select(
                equal(index, pivot),
                zero,
                Select(Abs(load(pivot, pivot)) < alpha * rowMax, one, zero));
        }
        const auto target   = symmetric ? index + pair : index;
        const auto encoded  = symmetric ? Select(pair < one, pivot, zero - pivot - one) : pivot;
        const auto previous = symmetric ? Select(equal(lane, target), encoded, pivots) : pivots;
        const auto mark     = Select(equal(lane, index), encoded, previous);
        pivots              = symmetric ? Select(active, mark, pivots) : mark;
        const auto swap     = [&](Value i) {
            return Select(equal(i, target), pivot, Select(equal(i, pivot), target, i));
        };

        /*
         * The two columns of the original block W remain in shared memory
         * while we compute L = W inverse(D) and subtract L W transpose.
         */
        const auto row = swap(r), col = symmetric ? swap(c) : c;
        const auto entry    = read(row, col);
        const auto first    = symmetric ? Select(pair < one, pivot, index) : index;
        const auto x        = read(row, first);
        auto       mult     = empty;
        auto       updated  = entry;
        auto       residual = entry;
        if (symmetric) {
            const auto a       = load(first, first);
            const auto divisor = Divisor(a);
            const auto inverse = Select(empty < Abs(a), 1.0f / divisor, empty);
            const auto single  = Select(IsFinite(inverse), x * inverse, x / divisor);
            const auto block =
                MultiplyBlock(a, load(pivot, first), load(pivot, pivot), x, read(row, pivot));
            mult                  = Select(pair < one, single, block[0]);
            const auto correction = Select(pair < one, empty, block[1] * read(col, pivot));
            updated               = Select(equal(c, target), block[1], entry);
            residual              = entry - mult * read(col, first) - correction;
        } else {
            mult     = x / Divisor(load(pivot, index));
            residual = entry - mult * load(pivot, col);
        }
        updated = Select(equal(c, index), mult, updated);
        updated = Select(target < c, residual, updated);
        updated = Select(target < r, updated, entry);
        recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
        work = symmetric ? Select(active, updated, work) : updated;
        if (symmetric) {
            skip = Select(active, pair, zero);
        }
    }
    const auto result  = Select(valid, symmetric ? Select(c <= r, work, empty) : work, empty);
    const auto factors = recording.WithPullback(matrix, result, [=](Value seed) {
        return PivotGradient(result, pivots, seed, order, symmetric, upper);
    });
    return {factors, pivots, info};
}

}  // namespace XOS::Parallix::Detail
