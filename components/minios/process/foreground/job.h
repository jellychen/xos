/**
 * @file job.h
 * @brief Session and job-control state shared by the threads of a foreground process.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_JOB_H
#define MINIOS_PROCESS_FOREGROUND_JOB_H

#include "process/foreground/disposition.h"
#include "process/resource-limits.h"
#include "process/foreground/signals.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Tracks group identity and the latest unreported transition independently of exit.
 */
struct ForegroundJob {
    /**
     * @brief Signals awaiting any eligible thread of this process.
     */
    ForegroundSignals signals_;

    /**
     * @brief Identifier used by group-directed signals and child selection.
     */
    unsigned group_;

    /**
     * @brief Session of the group, inherited until a successful setsid.
     */
    unsigned session_;

    /**
     * @brief Encoded stop or continuation status, consumed only after a successful copy.
     */
    unsigned event_;

    /**
     * @brief Prevent dispatch until a continuation or fatal kill arrives.
     */
    bool stopped_;

    /**
     * @brief Parent may no longer change this process's group after exec.
     */
    bool executed_;

    /**
     * @brief Sparse handler and ignore actions shared by the process.
     */
    ForegroundDisposition actions_;

    /**
     * @brief Process-wide limits inherited by value, including across image replacement.
     */
    ResourceLimits limits_{};

    /**
     * @brief Signed adjustment used only for ordinary scheduling.
     */
    int nice_ = 0;

    /**
     * @brief Weighted processor service consumed while competing with direct children.
     */
    uint64_t service_ = 0;

#if MINIOS_MODULE_mqueue
    /**
     * @brief One charge identity for all queues created by this process.
     */
    unsigned charge_id_ = 0;
#endif
};

}  // namespace XOS::MiniOS::Detail

#endif
