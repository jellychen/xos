/**
 * @file solve.h
 * @brief Resolves connected rigid chains in mesh-local space.
 */

#ifndef TS_RIG_POSE_SOLVE_H
#define TS_RIG_POSE_SOLVE_H

#include "ik-constraint.h"
#include "rig/result.h"

#include <span>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Computes joint positions while preserving the anchor and segment lengths.
 * @param joints Private FK points ordered from the anchored head to the final tip.
 * @param constraint Solver limits with the sampled goal.
 * @param reference Preferred bend direction if neither the pole nor FK defines a plane.
 * @return Success and actual endpoint error or a diagnostic for an unpublishable solution.
 */
[[nodiscard]] Result
Solve(std::span<glm::dvec3> joints, const IKConstraint& constraint, const glm::dvec3& reference);

/**
 * @brief Checks whether a bend range can be applied to this path.
 * @param constraint Static chain options.
 * @param count Number of driven bones.
 * @return True for unrestricted chains or valid two-bone limits.
 */
[[nodiscard]] bool ValidBend(const IKConstraint& constraint, size_t count) noexcept;

/**
 * @brief Checks all supplied coordinates, including the optional pole.
 * @param target Requested control.
 * @return True for finite components.
 */
[[nodiscard]] bool ValidTarget(const IKTarget& target) noexcept;

}

#endif
