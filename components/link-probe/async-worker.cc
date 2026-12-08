/**
 * @file async-worker.cc
 * @brief Runs asynchronous diagnostics with bounded admission and prompt queued cancellation.
 */

#include "async-worker.h"

#include "diagnostic-task.h"

#include <algorithm>
#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace XOS::LinkProbe::Detail {
namespace {

/**
 * @brief Synchronizes queue membership with worker and cancellation claims.
 */
struct QueueState {
    /**
     * @brief Guards queue membership, claims and closing state.
     */
    std::mutex mutex_;

    /**
     * @brief Wakes workers when tasks are queued or shutdown begins.
     */
    std::condition_variable ready_;

    /**
     * @brief Tasks waiting in submission order.
     */
    DiagnosticQueue pending_;

    /**
     * @brief Number of jobs claimed by workers, guarded by the queue mutex.
     */
    std::size_t active_ = 0;

    /**
     * @brief Set when workers should stop taking new tasks.
     */
    bool closing_ = false;
};

/**
 * @brief Claim a task under the queue mutex and remove it if it was enqueued.
 * @param queue Queue whose mutex is already held.
 * @param task Task with an unclaimed result.
 */
void Claim(QueueState& queue, DiagnosticTask& task) noexcept {
    task.claimed_ = true;
    if (task.position_) {
        queue.pending_.erase(*task.position_);
        task.position_.reset();
    }
}

/**
 * @brief Complete cancellation only if a worker has yet to claim the diagnostic.
 * @param queue Shared queue state kept alive by the cancellation callback.
 * @param task Pending task kept alive through result publication.
 */
void CancelQueued(QueueState& queue, DiagnosticTask& task) noexcept {
    {
        const std::lock_guard lock(queue.mutex_);
        if (task.claimed_) {
            return;
        }
        Claim(queue, task);
    }
    task.Complete(Result{.status_ = Status::CANCELLED});
}

/**
 * @brief Runs queued diagnostics with a small fixed thread count.
 */
class WorkerPool {
public:

    /**
     * @brief Start workers and join any partially started set if construction fails.
     * @throws std::system_error If a worker cannot start.
     * @throws std::bad_alloc If shared state or worker storage cannot be allocated.
     */
    WorkerPool() {
        const auto count = std::clamp(std::thread::hardware_concurrency(), 1u, kDiagnosticWorkers);
        workers_.reserve(count);
        try {
            for (unsigned index = 0; index < count; ++index) {
                workers_.emplace_back([this] { Work(shutdown_.get_token()); });
            }
        } catch (...) {
            Shutdown();
            throw;
        }
    }

    /**
     * @brief Complete queued requests and request cancellation from active workers.
     */
    ~WorkerPool() {
        Shutdown();
    }

    /**
     * @brief Submit a job while accounting for cancellation before admission.
     * @param job Owned diagnostic invocation.
     * @param stop Caller token that may cancel the job while queued.
     * @return Future for normal completion, cancellation or queue saturation.
     * @throws std::bad_alloc If the task or queue cannot be allocated.
     */
    [[nodiscard]] std::future<Result> Submit(DiagnosticJob&& job, XOS::Common::StopToken stop) {
        const auto task   = std::make_shared<DiagnosticTask>(std::move(job));
        auto       result = task->result_->get_future();

        // Registration can immediately run the callback, so it must precede locking the queue.
        if (stop.stop_possible()) {
            task->on_stop_.emplace(
                stop, [queue = std::weak_ptr(queue_), pending = std::weak_ptr(task)]() noexcept {
                    const auto owner  = queue.lock();
                    const auto target = pending.lock();
                    if (owner && target) {
                        CancelQueued(*owner, *target);
                    }
                });
        }

        Status rejected = Status::BUSY;
        {
            const std::lock_guard lock(queue_->mutex_);
            if (task->claimed_) {
                return result;
            }
            if (!queue_->closing_ && queue_->pending_.size() < kDiagnosticQueueLimit) {
                task->position_ = queue_->pending_.insert(queue_->pending_.end(), task);
                queue_->ready_.notify_one();
                return result;
            }
            if (queue_->closing_) {
                rejected = Status::CANCELLED;
            }
            Claim(*queue_, *task);
        }
        task->Complete(Result{.status_ = rejected});
        return result;
    }

    /**
     * @brief Admit a job only when the sum of active and pending work leaves a worker available.
     * @param job Invocation to run on the reserved worker.
     * @param completion Handler called after the worker releases its slot.
     * @return True once a worker slot has been reserved.
     */
    [[nodiscard]] bool TrySubmit(DiagnosticJob&& job, DiagnosticCompletion&& completion) {
        const std::lock_guard lock(queue_->mutex_);
        if (queue_->closing_ || queue_->active_ + queue_->pending_.size() >= workers_.size()) {
            return false;
        }
        auto task       = std::make_shared<DiagnosticTask>(std::move(job), std::move(completion));
        task->position_ = queue_->pending_.insert(queue_->pending_.end(), task);
        queue_->ready_.notify_one();
        return true;
    }

private:

    /**
     * @brief Close admission, complete pending requests, and join the workers already started.
     */
    void Shutdown() noexcept {
        {
            const std::lock_guard lock(queue_->mutex_);
            queue_->closing_ = true;
        }
        queue_->ready_.notify_all();
        shutdown_.request_stop();

        // Resolve pending requests even while an active job is returning from a system call.
        while (true) {
            std::shared_ptr<DiagnosticTask> task;
            {
                const std::lock_guard lock(queue_->mutex_);
                if (queue_->pending_.empty()) {
                    break;
                }
                task = queue_->pending_.front();
                Claim(*queue_, *task);
            }
            task->Complete(Result{.status_ = Status::CANCELLED});
        }

        for (auto& worker : workers_) {
            worker.join();
        }
    }

    /**
     * @brief Acquire queued jobs and run them outside the mutex.
     * @param stop Pool shutdown token passed to active jobs.
     */
    void Work(XOS::Common::StopToken stop) {
        while (true) {
            std::shared_ptr<DiagnosticTask> task;
            {
                std::unique_lock lock(queue_->mutex_);
                queue_->ready_.wait(
                    lock, [this] { return queue_->closing_ || !queue_->pending_.empty(); });
                if (queue_->closing_) {
                    return;
                }
                task = queue_->pending_.front();
                Claim(*queue_, *task);
                ++queue_->active_;
            }
            // Deregistration may wait for the callback to leave the queue mutex.
            task->on_stop_.reset();
            Result             result;
            std::exception_ptr failure;
            try {
                result = task->job_(stop);
            } catch (...) {
                failure = std::current_exception();
            }
            {
                const std::lock_guard lock(queue_->mutex_);
                --queue_->active_;
            }
            task->Complete(std::move(result), std::move(failure));
        }
    }

    /**
     * @brief Shared queue kept available to any in-flight cancellation callback.
     */
    std::shared_ptr<QueueState> queue_ = std::make_shared<QueueState>();

    /**
     * @brief Cancellation state for diagnostics already running during shutdown.
     */
    XOS::Common::StopSource shutdown_;

    /**
     * @brief Workers joined before releasing queue and cancellation state.
     */
    std::vector<std::thread> workers_;
};

/**
 * @brief Obtain the single pool shared by all diagnostic submission paths.
 * @return Borrowed process-wide worker pool.
 */
WorkerPool& SharedWorkerPool() {
    static WorkerPool workers;
    return workers;
}

}  // namespace

/**
 * @brief Submit a job to the process-wide diagnostic worker pool.
 * @param job Owned diagnostic invocation.
 * @param stop Caller cancellation while the invocation is queued.
 * @return Future fulfilled with a result or worker exception.
 * @throws std::system_error If the workers cannot start.
 * @throws std::bad_alloc If the pool or task cannot be allocated.
 */
std::future<Result> QueueDiagnostic(DiagnosticJob job, XOS::Common::StopToken stop) {
    return SharedWorkerPool().Submit(std::move(job), stop);
}

/**
 * @brief Submit an invocation only when an existing worker can take it without waiting.
 * @param job Owned diagnostic invocation.
 * @param completion Owned handler called for admitted work.
 * @return True when the job reserves a worker slot.
 */
bool TryQueueDiagnostic(DiagnosticJob job, DiagnosticCompletion completion) {
    return SharedWorkerPool().TrySubmit(std::move(job), std::move(completion));
}

}  // namespace XOS::LinkProbe::Detail
