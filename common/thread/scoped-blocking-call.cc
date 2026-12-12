/**
 * @file scoped-blocking-call.cc
 * @brief Publishes worker blocking annotations for task-runner compensation.
 */

#include "scoped-blocking-call.h"
#ifdef COMMON_PORTABLE

namespace XOS::Common {

/**
 * @brief Accept blocking annotations on targets without worker groups.
 * @param type Unused blocking severity.
 */
ScopedBlockingCall::ScopedBlockingCall(BlockingType /*type*/) noexcept {}

/**
 * @brief End an annotation without any worker state to restore.
 */
ScopedBlockingCall::~ScopedBlockingCall() = default;

}  // namespace XOS::Common

#else
#include "task-worker-context.h"
#include "task-runner.h"
#include "../diagnostics/check.h"

namespace XOS::Common {

/**
 * @brief Register a scope in the worker's group when compensation is enabled.
 * @param type Expected blocking severity.
 */
ScopedBlockingCall::ScopedBlockingCall(BlockingType type) noexcept {
    CHECK(type == BlockingType::MAY_BLOCK || type == BlockingType::WILL_BLOCK);
    auto* worker = Detail::TaskWorkerContext::current_;
    if (!worker || !worker->queue_.SupportsBlockingCompensation()) {
        return;
    }
    worker_           = worker;
    const auto wanted = worker->queue_.EnterBlocking(*worker, type == BlockingType::WILL_BLOCK);
    if (wanted != 0) {
        worker->runner_.EnsureCompensationWorkers(worker->queue_, wanted);
    }
}

/**
 * @brief End the annotation on the worker that registered it.
 */
ScopedBlockingCall::~ScopedBlockingCall() {
    if (worker_) {
        CHECK(Detail::TaskWorkerContext::current_ == worker_);
        worker_->queue_.LeaveBlocking(*worker_);
    }
}

}  // namespace XOS::Common

#endif  // COMMON_PORTABLE
