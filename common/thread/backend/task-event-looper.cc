/**
 * @file task-event-looper.cc
 * @brief Implements the task-only backend and shared defaults.
 */

#include "event-looper-backend.h"
#include "../run-loop.h"

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Waits for tasks and elapsed deadlines using the Common task queue.
 */
class TaskEventLooper final : public EventLooperBackend {
public:

    /**
     * @brief Bind the task queue to the current thread.
     * @param capacity Maximum pending tasks.
     */
    explicit TaskEventLooper(std::size_t capacity) : loop_(capacity) {
    }

    /**
     * @brief Borrow the task queue for producers.
     * @return Copyable task submission handle.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept override {
        return loop_.GetTaskRunner();
    }

    /**
     * @brief Dispatch tasks and timers until the queue closes.
     * @return Successful exit.
     */
    [[nodiscard]] EventLooper::RunResult Run() override {
        loop_.Run();
        return EventLooper::RunResult::Success(0);
    }

    /**
     * @brief Close the task queue and wake the consumer.
     */
    void Quit() override {
        loop_.Quit();
    }

private:

    /**
     * @brief Owner-thread task loop with a timed wait.
     */
    RunLoop loop_;
};

}  // namespace

/**
 * @brief Reject descriptor watches on a backend without a descriptor poller.
 * @return Unsupported-operation error.
 */
Result<EventLooper::WatchId, std::error_code> EventLooperBackend::WatchDescriptor(
    int,
    EventLooper::DescriptorInterest,
    EventLooper::WatchCallback&&,
    bool) {
    return Result<EventLooper::WatchId, std::error_code>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Reject descriptor cancellation on a backend without a descriptor poller.
 * @return Unsupported-operation error.
 */
Result<void, std::error_code> EventLooperBackend::UnwatchDescriptor(EventLooper::WatchId) {
    return Result<void, std::error_code>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Allocate a dedicated task looper.
 * @param capacity Maximum pending tasks.
 * @return Owned backend.
 */
std::unique_ptr<EventLooperBackend> CreateTaskEventLooper(std::size_t capacity) {
    return std::make_unique<TaskEventLooper>(capacity);
}

#if !defined(COMMON_HAS_WINDOWS_RUN_LOOP) && !defined(COMMON_HAS_POSIX_IO_RUN_LOOP) && \
    !defined(__APPLE__)
/**
 * @brief Report that no system event bridge is compiled for this platform.
 * @return False for any native mode.
 */
bool SupportsNativeEventLooper(EventLooper::Mode) noexcept {
    return false;
}

/**
 * @brief Supply the empty factory for platforms without a native event bridge.
 * @return Null backend.
 */
std::unique_ptr<EventLooperBackend> CreateNativeEventLooper(EventLooper::Mode, std::size_t) {
    return nullptr;
}
#endif

}  // namespace XOS::Common::Detail
