/**
 * @file barrier-callback.h
 * @brief Combines a fixed number of asynchronously produced results.
 */

#ifndef COMMON_FUNCTIONAL_BARRIER_CALLBACK_H
#define COMMON_FUNCTIONAL_BARRIER_CALLBACK_H

#include "once-callback.h"
#include "repeating-callback.h"
#include "../diagnostics/check.h"

#include <concepts>
#include <cstddef>
#include <deque>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>

namespace XOS::Common {
namespace Detail {

/**
 * @brief Accumulates barrier inputs and hands off an owned vector at completion.
 * @tparam T Parameter passed to each invocation.
 * @tparam Completion Callable that receives the finished vector.
 */
template <class T, class Completion>
class BarrierResults final {
public:

    /**
     * @brief Owned element type in the result vector.
     */
    using Value = std::remove_cvref_t<T>;

    /**
     * @brief Reserve all result slots up front when the element type is move-insertable.
     * @param count Positive number of arrivals to collect.
     * @param done Callback consumed when the final arrival succeeds.
     * @throws std::length_error or std::bad_alloc If the vector cannot reserve count slots.
     */
    BarrierResults(std::size_t count, Completion done) : remaining_(count), done_(std::move(done)) {
        if constexpr (std::is_move_constructible_v<Value>) {
            results_.reserve(count);
        }
    }

    /**
     * @brief Store one value and deliver results when the requested count is reached.
     * @param input Input owned by the caller or by the callback's invocation frame.
     * @throws Any exception from storing the input or invoking completion.
     * @details A failed insertion or vector construction leaves the arrival count unchanged.
     */
    void operator()(T&& input) {
        std::unique_lock lock(mutex_);
        CHECK(remaining_ != 0);
        // Copy-only elements use their lvalue constructor when their move constructor is deleted.
        if constexpr (std::constructible_from<Value, std::remove_reference_t<T>&&>) {
            results_.emplace_back(std::move(input));
        } else {
            results_.emplace_back(input);
        }
        if (remaining_ != 1) {
            --remaining_;
            return;
        }
        auto results = TakeResults();
        remaining_   = 0;
        auto done    = std::move(done_);
        lock.unlock();
        if constexpr (!std::is_move_constructible_v<Value>) {
            // Retire the staging elements outside the lock once no more arrivals can succeed.
            results_.clear();
        }
        std::move(done).Run(std::move(results));
    }

private:

    /**
     * @brief Transfer the final vector, rolling back the last arrival if it must be copied.
     * @return Results owned by the completion call.
     * @throws Any exception from constructing a vector of copy-only results.
     */
    [[nodiscard]] std::vector<Value> TakeResults() {
        if constexpr (std::is_move_constructible_v<Value>) {
            return std::move(results_);
        } else {
            try {
                // A vector range constructor only needs copy construction for forward iterators.
                return std::vector<Value>(results_.cbegin(), results_.cend());
            } catch (...) {
                results_.pop_back();
                throw;
            }
        }
    }

    /**
     * @brief Stage explicitly non-movable values in a container that can append without moving.
     */
    using Storage = std::
        conditional_t<std::is_move_constructible_v<Value>, std::vector<Value>, std::deque<Value>>;

    // The mutex protects the unfinished arrivals, accumulated values and completion target.

    /**
     * @brief Serializes arrivals and transfer of the completion callback.
     */
    std::mutex mutex_;

    /**
     * @brief Number of accepted arrivals still required to complete the barrier.
     */
    std::size_t remaining_;

    /**
     * @brief Stored callback arguments, passed to completion after the final arrival.
     */
    Storage results_;

    /**
     * @brief Owns the one-shot completion until the final arrival takes it.
     */
    Completion done_;
};

}  // namespace Detail

/**
 * @brief Run a completion callback with the results of exactly count successful arrivals.
 * @tparam T Input type accepted by the returned callback. References are stored as owned values.
 * @tparam DoneArg Vector parameter type accepted by the completion.
 * @tparam CallbackTemplate Once or repeating completion callback type.
 * @param count Number of results to collect. Zero runs completion immediately.
 * @param done Nonempty completion receiving results in unspecified order.
 * @return A copyable, thread-safe arrival callback with shared state.
 * @details Moves from mutable arguments whenever possible, including mutable references.
 *          Copies const inputs. Types with a deleted move constructor are staged by copy and
 *          copied into the final vector. Element constructors and destructors must not reenter
 *          the same barrier. Completion runs without the lock on the final arriving thread, or
 *          on the creating thread for zero inputs. Extra arrivals violate the checked contract.
 * @throws std::length_error or std::bad_alloc If result or callback storage cannot be created.
 * @throws Any exception from completion when count is zero.
 */
template <class T, class DoneArg, template <class> class CallbackTemplate>
    requires(
        !std::is_void_v<T> &&
        (std::is_move_constructible_v<std::remove_cvref_t<T>> ||
         std::is_copy_constructible_v<std::remove_cvref_t<T>>) &&
        (std::constructible_from<std::remove_cvref_t<T>, std::remove_reference_t<T> &&> ||
         std::constructible_from<std::remove_cvref_t<T>, T&>) &&
        std::same_as<std::vector<std::remove_cvref_t<T>>, std::remove_cvref_t<DoneArg>> &&
        std::is_convertible_v<std::vector<std::remove_cvref_t<T>> &&, DoneArg> &&
        (std::same_as<CallbackTemplate<void(DoneArg)>, OnceCallback<void(DoneArg)>> ||
         std::same_as<CallbackTemplate<void(DoneArg)>, RepeatingCallback<void(DoneArg)>>))
[[nodiscard]] RepeatingCallback<void(T)> BarrierCallback(
    std::size_t                     count,
    CallbackTemplate<void(DoneArg)> done) {
    CHECK(done);
    if (count == 0) {
        std::move(done).Run(std::vector<std::remove_cvref_t<T>>{});
        return RepeatingCallback<void(T)>([](T&&) { CHECK(false); });
    }
    using State = Detail::BarrierResults<T, CallbackTemplate<void(DoneArg)>>;
    return RepeatingCallback<void(T)>(std::in_place_type<State>, count, std::move(done));
}

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_BARRIER_CALLBACK_H
