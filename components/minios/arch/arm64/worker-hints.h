/**
 * @file worker-hints.h
 * @brief Cross-CPU scheduling hints isolated from owner-only queue management.
 */

#ifndef MINIOS_ARCH_ARM64_WORKER_HINTS_H
#define MINIOS_ARCH_ARM64_WORKER_HINTS_H

#include "kernel/cache-line.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief A lone worker may retain its CPU on yield while the global queue has no peer.
 * @details A hint only. New higher priorities use recall and the timer remains armed.
 */
struct alignas(kCacheLineBytes) WorkerHints {
    /**
     * @brief True when a runnable global peer needs a worker.
     */
    bool backlog_;

    /**
     * @brief One early-return request consumed by the first eligible donor.
     */
    bool idle_request_;
};

}  // namespace XOS::MiniOS::Detail

#endif
