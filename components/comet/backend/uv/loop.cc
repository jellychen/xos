/**
 * @file loop.cc
 * @brief Drives the native loop with one alarm for all Comet deadlines.
 */

#include "loop.h"
#include "uv-error.h"

#include <utility>

namespace XOS::Comet::Detail {

/**
 * @brief Open the loop and clean up partial native initialization on failure.
 */
Loop::Loop() : wheel_(storage_, Now()) {
    if (const int error = uv_loop_init(&loop_)) {
        throw std::system_error(UvError(error));
    }
    loop_.data = this;
    if (const int error = uv_async_init(&loop_, &wake_, [](uv_async_t* handle) {
            auto& loop = *static_cast<Loop*>(handle->data);
            if (!loop.halted_) {
                loop.Guard([&] { loop.on_wake_(); });
            }
        })) {
        uv_loop_close(&loop_);
        throw std::system_error(UvError(error));
    }
    wake_.data = this;
    if (const int error = uv_timer_init(&loop_, &alarm_)) {
        uv_close(reinterpret_cast<uv_handle_t*>(&wake_), nullptr);
        uv_run(&loop_, UV_RUN_DEFAULT);
        uv_loop_close(&loop_);
        throw std::system_error(UvError(error));
    }
}

/**
 * @brief Close control handles and release the native loop.
 */
Loop::~Loop() {
    uv_close(reinterpret_cast<uv_handle_t*>(&alarm_), nullptr);
    uv_close(reinterpret_cast<uv_handle_t*>(&wake_), nullptr);
    uv_run(&loop_, UV_RUN_DEFAULT);
    uv_loop_close(&loop_);
}

/**
 * @brief Borrow the loop for native submissions.
 * @return Endpoint's native loop.
 */
uv_loop_t* Loop::Native() noexcept {
    return &loop_;
}

/**
 * @brief Read steady milliseconds.
 * @return Milliseconds from the high-resolution clock.
 */
std::uint64_t Loop::Now() const noexcept {
    return uv_hrtime() / 1000000;
}

/**
 * @brief Add a callback to the wheel without cross-thread locking.
 * @param delay Relative milliseconds.
 * @param callback Owned callback.
 * @return Active slot identity.
 */
Loop::TimerId Loop::After(std::uint64_t delay, Common::Timer::Callback&& callback) {
    return At(Now() + delay, std::move(callback));
}

/**
 * @brief Add an absolute deadline to the worker's wheel.
 */
Loop::TimerId Loop::At(std::uint64_t deadline, Common::Timer::Callback&& callback) {
    const auto id = storage_.Acquire();
    if (id == no_timer_) {
        throw std::bad_alloc();
    }
    auto& entry             = storage_[id];
    entry.deadline_         = deadline;
    entry.order_            = ++order_;
    storage_.CallbackAt(id) = std::move(callback);
    wheel_.Add(id);
    ++pending_timers_;
    return id;
}

bool Loop::DeadlineReached(TimerId timer) const noexcept {
    return timer != no_timer_ && storage_[timer].deadline_ <= Now();
}

std::size_t Loop::PendingTimers() const noexcept {
    return pending_timers_;
}

/**
 * @brief Cancel an owned timer.
 * @param timer Slot reset to no_timer_.
 */
void Loop::Cancel(TimerId& timer) noexcept {
    if (timer != no_timer_) {
        wheel_.Remove(timer);
        storage_.CallbackAt(timer) = {};
        storage_.Release(std::exchange(timer, no_timer_));
        --pending_timers_;
    }
}

/**
 * @brief Coalesce cross-thread wakeups in the native loop.
 */
void Loop::Wake() noexcept {
    uv_async_send(&wake_);
}

/**
 * @brief Request exit from native dispatch.
 */
void Loop::Halt() noexcept {
    halted_ = true;
    uv_stop(&loop_);
}

/**
 * @brief Interleave bounded deadline maintenance with network completions.
 * @param onWake Worker callback for queued commands or shutdown.
 * @return First guarded failure.
 */
std::error_code Loop::Run(Common::Timer::Callback&& onWake) {
    on_wake_ = std::move(onWake);
    while (!halted_) {
        Guard([&] {
            const auto  now    = Now();
            const auto  cutoff = order_;
            std::size_t budget = 1024;
            while (!halted_) {
                const auto id = wheel_.Take(now, cutoff, budget);
                if (id == no_timer_) {
                    break;
                }
                auto callback = std::move(storage_.CallbackAt(id));
                storage_.Release(id);
                --pending_timers_;
                callback();
            }
        });
        if (halted_) {
            break;
        }
        const auto now  = Now();
        const auto next = wheel_.NextWakeup(now);
        if (next) {
            uv_update_time(&loop_);
            uv_timer_start(&alarm_, [](uv_timer_t*) {}, *next - now, 0);
        } else {
            uv_timer_stop(&alarm_);
        }
        // A wheel with more ready work must also give I/O a nonblocking dispatch turn.
        uv_run(&loop_, next && *next == now ? UV_RUN_NOWAIT : UV_RUN_ONCE);
    }
    return failure_;
}

/**
 * @brief Flush canceled requests and handle close callbacks.
 */
void Loop::Drain() noexcept {
    uv_timer_stop(&alarm_);
    uv_unref(reinterpret_cast<uv_handle_t*>(&wake_));
    uv_run(&loop_, UV_RUN_DEFAULT);
    if (uv_loop_alive(&loop_)) {
        // uv_stop can have been set outside uv_run by the last wheel callback.
        uv_run(&loop_, UV_RUN_DEFAULT);
    }
}

/**
 * @brief Provide independently owned read memory for pending native operations.
 * @param handle Native requesting handle.
 * @param suggested Libuv hint. The buffer cache uses fixed stream and datagram sizes.
 * @param buffer Buffer consumed and released by the paired read callback.
 */
void Loop::Allocate(uv_handle_t* handle, std::size_t, uv_buf_t* buffer) noexcept {
    auto&              loop     = *static_cast<Loop*>(handle->loop->data);
    const bool         datagram = handle->type == UV_UDP;
    auto&              cache    = datagram ? loop.datagram_buffers_ : loop.stream_buffers_;
    auto&              count    = datagram ? loop.datagram_count_ : loop.stream_count_;
    const unsigned int size     = datagram ? 2048 : 32768;
    auto* bytes = count == 0 ? new (std::nothrow) char[size] : cache[--count].release();
    *buffer     = uv_buf_init(bytes, bytes ? size : 0);
}

/**
 * @brief Reuse completed read memory on the owning worker.
 * @param handle Native requesting handle.
 * @param bytes Memory returned to the cache or released when the cache is full.
 */
void Loop::Release(uv_handle_t* handle, const uv_buf_t& bytes) noexcept {
    if (!bytes.base) {
        return;
    }
    auto&      loop     = *static_cast<Loop*>(handle->loop->data);
    const bool datagram = handle->type == UV_UDP;
    auto&      cache    = datagram ? loop.datagram_buffers_ : loop.stream_buffers_;
    auto&      count    = datagram ? loop.datagram_count_ : loop.stream_count_;
    if (count < cache.size()) {
        cache[count++].reset(bytes.base);
    } else {
        delete[] bytes.base;
    }
}

}  // namespace XOS::Comet::Detail
