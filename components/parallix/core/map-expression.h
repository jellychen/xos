/**
 * @file map-expression.h
 * @brief Adapt a C++ expression with positional arguments to a single array dispatch.
 */

#ifndef PARALLIX_CORE_MAP_EXPRESSION_H
#define PARALLIX_CORE_MAP_EXPRESSION_H

#include "ir/kernel.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <functional>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace XOS::Parallix {

class Computer;
struct Vector2;
struct Vector3;

namespace Detail {

/**
 * @brief Flatten a typed component group for a single multi-output dispatch.
 * @tparam Result A scalar handle, fixed array, Vector2 or Vector3.
 * @param result Borrowed callback result with graph-owned components.
 * @return Value or fixed array of handles in coordinate order.
 */
template <typename Result>
[[nodiscard]] auto MapResult(const Result& result) {
    if constexpr (std::same_as<Result, Vector2>) {
        return std::array{result.x_, result.y_};
    } else if constexpr (std::same_as<Result, Vector3>) {
        return std::array{result.x_, result.y_, result.z_};
    } else {
        return result;
    }
}

/**
 * @brief Snapshot a shared tile result before exporting it to a float array.
 * @param result A scalar expression or shared tile in the current graph.
 * @return The scalar or the logical element at this lane, zero outside a tile.
 * @throws std::logic_error For an invalid snapshot or recording.
 */
[[nodiscard]] Value MapElement(Value result);

/**
 * @brief Snapshot borrowed sources and record all scalar results in one kernel.
 * @param computer Bound execution target.
 * @param options Per-kernel compilation policy.
 * @param inputs One or more equal-length float ranges valid through the call.
 * @param outputs Empty owned result vectors, one per output.
 * @param record Callback receiving input nodes and filling the requested result nodes.
 * @throws std::logic_error For invalid extents, graphs or result types.
 * @throws std::runtime_error For backend failures.
 */
void MapColumns(
    const Computer&                                                      computer,
    KernelOptions                                                        options,
    std::span<const std::span<const float>>                              inputs,
    std::span<std::vector<float>>                                        outputs,
    const std::function<void(std::span<const Value>, std::span<Value>)>& record);

/**
 * @brief Snapshot borrowed sources and record all scalar results in one kernel.
 * @param computer Bound execution target.
 * @param options Per-kernel compilation policy.
 * @param inputs One or more equal-length double ranges valid through the call.
 * @param outputs Empty owned result vectors, one per output.
 * @param record Callback receiving input nodes and filling the requested result nodes.
 * @throws std::logic_error For invalid extents, graphs or result types.
 * @throws std::runtime_error For backend failures.
 */
void MapColumns(
    const Computer&                                                      computer,
    KernelOptions                                                        options,
    std::span<const std::span<const double>>                             inputs,
    std::span<std::vector<double>>                                       outputs,
    const std::function<void(std::span<const Value>, std::span<Value>)>& record);

/**
 * @brief Expand all but the last argument as inputs to the final callable.
 * @param computer Bound execution target.
 * @param args Borrowed arrays followed by a scalar or fixed-width expression.
 * @param indices Positions of the input arrays, excluding the callable.
 * @param options Per-kernel compilation policy.
 * @return A vector for a single node or an array of vectors in result order.
 * @throws std::logic_error For invalid extents, graphs or result types.
 * @throws std::runtime_error For backend failures.
 */
template <typename Tuple, std::size_t... I>
[[nodiscard]] auto MapExpression(
    const Computer&           computer,
    const Tuple&              args,
    std::index_sequence<I...> indices,
    KernelOptions             options = {}) {
    /*
     * Keep the caller's expression by reference for the synchronous recording.
     * The number of inputs and outputs is known before touching any array.
     */
    using Scalar = typename std::remove_cvref_t<decltype(std::get<0>(args))>::value_type;
    auto&            expression = std::get<indices.size()>(args);
    const std::array inputs{std::span<const Scalar>(std::get<I>(args))...};
    const auto       invoke = [&](std::span<const Value> values) {
        return MapResult(std::invoke(expression, Value(values[I])...));
    };
    using Result = decltype(invoke({}));
    if constexpr (std::same_as<Result, Value>) {
        std::vector<Scalar> output;
        MapColumns(computer, options, inputs, {&output, 1}, [&](auto values, auto results) {
            results.front() = invoke(values);
        });
        return output;
    } else {
        /*
         * A fixed count gives callers structured bindings and eliminates
         * runtime disagreement between the expression and its output list.
         */
        constexpr auto kCount = std::tuple_size_v<Result>;
        static_assert(
            kCount && std::same_as<Result, std::array<Value, kCount>>,
            "Map expects a scalar node or a nonempty std::array of scalar nodes");
        std::array<std::vector<Scalar>, kCount> outputs;
        MapColumns(computer, options, inputs, outputs, [&](auto values, auto results) {
            std::ranges::copy(invoke(values), results.begin());
        });
        return outputs;
    }
}

}  // namespace Detail
}  // namespace XOS::Parallix

#endif
