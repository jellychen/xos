/**
 * @file ring-source.h
 * @brief Readiness and sampling links for deferred ring operations.
 */

#ifndef MINIOS_PROCESS_RING_SOURCE_H
#define MINIOS_PROCESS_RING_SOURCE_H

namespace XOS::MiniOS::Detail {

struct RingRequest;

/**
 * @brief A FIFO shared by all aliases and rings waiting on one open description.
 * @details Multiple state changes before a drain consume a single ready-list position.
 */
struct RingSource {
    /**
     * @brief Oldest request awaiting readiness on this open description.
     */
    RingRequest* first_;

    /**
     * @brief Insertion slot after the last pending request.
     */
    RingRequest** tail_;

    /**
     * @brief Intrusive ready queue links for constant-time removal.
     */
    RingSource* ready_next_;

    /**
     * @brief Slot referencing this source in the ready queue.
     */
    RingSource** ready_link_;

    /**
     * @brief Intrusive polling list links for sources without notifications.
     */
    RingSource* sampled_next_;

    /**
     * @brief Slot referencing this source in the polling list.
     */
    RingSource** sampled_link_;
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_PROCESS_RING_SOURCE_H
