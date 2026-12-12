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
    Knote*    members_;
    Knote*    first_;
    Knote*    last_;
    unsigned  ready_;
    WaitQueue waiters_;
};

}  // namespace XOS::MiniOS::Detail

#endif
