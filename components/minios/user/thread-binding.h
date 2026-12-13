/**
 * @file thread-binding.h
 * @brief Per-thread key associations retained until cleanup.
 */

#ifndef MINIOS_USER_THREAD_BINDING_H
#define MINIOS_USER_THREAD_BINDING_H

#include "user/include/pthread.h"

namespace XOS::MiniOS::User::Detail {

/**
 * @brief One thread-owned association tagged with the key generation.
 */
struct Binding {
    /**
     * @brief Key identity including the generation at assignment.
     */
    pthread_key_t key_;

    /**
     * @brief Borrowed user value passed to the registered destructor.
     */
    void* value_;

    /**
     * @brief Next association owned by this thread or null.
     */
    Binding* next_;
};

}  // namespace XOS::MiniOS::User::Detail

#endif  // MINIOS_USER_THREAD_BINDING_H
