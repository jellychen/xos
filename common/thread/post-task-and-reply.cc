/**
 * @file post-task-and-reply.cc
 * @brief Reserves and publishes replies on the origin sequence after background callbacks.
 */

#include "post-task-and-reply.h"
#include "task-reservation.h"

#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Reserve the reply before transferring work to a worker.
 * @tparam Submit Callable that posts the wrapped work callback.
 * @param origin Sequence that owns the reply.
 * @param task Callback transferred to the worker on acceptance.
 * @param reply Callback transferred to the origin on reservation.
 * @param submit Destination posting operation.
 * @return Worker ticket or the error explaining rejection.
 * @throws std::bad_alloc If the reply or worker entry cannot be allocated.
 */
template <class Submit>
Result<TaskTicket, std::errc> PostRelay(
    const SequencedTaskRunner&  origin,
    SequencedTaskRunner::Task&& task,
    SequencedTaskRunner::Task&& reply,
    Submit&&                    submit) {
    using RelayResult = Result<TaskTicket, std::errc>;
    if (!task || !reply) {
        return RelayResult::Failure(std::errc::invalid_argument);
    }
    auto reserved = Detail::TaskReservation::Reserve(origin, std::move(reply));
    if (!reserved) {
        return RelayResult::Failure(reserved.GetError());
    }

    // Consuming the work destroys its captures on the worker before publishing the reply.
    // A rejected, canceled or throwing task drops the reservation without running the reply.
    SequencedTaskRunner::Task relay(
        [task = std::move(task), reservation = std::move(reserved).GetValue()]() mutable {
            std::move(task).Run();
            static_cast<void>(reservation.Publish());
        });
    return std::forward<Submit>(submit)(std::move(relay));
}

}  // namespace

/**
 * @brief Dispatch work to the selected group and reserve a reply on the calling loop.
 * @param worker Pool that will run the background callback.
 * @param origin Loop that will run the reply.
 * @param task Work callback consumed by this call.
 * @param reply Reply callback consumed by this call.
 * @param traits Scheduling requirements for the background callback.
 * @return Worker ticket or a posting error.
 * @throws std::bad_alloc If initial scheduling storage cannot be allocated.
 */
Result<TaskTicket, std::errc> PostTaskAndReply(
    TaskRunner&      worker,
    RunLoop&         origin,
    TaskRunner::Task task,
    RunLoop::Task    reply,
    TaskTraits       traits) {
    return PostTaskAndReply(
        worker, origin.GetTaskRunner(), std::move(task), std::move(reply), traits);
}

/**
 * @brief Deliver a pool callback's reply on the caller's sequence.
 * @param worker Pool that runs the background callback.
 * @param origin Sequence executing the caller and receiving the reply.
 * @param task Work callback consumed by this call.
 * @param reply Reply callback consumed by this call.
 * @param traits Background scheduling requirements.
 * @return Worker ticket or a posting error.
 */
Result<TaskTicket, std::errc> PostTaskAndReply(
    TaskRunner&                worker,
    const SequencedTaskRunner& origin,
    TaskRunner::Task           task,
    SequencedTaskRunner::Task  reply,
    TaskTraits                 traits) {
    return PostRelay(origin, std::move(task), std::move(reply), [&](TaskRunner::Task&& relay) {
        return worker.TryPostCancelable(std::move(relay), traits);
    });
}

/**
 * @brief Dispatch work to one serial sequence and reserve a reply on the calling loop.
 * @param worker Sequence that will run the background callback.
 * @param origin Loop that will run the reply.
 * @param task Work callback consumed by this call.
 * @param reply Reply callback consumed by this call.
 * @return Worker ticket or a posting error.
 * @throws std::bad_alloc If initial scheduling storage cannot be allocated.
 */
Result<TaskTicket, std::errc> PostTaskAndReply(
    const SequencedTaskRunner& worker,
    RunLoop&                   origin,
    SequencedTaskRunner::Task  task,
    RunLoop::Task              reply) {
    return PostTaskAndReply(worker, origin.GetTaskRunner(), std::move(task), std::move(reply));
}

/**
 * @brief Relay work between the worker and currently executing origin sequence.
 * @param worker Sequence that runs the background callback.
 * @param origin Sequence executing the caller and receiving the reply.
 * @param task Work callback consumed by this call.
 * @param reply Reply callback consumed by this call.
 * @return Worker ticket or a posting error.
 */
Result<TaskTicket, std::errc> PostTaskAndReply(
    const SequencedTaskRunner& worker,
    const SequencedTaskRunner& origin,
    SequencedTaskRunner::Task  task,
    SequencedTaskRunner::Task  reply) {
    return PostRelay(
        origin, std::move(task), std::move(reply), [&](SequencedTaskRunner::Task&& relay) {
            using PostResult = Result<TaskTicket, std::errc>;
            TaskTicket ticket;
            const auto result = worker.Post(std::move(relay), std::nullopt, &ticket);
            return result ? PostResult::Success(std::move(ticket))
                          : PostResult::Failure(result.GetError());
        });
}

}  // namespace XOS::Common
