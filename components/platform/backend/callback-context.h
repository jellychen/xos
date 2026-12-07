/**
 * @file callback-context.h
 * @brief Identifies application callbacks that must not wait for another subscription to drain.
 */

#ifndef NXR_PLATFORM_BACKEND_CALLBACK_CONTEXT_H
#define NXR_PLATFORM_BACKEND_CALLBACK_CONTEXT_H

namespace XOS::Platform::Internal {

/**
 * @brief Marks a callback or capture destructor that may cancel another subscription.
 */
class CallbackContext final {
public:

    /**
     * @brief Enters the callback context while preserving any enclosing context.
     */
    CallbackContext() noexcept : previous_(active_) {
        active_ = true;
    }

    /**
     * @brief Prevents copying an active context scope.
     */
    CallbackContext(const CallbackContext&) = delete;

    /**
     * @brief Prevents replacing an active context scope.
     */
    CallbackContext& operator=(const CallbackContext&) = delete;

    /**
     * @brief Restores the thread's previous context.
     */
    ~CallbackContext() {
        active_ = previous_;
    }

    /**
     * @brief Checks whether cancellation must avoid waiting on other callback workers.
     * @return True in a backend callback or capture destructor.
     */
    static bool Active() noexcept {
        return active_;
    }

private:

    // Each thread tracks its active context. A scope restores the previous value on exit.
    inline static thread_local bool active_ = false;
    const bool                      previous_;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_CALLBACK_CONTEXT_H
