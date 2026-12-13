/**
 * @file epoll-set.h
 * @brief Private interest and ready queues of one epoll instance.
 */

#ifndef MINIOS_PROCESS_EPOLL_SET_H
#define MINIOS_PROCESS_EPOLL_SET_H

#include "abi/epoll-params.h"
#include "process/descriptor.h"
#include "process/wait-queue.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Membership survives descriptor duplication, fork and individual alias closes.
 */
struct PollSet : OpenDescription {
    /**
     * @brief Separate source lists share the same ready queue.
     */
    Watch* direct_;

    /**
     * @brief Subscriptions that require peripheral readiness sampling.
     */
    Watch* peripherals_;

    /**
     * @brief Subscriptions targeting other event sets.
     */
    Watch* nested_;

    /**
     * @brief Oldest subscription awaiting delivery.
     */
    Watch* first_;

    /**
     * @brief Most recently enqueued ready subscription.
     */
    Watch* last_;

    /**
     * @brief Number of subscriptions on the ready list.
     */
    unsigned ready_;

    /**
     * @brief Threads blocked until an event can be delivered.
     */
    WaitQueue waiters_;

    /**
     * @brief Polling policy configured for this set.
     */
    epoll_params parameters_;
};

}  // namespace XOS::MiniOS::Detail

#endif
