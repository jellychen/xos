/**
 * @file gradient.cc
 * @brief Record scalar and shaped reverse-mode derivatives as ordinary portable nodes.
 */

#include "gradient.h"

#include "linear-access.h"
#include "tile-access.h"
#include "tile-view.h"
#include "../ir/recording.h"

#include <optional>
#include <stdexcept>
#include <utility>

namespace XOS::Parallix {

namespace {
/**
 * @brief Borrow scalar components while retaining an aggregate in the recording.
 * @param value Scalar or shaped handle in the caller's frame.
 * @return Components valid until the caller returns or the recording is destroyed.
 * @throws std::logic_error For an expired aggregate.
 */
std::span<const Value> Elements(const Value& value) {
    if (Detail::IsLinear(value)) {
        return Detail::ReadLinear(value)->elements_;
    }
    return {&value, 1};
}

/**
 * @brief Flatten outputs and seeds, differentiate once and restore each target's shape.
 * @param output Result in the active recording.
 * @param inputs Scalar, vector or matrix targets borrowed during recording.
 * @param seed Optional output cotangent. Only scalar outputs allow an implicit unit seed.
 * @return Gradients matching the ranks, dimensions and order of the input handles.
 * @throws std::logic_error For shape, type or scope errors or unsupported operations.
 */
std::vector<Value>
Differentiate(Value output, std::span<const Value> inputs, std::optional<Value> seed) {
    /*
     * A one-element vector is still distinct from a scalar. Equal element
     * counts alone also cannot distinguish a matrix from its transpose.
     */
    if (Detail::IsTile(output)) {
        if (seed && Detail::IsTile(*seed) && TileShapeOf(output) != TileShapeOf(*seed)) {
            throw std::invalid_argument("Tile gradient seed shape mismatch");
        }
        output = TileRead(output);
    }
    if (seed && Detail::IsTile(*seed)) {
        seed = TileRead(*seed);
    }
    if (Detail::IsLinear(output)) {
        if (!seed || !Detail::IsLinear(*seed)) {
            throw std::invalid_argument("Shaped gradient output requires a matching seed");
        }
        const auto result = Detail::ReadLinear(output);
        const auto weight = Detail::ReadLinear(*seed);
        if (result->rows_ != weight->rows_ || result->columns_ != weight->columns_ ||
            result->kind_ != weight->kind_) {
            throw std::invalid_argument("Gradient seed shape mismatch");
        }
    } else if (seed && Detail::IsLinear(*seed)) {
        throw std::invalid_argument("Expected a scalar gradient seed");
    }

    /*
     * Flatten by graph identity, preserving aliases. Both occurrences
     * of a shared input receive its full accumulated derivative.
     */
    std::vector<Value> targets;
    for (auto input : inputs) {
        const auto values = Elements(input);
        targets.insert(targets.end(), values.begin(), values.end());
    }
    const auto weights = seed ? Elements(*seed) : std::span<const Value>{};
    const auto flat    = Detail::Recording::Current().Gradient(Elements(output), targets, weights);

    /*
     * The reverse sweep never creates device arrays. Repack only graph
     * handles, preserving row-major order and vector rank.
     */
    std::vector<Value> result;
    result.reserve(inputs.size());
    auto remaining = std::span(flat);
    for (auto input : inputs) {
        if (Detail::IsLinear(input)) {
            const auto data  = Detail::ReadLinear(input);
            const auto group = remaining.first(data->elements_.size());
            result.push_back(
                Detail::PackLinear(
                    data->rows_, data->columns_, {group.begin(), group.end()}, data->kind_));
            remaining = remaining.subspan(group.size());
        } else {
            result.push_back(remaining.front());
            remaining = remaining.subspan(1);
        }
    }
    return result;
}
}

/**
 * @brief Differentiate a scalar result in one reverse pass.
 * @param output Scalar numeric result of a pure expression.
 * @param input Scalar, vector or matrix target in this graph.
 * @return A matching derivative, zero for integer array inputs.
 * @throws std::logic_error For invalid scope, shapes, types or unsupported effects.
 */
Value Grad(Value output, Value input) {
    return Differentiate(output, {&input, 1}, std::nullopt).front();
}

/**
 * @brief Compute a vector-Jacobian product in one reverse pass.
 * @param output Scalar, vector or matrix of numeric expressions.
 * @param input Scalar, vector or matrix target in this graph.
 * @param seed A cotangent matching output shape and precision.
 * @return A matching derivative, zero for integer array inputs.
 * @throws std::logic_error For invalid scope, shapes, types or unsupported effects.
 */
Value Grad(Value output, Value input, Value seed) {
    return Differentiate(output, {&input, 1}, seed).front();
}

/**
 * @brief Differentiate a scalar result in one reverse pass.
 * @param output Scalar numeric result of a pure expression.
 * @param inputs Borrowed scalar, vector or matrix targets in result order.
 * @return Ordered derivatives preserving input shapes, zero for integer array inputs.
 * @throws std::logic_error For invalid scope, shapes, types or unsupported effects.
 */
std::vector<Value> Gradients(Value output, std::span<const Value> inputs) {
    return Differentiate(output, inputs, std::nullopt);
}

/**
 * @brief Compute a vector-Jacobian product in one reverse pass.
 * @param output Scalar, vector or matrix of numeric expressions.
 * @param inputs Borrowed scalar, vector or matrix targets in result order.
 * @param seed A matching cotangent. Floating outputs permit an empty target list.
 * @return Ordered derivatives preserving input shapes, zero for integer array inputs.
 * @throws std::logic_error For invalid scope, shapes, types or unsupported effects.
 */
std::vector<Value> Gradients(Value output, std::span<const Value> inputs, Value seed) {
    return Differentiate(output, inputs, seed);
}

}  // namespace XOS::Parallix
