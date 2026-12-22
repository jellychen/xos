/**
 * @file closure-plan.h
 * @brief Private contract for optional closure selection during one pipeline run.
 */

#ifndef TS_SOUP_DOCTOR_CLOSURE_PLAN_H
#define TS_SOUP_DOCTOR_CLOSURE_PLAN_H

#include "geometry.h"

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Borrowed boundary policy. The automatic pipeline passes null and owns no selector.
 */
struct ClosurePlan {
    /**
     * @brief Intended extra support points for explicitly requested peaks.
     */
    std::vector<glm::vec3> tips_;

    /**
     * @brief Separates chosen rims from automatic profile fitting and creates checked patches.
     * @param map Private candidate with provisional caps.
     * @param firstCap First provisional cap.
     * @param details Receives actual closure statistics.
     * @param patches Receives validated manual patches for insertion after automatic fitting.
     * @return False on an absent, duplicated, deferred or incompatible selection.
     */
    [[nodiscard]] virtual bool Apply(
        PolygonMap&           map,
        size_t                firstCap,
        RepairDetails&        details,
        std::vector<Polygon>& patches) = 0;

    /**
     * @brief Checks that all requested triangle surfaces survived later repair stages.
     * @param map Working face ancestry.
     * @param geometry Final checked triangle stream.
     * @return True only when every requested surface is intact.
     */
    [[nodiscard]] virtual bool Matches(const PolygonMap& map, const Geometry& geometry) const = 0;

    /**
     * @brief Releases the temporary support positions of an application-supplied policy.
     */
    virtual ~ClosurePlan() = default;
};

/**
 * @brief Partitions an explicitly selected annulus using the same checked patch builder.
 * @param map Candidate positions and provisional cap rings.
 * @param firstCap First provisional cap.
 * @param outer Outer cycle relative to firstCap.
 * @param children Inner cycles relative to firstCap.
 * @param patches Receives simple faces on success.
 * @return False if any contour or bridge fails the geometric checks.
 */
[[nodiscard]] bool JoinSelected(
    const PolygonMap&     map,
    size_t                firstCap,
    uint32_t              outer,
    const Ring&           children,
    std::vector<Polygon>& patches);

/**
 * @brief Runs the regular transactional pipeline with optional session choices.
 * @param policy Enabled operations.
 * @param soup Read-only input for all attempts.
 * @param output Publication destination, allowed to alias the input. Unchanged on a no-op.
 * @param options Fidelity constraints for this attempt.
 * @param remaining Optional destination for diagnostics.
 * @param guidance Explicit boundary choices, null for ordinary automatic repair.
 * @return True when the retained geometry passes all checks.
 * @throws std::invalid_argument For invalid tolerances.
 */
[[nodiscard]] bool RunPipeline(
    const Pipeline& policy,
    const Soup&     soup,
    Soup&           output,
    const Options&  options,
    Report*         remaining,
    ClosurePlan*    guidance);

}

#endif
