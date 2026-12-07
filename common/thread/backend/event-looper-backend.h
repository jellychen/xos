/**
 * @file event-looper-backend.h
 * @brief Defines the private dispatch interface shared by platform event loop adapters.
 */

#ifndef COMMON_THREAD_BACKEND_EVENT_LOOPER_BACKEND_H
#define COMMON_THREAD_BACKEND_EVENT_LOOPER_BACKEND_H

#include "../event-looper.h"

namespace XOS::Common::Detail {

/**
 * @brief Owns the queue and the platform resources that deliver its events.
 */
class EventLooperBackend {
public:

    /**
     * @brief Release the underlying loop on its owning thread.
     */
    virtual ~EventLooperBackend() = default;

    /**
     * @brief Borrow the backend's queue.
     * @return Task submission handle that may outlive the backend.
     */
    [[nodiscard]] virtual SequencedTaskRunner GetTaskRunner() const noexcept = 0;

    /**
     * @brief Drive an owned backend until quit.
     * @return Exit code or a platform wait error.
     */
    [[nodiscard]] virtual EventLooper::RunResult Run() = 0;

    /**
     * @brief Close the queue and wake any owned platform wait.
     */
    virtual void Quit() = 0;

    /**
     * @brief Borrow the descriptor used by a descriptor-based host.
     * @return Borrowed descriptor or -1 for another integration mechanism.
     */
    [[nodiscard]] virtual int GetHostDescriptor() const noexcept {
        return -1;
    }

    /**
     * @brief Process ready work when a descriptor-based host wakes.
     * @return True if any Common callback ran.
     */
    virtual bool DispatchHostEvents() {
        return false;
    }

    /**
     * @brief Register descriptor readiness on backends providing a POSIX poller.
     * @param descriptor Nonblocking descriptor to duplicate.
     * @param interest Conditions to monitor.
     * @param callback Handler to invoke on the owning thread.
     * @param once Remove the watch before its first dispatch.
     * @return Watch ID or the registration error.
     */
    [[nodiscard]] virtual Result<EventLooper::WatchId, std::error_code> WatchDescriptor(
        int                             descriptor,
        EventLooper::DescriptorInterest interest,
        EventLooper::WatchCallback&&    callback,
        bool                            once);

    /**
     * @brief Remove descriptor readiness registration.
     * @param id Registration ID on this backend.
     * @return Success or an error.
     */
    [[nodiscard]] virtual Result<void, std::error_code> UnwatchDescriptor(EventLooper::WatchId id);
};

/**
 * @brief Check the native backend compiled into this library.
 * @param mode Requested mode for system events.
 * @return True if the native backend supports this mode.
 */
[[nodiscard]] bool SupportsNativeEventLooper(EventLooper::Mode mode) noexcept;

/**
 * @brief Construct the native backend on the calling thread.
 * @param mode Supported native dispatch mode.
 * @param capacity Maximum pending tasks.
 * @return Owned adapter or null if no native backend exists.
 */
[[nodiscard]] std::unique_ptr<EventLooperBackend> CreateNativeEventLooper(
    EventLooper::Mode mode,
    std::size_t       capacity);

/**
 * @brief Construct a backend that waits on task signals and timer deadlines.
 * @param capacity Maximum pending tasks.
 * @return Owned adapter on the calling thread.
 */
[[nodiscard]] std::unique_ptr<EventLooperBackend> CreateTaskEventLooper(std::size_t capacity);

#if defined(__APPLE__)
/**
 * @brief Construct the shared Core Foundation adapter selected by an Apple backend.
 * @param mode Whether the host drives dispatch.
 * @param capacity Maximum pending tasks.
 * @return Owned adapter on the calling thread.
 */
[[nodiscard]] std::unique_ptr<EventLooperBackend> CreateAppleEventLooper(
    EventLooper::Mode mode,
    std::size_t       capacity);
#endif

#if defined(__linux__) && !defined(__OHOS__)
/**
 * @brief Construct the epoll and timerfd bridge used by Linux and Android hosts.
 * @param capacity Maximum pending tasks.
 * @return Owned adapter on the calling thread.
 */
[[nodiscard]] std::unique_ptr<EventLooperBackend> CreatePollHostEventLooper(std::size_t capacity);
#endif

#if defined(__ANDROID__)
/**
 * @brief Attach a task and timer source to the current Android thread's ALooper.
 * @param capacity Maximum pending tasks.
 * @return Owned adapter on the calling thread.
 * @throws std::system_error If the thread has no ALooper or registration fails.
 */
[[nodiscard]] std::unique_ptr<EventLooperBackend> CreateAndroidHostEventLooper(
    std::size_t capacity);
#endif

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_BACKEND_EVENT_LOOPER_BACKEND_H
