/**
 * @file epoll-watch.h
 * @brief Weak observer record for an epoll subscription.
 */
#ifndef MINIOS_PROCESS_EPOLL_WATCH_H
#define MINIOS_PROCESS_EPOLL_WATCH_H

#include "process/epoll-set.h"

namespace XOS::MiniOS::Detail {

/** @brief Intrusive subscription in the target, interest and ready lists. */
struct Watch {
    PollSet*         owner_;
    OpenDescription* file_;
    unsigned         fd_;
    unsigned         mask_;
    uint64_t         data_;
    /** @brief Reverse links permit constant-time removal on either final close. */
    Watch**  observer_link_;
    Watch**  member_link_;
    Watch**  peripheral_link_;
    Watch*   peripheral_;
    Watch*   observer_;
    Watch*   member_;
    Watch*   next_;
    Watch*   previous_;
    uint16_t observed_;
    bool     queued_;
    bool     disabled_;
};

}  // namespace XOS::MiniOS::Detail

#endif
