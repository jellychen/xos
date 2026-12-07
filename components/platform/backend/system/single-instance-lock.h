/**
 * @file single-instance-lock.h
 * @brief Owns the native exclusion lock for one running application instance.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_SINGLE_INSTANCE_LOCK_H
#define NXR_PLATFORM_BACKEND_SYSTEM_SINGLE_INSTANCE_LOCK_H

#include <memory>
#include <utility>

namespace XOS::Platform {

class Backend;

/**
 * @brief Holds an application lock until release or process exit.
 */
class SingleInstanceLock final {
public:

    /**
     * @brief Transfers ownership of the application lock.
     * @param other Previous owner, left inactive.
     */
    SingleInstanceLock(SingleInstanceLock&& other) noexcept = default;

    /**
     * @brief Releases the current lock and takes ownership of the supplied one.
     * @param other Previous owner, left inactive.
     * @return This lock handle.
     */
    SingleInstanceLock& operator=(SingleInstanceLock&& other) noexcept = default;

    /**
     * @brief Releases the application lock if this handle owns one.
     */
    void Release() noexcept {
        owner_.reset();
    }

    /**
     * @brief Checks whether the handle still owns the single-instance lock.
     * @return True until the lock is released or moved.
     */
    [[nodiscard]] bool Active() const noexcept {
        return static_cast<bool>(owner_);
    }

private:

    friend class Backend;

    /**
     * @brief Takes ownership of a native lock acquired by the backend.
     * @param owner Native resource whose destruction releases the lock.
     */
    explicit SingleInstanceLock(std::shared_ptr<void> owner) noexcept : owner_(std::move(owner)) {
    }

    /**
     * @brief Platform-owned descriptor or handle held for this lock's lifetime.
     */
    std::shared_ptr<void> owner_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_SINGLE_INSTANCE_LOCK_H
