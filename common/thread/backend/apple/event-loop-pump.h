/**
 * @file event-loop-pump.h
 * @brief Declares the private Core Foundation driver for an owned EventLooper.
 */

#ifndef COMMON_THREAD_APPLE_EVENT_LOOP_PUMP_H
#define COMMON_THREAD_APPLE_EVENT_LOOP_PUMP_H

#include <atomic>

struct __CFRunLoop;
struct __CFRunLoopObserver;
struct __CFRunLoopSource;

namespace XOS::Common::Detail {

/**
 * @brief Wakes and drives the current thread's native loop when Common owns dispatch.
 */
class AppleEventLoopPump final {
public:

    /**
     * @brief Register a signal that remains pending until the owned loop handles it.
     * @param owned Whether Common owns dispatch. False leaves the host in control.
     * @param stopRequested Stop flag that outlives the pump.
     * @throws std::bad_alloc If the native source or observer cannot be allocated.
     */
    AppleEventLoopPump(bool owned, std::atomic<bool>& stopRequested);

    /**
     * @brief Disallow sharing ownership of the stop source.
     * @param other Pump that would otherwise be copied.
     */
    AppleEventLoopPump(const AppleEventLoopPump& other) = delete;

    /**
     * @brief Disallow replacing the registered stop source by copying.
     * @param other Pump that would otherwise be copied.
     * @return This pump.
     */
    AppleEventLoopPump& operator=(const AppleEventLoopPump& other) = delete;

    /**
     * @brief Unregister the signal on the thread that created it.
     */
    ~AppleEventLoopPump();

    /**
     * @brief Process default-mode native events until Common or Core Foundation stops.
     * @pre Call on the creating thread with an owned pump.
     */
    void Run() const noexcept;

    /**
     * @brief Wake an owned native pump after the caller publishes a stop request.
     */
    void Wake() const noexcept;

private:

    const std::atomic<bool>& stop_requested_;      ///< Borrowed shutdown flag.
    __CFRunLoop*             loop_     = nullptr;  ///< Loop borrowed from the creating thread.
    __CFRunLoopSource*       source_   = nullptr;  ///< Owned stop signal in the default mode.
    __CFRunLoopObserver*     observer_ = nullptr;  ///< Checks the flag before each native wait.
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_APPLE_EVENT_LOOP_PUMP_H
