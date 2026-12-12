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

/** @brief Membership survives descriptor duplication, fork and individual alias closes. */
struct PollSet : OpenDescription {
    /** @brief Separate source lists share the same ready queue. */
    Watch*       direct_;
    Watch*       peripherals_;
    Watch*       nested_;
    Watch*       first_;
    Watch*       last_;
    unsigned     ready_;
    WaitQueue    waiters_;
    epoll_params parameters_;
};

}  // namespace XOS::MiniOS::Detail

#endif
