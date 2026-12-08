/**
 * @file io-task.h
 * @brief Network coroutine with a future-based public completion channel.
 */

#ifndef NXR_NET_DETAIL_IO_TASK_H
#define NXR_NET_DETAIL_IO_TASK_H

#include "io-state.h"
#include "completion.h"

#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

namespace Net::Detail {

/**
 * @brief Queue a coroutine on a shared nonblocking reactor.
 * @param state Coroutine-owned operation state.
 * @throws Error If the reactor is full or cannot accept work.
 */
void SubmitIo(IoState& state);

/**
 * @brief Owns a network coroutine until it has been submitted.
 * @tparam T Value returned through the caller's future.
 */
template <typename T>
class IoTask final {
public:

    using Value = std::conditional_t<std::is_void_v<T>, std::monostate, T>;
    using Handler = std::function<void(std::optional<Value>, std::exception_ptr)>;

    /**
     * @brief Coroutine promise owning the operation's result and suspension metadata.
     */
    struct promise_type : IoState {
        using Frame = std::coroutine_handle<promise_type>;

        /**
         * @brief Result collected before destroying the coroutine.
         */
        std::optional<Completion<T>> completion_;
        std::optional<Value> value_;
        std::exception_ptr   exception_;
        std::unique_ptr<Handler> handler_;

        /**
         * @brief Create the wrapper and initialize its type-erased completion routine.
         * @return Unsubmitted task wrapper.
         */
        IoTask get_return_object() noexcept {
            frame_  = Frame::from_promise(*this);
            finish_ = &Finish;
            return IoTask(Frame::from_promise(*this));
        }

        /**
         * @brief Defer execution until reactor admission.
         * @return Suspension marker.
         */
        std::suspend_always initial_suspend() const noexcept {
            return {};
        }

        /**
         * @brief Keep the frame available until the reactor has detached its handles.
         * @return Suspension marker.
         */
        std::suspend_always final_suspend() const noexcept {
            return {};
        }

        /**
         * @brief Save the value returned by the network operation.
         * @param value Value forwarded by co_return, or an empty marker for void.
         */
        void return_value(Value value) {
            value_.emplace(std::move(value));
        }

        /**
         * @brief Preserve the operation's exception for its caller.
         */
        void unhandled_exception() noexcept {
            exception_ = std::current_exception();
        }

        /**
         * @brief Release all coroutine state and publish its final outcome.
         * @param state Registered operation state.
         * @param failure A failure supplied by the reactor, if any.
         */
        static void Finish(IoState& state, std::exception_ptr failure) noexcept {
            auto& task       = static_cast<promise_type&>(state);
            auto  completion = std::move(task.completion_);
            auto  handler    = std::move(task.handler_);
            if (!failure) {
                failure = std::move(task.exception_);
            }
            std::optional<Value> value;
            if (!failure) {
                try {
                    value.emplace(std::move(*task.value_));
                } catch (...) {
                    failure = std::current_exception();
                }
            }
            const auto frame = task.frame_;
            frame.destroy();
            try {
                if (handler) {
                    (*handler)(std::move(value), std::move(failure));
                } else if (failure) {
                    completion->set_exception(std::move(failure));
                } else if constexpr (std::is_void_v<T>) {
                    completion->set_value();
                } else {
                    completion->set_value(std::move(*value));
                }
            } catch (...) {
                try {
                    if (completion) {
                        completion->set_exception(std::current_exception());
                    }
                } catch (...) {
                    // A previously fulfilled promise needs no further notification.
                }
            }
        }
    };

    /**
     * @brief Destroy a task that was never accepted by the reactor.
     */
    ~IoTask() {
        if (frame_) {
            frame_.destroy();
        }
    }

    /**
     * @brief Disallow creating a second owner of the same coroutine.
     * @param other Task that cannot be copied.
     */
    IoTask(const IoTask& other) = delete;

    /**
     * @brief Disallow replacing a task through another task's coroutine.
     * @param other Task that cannot be copied.
     * @return This task.
     */
    IoTask& operator=(const IoTask& other) = delete;

    /**
     * @brief Submit the task and return a future without a joining destructor.
     * @param deadline Total deadline including admission time.
     * @param stop Optional cancellation token.
     * @param affinity Scheduling constraint for the protocol's library.
     * @return Operation future.
     */
    std::future<T> Start(
        IoState::Clock::time_point deadline = IoState::Clock::time_point::max(),
        Net::StopToken            stop     = {},
        IoAffinity                 affinity = IoAffinity::ANY) && {
        auto result = frame_.promise().completion_.emplace().get_future();
        Submit(deadline, std::move(stop), affinity);
        return result;
    }

    /**
     * @brief Submit with a completion selected by the public entry point.
     * @param completion Future or callback endpoint owned by the task after submission.
     * @param deadline Absolute end of the operation budget.
     * @param stop Optional cancellation token.
     * @param affinity Scheduling constraint for the protocol.
     */
    void Start(
        Completion<T> completion,
        IoState::Clock::time_point deadline = IoState::Clock::time_point::max(),
        Net::StopToken stop = {},
        IoAffinity affinity = IoAffinity::ANY) && {
        frame_.promise().completion_.emplace(std::move(completion));
        Submit(deadline, std::move(stop), affinity);
    }

    /**
     * @brief Submit a task with an internal handler for its result or reactor failure.
     * @param handler Function invoked after frame teardown, including for early cancellation.
     * @param stop Optional cancellation token.
     * @details The handler runs on the I/O reactor and must dispatch user callbacks separately.
     */
    void StartWithHandler(Handler handler, Net::StopToken stop) && {
        frame_.promise().handler_ = std::make_unique<Handler>(std::move(handler));
        Submit(IoState::Clock::time_point::max(), std::move(stop), IoAffinity::ANY);
    }

private:

    /**
     * @brief Transfer the coroutine to an I/O reactor.
     * @param deadline Total reactor deadline, including admission time.
     * @param stop Optional cancellation token.
     * @param affinity Scheduling constraint for the protocol's library.
     */
    void Submit(IoState::Clock::time_point deadline, Net::StopToken stop, IoAffinity affinity) {
        auto& state       = frame_.promise();
        state.deadline_   = deadline;
        state.stop_       = std::move(stop);
        state.affinity_   = affinity;
        const auto owned  = std::exchange(frame_, {});
        try {
            SubmitIo(state);
        } catch (...) {
            owned.destroy();
            throw;
        }
    }

    /**
     * @brief Take ownership of a newly allocated coroutine frame.
     * @param frame Frame stored until successful submission.
     */
    explicit IoTask(std::coroutine_handle<promise_type> frame) noexcept : frame_(frame) {
    }

    /**
     * @brief Coroutine handle owned while the task is not yet submitted.
     */
    std::coroutine_handle<promise_type> frame_;
};

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_IO_TASK_H
