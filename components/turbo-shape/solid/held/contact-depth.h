/**
 * @file contact-depth.h
 * @brief Describes certified contact answers on immutable solids.
 * @details C++20 adaptation of SolidCraft kernel-api and SolidCore contact. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_CONTACT_DEPTH_H
#define TS_SOLID_HELD_CONTACT_DEPTH_H

namespace XOS::TS::Solid {

/**
 * @brief Distinguishes a proved answer from an unresolved or unavailable query.
 */
enum class ContactVerdict {
    /**
     * @brief The requested predicate has been proved.
     */
    YES,
    /**
     * @brief The opposite predicate has been proved.
     */
    NO,
    /**
     * @brief The certified bounds or classifications could not decide.
     */
    UNDECIDED,
    /**
     * @brief The native solver cannot process this geometry.
     */
    UNSUPPORTED,
    /**
     * @brief An input body or tolerance is invalid.
     */
    INVALID
};

/**
 * @brief Result of the symmetric boundary penetration query.
 */
enum class DepthStatus {
    /**
     * @brief Both bounds are available.
     */
    BRACKET,
    /**
     * @brief The surface has no certified depth enclosure.
     */
    UNDECIDED,
    /**
     * @brief The search exhausted its caller's budget.
     */
    WORK_LIMIT,
    /**
     * @brief The search requires a branch absent from this backend.
     */
    UNSUPPORTED,
    /**
     * @brief An input body or tolerance is invalid.
     */
    INVALID
};

/**
 * @brief Bounds on the deepest point of either boundary inside the opposite body.
 */
struct ContactDepth {
    /**
     * @brief Only BRACKET supplies numeric bounds.
     */
    DepthStatus status_ = DepthStatus::UNSUPPORTED;

    /**
     * @brief Witnessed lower bound and certified upper bound, in model units.
     */
    double lower_ = 0.;
    double upper_ = 0.;
};

}

#endif
