/**
 * @file state.h
 * @brief Owns the QuickJS heap and the deferred finalizer queue.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_STATE_H
#define COMPONENTS_INTERPRETER_QUICKJS_STATE_H

#include "retired.h"

#include <quickjs.h>

#include <cstddef>

namespace XOS::Interpreter::Detail {

/**
 * @brief Shared heap and allocation-free finalizer queue for sibling contexts.
 */
class QuickJsState final {
public:

    /**
     * @brief Allocate the heap shared by sibling contexts.
     * @throws std::bad_alloc If QuickJS cannot allocate a runtime.
     */
    QuickJsState() : engine_(JS_NewRuntime()) {
        if (!engine_) {
            throw std::bad_alloc();
        }
    }

    /**
     * @brief Forbid copying the resource owned by this scope.
     * @param other Owner whose lifetime must remain unique.
     */
    QuickJsState(const QuickJsState& other) = delete;

    /**
     * @brief Prevent assignment from bypassing resource cleanup.
     * @param other Owner whose lifetime must remain unique.
     * @return Assignment is unavailable.
     */
    QuickJsState& operator=(const QuickJsState& other) = delete;

    /**
     * @brief Free the last heap reference before draining its finalizer queue.
     */
    ~QuickJsState() {
        JS_FreeRuntime(engine_);
        Drain();
    }

    /**
     * @brief Queue a payload without allocating or invoking C++ destructors during GC.
     * @param item Non-null payload transferred by a QuickJS finalizer.
     */
    void Retire(QuickJsRetired* item) noexcept {
        item->next_ = retired_;
        retired_    = item;
    }

    /**
     * @brief Destroy detached payloads, including any retired by nested destructors.
     */
    void Drain() noexcept {
        if (draining_) {
            return;
        }
        draining_ = true;
        while (retired_) {
            // Unlink before destruction because releasing a handle can retire more values.
            auto* item = retired_;
            retired_   = item->next_;
            item->destroy_(item);
        }
        draining_ = false;
    }

    /**
     * @brief Owned heap, released after the last context closes.
     */
    JSRuntime* engine_;

    /**
     * @brief Class IDs for wrappers and constructors, allocated once per heap.
     */
    JSClassID instances_    = 0;
    JSClassID constructors_ = 0;

    /**
     * @brief Number of open contexts on this heap.
     */
    std::size_t contexts_ = 0;

    /**
     * @brief Nested host entries and the entry depth of the active native callback.
     */
    std::size_t depth_          = 0;
    std::size_t callback_entry_ = 0;

    /**
     * @brief First pending payload and guard against draining from a nested destructor.
     */
    QuickJsRetired* retired_  = nullptr;
    bool            draining_ = false;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_QUICKJS_STATE_H
