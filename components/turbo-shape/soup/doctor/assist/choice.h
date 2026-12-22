/**
 * @file choice.h
 * @brief Stores an explicit instruction for one diagnosed opening.
 */

#ifndef TS_SOUP_DOCTOR_ASSIST_CHOICE_H
#define TS_SOUP_DOCTOR_ASSIST_CHOICE_H

#include "base/math/vector.h"

#include <cstdint>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Disposition of a simple boundary after the normal incidence and stitching stages.
 */
enum class Closure {
    /**
     * @brief Use the existing repair policy.
     */
    AUTOMATIC,
    /**
     * @brief Keep this opening independent of neighboring contours.
     */
    CAP,
    /**
     * @brief Connect this hole to the designated outer boundary.
     */
    BRIDGE,
    /**
     * @brief Join the rim to a measured or user-specified tip.
     */
    PEAK,
    /**
     * @brief Block publication until this opening has been reviewed.
     */
    DEFER
};

/**
 * @brief One session-owned editing choice in original boundary numbering.
 */
struct Choice {
    /**
     * @brief Closure requested by the caller.
     */
    Closure closure_ = Closure::AUTOMATIC;

    /**
     * @brief Outer cycle when this entry is a bridge child.
     */
    uint32_t outer_ = UINT32_MAX;

    /**
     * @brief Supplied tip position for a fan patch in model units.
     */
    glm::vec3 peak_{};
};

}

#endif
