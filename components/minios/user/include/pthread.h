/**
 * @file pthread.h
 * @brief POSIX thread creation, termination and collection.
 */

#ifndef MINIOS_USER_PTHREAD_H
#define MINIOS_USER_PTHREAD_H

#include "user/include/features.h"

#include "user/include/sys/types.h"

typedef struct MiniOSPthreadAttr pthread_attr_t;

MINIOS_POSIX_BEGIN

/**
 * @brief Returns the calling thread identity.
 */
pthread_t pthread_self(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a joinable thread in the current address space.
 * @param thread Destination for the new thread ID.
 * @param attributes Null to use the default attributes.
 * @param start User thread entry function.
 * @param argument Opaque argument passed to start.
 * @return Zero or an error number returned directly.
 */
int pthread_create(
    pthread_t*            thread,
    const pthread_attr_t* attributes,
    void* (*start)(void*),
    void* argument) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for and collects a joinable thread.
 * @param thread Target in the current process.
 * @param result Optional destination for the return value.
 * @return Zero or an error number returned directly.
 */
int pthread_join(pthread_t thread, void** result) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Ends the calling thread.
 * @param result Opaque return value collected by pthread_join.
 */
MINIOS_POSIX_NORETURN void pthread_exit(void* result) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
