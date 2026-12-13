/**
 * @file task.h
 * @brief Scoped worker attachment, safe handoff and GC-aware waiting.
 */

#ifndef COMPONENTS_MEMORA_TASK_H
#define COMPONENTS_MEMORA_TASK_H

#include "handle.h"

#if !MEMORA_SINGLE_THREAD
#include <exception>

namespace XOS::Memora {

/**
 * @brief Owns a worker started by Thread::Spawn. Join or destroy it on the starting thread.
 */
class Task final {
public:

    /**
     * @brief Waits outside the active set. Unobserved worker exceptions terminate the process.
     */
    ~Task() noexcept {
        if (worker_.joinable()) {
            Join();
        }
    }

    /**
     * @brief Prevents duplicate ownership of a join.
     * @param other Existing task.
     */
    Task(const Task& other) = delete;

    /**
     * @brief Preserves the address used to publish worker failures.
     * @param other Existing task.
     * @return Unavailable.
     */
    Task& operator=(const Task& other) = delete;

    /**
     * @brief Waits for the worker and restores managed access before propagating errors.
     * @throws Rethrows a worker exception once on hosts with exception support.
     */
    void Join() {
        if (!worker_.joinable()) {
            return;
        }
        owner_.CallNative([this] { worker_.join(); });
        --owner_.tasks_;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        if (failure_) {
            std::rethrow_exception(failure_);
        }
#endif
    }

private:

    friend class Thread;

    /**
     * @brief Parent attachment remains valid until the first successful join.
     */
    Thread& owner_;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)

    /**
     * @brief Written only by the child and observed after joining it.
     */
    std::exception_ptr failure_;
#endif

    /**
     * @brief Initialized after all state visible to the new system thread.
     */
    std::thread worker_;

    /**
     * @brief Starts a callable owning its cross-thread root.
     * @param owner Active parent context.
     * @param function Bound worker body.
     * @throws std::system_error on thread creation failure or a callable construction error.
     */
    template <typename F>
    Task(Thread& owner, F&& function)
        : owner_(owner), worker_([this, body = std::forward<F>(function)]() mutable {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
              try {
                  body();
              } catch (...) {
                  failure_ = std::current_exception();
              }
#else
              (void)this;
              body();
#endif
          }) {
        ++owner_.tasks_;
    }
};

/**
 * @brief Hands a protected root to an automatically attached worker on the same heap.
 * @param source Nonempty root on this attachment.
 * @param function Callable accepting the child Thread and its own Local by reference.
 * @return Scoped task. Join explicitly to handle child errors.
 * @throws Propagates errors creating the shared root, callable or thread.
 */
template <typename T, typename F>
Task Thread::Spawn(const Local<T>& source, F&& function) {
    CheckActive();
    if (source.thread_ != this) {
        std::abort();
    }
    return Task(
        *this,
        [heap = &heap_, shared = source.Share(), body = std::forward<F>(function)]() mutable {
            /*
             * Release the handoff root as soon as the receiving thread has its own.
             */
            Thread child(*heap);
            auto   local = shared->Lock(child);
            shared.reset();
            std::invoke(body, child, local);
        });
}
}
#endif

#endif
