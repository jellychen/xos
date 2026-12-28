/**
 * @file removing.h
 * @brief Builds ordered rounds with the SolidCraft overflow-first deletion report.
 * @details Adapted from SolidCraft solidcore-ops blend::overflow_first. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_REMOVING_H
#define TS_SOLID_BLEND_REMOVING_H

#include "removing-result.h"
#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Corner preference used by the upstream rollover operation.
 */
enum class FilletTurn {
    /**
     * @brief Intersect neighboring fillets at a crease.
     */
    MITRE,
    /**
     * @brief Revolve a cross section about the side edge.
     */
    SWEPT,
    /**
     * @brief Let the upstream policy choose between crease and sweep.
     */
    AUTO,
    /**
     * @brief Prefer a crease when it can be built.
     */
    MITRE_FIRST
};

/**
 * @brief Follows a single overflowing box edge and reports the transverse edges removed in full.
 * @param body Checked immutable stock.
 * @param picks Distinct ordered pick locations.
 * @param radius Common rolling radius.
 * @param turn Turn rule. Only cases without a surviving turn corner are supported.
 * @return Validated solid and ordered picks, or no result for an unsupported or unsafe operation.
 */
[[nodiscard]] std::optional<RemovingResult<Body>> FilletRemoving(
    const Body&                 body,
    std::span<const glm::dvec3> picks,
    double                      radius,
    FilletTurn                  turn = FilletTurn::MITRE);

}

#endif
