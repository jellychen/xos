/**
 * @file native-instance.h
 * @brief Couples a C++ class instance to a weak JavaScript wrapper.
 */

#ifndef COMPONENTS_INTERPRETER_NATIVE_INSTANCE_H
#define COMPONENTS_INTERPRETER_NATIVE_INSTANCE_H

#include <v8.h>

#include <memory>
#include <variant>

namespace XOS::Interpreter::Detail {

class Runtime;

/**
 * @brief Tracks one JS wrapper for a shared or host-owned native instance.
 */
struct NativeInstance {
    /**
     * @brief Clear the weak handle and queue the native record for release outside GC.
     * @param info Weak callback parameters identifying the collected wrapper.
     */
    static void ResetHandle(const v8::WeakCallbackInfo<NativeInstance>& info);

    /**
     * @brief Pin the native object for use even when the wrapper only borrows it.
     * @return Shared reference, or empty if a host-owned instance has been destroyed.
     */
    [[nodiscard]] std::shared_ptr<void> LockObject() const noexcept;

    /**
     * @brief Check whether a shared pointer names the same ownership as this wrapper.
     * @param object Pointer with the same stored native address.
     * @return True when both refer to the same control block.
     */
    [[nodiscard]] bool HasOwner(const std::shared_ptr<void>& object) const noexcept;

    /**
     * @brief Runtime that owns this record and outlives its callbacks.
     */
    Runtime* runtime_;

    /**
     * @brief Stable identity of the constructor that created this native type.
     */
    const void* class_id_;

    /**
     * @brief Exact C++ type used for wrapper identity and typed argument validation.
     */
    const void* native_type_;

    /**
     * @brief Address used as the registry key, retained even if the native instance expires.
     */
    const void* address_;

    /**
     * @brief The wrapper either shares native ownership or observes host-owned data weakly.
     */
    std::variant<std::shared_ptr<void>, std::weak_ptr<void>> owner_;

    /**
     * @brief Weak wrapper handle reset before native destruction.
     */
    v8::Global<v8::Object> wrapper_;

    /**
     * @brief Next record queued for destruction after V8 finishes its callbacks.
     */
    NativeInstance* next_retired_ = nullptr;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_NATIVE_INSTANCE_H
