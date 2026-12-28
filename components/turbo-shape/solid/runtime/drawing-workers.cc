/**
 * @file drawing-workers.cc
 * @brief Joins all successfully started workers, including workers that failed.
 * @details Based on the SolidCraft Workers contract. See solid/NOTICE.
 */

#include "drawing-workers.h"

#include "work-scope.h"

#include <array>
#include <thread>

namespace XOS::TS::Solid {

/**
 * @brief Runs one callback per started drawing worker and waits for every worker to return.
 * @param count Requested workers in the drawing range of two through 64.
 * @param work Shared thread-safe callback. Each worker contains its own exceptions.
 * @return True if any worker started. False asks the caller to use its serial path.
 */
bool DrawingWorkers::Run(std::size_t count, const std::function<void()>& work) noexcept {
#if defined(TS_SERIAL) || defined(__wasm__)
    static_cast<void>(count);
    static_cast<void>(work);
    return false;
#else
    if (count < 2 || count > kMaxThreads || !work) {
        return false;
    }
    const auto context = WorkScope::Current();
    if (context.token_ && context.token_->CountsPolls()) {
        return false;
    }

    /*
     * Each invocation must run off the calling thread. A range scheduler could
     * execute several callbacks inline while other workers wait at a barrier.
     */
    const auto invoke = [&] {
        const WorkScope scope(context);
        try {
            work();
        } catch (...) {
            /*
             * Only completed work contributes results. The drawing phase
             * checks missing items after joining all started workers.
             */
        }
    };
    std::array<std::thread, kMaxThreads> workers;
    std::size_t                          started = 0;
    for (std::size_t i = 0; i < count; ++i) {
        try {
            workers[started] = std::thread(invoke);
            ++started;
        } catch (...) {
            /*
             * A resource failure only removes this slot. Already started
             * workers still own the shared queue until they return.
             */
        }
    }
    for (std::size_t i = 0; i < started; ++i) {
        workers[i].join();
    }
    return started != 0;
#endif
}

}
