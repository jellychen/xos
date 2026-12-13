/**
 * @file pthread-fork.cc
 * @brief Process-local registration and ordered fork callbacks.
 */

#include "user/include/pthread.h"
#include "user/include/errno.h"
#include "user/include/stdlib.h"
#include "user/include/unistd.h"

namespace {

using Handler = void (*)();

/**
 * @brief Append-only nodes remain live until exec or process exit.
 * @details Publish a fully initialized node with one CAS. A fork cannot inherit
 * an incomplete registration or a lock owned by a thread absent in the child.
 */
struct Registration {
    /**
     * @brief Callback executed before process duplication.
     */
    Handler prepare_;

    /**
     * @brief Callback executed in the parent after duplication.
     */
    Handler parent_;

    /**
     * @brief Callback executed in the child after duplication.
     */
    Handler child_;

    /**
     * @brief Earlier registration for reverse preparation order.
     */
    Registration* previous_;

    /**
     * @brief Later registration for forward completion order.
     */
    Registration* next_;
};

constinit Registration* g_first = nullptr;

/**
 * @brief Reserves one permanent entry without inheriting a held allocator lock.
 * @return Exclusive storage or null on exhaustion, preserving caller errno.
 */
Registration* ReserveRegistration() noexcept {
    const int saved = errno;
    auto*     node  = static_cast<Registration*>(malloc(sizeof(Registration)));
    errno           = saved;
    return node;
}

}  // namespace

/**
 * @brief Publishes one callback group after initializing its links.
 * @param prepare Optional handler before duplication.
 * @param parent Optional handler after the parent returns or duplication fails.
 * @param child Optional handler in the child.
 * @return Zero or ENOMEM without changing errno.
 */
extern "C" int pthread_atfork(Handler prepare, Handler parent, Handler child) noexcept {
    auto* node = ReserveRegistration();
    if (!node) {
        return ENOMEM;
    }
    *node       = {prepare, parent, child, nullptr, nullptr};
    auto** link = &g_first;
    for (;;) {
        Registration* previous = nullptr;
        if (__atomic_compare_exchange_n(
                link, &previous, node, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            return 0;
        }

        node->previous_ = previous;
        link            = &previous->next_;
    }
}

/**
 * @brief Calls prepare handlers in reverse order and completion handlers in order.
 * @return Child identifier, zero in the child, or -1 with the duplication error.
 */
extern "C" pid_t fork() noexcept {
    auto* first = __atomic_load_n(&g_first, __ATOMIC_ACQUIRE);
    if (!first) {
        return _Fork();
    }

    /*
     * Freeze the boundary before calling user code, which may register more handlers.
     */
    auto* last = first;
    while (auto* next = __atomic_load_n(&last->next_, __ATOMIC_ACQUIRE)) {
        last = next;
    }
    for (auto* node = last; node; node = node->previous_) {
        if (node->prepare_) {
            node->prepare_();
        }
    }
    const pid_t pid   = _Fork();
    const int   error = errno;
    for (auto* node = first;; node = node->next_) {
        Handler callback = pid ? node->parent_ : node->child_;
        if (callback) {
            callback();
        }
        if (node == last) {
            break;
        }
    }
    if (pid < 0) {
        errno = error;
    }
    return pid;
}
