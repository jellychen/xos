/**
 * @file drawing-workers.h
 * @brief Runs scoped hidden-line workers without transferring ownership of the drawing.
 * @details Based on the SolidCraft Workers contract. See solid/NOTICE.
 */

#ifndef TS_SOLID_RUNTIME_DRAWING_WORKERS_H
#define TS_SOLID_RUNTIME_DRAWING_WORKERS_H

#include <cstddef>
#include <functional>

namespace XOS::TS::Solid {

/**
 * @brief Synchronous dispatch for drawing phases with a shared work queue.
 */
class DrawingWorkers {
public:

    /**
     * @brief Maximum concurrency admitted by the hidden-line drawing options.
     */
    static constexpr std::size_t kMaxThreads = 64;

    /**
     * @brief Runs one callback per started drawing worker and waits for every worker to return.
     * @param count Requested workers in the drawing range of two through 64.
     * @param work Shared thread-safe callback. Each worker contains its own exceptions.
     * @return True if any worker started. False asks the caller to use its serial path.
     */
    [[nodiscard]] static bool Run(std::size_t count, const std::function<void()>& work) noexcept;
};

}

#endif
