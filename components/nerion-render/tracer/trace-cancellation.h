/**
 * @file trace-cancellation.h
 * @brief Shared cancellation across native workers and event-loop WebAssembly builds.
 */

#ifndef NXR_RENDER_TRACER_TRACE_CANCELLATION_H
#define NXR_RENDER_TRACER_TRACE_CANCELLATION_H

#include <atomic>
#include <memory>

#if (defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)) || \
    (defined(__wasi__) && !defined(__wasm_atomics__))
#define NXR_RENDER_TRACER_COOPERATIVE 1
#else
#define NXR_RENDER_TRACER_COOPERATIVE 0
#endif

namespace XOS::Nerion {

/**
 * @brief Cancellable trace handle compatible with platforms lacking the standard stop-token API.
 * @details The standard-library spelling preserves the original tracer cancellation call.
 */
class TraceStopSource final {
public:

    /**
     * @brief Request cancellation from any thread allowed by the host runtime.
     * @return True for the first request.
     */
    bool request_stop() const noexcept {
        return stop_ && !stop_->exchange(true, std::memory_order_relaxed);
    }

    /**
     * @brief Read the shared cancellation state.
     * @return True after cancellation has been requested.
     */
    [[nodiscard]] bool stop_requested() const noexcept {
        return stop_ && stop_->load(std::memory_order_relaxed);
    }

    /**
     * @brief Copy ownership of the shared cancellation state.
     * @return Handle used by a render worker to observe cancellation.
     */
    [[nodiscard]] TraceStopSource get_token() const noexcept {
        return *this;
    }

private:

    /**
     * @brief Shared advisory flag, independent of thread startup or operating-system objects.
     */
    std::shared_ptr<std::atomic<bool>> stop_{std::make_shared<std::atomic<bool>>(false)};
};

/**
 * @brief Cancellation state retained by render preparation and traversal.
 */
using TraceStopToken = TraceStopSource;

}  // namespace XOS::Nerion

#endif  // NXR_RENDER_TRACER_TRACE_CANCELLATION_H
