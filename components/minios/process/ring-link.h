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
     * @brief Immutable submission and the next dependent operation.
     */
    io_uring_sqe operation_;
    RingLink*    next_;

    /**
     * @brief Weak target index invalidated before a descriptor can be reused.
     */
    OpenDescription* target_;
    RingLink*        source_next_;
    RingLink**       source_link_;
};

}  // namespace XOS::MiniOS::Detail
#endif
