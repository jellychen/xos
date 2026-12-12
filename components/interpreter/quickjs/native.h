/**
 * @file native.h
 * @brief Tracks a native instance without rooting its JavaScript wrapper.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_NATIVE_H
#define COMPONENTS_INTERPRETER_QUICKJS_NATIVE_H

#include "retired.h"

#include <quickjs.h>

#include <memory>
#include <unordered_map>

namespace XOS::Interpreter::Detail {

class QuickJsState;

/**
 * @brief A wrapper's weak identity record and its native ownership.
 */
struct QuickJsNative final : QuickJsRetired {
    /**
     * @brief Non-owning identity index allowing distinct bindings at the same address.
     */
    using Registry = std::unordered_multimap<const void*, QuickJsNative*>;

    /**
     * @brief Borrowed heap state that outlives this wrapper.
     */
    QuickJsState* state_;

    /**
     * @brief Context index, which may already be gone during finalization.
     */
    std::weak_ptr<Registry> registry_;

    /**
     * @brief Ownership of a shared native instance until its wrapper retires.
     */
    std::shared_ptr<void> strong_;

    /**
     * @brief Native owner used for identity checks without adding another strong reference.
     */
    std::weak_ptr<void> weak_;

    /**
     * @brief Native address used as the registry key.
     */
    const void* address_;

    /**
     * @brief Exact C++ class identity used when unwrapping arguments.
     */
    const void* type_;

    /**
     * @brief Prototype identity distinguishing separate class registrations.
     */
    const void* binding_;

    /**
     * @brief Borrowed wrapper, valid until its finalizer removes this entry.
     */
    JSValue wrapper_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_QUICKJS_NATIVE_H
