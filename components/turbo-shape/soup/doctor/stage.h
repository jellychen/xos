/**
 * @file stage.h
 * @brief Records the outcome and runtime of one ordered repair stage.
 */

#ifndef TS_SOUP_DOCTOR_STAGE_H
#define TS_SOUP_DOCTOR_STAGE_H

#include <cstdint>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Distinguishes disabled operations from stages skipped after an earlier failure.
 */
enum class StageStatus {
    /**
     * @brief No attempt was made because a prerequisite failed.
     */
    NOT_REACHED,

    /**
     * @brief Editing was disabled. Verification still runs when needed.
     */
    DISABLED,

    /**
     * @brief The stage had no work to do.
     */
    UNCHANGED,

    /**
     * @brief The private candidate was modified, pending final publication.
     */
    APPLIED,

    /**
     * @brief The stage could not meet its postcondition.
     */
    FAILED
};

/**
 * @brief Result for one stage of the last repair attempt, including unpublished work.
 */
struct Stage {
    /**
     * @brief Candidate state at exit from this stage.
     */
    StageStatus status_ = StageStatus::NOT_REACHED;

    /**
     * @brief Elapsed monotonic time including prerequisite checks in this stage.
     */
    uint64_t nanoseconds_ = 0;
};

}

#endif
