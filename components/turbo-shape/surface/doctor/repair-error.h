/**
 * @file repair-error.h
 * @brief Machine-readable reason why the original model was preserved.
 */

#ifndef TS_SURFACE_DOCTOR_REPAIR_ERROR_H
#define TS_SURFACE_DOCTOR_REPAIR_ERROR_H

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Stage at which an unpublished candidate was discarded.
 */
enum class RepairError {
    /**
     * @brief No repair was attempted, or the live version passed all checks.
     */
    NONE,

    /**
     * @brief Empty model or nonfinite coordinates.
     */
    INVALID_INPUT,

    /**
     * @brief Connectivity or degeneracies could not be rebuilt as a manifold.
     */
    TOPOLOGY,

    /**
     * @brief A remaining opening is ambiguous, too narrow or over budget.
     */
    BOUNDARY,

    /**
     * @brief A contact search could not cover the entire closed mesh.
     */
    INCOMPLETE,

    /**
     * @brief Crossing regions could not be resolved safely.
     */
    INTERSECTION,

    /**
     * @brief A shell could not be reoriented.
     */
    ORIENTATION,

    /**
     * @brief The final independent audit rejected a candidate.
     */
    VALIDATION
};

}

#endif
