/**
 * @file event-looper.cc
 * @brief Drives native descriptor readiness on POSIX platforms without a host UI bridge.
 */

#include "../event-looper-backend.h"

#if defined(COMMON_HAS_POSIX_IO_RUN_LOOP) && !defined(__APPLE__)

#include "io-run-loop.h"

#include <utility>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief Uses the platform POSIX poller to dispatch descriptors, tasks and timers.
 */
class PosixEventLooper final : public EventLooperBackend {
public:

    /**
     * @brief Create the poller and queue on the current thread.
     * @param capacity Maximum pending tasks.
     */
    explicit PosixEventLooper(std::size_t capacity) : loop_(capacity, 128) {
    }

    /**
     * @brief Borrow the queue that wakes the native descriptor wait.
     * @return Copyable task submission handle.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept override {
        return loop_.GetTaskRunner();
    }

    /**
     * @brief Wait for descriptor events, tasks and due timers until shutdown.
     * @return Successful exit.
     */
    [[nodiscard]] EventLooper::RunResult Run() override {
        loop_.Run();
        return EventLooper::RunResult::Success(0);
    }

    /**
     * @brief Close task and I/O dispatch and wake the poller.
     */
    void Quit() override {
        loop_.Quit();
    }

    /**
     * @brief Register a descriptor with the POSIX poller.
     * @param descriptor Nonblocking descriptor to duplicate.
     * @param interest Conditions to monitor.
     * @param callback Handler invoked on the owner.
     * @param once Whether dispatch removes the watch before invoking the handler.
     * @return Watch ID or an error.
     */
    [[nodiscard]] Result<EventLooper::WatchId, std::error_code> WatchDescriptor(
        int                             descriptor,
        EventLooper::DescriptorInterest interest,
        EventLooper::WatchCallback&&    callback,
        bool                            once) override {
        using WatchResult = Result<EventLooper::WatchId, std::error_code>;
        using Interest    = PosixIoRunLoop::Interest;
        Interest nativeInterest;
        switch (interest) {
        case EventLooper::DescriptorInterest::READ:  nativeInterest = Interest::READ; break;
        case EventLooper::DescriptorInterest::WRITE: nativeInterest = Interest::WRITE; break;
        case EventLooper::DescriptorInterest::READ_WRITE:
            nativeInterest = Interest::READ_WRITE;
            break;
        default: return WatchResult::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        if (!callback) {
            return WatchResult::Failure(std::make_error_code(std::errc::invalid_argument));
        }
        return loop_.Watch(
            descriptor,
            nativeInterest,
            once ? PosixIoRunLoop::WatchMode::ONCE : PosixIoRunLoop::WatchMode::PERSISTENT,
            [callback = std::move(callback)](int fd, PosixIoRunLoop::Events events) {
                callback(fd, {events.readable_, events.writable_, events.hangup_, events.error_});
            });
    }

    /**
     * @brief Remove a descriptor registration.
     * @param id Watch ID issued by this poller.
     * @return Success or no_such_file_or_directory for an unknown watch.
     */
    [[nodiscard]] Result<void, std::error_code> UnwatchDescriptor(
        EventLooper::WatchId id) override {
        using UnwatchResult = Result<void, std::error_code>;
        return loop_.Unwatch(id) ? UnwatchResult::Success()
                                 : UnwatchResult::Failure(
                                       std::make_error_code(std::errc::no_such_file_or_directory));
    }

private:

    /**
     * @brief Native readiness poller and bounded task queue.
     */
    PosixIoRunLoop loop_;
};

}  // namespace

/**
 * @brief Check the descriptor-backed native dispatch mode.
 * @param mode Requested dispatch mode.
 * @return True when this build provides an owned loop or a native host bridge.
 */
bool SupportsNativeEventLooper(EventLooper::Mode mode) noexcept {
#if defined(__linux__) || defined(__OHOS__)
    return mode == EventLooper::Mode::OWNED || mode == EventLooper::Mode::HOST;
#else
    return mode == EventLooper::Mode::OWNED;
#endif
}

/**
 * @brief Allocate the POSIX event backend.
 * @param mode Dispatch ownership requested by the caller.
 * @param capacity Maximum pending tasks.
 * @return Owned backend.
 */
std::unique_ptr<EventLooperBackend> CreateNativeEventLooper(
    EventLooper::Mode mode,
    std::size_t       capacity) {
    if (mode == EventLooper::Mode::HOST) {
#if defined(__OHOS__)
        // The Harmony factory requires the napi_env that belongs to the host thread.
        throw std::system_error(
            std::make_error_code(std::errc::invalid_argument),
            "OpenHarmony HOST requires CreateHarmonyEventLooper");
#elif defined(__ANDROID__)
        return CreateAndroidHostEventLooper(capacity);
#elif defined(__linux__)
        return CreatePollHostEventLooper(capacity);
#else
        return nullptr;
#endif
    }
    return std::make_unique<PosixEventLooper>(capacity);
}

}  // namespace XOS::Common::Detail

#endif  // COMMON_HAS_POSIX_IO_RUN_LOOP && !__APPLE__
