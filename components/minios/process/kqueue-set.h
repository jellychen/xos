/**
 * @file kqueue-set.h
 * @brief Kernel event queue state and waiter ownership.
 */

#ifndef MINIOS_PROCESS_KQUEUE_SET_H
#define MINIOS_PROCESS_KQUEUE_SET_H

#include "process/descriptor.h"
#include "process/wait-queue.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Interests and deliverable records have independent list membership.
 */
struct Kqueue : OpenDescription {
    /**
     * @brief Head of the registered filter list.
     */
    Knote* members_;

    /**
     * @brief Oldest event ready for delivery.
     */
    Knote* first_;

    /**
     * @brief Newest event ready for delivery.
     */
    Knote* last_;

    /**
     * @brief Number of queued events awaiting retrieval.
     */
    unsigned ready_;

    /**
     * @brief Threads blocked waiting for event delivery.
     */
    WaitQueue waiters_;
};

}  // namespace XOS::MiniOS::Detail

#endif
