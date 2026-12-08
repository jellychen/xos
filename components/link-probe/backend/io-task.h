/**
 * @file backend/io-task.h
 * @brief Owns a suspended diagnostic coroutine and forwards its result.
 */

#ifndef XOS_LINK_PROBE_BACKEND_IO_TASK_H
#define XOS_LINK_PROBE_BACKEND_IO_TASK_H

#include "final-transfer.h"

#include <coroutine>
#include <exception>
#include <utility>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Owns a lazy coroutine until its result is consumed or the task is discarded.
 * @tparam Value Type returned by the coroutine.
 */
template <typename Value>
class IoTask {
public:

    /**
     * @brief Stores the result and the caller to resume at final suspension.
     */
    struct promise_type {
        /**
         * @brief Wrap the newly created coroutine frame.
         * @return Owner of the created frame.
         */
        IoTask get_return_object() noexcept {
            return IoTask(Handle::from_promise(*this));
        }

        /**
         * @brief Leave execution to the caller or reactor.
         * @return A suspension point before any diagnostic begins.
         */
        std::suspend_always initial_suspend() const noexcept {
            return {};
        }

        /**
         * @brief Suspend the completed frame and transfer execution to its caller.
         * @return Awaiter for symmetric transfer to the parent frame.
         */
        auto final_suspend() const noexcept {
            return FinalTransfer{parent_};
        }

        /**
         * @brief Store the completed value until the owner consumes it.
         * @param value Owned diagnostic outcome.
         */
        void return_value(Value value) noexcept {
            value_ = std::move(value);
        }

        /**
         * @brief Record an exception to propagate when the task is consumed.
         */
        void unhandled_exception() noexcept {
            failure_ = std::current_exception();
        }

        /**
         * @brief Caller resumed when this task reaches final suspension.
         */
        std::coroutine_handle<> parent_ = std::noop_coroutine();
        /**
         * @brief Completed value or saved exception.
         */
        Value              value_{};
        std::exception_ptr failure_;
    };

    /**
     * @brief Transfer frame ownership.
     * @param other Task left without a frame.
     */
    IoTask(IoTask&& other) noexcept : handle_(std::exchange(other.handle_, {})) {
    }

    /**
     * @brief Destroy the owned frame after its native operations are retired.
     */
    ~IoTask() {
        if (handle_) {
            handle_.destroy();
        }
    }

    /**
     * @brief Resume a newly scheduled top-level task.
     */
    void Start() {
        handle_.resume();
    }

    /**
     * @brief Inspect whether the frame has reached its final suspension.
     * @return True when the result can be consumed.
     */
    [[nodiscard]] bool IsDone() const noexcept {
        return handle_.done();
    }

    /**
     * @brief Defer a child coroutine to its current caller.
     * @return False because a new child task starts suspended.
     */
    bool await_ready() const noexcept {
        return false;
    }

    /**
     * @brief Set the awaiting coroutine and transfer execution to this frame.
     * @param parent Awaiting diagnostic frame.
     * @return Handle of the child to start.
     */
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> parent) noexcept {
        handle_.promise().parent_ = parent;
        return handle_;
    }

    /**
     * @brief Consume a finished result or propagate the stored failure.
     * @return Owned result.
     * @throws std::exception The operation's saved exception, if any.
     */
    Value await_resume() {
        if (handle_.promise().failure_) {
            std::rethrow_exception(handle_.promise().failure_);
        }
        return std::move(handle_.promise().value_);
    }

private:

    using Handle = std::coroutine_handle<promise_type>;

    /**
     * @brief Take ownership of the compiler-created frame.
     * @param handle Frame to own.
     */
    explicit IoTask(Handle handle) noexcept : handle_(handle) {
    }

    /**
     * @brief Coroutine frame owned by this task.
     */
    Handle handle_;
};

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_IO_TASK_H
