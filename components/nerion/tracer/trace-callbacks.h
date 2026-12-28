/**
 * @file trace-callbacks.h
 * @brief Callbacks and optional host scheduling for an asynchronous trace.
 */

#ifndef NXR_TRACER_TRACE_CALLBACKS_H
#define NXR_TRACER_TRACE_CALLBACKS_H

#include "trace-progress.h"
#include "trace-result.h"

#include <functional>

namespace XOS::Nerion {

/**
 * @brief Receive intermediate previews and one terminal result.
 */
struct TraceCallbacks {
    /**
     * @brief Required completion callback. Receives image, error, or cancellation by value.
     */
    std::function<void(TraceResult)> complete_;

    /**
     * @brief Optional intermediate preview callback. Preview data is borrowed for the call.
     */
    std::function<void(const TraceProgress&)> progress_;

    /**
     * @brief Optional host scheduler for a single-threaded WebAssembly event loop.
     * @details The scheduler takes ownership of each operation. Run operations later, serially,
     * on the submitting event loop, and never inline. Native builds use a background worker.
     */
    std::function<void(std::function<void()>)> schedule_;

    /** @brief Optional notification just before filtering, with the actual sample count. */
    std::function<void(unsigned)> denoising_;
};

}  // namespace XOS::Nerion

#endif  // NXR_TRACER_TRACE_CALLBACKS_H
