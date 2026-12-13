/**
 * @file epoll-watch.h
 * @brief Weak observer record for an epoll subscription.
 */

#ifndef MINIOS_PROCESS_EPOLL_WATCH_H
#define MINIOS_PROCESS_EPOLL_WATCH_H

#include "process/epoll-set.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Intrusive subscription in the target, interest and ready lists.
 */
struct Watch {
    /**
     * @brief Event set owning this subscription.
     */
    PollSet* owner_;

    /**
     * @brief Weak reference invalidated on final close.
     */
    OpenDescription* file_;

    /**
     * @brief Descriptor number used with the description to identify the watch.
     */
    unsigned fd_;

    /**
     * @brief Requested event bits and delivery modifiers.
     */
    unsigned mask_;

    /**
     * @brief Caller token returned with each event.
     */
    uint64_t data_;

    /**
     * @brief Reverse links permit constant-time removal on either final close.
     */
    Watch** observer_link_;

    /**
     * @brief Slot referencing this watch in the interest list.
     */
    Watch** member_link_;

    /**
     * @brief Slot referencing this watch in the peripheral list.
     */
    Watch** peripheral_link_;

    /**
     * @brief Next watch requiring readiness sampling.
     */
    Watch* peripheral_;

    /**
     * @brief Next observer of the same open description.
     */
    Watch* observer_;

    /**
     * @brief Next interest owned by the set.
     */
    Watch* member_;

    /**
     * @brief Successor in delivery order.
     */
    Watch* next_;

    /**
     * @brief Predecessor in delivery order.
     */
    Watch* previous_;

    /**
     * @brief Last readiness bits used to detect transitions.
     */
    uint16_t observed_;

    /**
     * @brief Whether the ready list already contains this watch.
     */
    bool queued_;

    /**
     * @brief Whether one-shot delivery needs explicit rearming.
     */
    bool disabled_;
};

}  // namespace XOS::MiniOS::Detail

#endif
