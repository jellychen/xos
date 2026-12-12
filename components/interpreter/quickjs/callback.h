/**
 * @file callback.h
 * @brief Keeps native callbacks alive while their JavaScript functions are reachable.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_CALLBACK_H
#define COMPONENTS_INTERPRETER_QUICKJS_CALLBACK_H

#include "retired.h"
#include "runtime.h"

namespace XOS::Interpreter::Detail {

/**
 * @brief Native callback owned by a QuickJS C closure.
 */
struct QuickJsCallback final : QuickJsRetired {
    /**
     * @brief Heap owning the closure, valid through its finalizer.
     */
    QuickJsState* state_;

    /**
     * @brief Owned callable and any native state captured by the binding.
     */
    Runtime::Callback function_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_QUICKJS_CALLBACK_H
