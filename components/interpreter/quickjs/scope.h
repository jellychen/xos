/**
 * @file scope.h
 * @brief Tracks nested calls into a shared QuickJS heap.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_SCOPE_H
#define COMPONENTS_INTERPRETER_QUICKJS_SCOPE_H

#include "runtime.h"
#include "state.h"

namespace XOS::Interpreter::Detail {

/**
 * @brief Marks a host entry so callbacks are dispatched and reclaimed outside QuickJS GC.
 */
class QuickJsScope final {
public:

    /**
     * @brief Enter an operation on the runtime owner thread.
     * @param runtime Context kept alive by the calling operation.
     */
    explicit QuickJsScope(Runtime& runtime) : state_(*runtime.state_) {
        ++state_.depth_;
    }

    /**
     * @brief Forbid copying the resource owned by this scope.
     * @param other Owner whose lifetime must remain unique.
     */
    QuickJsScope(const QuickJsScope& other) = delete;

    /**
     * @brief Prevent assignment from bypassing resource cleanup.
     * @param other Owner whose lifetime must remain unique.
     * @return Assignment is unavailable.
     */
    QuickJsScope& operator=(const QuickJsScope& other) = delete;

    /**
     * @brief Drain deferred finalizers before returning from the outermost host call.
     */
    ~QuickJsScope() {
        if (state_.depth_ == 1 && state_.retired_) {
            state_.Drain();
        }
        --state_.depth_;
    }

private:

    /**
     * @brief Borrowed heap state valid until the host entry returns.
     */
    QuickJsState& state_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_QUICKJS_SCOPE_H
