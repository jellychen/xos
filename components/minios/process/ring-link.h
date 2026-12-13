/**
 * @file ring-link.h
 * @brief Snapshotted successor of an ordered I/O operation.
 */

#ifndef MINIOS_PROCESS_RING_LINK_H
#define MINIOS_PROCESS_RING_LINK_H

#include "abi/ring-submission.h"

namespace XOS::MiniOS::Detail {

struct OpenDescription;

/**
 * @brief One reserved completion waiting for the preceding operation.
 */
struct RingLink {
    /**
     * @brief Submission snapshot protected from later changes to the mapped queue.
     */
    io_uring_sqe operation_;

    /**
     * @brief Successor released after this operation completes.
     */
    RingLink* next_;

    /**
     * @brief Weak target index invalidated before a descriptor can be reused.
     */
    OpenDescription* target_;

    /**
     * @brief Next dependent submission targeting the same description.
     */
    RingLink* source_next_;

    /**
     * @brief Slot referencing this submission in the target list.
     */
    RingLink** source_link_;
};

}  // namespace XOS::MiniOS::Detail

#endif
