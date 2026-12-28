/**
 * @file linear.cc
 * @brief Lower fixed-size vectors and matrices to ordinary scalar graph expressions.
 */

#include "linear.h"

#include "float16-access.h"
#include "float64-access.h"
#include "index.h"
#include "integer-access.h"
#include "linear-access.h"
#include "rigid-access.h"
#include "scalar.h"
#include "../ir/recording.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace XOS::Parallix {
namespace {

/**
 * @brief Check an operand used by a vector-only overload.
 * @param value Scoped aggregate handle.
 * @param width Required component count, zero to accept every nonempty vector.
 * @return Immutable vector metadata.
 * @throws std::logic_error For a wrong shape, recording or object type.
 */
Detail::LinearRef VectorData(Value value, std::size_t width = 0) {
    const auto data = Detail::ReadLinear(value);
    if (data->kind_ != Detail::LinearKind::PLAIN || data->columns_ ||
        (width && data->rows_ != width)) {
        throw std::invalid_argument("Expected a vector of the specified length");
    }
    return data;
}

/**
 * @brief Require matrix rank and optionally a square shape.
 * @param value Scoped matrix handle.
 * @param square Require equal dimensions.
 * @return Immutable matrix metadata.
 * @throws std::logic_error For the wrong shape or scope.
 */
Detail::LinearRef MatrixData(Value value, bool square = false) {
    const auto data = Detail::ReadLinear(value);
    if (!data->columns_ || (square && data->columns_ != data->rows_)) {
        throw std::invalid_argument(square ? "Expected a square matrix" : "Expected a matrix");
    }
    return data;
}

/**
 * @brief Require matching rank and dimensions before a paired operation.
 * @param a First operand.
 * @param b Second operand.
 * @throws std::invalid_argument For mismatched shapes.
 */
void CheckPair(const Detail::Linear& a, const Detail::Linear& b) {
    if (a.rows_ != b.rows_ || a.columns_ != b.columns_ || a.kind_ != b.kind_) {
        throw std::invalid_argument("Linear operand shapes must match");
    }
}

/**
 * @brief Apply a uniform scalar operation to all components of a shape.
 * @param shape Borrowed shape and elements.
 * @param transform Callback receiving the scalar handle and linear index.
 * @return New immutable value of the same shape.
 * @throws std::logic_error For invalid scalar operations or operands.
 */
template <typename Function>
Value TransformEach(const Detail::Linear& shape, Function&& transform) {
    std::vector<Value> result;
    result.reserve(shape.elements_.size());
    for (std::size_t i = 0; i < shape.elements_.size(); ++i) {
        result.push_back(transform(shape.elements_[i], i));
    }
    return Detail::PackLinear(shape.rows_, shape.columns_, std::move(result), shape.kind_);
}

/**
 * @brief Negate a vector or matrix component with native unary signs.
 * @param x Component snapshot.
 * @return Negated value with both zero signs exchanged.
 * @throws std::logic_error For an invalid operand or scope.
 */
Value NegateComponent(Value x) {
    /*
     * Warp negates vector elements with unary minus. Scalar negation
     * uses subtraction from zero and has a different zero sign.
     */
    if (!Detail::IsBinary16(x)) {
        return Detail::NativeNegate(x);
    }
    const auto result = AsFloat16(Bits16(x) ^ UInt(0x8000));
    return Detail::Recording::Current().TrackFloat16(Op::NEG, {x}, result);
}

/**
 * @brief Widen half components before taking a length or normalizing.
 * @param data Validated binary16 vector.
 * @return Binary32 components in their original order.
 * @throws std::logic_error For expired components.
 */
Value WidenVector(const Detail::Linear& data) {
    std::vector<Value> components;
    components.reserve(data.rows_);
    for (const auto x : data.elements_) {
        components.push_back(Float(x));
    }
    return Vec(components);
}

/**
 * @brief Compute a matrix product or either matrix-vector orientation.
 * @param left Left operand, with vectors interpreted as rows.
 * @param right Right operand, with vectors interpreted as columns.
 * @return Matrix or vector matching the original operand ranks.
 * @throws std::invalid_argument For a vector pair or incorrect contraction extent.
 * @throws std::length_error On an oversized result.
 * @throws std::logic_error For invalid recording scopes.
 */
Value Product(Value left, Value right) {
    /*
     * Promote only the contracted axes. A matrix with one row remains
     * rank two unless one operand was a vector at the call site.
     */
    const auto a = Detail::ReadLinear(left), b = Detail::ReadLinear(right);
    const bool rowVector = !a->columns_, columnVector = !b->columns_;
    const auto rows    = rowVector ? 1 : a->rows_;
    const auto inner   = rowVector ? a->rows_ : a->columns_;
    const auto columns = columnVector ? 1 : b->columns_;
    if ((rowVector && columnVector) || inner != b->rows_) {
        throw std::invalid_argument("Matrix contraction requires matching inner dimensions");
    }

    /*
     * Emit the last contraction step as one consecutive group. Matrix
     * products start at zero with fused f32 and f64 updates or separate
     * binary16 products and sums. A vector product
     * starts with the first ordinary product and adds the remaining terms.
     */
    const auto         count  = Detail::LinearCount(rows, columns);
    const bool         vector = rowVector || columnVector;
    const auto         first  = a->elements_.front();
    const bool         half   = Detail::IsBinary16(first);
    std::vector<Value> result(count, Detail::FloatLike(first, 0)), terms(vector ? count : 0);
    for (std::size_t k = 0; k < inner; ++k) {
        for (std::size_t i = 0; i < rows; ++i) {
            for (std::size_t j = 0; j < columns; ++j) {
                const auto index = i * columns + j;
                const auto x = a->elements_[i * inner + k], y = b->elements_[k * columns + j];
                if (vector) {
                    terms[index] = x * y;
                } else {
                    result[index] = half ? result[index] + x * y : Fma(x, y, result[index]);
                }
            }
        }
        if (vector) {
            for (std::size_t i = 0; i < count; ++i) {
                result[i] = k ? result[i] + terms[i] : terms[i];
            }
        }
    }
    const auto output =
        Detail::PackLinear(vector ? count : rows, vector ? 0 : columns, std::move(result));

    return Detail::Recording::Current().WithPullbacks(
        std::array{left, right}, output, [=](Value seed) {
            if (columnVector) {
                return std::vector<Value>{Outer(seed, right), Transpose(left) * seed};
            }
            if (rowVector) {
                return std::vector<Value>{seed * Transpose(right), Outer(left, seed)};
            }
            return std::vector<Value>{seed * Transpose(right), Transpose(left) * seed};
        });
}

/**
 * @brief Select the first non-NaN extremum and retain its index for ties and gradients.
 * @param vector Source vector handle.
 * @param maximum Select the largest finite or infinite component when true.
 * @param position Return the unsigned index instead of the component.
 * @return Extremal index or selected component.
 * @throws std::logic_error For invalid operands or scopes.
 */
Value Extreme(Value vector, bool maximum, bool position) {
    const auto data    = VectorData(vector);
    auto       best    = data->elements_.front();
    const bool integer = Detail::IsInteger(best);
    const auto zero = UInt(0), one = UInt(1);
    auto       index = zero;
    for (std::uint32_t i = 1; i < data->rows_; ++i) {
        const auto next   = data->elements_[i];
        const auto better = maximum ? best < next : next < best;
        const auto replace =
            integer
                ? better
                : zero <
                      Select(
                          IsNan(next), zero, Select(IsNan(best), one, Select(better, one, zero)));
        if (position) {
            index = Select(replace, UInt(i), index);
        }
        best = Select(replace, next, best);
    }
    return position ? index : best;
}

/**
 * @brief Split a sum of finite floats into its rounded part and discarded residual.
 * @param a Left operand.
 * @param b Right operand.
 * @return Rounded sum and its low part when the sum is in binary32 range.
 * @throws std::logic_error For invalid scalar handles.
 */
std::pair<Value, Value> SplitSum(Value a, Value b) {
    const auto sum      = a + b;
    const auto virtualB = sum - a;
    return {sum, (a - (sum - virtualB)) + (b - virtualB)};
}

/**
 * @brief Share paired-column minors across all cofactors of a four by four matrix.
 */
struct CofactorExpansion {
    /**
     * @brief Original row-major matrix borrowed while recording its determinant or inverse.
     */
    std::span<const Value> values_;

    /**
     * @brief Upper triangles for column pairs (0,1) and (2,3), indexed by row pair.
     */
    std::array<Value, 32> minors_{};

    /**
     * @brief Form two by two determinants at the precision of the input elements.
     * @param values Exactly sixteen validated scalar components.
     * @throws std::logic_error For invalid scalar operands.
     */
    explicit CofactorExpansion(std::span<const Value> values) : values_(values) {
        for (unsigned col : {0u, 2u}) {
            for (unsigned i = 0; i < 4; ++i) {
                for (unsigned j = i + 1; j < 4; ++j) {
                    const auto a = i * 4 + col, b = j * 4 + col;
                    minors_[col * 8 + i * 4 + j] =
                        values[a] * values[b + 1] - values[b] * values[a + 1];
                }
            }
        }
    }

    /**
     * @brief Accumulate the three signed terms while retaining multiplication residuals.
     * @param row Omitted row.
     * @param column Omitted column.
     * @return Rounded cofactor and its low part for the widened inverse columns.
     * @throws std::logic_error For invalid scalar operands.
     */
    std::pair<Value, Value> Expand(std::size_t row, std::size_t column) const {
        /*
         * Warp evaluates the three-term sum in wider precision. Recover
         * low bits with explicit product residuals and compensated sums
         * on targets without native double precision.
         */
        const auto                 other = column ^ 1u;
        const auto                 base  = column < 2 ? 16u : 0u;
        std::array<std::size_t, 3> rows{};
        for (std::size_t i = 0; i < 3; ++i) {
            rows[i] = i + (i >= row);
        }
        /*
         * A binary16 factor multiplied by a promoted minor still yields
         * binary16. Binary64 already matches the promoted precision. Both
         * paths need only the original three terms in the reference order.
         */
        if (Detail::IsBinary16(values_.front()) || Detail::IsFloat64(values_.front())) {
            const auto a = values_[rows[0] * 4 + other] * minors_[base + rows[1] * 4 + rows[2]];
            const auto b = values_[rows[1] * 4 + other] * minors_[base + rows[0] * 4 + rows[2]];
            const auto c = values_[rows[2] * 4 + other] * minors_[base + rows[0] * 4 + rows[1]];
            return {(row + column) % 2 ? b - c - a : a - b + c, Value{}};
        }
        const auto term = [&](unsigned i, unsigned a, unsigned b) {
            const auto x       = values_[rows[i] * 4 + other];
            const auto y       = minors_[base + rows[a] * 4 + rows[b]];
            const auto product = x * y;
            return std::pair{product, Fma(x, y, Detail::NativeNegate(product))};
        };
        const auto [a, da]  = term(0, 1, 2);
        const auto [b, db]  = term(1, 0, 2);
        const auto [c, dc]  = term(2, 0, 1);
        const auto negative = (row + column) % 2;
        const auto [first, error] =
            negative ? SplitSum(b, Detail::NativeNegate(c)) : SplitSum(a, Detail::NativeNegate(b));
        const auto [pair, pairLow] = negative ? SplitSum(db, Detail::NativeNegate(dc))
                                              : SplitSum(da, Detail::NativeNegate(db));
        const auto [tail, tailLow] = SplitSum(error, pair);

        /*
         * Warp rounds the first pair to binary64 before adding the third
         * term. Keep a coarse part of its residual, then round the remainder
         * to a grid with spacing 2^(exponent - 52). A single f32 rounding
         * of the entire residual loses bits when the third term cancels
         * most of the first pair. The offsets keep each sum in one binade.
         */
        const auto scale        = AsFloat(AsUInt(first) & UInt(0x7f800000u));
        const auto coarseOffset = scale * 0x1.8p-21f;
        const auto fineOffset   = scale * 0x1.8p-29f;
        const auto coarse       = (coarseOffset + tail) - coarseOffset;
        const auto fine         = (tail - coarse) + (pairLow + tailLow);
        const auto fraction     = (fineOffset + fine) - fineOffset;

        /*
         * Recombine the third term in decreasing order of magnitude.
         * Preserve the exact sign of zero if all corrections vanish.
         */
        const auto [sum, rest]           = SplitSum(first, negative ? Detail::NativeNegate(a) : c);
        const auto [low, lowError]       = SplitSum(rest, negative ? Detail::NativeNegate(da) : dc);
        const auto [middle, middleError] = SplitSum(low, coarse);
        const auto [head, headError]     = SplitSum(sum, middle);
        const auto correction            = headError + ((lowError + middleError) + fraction);
        const auto [rounded, residual]   = SplitSum(head, correction);
        const auto exact                 = Abs(middle) + Abs(correction) <= 0.0f;
        return {Select(exact, sum, rounded), residual};
    }

    /**
     * @brief Contract the first column against its cofactors from bottom to top.
     * @return Rounded determinant of the source.
     * @throws std::logic_error For invalid operands.
     */
    Value Determinant() const {
        auto result = values_[12] * Expand(3, 0).first;
        for (std::size_t row = 3; row-- > 0;) {
            result = result + values_[row * 4] * Expand(row, 0).first;
        }
        return result;
    }
};

/**
 * @brief Expand one small determinant by cofactors.
 * @param values Row-major matrix with order at most three.
 * @param n Number of rows and columns.
 * @return Scalar determinant.
 * @throws std::logic_error For a stale component handle.
 */
Value Det(std::span<const Value> values, std::size_t n);

/**
 * @brief Exclude one row and column and apply the alternating determinant sign.
 * @param values Source matrix, row-major.
 * @param n Matrix order two or three.
 * @param row Removed row.
 * @param column Removed column.
 * @return Signed minor.
 * @throws std::logic_error For invalid input handles.
 */
Value Cofactor(std::span<const Value> values, std::size_t n, std::size_t row, std::size_t column) {
    std::array<Value, 4> minor{};
    std::size_t          count = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (i == row) {
            continue;
        }
        for (std::size_t j = 0; j < n; ++j) {
            if (j != column) {
                minor[count++] = values[i * n + j];
            }
        }
    }
    /*
     * For a negative 2x2 minor swap the products rather than negating
     * a rounded difference. Cancellation then retains positive zero.
     */
    if (n == 3 && (row + column) % 2) {
        return minor[2] * minor[1] - minor[0] * minor[3];
    }
    const auto result = Det(std::span(minor).first(count), n - 1);
    return (row + column) % 2 ? NegateComponent(result) : result;
}

/**
 * @brief Evaluate the small determinant recursively down to one- and two-entry products.
 * @param values Row-major matrix components.
 * @param n Matrix order, one through three.
 * @return Scalar determinant.
 * @throws std::logic_error For invalid input handles.
 */
Value Det(std::span<const Value> values, std::size_t n) {
    if (n == 1) {
        return values[0];
    }
    if (n == 2) {
        return values[0] * values[3] - values[2] * values[1];
    }
    auto result = values[0] * Cofactor(values, n, 0, 0);
    for (std::size_t j = 1; j < n; ++j) {
        result = result + values[j] * Cofactor(values, n, 0, j);
    }
    return result;
}

/**
 * @brief Restrict cofactor expansions to Warp's supported square orders.
 * @param matrix Source aggregate.
 * @return Validated matrix data.
 * @throws std::logic_error For an unsupported shape or scope.
 */
Detail::LinearRef SmallSquare(Value matrix) {
    const auto data = MatrixData(matrix, true);
    if (data->rows_ < 2 || data->rows_ > 4) {
        throw std::invalid_argument("Expected a square matrix of order two through four");
    }
    return data;
}

}

/**
 * @brief Make an immutable vector without a host-side device allocation.
 * @param values One or more same-type f32, binary16 or integer scalar handles copied in order.
 * @return Scoped vector handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Vec(std::span<const Value> values) {
    (void)Detail::LinearCount(values.size(), 1);
    return Detail::PackLinear(values.size(), 0, {values.begin(), values.end()});
}

/**
 * @brief Make an immutable vector from a braced list.
 * @param values Nonempty components of one integer type, binary16 or f32.
 * @return Scoped vector handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Vec(std::initializer_list<Value> values) {
    return Vec(std::span<const Value>(values));
}

/**
 * @brief Repeat a scalar node across a vector.
 * @param length Positive vector length.
 * @param fill Integer, binary16 or f32 scalar value.
 * @return Scoped vector handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Vec(std::size_t length, Value fill) {
    return Detail::PackLinear(length, 0, std::vector<Value>(Detail::LinearCount(length, 1), fill));
}

/**
 * @brief Construct a matrix with a fixed shape in row-major order.
 * @param rows Positive row count.
 * @param columns Positive column count.
 * @param values Exactly rows times columns homogeneous integer or floating nodes.
 * @return Scoped matrix handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Mat(std::size_t rows, std::size_t columns, std::span<const Value> values) {
    if (values.size() != Detail::LinearCount(rows, columns)) {
        throw std::invalid_argument("Expected one component per matrix entry");
    }
    return Detail::PackLinear(rows, columns, {values.begin(), values.end()});
}

/**
 * @brief Construct a matrix directly from nested component lists.
 * @param rows Nonempty equal-width rows of homogeneous integer or floating handles.
 * @return Scoped matrix handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Mat(std::initializer_list<std::initializer_list<Value>> rows) {
    const auto         width = rows.size() ? rows.begin()->size() : 0;
    std::vector<Value> elements;
    elements.reserve(Detail::LinearCount(rows.size(), width));
    for (const auto& row : rows) {
        if (row.size() != width) {
            throw std::invalid_argument("Expected equal-width matrix rows");
        }
        elements.insert(elements.end(), row.begin(), row.end());
    }
    return Detail::PackLinear(rows.size(), width, std::move(elements));
}

/**
 * @brief Stack vectors as matrix rows.
 * @param rows One or more equal-length vector handles.
 * @return Row-major matrix handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value MatrixFromRows(std::span<const Value> rows) {
    if (rows.empty()) {
        throw std::invalid_argument("Expected one or more row vectors");
    }
    const auto         width = VectorData(rows.front())->rows_;
    std::vector<Value> elements;
    elements.reserve(Detail::LinearCount(rows.size(), width));
    for (auto value : rows) {
        const auto row = VectorData(value, width);
        elements.insert(elements.end(), row->elements_.begin(), row->elements_.end());
    }
    return Detail::PackLinear(rows.size(), width, std::move(elements));
}

/**
 * @brief Stack vectors as matrix columns.
 * @param columns One or more equal-length vector handles.
 * @return Row-major matrix handle.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value MatrixFromColumns(std::span<const Value> columns) {
    return Transpose(MatrixFromRows(columns));
}

/**
 * @brief Construct a square matrix with a unit diagonal.
 * @param width Positive side length.
 * @return Scoped f32 matrix.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Identity(std::size_t width) {
    const auto         count = Detail::LinearCount(width, width);
    const auto         zero = Constant(0), one = Constant(1);
    std::vector<Value> result(count, zero);
    for (std::size_t i = 0; i < width; ++i) {
        result[i * width + i] = one;
    }
    return Detail::PackLinear(width, width, std::move(result));
}

/**
 * @brief Unpack scalar handles without reading device memory.
 * @param value Vector or matrix handle.
 * @return Owned list of component nodes in row-major order.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
std::vector<Value> Components(Value value) {
    return Detail::ReadLinear(value)->elements_;
}

/**
 * @brief Compute a dot product in component order.
 * @param a First vector or quaternion.
 * @param b Matching vector or quaternion.
 * @return Scalar dot product.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Dot(Value a, Value b) {
    if (Detail::ReadLinear(a)->kind_ == Detail::LinearKind::QUATERNION) {
        return Dot(Detail::ReadQuat(a), Detail::ReadQuat(b));
    }
    const auto left   = VectorData(a);
    const auto right  = VectorData(b, left->rows_);
    auto       result = left->elements_[0] * right->elements_[0];
    if (left->rows_ != 2 && left->rows_ != 3 && !Detail::IsInteger(result)) {
        result = Detail::FloatLike(result, 0) + result;
    }
    for (std::size_t i = 1; i < left->rows_; ++i) {
        result = result + left->elements_[i] * right->elements_[i];
    }
    return result;
}

/**
 * @brief Contract two equal-shape matrices in row-major order.
 * @param a First matrix.
 * @param b Second matrix.
 * @return Scalar sum of paired products.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value DDot(Value a, Value b) {
    const auto left  = MatrixData(a);
    const auto right = MatrixData(b);
    CheckPair(*left, *right);
    const auto first  = left->elements_.front();
    const bool half   = Detail::IsBinary16(first);
    auto       result = Detail::FloatLike(first, 0);
    for (std::size_t i = 0; i < left->elements_.size(); ++i) {
        const auto x = left->elements_[i], y = right->elements_[i];
        result = half ? result + x * y : Fma(x, y, result);
    }
    return result;
}

/**
 * @brief Multiply corresponding components.
 * @param a Vector or matrix.
 * @param b Operand of the same shape.
 * @return Product with the original shape.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value CwMul(Value a, Value b) {
    const auto left  = Detail::ReadLinear(a);
    const auto right = Detail::ReadLinear(b);
    CheckPair(*left, *right);
    return TransformEach(*left, [&](Value x, std::size_t i) { return x * right->elements_[i]; });
}

/**
 * @brief Divide corresponding components.
 * @param a Vector or matrix.
 * @param b Divisor of the same shape.
 * @return Quotient with the original shape.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value CwDiv(Value a, Value b) {
    const auto left  = Detail::ReadLinear(a);
    const auto right = Detail::ReadLinear(b);
    CheckPair(*left, *right);
    const auto result =
        TransformEach(*left, [&](Value x, std::size_t i) { return x / right->elements_[i]; });
    if (Detail::IsInteger(left->elements_.front())) {
        return result;
    }

    /*
     * Component division rounds the second quotient before multiplying
     * by the upstream cotangent. Scalar division uses a different order.
     */
    return Detail::Recording::Current().WithPullbacks(std::array{a, b}, result, [=](Value seed) {
        return std::vector<Value>{CwDiv(seed, b), -CwMul(seed, CwDiv(result, b))};
    });
}

/**
 * @brief Form all pairwise products of two vectors.
 * @param a Vector specifying the rows.
 * @param b Vector specifying the columns.
 * @return Rectangular matrix of products.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Outer(Value a, Value b) {
    const auto         left  = VectorData(a);
    const auto         right = VectorData(b);
    std::vector<Value> result;
    result.reserve(Detail::LinearCount(left->rows_, right->rows_));
    for (const auto x : left->elements_) {
        for (const auto y : right->elements_) {
            result.push_back(x * y);
        }
    }
    const auto matrix = Detail::PackLinear(left->rows_, right->rows_, std::move(result));
    if (Detail::IsInteger(left->elements_.front())) {
        return matrix;
    }

    /*
     * Each input contracts one axis in increasing index order. A scalar
     * reverse traversal would accumulate contributions in reverse order.
     */
    return Detail::Recording::Current().WithPullbacks(std::array{a, b}, matrix, [=](Value seed) {
        return std::vector<Value>{seed * b, Transpose(seed) * a};
    });
}

/**
 * @brief Exchange the two axes of a matrix.
 * @param matrix Source matrix.
 * @return Matrix with swapped dimensions.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Transpose(Value matrix) {
    const auto         data = MatrixData(matrix);
    std::vector<Value> result;
    result.reserve(data->elements_.size());
    for (std::size_t j = 0; j < data->columns_; ++j) {
        for (std::size_t i = 0; i < data->rows_; ++i) {
            result.push_back(data->elements_[i * data->columns_ + j]);
        }
    }
    return Detail::PackLinear(data->columns_, data->rows_, std::move(result));
}

/**
 * @brief Place the vector along the diagonal.
 * @param vector Vector of diagonal components.
 * @return Square matrix with zero off-diagonal entries.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Diag(Value vector) {
    const auto         data = VectorData(vector);
    const auto         n    = data->rows_;
    std::vector<Value> result(
        Detail::LinearCount(n, n), Detail::FloatLike(data->elements_.front(), 0));
    for (std::size_t i = 0; i < n; ++i) {
        result[i * n + i] = data->elements_[i];
    }
    return Detail::PackLinear(n, n, std::move(result));
}

/**
 * @brief Extract diagonal handles in row order.
 * @param matrix Square matrix.
 * @return Vector containing the diagonal.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value GetDiag(Value matrix) {
    const auto         data = MatrixData(matrix, true);
    std::vector<Value> result;
    result.reserve(data->rows_);
    for (std::size_t i = 0; i < data->rows_; ++i) {
        result.push_back(data->elements_[i * (data->rows_ + 1)]);
    }
    return Detail::PackLinear(data->rows_, 0, std::move(result));
}

/**
 * @brief Sum the diagonal entries in row order.
 * @param matrix Square matrix.
 * @return Scalar trace.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Trace(Value matrix) {
    const auto data = MatrixData(matrix, true);
    auto       sum  = data->elements_.front();
    for (std::size_t i = 1; i < data->rows_; ++i) {
        sum = sum + data->elements_[i * (data->rows_ + 1)];
    }
    return sum;
}

/**
 * @brief Record the determinant of a small square matrix.
 * @param matrix Square matrix of order two through four.
 * @return Scalar determinant.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Determinant(Value matrix) {
    const auto data = SmallSquare(matrix);
    if (data->rows_ != 4) {
        const auto size = data->rows_;
        const auto det  = Det(data->elements_, size);
        if (size != 3) {
            return det;
        }

        /*
         * The 3x3 adjoint rounds each cross product before scaling it.
         * Reversing the scalar determinant directly scales the terms first.
         */
        return Detail::Recording::Current().WithPullback(matrix, det, [data, size](Value seed) {
            std::vector<Value> values;
            values.reserve(size * size);
            for (std::size_t i = 0; i < size * size; ++i) {
                values.push_back(Cofactor(data->elements_, size, i / size, i % size) * seed);
            }
            return Mat(size, size, values);
        });
    }

    /*
     * The derivative is the cofactor matrix even at singular inputs.
     * Keep the exact order of each expansion instead of differentiating
     * the compensation steps as independent scalar arithmetic.
     */
    const auto det = CofactorExpansion(data->elements_).Determinant();
    return Detail::Recording::Current().WithPullback(matrix, det, [data](Value seed) {
        const CofactorExpansion expansion(data->elements_);
        std::array<Value, 16>   values{};
        for (unsigned i = 0; i < 16; ++i) {
            const auto [high, low] = expansion.Expand(i / 4, i % 4);
            values[i] = i % 4 < 2 || Detail::IsBinary16(seed) || Detail::IsFloat64(seed)
                            ? high * seed
                            : Fma(high, seed, low * seed);
        }
        return Mat(4, 4, values);
    });
}

/**
 * @brief Invert a small matrix, unit quaternion or rigid transform.
 * @param matrix Square matrix of order two through four, quaternion or pose.
 * @return Inverse of the same kind or a zero matrix for a singular matrix.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Inverse(Value matrix) {
    const auto kind = Detail::ReadLinear(matrix)->kind_;
    if (kind == Detail::LinearKind::QUATERNION) {
        return Detail::PackQuat(QuatInverse(Detail::ReadQuat(matrix)));
    }
    if (kind == Detail::LinearKind::TRANSFORM) {
        return Detail::PackPose(TransformInverse(Detail::ReadPose(matrix)));
    }
    const auto data = SmallSquare(matrix);
    const auto n    = data->rows_;

    /*
     * Reuse first-row cofactors in the determinant. Both select arms
     * can execute eagerly on a GPU, so guard the reciprocal itself.
     */
    std::vector<Value>    adjugate(n * n);
    std::array<Value, 16> residual{};
    if (n == 4) {
        const CofactorExpansion expansion(data->elements_);
        for (unsigned i = 0; i < 16; ++i) {
            const auto [high, low] = expansion.Expand(i % 4, i / 4);
            adjugate[i]            = high;
            residual[i]            = low;
        }
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = 0; j < n; ++j) {
                adjugate[j * n + i] = Cofactor(data->elements_, n, i, j);
            }
        }
    }
    /*
     * Order four expands down the first column, bottom to top. Smaller
     * orders expand across the first row from left to right.
     */
    auto det = n == 4 ? data->elements_[12] * adjugate[3] : data->elements_[0] * adjugate[0];
    for (std::size_t i = 1; i < n; ++i) {
        det = n == 4 ? det + data->elements_[4 * (3 - i)] * adjugate[3 - i]
                     : det + data->elements_[i] * adjugate[i * n];
    }
    const auto zero = Detail::FloatLike(det, 0), one = Detail::FloatLike(det, 1);
    const auto valid   = zero < Abs(det);
    const auto divisor = Select(valid, det, one);
    if (n == 4 && Detail::IsBinary16(det)) {
        /*
         * The fourth-order reciprocal is wide. Divide each cofactor
         * before narrowing, avoiding an extra binary16 reciprocal round.
         */
        for (auto& component : adjugate) {
            component = component / divisor;
        }
    } else if (n == 4 && !Detail::IsFloat64(det)) {
        /*
         * Avoid rounding the reciprocal to binary32 before scaling the
         * cofactors. This also preserves the sign of zero components.
         */
        for (std::size_t i = 0; i < adjugate.size(); ++i) {
            const auto x = adjugate[i];
            const auto q = x / divisor;
            if (i < 8) {
                adjugate[i] = q;
            } else {
                /*
                 * Columns two and three retain wide cofactors through
                 * division. Correct the quotient with its exact residual.
                 */
                const auto correction =
                    (Fma(Detail::NativeNegate(q), divisor, x) + residual[i]) / divisor;
                adjugate[i] = Select(zero < Abs(correction), q + correction, q);
            }
        }
    } else {
        const auto reciprocal = one / divisor;
        for (auto& component : adjugate) {
            component = component * reciprocal;
        }
    }
    for (auto& component : adjugate) {
        component = Select(valid, component, zero);
    }

    /*
     * Reuse the inverse for both contractions. This avoids differentiating
     * every minor separately and yields a zero adjoint for a singular input.
     */
    const auto result = Detail::PackLinear(n, n, std::move(adjugate));
    return Detail::Recording::Current().WithPullback(matrix, result, [result](Value seed) {
        const auto inverseTranspose = Transpose(result);
        return -(inverseTranspose * seed * inverseTranspose);
    });
}

/**
 * @brief Record the three-dimensional cross product.
 * @param a First three-component vector.
 * @param b Second three-component vector.
 * @return Oriented cross product.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Cross(Value a, Value b) {
    const auto  x = VectorData(a, 3), y = VectorData(b, 3);
    const auto& u        = x->elements_;
    const auto& v        = y->elements_;
    const auto  positive = Vec({u[1] * v[2], u[2] * v[0], u[0] * v[1]});
    const auto  negative = Vec({u[2] * v[1], u[0] * v[2], u[1] * v[0]});
    const auto  result   = positive - negative;
    if (Detail::IsInteger(u[0])) {
        return result;
    }
    return Detail::Recording::Current().WithPullbacks(std::array{a, b}, result, [=](Value seed) {
        return std::vector<Value>{Cross(b, seed), -Cross(a, seed)};
    });
}

/**
 * @brief Build a skew-symmetric cross product matrix.
 * @param vector Three-component vector.
 * @return Three-by-three skew matrix.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Skew(Value vector) {
    const auto  data = VectorData(vector, 3);
    const auto& v    = data->elements_;
    const auto  zero = Detail::FloatLike(v[0], 0);
    return Mat({
        {                 zero, NegateComponent(v[2]),                  v[1]},
        {                 v[2],                  zero, NegateComponent(v[0])},
        {NegateComponent(v[1]),                  v[0],                  zero}
    });
}

/**
 * @brief Accumulate squared components.
 * @param vector Input vector or quaternion.
 * @return Squared Euclidean length.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value LengthSquared(Value vector) {
    const auto result = Dot(vector, vector);
    if (Detail::IsInteger(result)) {
        return result;
    }

    /*
     * Warp doubles each coordinate before applying the seed for both
     * vectors and quaternions. Differentiating Dot(q,q) separately can
     * round two half products to subnormal values before adding them.
     */
    return Detail::Recording::Current().WithPullback(
        vector, result, [=](Value seed) { return (Detail::FloatLike(result, 2) * vector) * seed; });
}

/**
 * @brief Compute the Euclidean norm.
 * @param vector Input vector or quaternion.
 * @return Nonnegative scalar length.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Length(Value vector) {
    if (Detail::ReadLinear(vector)->kind_ == Detail::LinearKind::QUATERNION) {
        return Detail::QuatLength(vector);
    }
    const auto data  = VectorData(vector);
    const auto first = data->elements_.front();

    /*
     * Half inputs use a wide sum of squares, but the derivative divides
     * by the returned, rounded length in the input precision.
     */
    const bool half   = Detail::IsBinary16(first);
    const auto wide   = half ? WidenVector(*data) : vector;
    const auto norm   = Sqrt(Dot(wide, wide));
    const auto result = half ? Float16(norm) : norm;
    return Detail::Recording::Current().WithPullback(vector, result, [=](Value seed) {
        const auto zero  = Detail::FloatLike(first, 0);
        const auto valid = zero < result;
        const auto safe  = Select(valid, result, Detail::FloatLike(first, 1));
        return Select(valid, (vector / safe) * seed, Vec(data->rows_, zero));
    });
}

/**
 * @brief Normalize a vector or quaternion with a zero derivative at the origin.
 * @param vector Input vector or quaternion.
 * @return Unit result, falling back to a zero vector or identity quaternion.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Normalize(Value vector) {
    if (Detail::ReadLinear(vector)->kind_ == Detail::LinearKind::QUATERNION) {
        return Detail::PackQuat(Normalize(Detail::ReadQuat(vector)));
    }
    const auto data   = VectorData(vector);
    const bool half   = Detail::IsBinary16(data->elements_.front());
    const auto wide   = half ? WidenVector(*data) : vector;
    const auto length = Length(wide);
    const auto zero   = Detail::FloatLike(length, 0);
    const auto valid  = zero < length;
    const auto safe   = Select(valid, length, Detail::FloatLike(length, 1));
    const auto zeros  = Vec(data->rows_, zero);
    const auto unit   = Select(valid, wide / safe, zeros);
    const auto narrow = [](Value value) {
        return TransformEach(
            *Detail::ReadLinear(value), [](Value x, std::size_t) { return Float16(x); });
    };
    const auto result = half ? narrow(unit) : unit;

    /*
     * Warp recomputes the half projection with a wide reciprocal. For
     * single precision it reuses the forward division, including its rounding.
     */
    return Detail::Recording::Current().WithPullback(vector, result, [=](Value seed) {
        const auto inverse   = 1.0f / safe;
        const auto direction = half ? wide * inverse : unit;
        const auto weight    = half ? WidenVector(*Detail::ReadLinear(seed)) : seed;
        const auto tangent   = weight * inverse - direction * Dot(direction, weight) * inverse;
        const auto slope     = Select(valid, tangent, zeros);
        return half ? narrow(slope) : slope;
    });
}

/**
 * @brief Sum absolute values in component order.
 * @param vector Input vector.
 * @return Scalar L1 norm.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value NormL1(Value vector) {
    const auto data   = VectorData(vector);
    auto       result = Detail::FloatLike(data->elements_.front(), 0);
    for (auto x : data->elements_) {
        result = result + Abs(x);
    }
    return result;
}

/**
 * @brief Apply the Huber penalty to the vector length.
 * @param vector Input vector.
 * @param delta Scalar transition scale.
 * @return Scalar penalty.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value NormHuber(Value vector, Value delta) {
    /*
     * Warp returns before evaluating the square root in the quadratic
     * region. Keep its inactive derivative finite, even at a zero norm.
     */
    const auto squared = Dot(vector, vector);
    const auto inside  = squared <= delta * delta;
    const auto radius  = Sqrt(Select(inside, Constant(1.f), squared));
    return Select(inside, 0.5f * squared, delta * (radius - 0.5f * delta));
}

/**
 * @brief Apply the Warp pseudo-Huber formula.
 * @param vector Input vector.
 * @param delta Scalar smoothing scale.
 * @return Smoothed norm.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value NormPseudoHuber(Value vector, Value delta) {
    /*
     * In smooth_normalize the adjoint already contains the quotient's
     * direct contribution. Dot adds both operand gradients sequentially.
     * LengthSquared would combine them first and change FP32 rounding.
     */
    return delta * Sqrt(1.0f + Dot(vector, vector) / (delta * delta));
}

/**
 * @brief Divide each component by the pseudo-Huber norm.
 * @param vector Input vector.
 * @param delta Scalar smoothing scale.
 * @return Smoothed vector.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value SmoothNormalize(Value vector, Value delta) {
    return vector / NormPseudoHuber(vector, delta);
}

/**
 * @brief Reduce a vector to its first non-NaN minimum.
 * @param vector Input vector.
 * @return Minimum component or the first NaN if all components are NaN.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Min(Value vector) {
    return Extreme(vector, false, false);
}

/**
 * @brief Reduce a vector to its first non-NaN maximum.
 * @param vector Input vector.
 * @return Maximum component or the first NaN if all components are NaN.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value Max(Value vector) {
    return Extreme(vector, true, false);
}

/**
 * @brief Locate the first non-NaN minimum.
 * @param vector Input vector.
 * @return Unsigned component index, zero if all components are NaN.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value ArgMin(Value vector) {
    return Extreme(vector, false, true);
}

/**
 * @brief Locate the first non-NaN maximum.
 * @param vector Input vector.
 * @return Unsigned component index, zero if all components are NaN.
 * @throws std::logic_error For invalid dimensions, operand types or recording scopes.
 */
Value ArgMax(Value vector) {
    return Extreme(vector, true, true);
}

namespace Detail {

/**
 * @brief Dispatch supported primitive overloads while leaving all emitted nodes scalar.
 * @param op Operator selected by the C++ expression.
 * @param args Original operands with at least one shaped argument.
 * @return Typed result in the active graph.
 * @throws std::logic_error For unregistered scalar broadcasts, type or dimension mismatches.
 */
Value LinearOp(Op op, std::span<const Value> args) {
    if (op == Op::SELECT) {
        const auto a = ReadLinear(args[1]);
        const auto b = ReadLinear(args[2]);
        CheckPair(*a, *b);
        return TransformEach(
            *a, [&](Value x, std::size_t i) { return Select(args[0], x, b->elements_[i]); });
    }
    if (std::ranges::any_of(args, IsRigid)) {
        if (op == Op::MUL || op == Op::DIV) {
            return RigidOp(op, args);
        }
        if (op != Op::ADD && op != Op::SUB && op != Op::NEG) {
            throw std::invalid_argument("Unsupported rigid operation");
        }
    }
    if (op == Op::NEG || op == Op::ABS) {
        const auto data = op == Op::ABS ? VectorData(args[0]) : ReadLinear(args[0]);
        return TransformEach(*data, [&](Value x, std::size_t) {
            return op == Op::NEG ? NegateComponent(x) : Abs(x);
        });
    }

    /*
     * Bit operations, shifts and remainder are componentwise. Scalar
     * broadcasts are reserved for scale and division, in either order.
     */
    if (op == Op::BIT_AND || op == Op::BIT_OR || op == Op::BIT_XOR || op == Op::SHL ||
        op == Op::SHR || op == Op::REM) {
        /*
         * Remainder requires vectors. Require equal rank, dimensions and
         * integer representation before emitting the first bit operation.
         */
        const auto a = op == Op::REM ? VectorData(args[0]) : ReadLinear(args[0]);
        const auto b = ReadLinear(args[1]);
        CheckPair(*a, *b);
        if (op != Op::REM &&
            (IntegerTypeOf(a->elements_.front()) != IntegerTypeOf(b->elements_.front()))) {
            throw std::invalid_argument("Expected matching integer components");
        }
        return TransformEach(
            *a, [&](Value x, std::size_t i) { return Emit(op, {x, b->elements_[i]}); });
    }
    if (op != Op::ADD && op != Op::SUB && op != Op::MUL && op != Op::DIV && op != Op::MIN &&
        op != Op::MAX) {
        throw std::invalid_argument("Unsupported vector or matrix operator");
    }

    /*
     * Elementwise multiply and divide have their own named overloads.
     * Ordinary multiplication contracts axes or scales by one matching scalar.
     */
    const auto left  = IsLinear(args[0]);
    const auto right = IsLinear(args[1]);
    if (left && right) {
        if (op == Op::MUL) {
            return Product(args[0], args[1]);
        }
        const auto a = ReadLinear(args[0]);
        const auto b = ReadLinear(args[1]);
        CheckPair(*a, *b);
        if (op == Op::DIV || (a->columns_ && (op == Op::MIN || op == Op::MAX))) {
            throw std::invalid_argument("Unsupported paired linear operation");
        }
        return TransformEach(
            *a, [&](Value x, std::size_t i) { return Emit(op, {x, b->elements_[i]}); });
    }
    const auto data   = ReadLinear(args[left ? 0 : 1]);
    const auto scalar = args[left ? 1 : 0];
    const auto first  = data->elements_.front();
    if (op != Op::MUL && op != Op::DIV) {
        throw std::invalid_argument("Only multiplication and division allow scalar broadcasts");
    }
    if (IsFloat64(first)) {
        (void)Bits64(scalar);
    } else if (IsBinary16(first)) {
        CheckFloat16(first, scalar);
    } else if (
        IsInteger(first) ? IntegerTypeOf(first) != IntegerTypeOf(scalar)
                         : Recording::Current().Resolve(scalar).type_ != "f32") {
        throw std::invalid_argument("Linear scaling needs a matching scalar");
    }
    const auto result = TransformEach(*data, [&](Value x, std::size_t) {
        return left ? Emit(op, {x, scalar}) : Emit(op, {scalar, x});
    });
    if (IsInteger(first)) {
        return result;
    }

    /*
     * Accumulate the broadcast scalar in row-major order. Reversing an
     * elementwise expansion would add its contributions in reverse order.
     */
    const auto shape = args[left ? 0 : 1];
    return Recording::Current().WithPullbacks(std::array{shape, scalar}, result, [=](Value seed) {
        if (op == Op::DIV && left) {
            const auto sum = data->columns_ ? DDot(shape, seed) : Dot(shape, seed);
            return std::vector<Value>{seed / scalar, Detail::NativeNegate(sum / (scalar * scalar))};
        }

        /*
         * Scaling a matrix and dividing by an aggregate use separate
         * products and additions, including on devices with fused DDot.
         */
        const auto accumulate = [=](Value factors) {
            if (!data->columns_ && op == Op::MUL) {
                return Dot(shape, seed);
            }
            const auto terms = ReadLinear(CwMul(factors, seed));
            auto       sum   = FloatLike(scalar, 0);
            for (auto term : terms->elements_) {
                sum = sum + term;
            }
            return sum;
        };
        if (op == Op::MUL) {
            return std::vector<Value>{seed * scalar, accumulate(shape)};
        }

        /*
         * Scalar over matrix uses a separately rounded reciprocal for
         * each component of both adjoints.
         */
        const auto inverse = FloatLike(scalar, 1) / shape;
        const auto sum     = accumulate(inverse);
        return std::vector<Value>{-CwMul(CwMul(seed * scalar, inverse), inverse), sum};
    });
}

}  // namespace Detail

}  // namespace XOS::Parallix
