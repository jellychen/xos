/**
 * @file work-scope.h
 * @brief Scoped kernel work, progress and worker context transfer.
 * @details C++20 adaptation of SolidCraft watch, stop and ops cancel. See solid/NOTICE.
 */

#ifndef TS_SOLID_RUNTIME_WORK_SCOPE_H
#define TS_SOLID_RUNTIME_WORK_SCOPE_H

#include "stop.h"
#include "watch.h"

namespace XOS::TS::Solid {

/**
 * @brief Owned snapshot for a child thread. Empty members disable the corresponding hook.
 */
struct WorkContext {
    /**
     * @brief Operation budget, enclosing job and application observer.
     */
    std::optional<CancelToken> token_;
    std::optional<Stop>        stop_;
    std::shared_ptr<Watch>     watch_;
};

/**
 * @brief Installs work controls until block exit, including exception unwinding.
 * @details Keep scopes on their creating thread in stack order. Transfer Current() to workers.
 */
class [[nodiscard]] WorkScope {
public:

    /**
     * @brief Joins this operation's signal with any surrounding operation.
     * @param token New first signal. An enclosing job and observer stay active.
     */
    explicit WorkScope(const CancelToken& token);

    /**
     * @brief Installs a job that also stops with the surrounding job.
     * @param stop New job, which may already be the active job.
     */
    explicit WorkScope(const Stop& stop);

    /**
     * @brief Replaces just the progress observer.
     * @param watch Shared observer or null to silence notifications in this block.
     */
    explicit WorkScope(std::shared_ptr<Watch> watch) noexcept;

    /**
     * @brief Installs the exact captured worker context without joining another job.
     * @param context Snapshot from the launching thread, or empty to clear all controls.
     */
    explicit WorkScope(const WorkContext& context) noexcept;

    /**
     * @brief Scopes cannot transfer ownership of thread-local state.
     * @param other Scope that must stay in place.
     */
    WorkScope(const WorkScope& other) = delete;

    /**
     * @brief Each scope restores its own predecessor.
     * @param other Scope that must stay in place.
     * @return Assignment is disabled.
     */
    WorkScope& operator=(const WorkScope& other) = delete;

    /**
     * @brief Restores the previous context before releasing any shared handles.
     */
    ~WorkScope();

    /**
     * @brief Captures this thread's work controls without polling.
     * @return Shared handles for synchronous or deferred worker use.
     */
    [[nodiscard]] static WorkContext Current() noexcept;

    /**
     * @brief Reads the job enclosing work on this thread.
     * @return The job's token or no value outside a job.
     */
    [[nodiscard]] static std::optional<CancelToken> StopToken() noexcept;

    /**
     * @brief Checks the operation budget, enclosing job and observer.
     * @return True when this candidate must be discarded.
     */
    [[nodiscard]] static bool Cancelled() noexcept;

    /**
     * @brief Polls before notifying the observer about work completed so far.
     * @param stage Static stage name.
     * @param done Units completed in the current stage.
     * @param total Stage size in the same units.
     * @return True if work can continue to the next check.
     */
    [[nodiscard]] static bool
    Report(std::string_view stage, std::size_t done, std::size_t total) noexcept;

private:

    /**
     * @brief Active snapshot and borrowed predecessor, both on this thread's stack.
     */
    WorkContext        context_;
    const WorkContext* previous_;
};

}

#endif
