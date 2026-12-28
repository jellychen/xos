/**
 * @file parallel.h
 * @brief Synchronous parallel algorithms with an optional oneTBB backend.
 */

#ifndef COMMON_THREADING_PARALLEL_H
#define COMMON_THREADING_PARALLEL_H

#include "parallel-options.h"

#include <array>
#include <concepts>
#include <cstddef>
#include <functional>
#include <ranges>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>

namespace XOS::Common::Threading {

/**
 * @brief Reports whether the linked Common library uses oneTBB for parallel algorithms.
 */
[[nodiscard]] bool HasOneTbb() noexcept;

/**
 * @brief Run nested parallel work without letting the caller steal unrelated tasks.
 * @param work Synchronous callback borrowed until return. May throw.
 * @details Use inside a one-time initializer whose outer tasks can request the
 * same resource. Serial builds invoke the callback directly.
 */
void RunIsolated(const std::function<void()>& work);

namespace Detail {

/**
 * @brief Runs a borrowed range callback on disjoint portions of [0, count).
 * @param count Number of indices in the range.
 * @param options Scheduling options. Invalid options throw std::invalid_argument.
 * @param context Borrowed callable state, valid through completion.
 * @param invoke Function that dispatches a chunk to the callable state.
 */
void RunParallelRanges(
    std::size_t            count,
    const ParallelOptions& options,
    const void*            context,
    void (*invoke)(const void*, std::size_t, std::size_t));

}  // namespace Detail

/**
 * @brief Calls body(begin, end) for disjoint chunks of the half-open interval [first, last).
 * @param first Inclusive index.
 * @param last Exclusive index. An empty or reversed range does no work.
 * @param body Borrowed callback. It may be invoked concurrently and in any order.
 * @param options Scheduling options for the call. Invalid values throw std::invalid_argument
 * for a nonempty interval.
 * @throws std::length_error If the number of indices does not fit in std::size_t.
 *
 * All invocations finish before the call returns or rethrows a callback exception.
 * Some chunks may be skipped after an exception. Builds without oneTBB call body
 * once on the calling thread for the entire nonempty range.
 */
template <std::integral Index, typename Function>
    requires(!std::same_as<Index, bool> && std::invocable<Function&, Index, Index>)
void ParallelForRanges(
    Index                  first,
    Index                  last,
    Function&&             body,
    const ParallelOptions& options = {}) {
    if (first >= last) {
        return;
    }

    // Use unsigned arithmetic so an interval spanning zero can exceed the signed index limit.
    using Unsigned = std::make_unsigned_t<Index>;
    const auto width =
        static_cast<Unsigned>(static_cast<Unsigned>(last) - static_cast<Unsigned>(first));
    if (!std::in_range<std::size_t>(width)) {
        throw std::length_error("parallel range is too large");
    }

    // Count offsets from the first index and convert back at the chunk boundaries.
    const auto visit = [first, &body](std::size_t begin, std::size_t end) {
        const auto toIndex = [first](std::size_t offset) {
            return static_cast<Index>(static_cast<Unsigned>(
                static_cast<Unsigned>(first) + static_cast<Unsigned>(offset)));
        };
        std::invoke(body, toIndex(begin), toIndex(end));
    };
    Detail::RunParallelRanges(
        static_cast<std::size_t>(width),
        options,
        &visit,
        [](const void* context, std::size_t begin, std::size_t end) {
            (*static_cast<decltype(visit)*>(context))(begin, end);
        });
}

/**
 * @brief Calls body(index) once per index in [first, last) on successful completion.
 * @param first Inclusive index.
 * @param last Exclusive index. An empty or reversed range does no work.
 * @param body Borrowed callback. It may be invoked concurrently and in any order.
 * @param options Scheduling options for the call.
 *
 * Uses the synchronous execution and exception semantics of ParallelForRanges().
 */
template <std::integral Index, typename Function>
    requires(!std::same_as<Index, bool> && std::invocable<Function&, Index>)
void ParallelFor(Index first, Index last, Function&& body, const ParallelOptions& options = {}) {
    ParallelForRanges(
        first,
        last,
        [&body](Index begin, Index end) {
            for (Index index = begin; index < end; ++index) {
                std::invoke(body, Index{index});
            }
        },
        options);
}

/**
 * @brief Calls body(element) once per element of a contiguous range on successful completion.
 * @param elements Borrowed storage such as a vector, span, or array. Keep it valid and
 * avoid changing its size while callbacks execute.
 * @param body Borrowed callback receiving a reference that preserves element constness.
 * It may be invoked concurrently and in any order.
 * @param options Scheduling options for the call.
 */
template <std::ranges::contiguous_range Range, typename Function>
    requires(
        std::ranges::sized_range<Range> &&
        std::invocable<Function&, std::ranges::range_reference_t<Range>>)
void ParallelForEach(Range&& elements, Function&& body, const ParallelOptions& options = {}) {
    // Capture only the starting address. ParallelFor bounds every offset by the size.
    auto* const data = std::ranges::data(elements);
    ParallelFor(
        std::size_t{0},
        static_cast<std::size_t>(std::ranges::size(elements)),
        [data, &body](std::size_t index) { std::invoke(body, data[index]); },
        options);
}

/**
 * @brief Runs independent nullary tasks and waits for them to finish.
 * @param options Scheduling options for the call.
 * @param functions Borrowed tasks, each invoked once on successful completion. Tasks
 * may execute concurrently and in any order. Return values are discarded.
 *
 * Reuses the execution and exception semantics of ParallelFor(). Taking references
 * lets tasks contain move-only state.
 */
template <typename... Functions>
    requires(std::invocable<Functions&> && ...)
void ParallelInvoke(const ParallelOptions& options, Functions&&... functions) {
    const auto borrowed = std::forward_as_tuple(functions...);
    using Tasks         = decltype(borrowed);

    // A compile-time dispatch table invokes heterogeneous tasks through one indexed loop.
    static constexpr auto invoke = []<std::size_t... I>(std::index_sequence<I...>) {
        return std::array<void (*)(Tasks&), sizeof...(I)>{
            [](Tasks& tasks) { std::invoke(std::get<I>(tasks)); }...};
    }(std::index_sequence_for<Functions...>{});
    ParallelFor(
        std::size_t{0},
        invoke.size(),
        [&borrowed](std::size_t index) { invoke[index](borrowed); },
        options);
}

/**
 * @brief Runs independent nullary tasks with the default scheduling options.
 * @param functions Borrowed tasks with the same contract as the options overload.
 */
template <typename... Functions>
    requires(std::invocable<Functions&> && ...)
void ParallelInvoke(Functions&&... functions) {
    ParallelInvoke(ParallelOptions{}, std::forward<Functions>(functions)...);
}

}  // namespace XOS::Common::Threading

#endif  // COMMON_THREADING_PARALLEL_H
