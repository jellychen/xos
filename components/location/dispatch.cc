/**
 * @file dispatch.cc
 * @brief Schedules reads on native workers or the browser event loop.
 */

#include "dispatch.h"
#include "thread-model.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#include <memory>
#elif XOS_LOCATION_HAS_THREADS
#include <thread>
#endif

#include <utility>

namespace XOS::Location::Detail {

/**
 * @brief Schedule a single operation on the execution context available to this build.
 * @param task Owned callable that handles its own failures.
 * @return True when the task has been scheduled or delivered inline.
 */
bool Dispatch(std::function<void()> task) noexcept {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
#if defined(__EMSCRIPTEN__)
        // The browser takes ownership and invokes the task after the caller yields.
        using Task = std::function<void()>;
        auto owned = std::make_unique<Task>(std::move(task));
        emscripten_async_call(
            [](void* data) { (*std::unique_ptr<Task>(static_cast<Task*>(data)))(); },
            owned.release(),
            0);
#elif !XOS_LOCATION_HAS_THREADS
    /*
     * Hosts without a scheduler can deliver an immediate result from a custom provider.
     */
    task();
#else
    std::thread(std::move(task)).detach();
#endif
        return true;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (...) {
        return false;
    }
#endif
}

}  // namespace XOS::Location::Detail
