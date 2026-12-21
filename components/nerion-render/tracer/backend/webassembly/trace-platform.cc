/**
 * @file trace-platform.cc
 * @brief WebAssembly host identity and optional Emscripten event-loop scheduling.
 */

#include "../../trace-platform.h"

#include "../../trace-cancellation.h"

#if defined(__EMSCRIPTEN__) && NXR_RENDER_TRACER_COOPERATIVE
#include <emscripten.h>
#include <deque>
#endif

namespace XOS::Nerion::Detail {

/**
 * @brief Record the WebAssembly ABI and whether the embedding app must supply scheduling.
 * @param capabilities Platform metadata to fill.
 */
void ReadTracePlatformIdentity(TraceCapabilities& capabilities) {
#if defined(__EMSCRIPTEN__)
    capabilities.system_name_ = "Emscripten";
#elif defined(__wasi__)
    capabilities.system_name_ = "WASI";
#else
    capabilities.system_name_ = "WebAssembly";
#endif
#if NXR_RENDER_TRACER_COOPERATIVE && !defined(__EMSCRIPTEN__)
    capabilities.requires_scheduler_ = true;
#endif
}

#if defined(__EMSCRIPTEN__) && NXR_RENDER_TRACER_COOPERATIVE

namespace {

/**
 * @brief Serialize suspended Asyncify calls on one browser instance.
 */
std::deque<std::function<void()>> pendingWork;
bool                              running = false;

/**
 * @brief Run one scheduled operation and resume the queue only once that call has returned.
 * @param unused Emscripten callback context.
 */
void DrainTraceWork([[maybe_unused]] void* unused) {
    auto next = std::move(pendingWork.front());
    pendingWork.pop_front();
    try {
        next();
    } catch (...) {
        // Keep later trace jobs available after a failing host callback.
    }
    if (pendingWork.empty()) {
        running = false;
    } else {
        emscripten_async_call(DrainTraceWork, nullptr, 0);
    }
}

}  // namespace

/**
 * @brief Transfer one trace operation to the browser or Node event loop.
 * @param work Owned work to invoke once on a later event-loop turn.
 */
void ScheduleTraceEventLoop(std::function<void()>&& work) {
    pendingWork.push_back(std::move(work));
    if (!running) {
        running = true;
        emscripten_async_call(DrainTraceWork, nullptr, 0);
    }
}

#endif

}  // namespace XOS::Nerion::Detail
