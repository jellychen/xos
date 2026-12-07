/**
 * @file native-instance.h
 * @brief Couples a C++ class instance to a weak JavaScript wrapper.
 */

#ifndef COMPONENTS_INTERPRETER_NATIVE_INSTANCE_H
#define COMPONENTS_INTERPRETER_NATIVE_INSTANCE_H

#include "runtime.h"

namespace XOS::Interpreter::Detail {

/**
 * @brief Holds shared ownership of one native object exposed through a JavaScript instance.
 */
struct NativeInstance {
    /**
     * @brief Clear the weak handle in the first GC callback.
     * @param info Weak callback parameters identifying the collected wrapper.
     */
    static void ResetHandle(const v8::WeakCallbackInfo<NativeInstance>& info);

    /**
     * @brief Release native ownership in the second GC callback.
     * @param info Weak callback parameters identifying the collected wrapper.
     */
    static void ReleaseObject(const v8::WeakCallbackInfo<NativeInstance>& info);

    /**
     * @brief Runtime that owns this record and outlives its callbacks.
     */
    Runtime* runtime_;

    /**
     * @brief Stable identity of the constructor that created this native type.
     */
    const void* class_id_;

    /**
     * @brief C++ object retained for the life of its wrapper.
     */
    std::shared_ptr<void> object_;

    /**
     * @brief Weak wrapper handle reset before native destruction.
     */
    v8::Global<v8::Object> wrapper_;

    /**
     * @brief Stable position in the live instance list until V8 collects the wrapper.
     */
    std::list<NativeInstance>::iterator entry_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_NATIVE_INSTANCE_H
