/**
 * @file backend/native-loop.h
 * @brief Waits for socket readiness or completion using the platform event queue.
 */

#ifndef XOS_LINK_PROBE_BACKEND_NATIVE_LOOP_H
#define XOS_LINK_PROBE_BACKEND_NATIVE_LOOP_H

#include "io-wait.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Identifies a readiness event or a native overlapped completion.
 */
struct NativeCompletion {
    /**
     * @brief Reactor key for readiness, or zero for wakeups and overlapped packets.
     */
    std::uintptr_t key_ = 0;
    /**
     * @brief Native operation pointer for overlapped packets.
     */
    void* overlapped_ = nullptr;
};

/**
 * @brief Owns the kernel queue and its cross-thread wake mechanism.
 */
class NativeLoop {
public:

    /**
     * @brief Open the kernel queue and register its persistent wake interest.
     * @throws std::system_error If the native queue cannot be initialized.
     */
    NativeLoop();

    /**
     * @brief Release native handles after all active interests have retired.
     */
    ~NativeLoop();

    /**
     * @brief Register a suspended probe until it advances or is cancelled.
     * @param wait Probe interest with stable storage for the registration lifetime.
     * @return Zero or a native registration error.
     */
    int Arm(IoWait& wait) noexcept;

    /**
     * @brief Remove a registration before its descriptor or callback state can be reused.
     * @param wait Interest previously registered by Arm.
     */
    void Disarm(IoWait& wait) noexcept;

    /**
     * @brief Collect readiness keys and wake notifications.
     * @param ready Storage for returned registration keys. Zero represents a wake.
     * @param timeout Milliseconds to wait, or -1 to wait indefinitely.
     * @param count Receives the number of returned keys.
     * @return Zero or a native waiting error.
     */
    int Wait(std::span<NativeCompletion> ready, int timeout, std::size_t& count) noexcept;

    /**
     * @brief Wake the event loop without blocking the submitting thread.
     */
    void Wake() const noexcept;

#if defined(_WIN32)
    /**
     * @brief Borrow the port for sockets that submit overlapped I/O directly.
     * @return Port valid until the native loop shuts down.
     */
    [[nodiscard]] void* GetPort() const noexcept {
        return port_;
    }
#endif

private:

    /**
     * @brief Last allocated key. Keys survive short-lived stale kernel notifications.
     */
    std::uintptr_t key_ = 0;

#if defined(_WIN32)
    /**
     * @brief Native I/O completion port.
     */
    void* port_ = nullptr;
#else
    /**
     * @brief Native epoll or kqueue descriptor and the ends of the wake pipe.
     */
    std::optional<Socket> queue_;
    std::optional<Socket> read_;
    std::optional<Socket> write_;
#endif
};

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_NATIVE_LOOP_H
