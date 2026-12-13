/**
 * @file pthread-barrier.h
 * @brief Storage for reusable thread barriers.
 */

#ifndef MINIOS_USER_PTHREAD_BARRIER_H
#define MINIOS_USER_PTHREAD_BARRIER_H

#include <stdint.h>

/**
 * @brief The upper half of phase_ is the generation, the lower half counts arrivals.
 */
typedef struct MiniOSBarrier {
    /**
     * @brief Packed generation and participant count.
     */
    uintptr_t phase_;

    /**
     * @brief Number of arrivals required to release a generation.
     */
    unsigned count_;

    /**
     * @brief Select a process-local or shared wait key.
     */
    int shared_;
} pthread_barrier_t;

#endif  // MINIOS_USER_PTHREAD_BARRIER_H
