/**
 * @file event.h
 * @brief Notification records for membership transitions and application data.
 */

#ifndef XOS_MEMBERLIST_EVENT_H
#define XOS_MEMBERLIST_EVENT_H

#include "node.h"

namespace XOS::Memberlist {

/**
 * @brief Reason an event was published.
 */
enum class EventKind {
    JOIN,          ///< Member became active.
    LEAVE,         ///< Member was declared dead or left voluntarily.
    UPDATE,        ///< Active member metadata changed.
    CONFLICT,      ///< A live name was advertised by a different endpoint.
    MESSAGE,       ///< Application message received over UDP or TCP.
    REMOTE_STATE,  ///< Application state received in a push/pull exchange.
};

/**
 * @brief Owns the data for a delivered notification.
 */
struct Event {
    /**
     * @brief Event discriminator.
     */
    EventKind kind_;

    /**
     * @brief Node snapshot for membership notifications.
     */
    Node node_;

    /**
     * @brief Remote transport address for application notifications.
     */
    Address from_;

    /**
     * @brief Owned message or state bytes for application notifications.
     */
    std::vector<std::uint8_t> payload_;

    /**
     * @brief Whether a REMOTE_STATE event occurred during a join.
     */
    bool joining_ = false;
};

}

#endif
