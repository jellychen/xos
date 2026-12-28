/**
 * @file result.h
 * @brief Reports mesh editing and correspondence failures without publishing partial state.
 */

#ifndef TS_RIG_RESULT_H
#define TS_RIG_RESULT_H

#include <cstdint>

namespace XOS::TS::Rig {

/**
 * @brief Distinguishes invalid input from a mesh that needs manual correspondence.
 */
enum class Status {
    /**
     * @brief Complete operation.
     */
    OK,
    /**
     * @brief Missing binding, bad index, invalid transform or invalid input value.
     */
    INVALID,
    /**
     * @brief The original or deformed mesh failed solid validation.
     */
    UNSAFE_MESH,
    /**
     * @brief Source indices or row counts do not describe this mesh version.
     */
    MAPPING_REQUIRED,
    /**
     * @brief A row has invalid, duplicate or insufficient influences.
     */
    INVALID_WEIGHTS,
    /**
     * @brief Locked groups prevent the requested edit.
     */
    LOCKED,
    /**
     * @brief No source within the distance or orientation limits.
     */
    NO_MATCH,
    /**
     * @brief Distinct source locations cannot be distinguished reliably.
     */
    AMBIGUOUS,
    /**
     * @brief Painting must end or be cancelled before another edit.
     */
    STROKE_ACTIVE,
    /**
     * @brief The requested tool was disabled at build time.
     */
    UNAVAILABLE,
    /**
     * @brief Target outside the reachable radial interval with clamping disabled.
     */
    UNREACHABLE,
    /**
     * @brief The chain could not satisfy its endpoint tolerance within the iteration budget.
     */
    NOT_CONVERGED,
    /**
     * @brief Competing constraints, key times or interactive transactions.
     */
    CONFLICT
};

/**
 * @brief Inspect this value before consuming the current preview.
 */
struct Result {
    /**
     * @brief Operation outcome.
     */
    Status status_ = Status::OK;

    /**
     * @brief First rejected target vertex or UINT32_MAX for a global result.
     */
    uint32_t vertex_ = UINT32_MAX;

    /**
     * @brief Projection distance or maximum IK endpoint residual, in mesh units.
     */
    double distance_ = 0;

    /**
     * @brief Checks whether the entire operation succeeded.
     * @return True only for Status::OK.
     */
    [[nodiscard]] explicit operator bool() const noexcept;
};

}

#endif
