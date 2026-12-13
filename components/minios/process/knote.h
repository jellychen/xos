/**
 * @file knote.h
 * @brief Intrusive notification record shared with the event queue cycle check.
 */

#ifndef MINIOS_PROCESS_KNOTE_H
#define MINIOS_PROCESS_KNOTE_H

#include "process/kqueue-set.h"
#include "user/include/sys/event.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief User and timer notes have no descriptor target.
 */
struct Knote {
    /**
     * @brief User registration retained for subsequent deliveries.
     */
    struct kevent event_;

    /**
     * @brief Event queue owning this filter.
     */
    Kqueue* queue_;

    /**
     * @brief Process supplying descriptor and process context.
     */
    Process* owner_;

    /**
     * @brief Watched description or null for non-file filters.
     */
    OpenDescription* file_;

    /**
     * @brief Intrusive indices for queue membership, target, and optional clock or inode.
     */
    Knote* member_;

    /**
     * @brief Slot referencing this filter in its queue.
     */
    Knote** member_link_;

    /**
     * @brief Next observer of the watched description.
     */
    Knote* observer_;

    /**
     * @brief Slot referencing this observer on the watched description.
     */
    Knote** observer_link_;

    /**
     * @brief Next filter requiring periodic sampling.
     */
    Knote* sampled_;

    /**
     * @brief Slot referencing this filter in the sampling list.
     */
    Knote** sampled_link_;

    /**
     * @brief FIFO links used only while this note is ready.
     */
    Knote* previous_;

    /**
     * @brief Successor in ready event order.
     */
    Knote* next_;

    /**
     * @brief Expiration and recurrence in physical counter ticks.
     */
    uint64_t deadline_;

    /**
     * @brief Counter ticks between timer firings.
     */
    uint64_t interval_;

    /**
     * @brief Last quantity available for delivery by the filter.
     */
    intptr_t available_;

    /**
     * @brief Subscribed file change notifications.
     */
    uint32_t vnode_mask_;

    /**
     * @brief Previous readiness bits for transition detection.
     */
    uint16_t observed_;

    /**
     * @brief Whether this event already has a ready list position.
     */
    bool queued_;

    /**
     * @brief Whether delivery is suspended until explicitly enabled.
     */
    bool disabled_;

    /**
     * @brief Latched trigger state pending delivery.
     */
    bool triggered_;
};

}  // namespace XOS::MiniOS::Detail

#endif
