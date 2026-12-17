/**
 * @file thread.h
 * @brief Scope-bound execution with identical ownership in serial and parallel builds.
 */

#ifndef TS_BASE_PARALLEL_THREAD_H
#define TS_BASE_PARALLEL_THREAD_H

#include "async-task.h"

#include <tuple>

namespace XOS::TS::Base {

/**
 * @brief Joins at scope exit. Call join explicitly to receive task exceptions.
 */
class Thread final {
public:

    /**
     * @brief Initializes the thread from the supplied parameters.
     * @param function Function.
     */
    template <class Function, class... Args>
    explicit Thread(Function&& function, Args&&... args) {
        auto bound = [call   = std::forward<Function>(function),
                      values = std::make_tuple(std::forward<Args>(args)...)]() mutable {
            std::apply(std::move(call), std::move(values));
        };
        auto action = std::make_shared<decltype(bound)>(std::move(bound));
        task_       = AsyncTask([action] { (*action)(); });
    }

    /**
     * @brief Initializes the thread with its default state.
     */
    Thread(Thread&&) noexcept = default;

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    Thread& operator=(Thread&& other) {
        if (this != &other) {
            join();
            task_ = std::move(other.task_);
        }

        return *this;
    }

    /**
     * @brief Releases the resources held by this thread.
     */
    ~Thread() {
        try {
            join();
        } catch (...) {
            std::terminate();
        }
    }

    /**
     * @brief Retrieves the hardware concurrency of the thread.
     * @return Hardware concurrency.
     */
    [[nodiscard]] static size_t HardwareConcurrency() {
#ifdef TS_SERIAL
        return 1;
#else
        return XOS::TS::Base::Concurrency();
#endif
    }

    /**
     * @brief Checks whether this handle still owns a task that can be joined.
     * @return True while the task can still be joined.
     */
    [[nodiscard]] bool joinable() const noexcept {
        return task_.joinable();
    }

    /**
     * @brief Waits for the associated work to finish.
     */
    void join() {
        task_.join();
    }

    /**
     * @brief Releases the completion handle without waiting for the task.
     */
    void detach() noexcept {
        task_.detach();
    }

private:

    /**
     * @brief Task.
     */
    AsyncTask task_;
};
}

#endif
