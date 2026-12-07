/**
 * @file scoped-blocking-call.h
 * @brief Declares work that temporarily occupies a task-pool worker without using the CPU.
 */

#ifndef COMMON_THREAD_SCOPED_BLOCKING_CALL_H
#define COMMON_THREAD_SCOPED_BLOCKING_CALL_H

#include <cstdint>

namespace XOS::Common {

namespace Detail {
struct TaskWorkerContext;
}

/**
 * @brief Describes how soon a blocking scope is expected to need compensation.
 */
enum class BlockingType : std::uint8_t {
    /**
     * @brief Compensate only if the scope outlasts the group's threshold.
     */
    MAY_BLOCK,
    /**
     * @brief Make compensation available immediately.
     */
    WILL_BLOCK,
};

/**
 * @brief Temporarily allows a worker group to replace a blocked execution slot.
 * @details The group must have supplementary capacity configured. On other threads the scope
 *          has no effect. Nested scopes count once, and WILL_BLOCK upgrades the outer scope
 *          until it exits. Destroy the scope on its construction thread before the callback ends.
 *          If another thread cannot be started, existing workers remain available.
 */
class ScopedBlockingCall final {
public:

    /**
     * @brief Mark the current pool worker as potentially or certainly blocked.
     * @param type Expected blocking behavior.
     */
    explicit ScopedBlockingCall(BlockingType type) noexcept;

    /**
     * @brief Restore normal concurrency when the outermost scope ends.
     */
    ~ScopedBlockingCall();

    /**
     * @brief Disallow duplicating one blocking scope.
     * @param other Scope that would otherwise be copied.
     */
    ScopedBlockingCall(const ScopedBlockingCall& other) = delete;

    /**
     * @brief Disallow replacing an active blocking scope.
     * @param other Scope that would otherwise be copied.
     * @return This scope.
     */
    ScopedBlockingCall& operator=(const ScopedBlockingCall& other) = delete;

private:

    /**
     * @brief Worker owning the annotation, or null outside a compensated group.
     */
    Detail::TaskWorkerContext* worker_ = nullptr;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_SCOPED_BLOCKING_CALL_H
