/**
 * @file assembly.h
 * @brief Preserves instanced solids and nested component placements.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_ASM_ASSEMBLY_H
#define TS_SOLID_ASM_ASSEMBLY_H

#include "assembly-mass.h"
#include "part.h"
#include "placed-body.h"

#include <optional>
#include <span>

namespace XOS::TS::Solid {

class Body;

/**
 * @brief Product definitions shared by occurrences in a directed acyclic graph.
 * @details An empty graph places each body once. Otherwise definitions without parents
 * are roots and every body must be reachable. Traversal uses column-vector matrices.
 */
struct Assembly {
    /**
     * @brief Definitions in source order. Occurrences refer to stable positions in this array.
     */
    std::vector<Part> parts_;

    /**
     * @brief Verifies reference bounds, reachability and accumulated frames without emitting
     * instances.
     * @param bodyCount Number of shared solids.
     * @return True for a complete finite placement graph.
     */
    [[nodiscard]] bool IsValid(std::size_t bodyCount) const;

    /**
     * @brief Measures all placements using the exact local integrals of each body once.
     * @param bodies Closed solids in definition space.
     * @param densities Optional positive densities in g/cm³, one per body. Empty means 1 g/cm³.
     * @return Total measurements or no value on invalid input, overflow or incomplete moments.
     */
    [[nodiscard]] std::optional<AssemblyMass> Measure(
        std::span<const Body>   bodies,
        std::span<const double> densities = {}) const;

    /**
     * @brief Composes placements without modifying or duplicating the shared solids.
     * @param bodyCount Size of the owning solid array.
     * @return Ordered instances or an empty vector for invalid indices, missing bodies,
     * cycles, singular frames or exceeded depth and visit limits.
     */
    [[nodiscard]] std::vector<PlacedBody> Instances(std::size_t bodyCount) const;
};

}

#endif
