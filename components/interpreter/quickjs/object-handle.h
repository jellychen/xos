/**
 * @file object-handle.h
 * @brief Retains a QuickJS object without keeping its interpreter alive.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_OBJECT_HANDLE_H
#define COMPONENTS_INTERPRETER_QUICKJS_OBJECT_HANDLE_H

#include <quickjs.h>
#include <memory>
#include <utility>

namespace XOS::Interpreter::Detail {
class Runtime;

/**
 * @brief Handle reset by its owning context before the context closes.
 */
class ObjectHandle final {
public:

    /**
     * @brief Create a context-bound persistent handle.
     * @param runtime Weak link to the context that registers this handle.
     * @param value Owned reference, initially undefined during registration.
     */
    ObjectHandle(std::weak_ptr<Runtime> runtime, JSValue value) noexcept
        : runtime_(std::move(runtime)), value_(value) {
    }

    /**
     * @brief Forbid copying the resource owned by this scope.
     * @param other Owner whose lifetime must remain unique.
     */
    ObjectHandle(const ObjectHandle& other) = delete;

    /**
     * @brief Prevent assignment from bypassing resource cleanup.
     * @param other Owner whose lifetime must remain unique.
     * @return Assignment is unavailable.
     */
    ObjectHandle& operator=(const ObjectHandle& other) = delete;

    /**
     * @brief Release the reference if the owner is still active.
     */
    ~ObjectHandle();

    /**
     * @brief Keep the context alive for one operation.
     * @return Shared owner or an empty pointer after shutdown.
     */
    [[nodiscard]] std::shared_ptr<Runtime> LockRuntime() const noexcept {
        return runtime_.lock();
    }

private:

    friend class Runtime;

    /**
     * @brief Weak owner and its retained JS reference, cleared before context teardown.
     */
    std::weak_ptr<Runtime> runtime_;
    JSValue                value_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_QUICKJS_OBJECT_HANDLE_H
