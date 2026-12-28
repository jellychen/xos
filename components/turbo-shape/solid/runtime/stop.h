/**
 * @file stop.h
 * @brief Hierarchical stop requests for nested modelling jobs.
 * @details C++20 adaptation of SolidCraft stop. See solid/NOTICE.
 */

#ifndef TS_SOLID_RUNTIME_STOP_H
#define TS_SOLID_RUNTIME_STOP_H

#include "cancel-token.h"

namespace XOS::TS::Solid {

/**
 * @brief Copyable job handle. Requesting a stop reaches its live dependent jobs.
 * @details Install with WorkScope. Nested independent jobs never cancel either parent.
 */
class Stop {
public:

    /**
     * @brief Starts an independent job without a work limit.
     */
    Stop();

    /**
     * @brief Shares the same job and dependent stops.
     * @param other Existing job handle.
     */
    Stop(const Stop& other) noexcept = default;

    /**
     * @brief Replaces this handle without stopping its old job.
     * @param other Existing job handle.
     * @return This handle.
     */
    Stop& operator=(const Stop& other) noexcept = default;

    /**
     * @brief Signals this job and its currently linked dependents.
     */
    void Request() const;

    /**
     * @brief Polls this job's cancellation signal.
     * @return True when stopped.
     */
    [[nodiscard]] bool IsStopped() const noexcept;

    /**
     * @brief Exposes the underlying signal to operations running under this job.
     * @return A shared token without an additional poll.
     */
    [[nodiscard]] CancelToken Token() const noexcept;

private:

    friend class WorkScope;

    /**
     * @brief Shared job state and weak links to nested jobs.
     */
    struct State;
    std::shared_ptr<State> state_;

    /**
     * @brief Binds an inner job to an enclosing job, reusing an identical job.
     * @param inner Job entering the current scope.
     * @return Job stopped by either source.
     */
    [[nodiscard]] Stop Join(const Stop& inner) const;
};

}

#endif
