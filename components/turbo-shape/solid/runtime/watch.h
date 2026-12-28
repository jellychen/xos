/**
 * @file watch.h
 * @brief Application hooks for cooperative cancellation and progress.
 * @details C++20 adaptation of SolidCraft kernel-api watch. See solid/NOTICE.
 */

#ifndef TS_SOLID_RUNTIME_WATCH_H
#define TS_SOLID_RUNTIME_WATCH_H

#include <cstddef>
#include <string_view>

namespace XOS::TS::Solid {

/**
 * @brief A thread-safe application observer installed through WorkScope.
 * @details Callbacks run on the reporting thread. They must not throw.
 */
class Watch {
public:

    /**
     * @brief Releases observer resources after the final worker has finished.
     */
    virtual ~Watch() = default;

    /**
     * @brief Checks whether work should stop at this boundary.
     * @return True to discard the private candidate.
     */
    [[nodiscard]] virtual bool Cancelled() const noexcept = 0;

    /**
     * @brief Reports a bounded count for the current stage.
     * @param stage Static stage name.
     * @param done Completed units.
     * @param total Number of units in this stage.
     */
    virtual void Progress(std::string_view stage, std::size_t done, std::size_t total) noexcept = 0;
};

}

#endif
