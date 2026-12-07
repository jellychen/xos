/**
 * @file post-task-and-reply.h
 * @brief Runs work on one task destination and delivers its reply on the origin sequence.
 */

#ifndef COMMON_THREAD_POST_TASK_AND_REPLY_H
#define COMMON_THREAD_POST_TASK_AND_REPLY_H

#include "run-loop.h"
#include "task-runner.h"

#include <memory>
#include <optional>
#include <system_error>
#include <type_traits>
#include <utility>

namespace XOS::Common {

/**
 * @brief Submit worker work followed by an owner-thread reply.
 * @param worker Pool to receive the work.
 * @param origin Reply loop owned by the calling thread.
 * @param task Background callback consumed by this call.
 * @param reply Callback consumed by this call and invoked after successful background work.
 * @param traits Scheduling requirements for the worker callback.
 * @return Worker ticket, invalid_argument for empty callbacks or invalid traits,
 *         operation_not_permitted on a foreign origin thread, operation_not_supported for
 *         an unavailable blocking group, operation_canceled for a closed queue, no_buffer_space
 *         when either queue is full, or value_too_large if scheduling IDs are exhausted.
 * @details Accepted work reserves capacity on the origin before submission. The reply can run
 *          only on the origin and is discarded if the origin closes before publication or the
 *          worker callback is canceled or throws. The origin owns ready replies as ordinary tasks.
 *          Discarded captures may be released by whichever thread closes or cancels the work.
 *          The worker ticket cancels only until the worker claims its callback.
 * @throws std::bad_alloc If initial queue or callback storage cannot be allocated.
 */
[[nodiscard]] Result<TaskTicket, std::errc> PostTaskAndReply(
    TaskRunner&      worker,
    RunLoop&         origin,
    TaskRunner::Task task,
    RunLoop::Task    reply,
    TaskTraits       traits = {});

/**
 * @brief Submit work on a logical worker sequence and reply on the caller's loop.
 * @param worker Sequence whose fixed scheduling traits apply to the background callback.
 * @param origin Reply loop owned by the calling thread.
 * @param task Background callback consumed by this call.
 * @param reply Callback consumed by this call and invoked after successful background work.
 * @return Worker ticket or the posting error. An expired sequence reports operation_canceled.
 * @details Capacity, cancellation and capture lifetime follow the TaskRunner overload.
 * @throws std::bad_alloc If initial queue or callback storage cannot be allocated.
 */
[[nodiscard]] Result<TaskTicket, std::errc> PostTaskAndReply(
    const SequencedTaskRunner& worker,
    RunLoop&                   origin,
    SequencedTaskRunner::Task  task,
    RunLoop::Task              reply);

/**
 * @brief Submit pool work with a reply on the current native, portable or pooled sequence.
 * @param worker Pool to receive the work.
 * @param origin Sequence currently executing the caller.
 * @param task Background callback consumed by this call.
 * @param reply Callback consumed by this call and invoked after successful background work.
 * @param traits Scheduling requirements for the worker callback.
 * @return Worker ticket or the posting error documented by the RunLoop overload.
 * @throws std::bad_alloc If initial queue or callback storage cannot be allocated.
 */
[[nodiscard]] Result<TaskTicket, std::errc> PostTaskAndReply(
    TaskRunner&                worker,
    const SequencedTaskRunner& origin,
    TaskRunner::Task           task,
    SequencedTaskRunner::Task  reply,
    TaskTraits                 traits = {});

/**
 * @brief Submit work to a sequence and post its reply back to the caller's sequence.
 * @param worker Logical sequence receiving the background work.
 * @param origin Sequence currently executing the caller.
 * @param task Background callback consumed by this call.
 * @param reply Callback consumed by this call and invoked after successful background work.
 * @return Worker ticket or the posting error documented by the RunLoop overload.
 * @throws std::bad_alloc If initial queue or callback storage cannot be allocated.
 */
[[nodiscard]] Result<TaskTicket, std::errc> PostTaskAndReply(
    const SequencedTaskRunner& worker,
    const SequencedTaskRunner& origin,
    SequencedTaskRunner::Task  task,
    SequencedTaskRunner::Task  reply);

namespace Detail {

/**
 * @brief Materializes a returned value directly in the state delivered to the reply.
 * @tparam Value Object type returned by the worker.
 */
template <class Value>
struct TaskReplyValue {
    /**
     * @brief Initialize the result without an intermediate copy or move.
     * @param task Worker callback consumed to construct the value.
     * @throws Any exception from the task.
     */
    explicit TaskReplyValue(OnceCallback<Value()>& task) : value_(std::move(task).Run()) {
    }

    /**
     * @brief Result owned through reply execution or cancellation.
     */
    Value value_;
};

/**
 * @brief Check whether the reply accepts the exact produced type by value or reference.
 * @tparam Value Type returned by the work.
 * @tparam ReplyArg Parameter accepted by the reply.
 */
template <class Value, class ReplyArg>
concept TaskReplyCompatible =
    std::is_object_v<Value> && std::is_same_v<Value, std::remove_cvref_t<ReplyArg>> &&
    std::is_convertible_v<Value&&, ReplyArg>;

/**
 * @brief Connect a typed result to the same cancellation lifecycle as an untyped reply.
 * @tparam Value Type returned by the work.
 * @tparam ReplyArg Type accepted by the reply.
 * @tparam Submit Callable accepting the adapted worker and reply tasks.
 * @param submit Dispatch operation for the selected worker.
 * @param task Work callback consumed by this call.
 * @param reply Reply callback consumed by this call.
 * @return Worker ticket or the error explaining rejection.
 * @throws std::bad_alloc If result storage or the adapted callbacks cannot be allocated.
 */
template <class Value, class ReplyArg, class Submit>
    requires TaskReplyCompatible<Value, ReplyArg>
[[nodiscard]] Result<TaskTicket, std::errc> SubmitTaskReplyValue(
    Submit&&                       submit,
    OnceCallback<Value()>&&        task,
    OnceCallback<void(ReplyArg)>&& reply) {
    if (!task || !reply) {
        return Result<TaskTicket, std::errc>::Failure(std::errc::invalid_argument);
    }

    auto                      result = std::make_shared<std::optional<TaskReplyValue<Value>>>();
    SequencedTaskRunner::Task work(
        [result, task = std::move(task)]() mutable { result->emplace(task); });
    SequencedTaskRunner::Task deliver(
        [result = std::move(result), reply = std::move(reply)]() mutable {
            std::move(reply).Run(std::move(result->value().value_));
        });
    return std::forward<Submit>(submit)(std::move(work), std::move(deliver));
}

}  // namespace Detail

/**
 * @brief Run work on a pool and deliver its value as a callback on the origin sequence.
 * @tparam Value Object type returned by the worker.
 * @tparam ReplyArg The same type by value, const reference or rvalue reference.
 * @param worker Pool to receive the work.
 * @param origin Sequence currently executing the caller.
 * @param task Worker callback consumed by this call.
 * @param reply Callback consumed by this call. Borrowed results are valid during invocation.
 * @param traits Scheduling requirements for the worker callback.
 * @return Worker ticket or the errors documented by PostTaskAndReply().
 * @throws std::bad_alloc If initial storage cannot be allocated.
 */
template <class Value, class ReplyArg>
    requires Detail::TaskReplyCompatible<Value, ReplyArg>
[[nodiscard]] Result<TaskTicket, std::errc> PostTaskAndReplyWithResult(
    TaskRunner&                  worker,
    const SequencedTaskRunner&   origin,
    OnceCallback<Value()>        task,
    OnceCallback<void(ReplyArg)> reply,
    TaskTraits                   traits = {}) {
    return Detail::SubmitTaskReplyValue(
        [&](SequencedTaskRunner::Task work, SequencedTaskRunner::Task deliver) {
            return PostTaskAndReply(worker, origin, std::move(work), std::move(deliver), traits);
        },
        std::move(task),
        std::move(reply));
}

/**
 * @brief Run work on a logical sequence and deliver its value on the caller's sequence.
 * @tparam Value Object type returned by the worker.
 * @tparam ReplyArg The same type by value, const reference or rvalue reference.
 * @param worker Sequence to receive the work.
 * @param origin Sequence currently executing the caller.
 * @param task Worker callback consumed by this call.
 * @param reply Callback consumed by this call. Borrowed results are valid during invocation.
 * @return Worker ticket or the errors documented by PostTaskAndReply().
 * @throws std::bad_alloc If initial storage cannot be allocated.
 */
template <class Value, class ReplyArg>
    requires Detail::TaskReplyCompatible<Value, ReplyArg>
[[nodiscard]] Result<TaskTicket, std::errc> PostTaskAndReplyWithResult(
    const SequencedTaskRunner&   worker,
    const SequencedTaskRunner&   origin,
    OnceCallback<Value()>        task,
    OnceCallback<void(ReplyArg)> reply) {
    return Detail::SubmitTaskReplyValue(
        [&](SequencedTaskRunner::Task work, SequencedTaskRunner::Task deliver) {
            return PostTaskAndReply(worker, origin, std::move(work), std::move(deliver));
        },
        std::move(task),
        std::move(reply));
}

/**
 * @brief Run work on a pool and deliver its value as an owner-thread callback argument.
 * @tparam Value Object type returned by the worker.
 * @tparam ReplyArg The same type by value, const reference or rvalue reference.
 * @param worker Pool to receive the work.
 * @param origin Reply loop owned by the calling thread.
 * @param task Worker callback consumed by this call.
 * @param reply Callback consumed by this call. Borrowed results are valid during the invocation.
 * @param traits Scheduling requirements for the worker callback.
 * @return Worker ticket or the errors documented by PostTaskAndReply().
 * @throws std::bad_alloc If initial storage cannot be allocated.
 */
template <class Value, class ReplyArg>
    requires Detail::TaskReplyCompatible<Value, ReplyArg>
[[nodiscard]] Result<TaskTicket, std::errc> PostTaskAndReplyWithResult(
    TaskRunner&                  worker,
    RunLoop&                     origin,
    OnceCallback<Value()>        task,
    OnceCallback<void(ReplyArg)> reply,
    TaskTraits                   traits = {}) {
    return PostTaskAndReplyWithResult(
        worker, origin.GetTaskRunner(), std::move(task), std::move(reply), traits);
}

/**
 * @brief Run work on a logical sequence and deliver its value on the caller's loop.
 * @tparam Value Object type returned by the worker.
 * @tparam ReplyArg The same type by value, const reference or rvalue reference.
 * @param worker Sequence to receive the work.
 * @param origin Reply loop owned by the calling thread.
 * @param task Worker callback consumed by this call.
 * @param reply Callback consumed by this call. Borrowed results are valid during the invocation.
 * @return Worker ticket or the errors documented by PostTaskAndReply().
 * @throws std::bad_alloc If initial storage cannot be allocated.
 */
template <class Value, class ReplyArg>
    requires Detail::TaskReplyCompatible<Value, ReplyArg>
[[nodiscard]] Result<TaskTicket, std::errc> PostTaskAndReplyWithResult(
    const SequencedTaskRunner&   worker,
    RunLoop&                     origin,
    OnceCallback<Value()>        task,
    OnceCallback<void(ReplyArg)> reply) {
    return PostTaskAndReplyWithResult(
        worker, origin.GetTaskRunner(), std::move(task), std::move(reply));
}

}  // namespace XOS::Common

#endif  // COMMON_THREAD_POST_TASK_AND_REPLY_H
