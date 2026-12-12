/**
 * @file loop.h
 * @brief Integrates libuv's native I/O dispatcher with Common's hierarchical timing wheel.
 */

#ifndef XOS_COMET_BACKEND_UV_LOOP_H
#define XOS_COMET_BACKEND_UV_LOOP_H

#include "../../../../common/timer/timer-wheel.h"

#include <uv.h>

#include <array>
#include <functional>
#include <memory>
#include <new>
#include <system_error>
#include <utility>

/**
 * @brief Native libuv types stay inside the backend and private endpoint implementation.
 */
namespace XOS::Comet::Detail {

/**
 * @brief Drives native I/O and monotonic deadlines on one worker.
 */
class Loop final {
public:

    /**
     * @brief Index owned by the code that armed the deadline.
     */
    using TimerId                      = Common::Detail::TimerIndex;
    static constexpr TimerId no_timer_ = Common::Detail::kNoTimer;

    /**
     * @brief Initialize the native loop and its cross-thread wake handle.
     */
    Loop();

    /**
     * @brief Release handles after transports are stopped and closed.
     */
    ~Loop();

    /**
     * @brief Borrow the native loop for worker-thread operations.
     * @return Native loop for this endpoint.
     */
    uv_loop_t* Native() noexcept;

    /**
     * @brief Read the monotonic millisecond clock.
     * @return Milliseconds on the libuv monotonic time base.
     */
    std::uint64_t Now() const noexcept;

    /**
     * @brief Arm a one-shot deadline on the owning worker.
     * @param delay Relative milliseconds.
     * @param callback Owned callback to invoke.
     * @return Slot identity, valid until canceled or invoked.
     */
    template <class Callback>
    TimerId After(std::uint64_t delay, Callback&& callback) {
        return At(Now() + delay, std::forward<Callback>(callback));
    }

    /**
     * @brief Arm a one-shot timer at an absolute monotonic deadline.
     * @param deadline Monotonic milliseconds.
     * @param callback Owned callback to invoke.
     * @return Active timer slot.
     */
    template <class Callback>
    TimerId At(std::uint64_t deadline, Callback&& callback) {
        // Construct before acquiring a slot so a throwing allocation cannot leak a timer.
        return Schedule(deadline, Common::Detail::TimerCallback(std::forward<Callback>(callback)));
    }

    /**
     * @brief Check a timer on the owning worker before advancing an I/O state.
     * @param timer Active slot or no_timer_.
     * @return True when the active deadline has elapsed.
     */
    bool DeadlineReached(TimerId timer) const noexcept;

    /**
     * @brief Count queued timers on the owning worker or after it has stopped.
     * @return Timers awaiting dispatch.
     */
    std::size_t PendingTimers() const noexcept;

    /**
     * @brief Remove an owned timer and clear its handle.
     * @param timer Active slot or no_timer_.
     */
    void Cancel(TimerId& timer) noexcept;

    /**
     * @brief Wake native wait from any thread while the loop is alive.
     */
    void Wake() noexcept;

    /**
     * @brief End the outer dispatch loop after the current callback returns.
     */
    void Halt() noexcept;

    /**
     * @brief Dispatch I/O and timer work until Halt or a guarded operation fails.
     * @param onWake Worker callback for cross-thread requests.
     * @return First worker failure if dispatch could not continue.
     */
    std::error_code Run(std::function<void()> onWake);

    /**
     * @brief Drain request completions after closing transports.
     */
    void Drain() noexcept;

    /**
     * @brief Bound exceptions at the libuv callback boundary.
     * @param action Work to run on the worker.
     */
    template <class Callback>
    void Guard(Callback&& action) noexcept {
        try {
            action();
        } catch (const std::bad_alloc&) {
            failure_ = std::make_error_code(std::errc::not_enough_memory);
            Halt();
        } catch (...) {
            failure_ = std::make_error_code(std::errc::io_error);
            Halt();
        }
    }

    /**
     * @brief Allocate a read buffer for a native read request.
     * @param handle Stream or datagram handle requesting memory.
     * @param suggested Size requested by libuv.
     * @param buffer Receives owned memory or an empty allocation on exhaustion.
     */
    static void Allocate(uv_handle_t* handle, std::size_t suggested, uv_buf_t* buffer) noexcept;

    /**
     * @brief Return a read buffer to its worker-local cache.
     * @param handle Native stream or UDP handle.
     * @param bytes Borrowed description of the owned read buffer.
     */
    static void Release(uv_handle_t* handle, const uv_buf_t& bytes) noexcept;

private:

    TimerId Schedule(std::uint64_t deadline, Common::Detail::TimerCallback&& callback);

    /**
     * @brief Native dispatcher and its cross-thread wake and nearest-deadline handles.
     */
    uv_loop_t  loop_{};
    uv_async_t wake_{};
    uv_timer_t alarm_{};
    /**
     * @brief Stable timer storage and single-threaded wheel.
     */
    Common::Detail::TimerStorage storage_;
    Common::Detail::TimerWheel   wheel_;
    std::size_t                  pending_timers_ = 0;
    /**
     * @brief Wake handler, insertion order, first failure and loop exit state.
     */
    std::function<void()> on_wake_;
    std::uint64_t         order_ = 0;
    std::error_code       failure_;
    bool                  halted_ = false;
    /**
     * @brief Small loop-owned read caches. No connection reserves a read buffer while idle.
     */
    std::array<std::unique_ptr<char[]>, 16> stream_buffers_;
    std::array<std::unique_ptr<char[]>, 16> datagram_buffers_;
    std::size_t                             stream_count_   = 0;
    std::size_t                             datagram_count_ = 0;
};

}  // namespace XOS::Comet::Detail

#endif
