/**
 * @file material.h
 * @brief Assigns crossing walls to positive solids and their nested voids.
 */

#ifndef TS_SOUP_DOCTOR_MATERIAL_H
#define TS_SOUP_DOCTOR_MATERIAL_H

#include "geometry.h"

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Per-reconstruction shell hierarchy and reusable ray counters.
 */
struct Material {
    /**
     * @brief Positive shell owning each wall, or its own id for a solid.
     */
    Ring owners_;

    /**
     * @brief Whether the contact regions involve a nested boundary.
     */
    bool nested_ = false;

    /**
     * @brief Finds strict shell containment and associates each cavity with its enclosing solid.
     * @param geometry Oriented, closed candidate before intersection trimming.
     * @param map Source polygon ancestry for the candidate.
     * @param options Borrowed shell markers and winding policy.
     * @param details Receives one representative input face for each ambiguous shell.
     * @return False if the enclosing material is ambiguous or a participating shell has no volume.
     */
    [[nodiscard]] bool Build(
        const Geometry&   geometry,
        const PolygonMap& map,
        const Options&    options,
        RepairDetails&    details);

    /**
     * @brief Distinguishes an internal wall from a positive component.
     * @param shell Input shell id.
     * @return True when triangles must face into the enclosed empty space.
     */
    [[nodiscard]] bool IsCavity(uint32_t shell) const;

    /**
     * @brief Tests the union of the solids after subtracting each solid's own cavities.
     * @param geometry Indexed boundary used to determine shell ownership.
     * @param point Probe on one side of a candidate fragment.
     * @param axis Positive coordinate ray direction.
     * @return True when at least one material group contains the probe.
     */
    [[nodiscard]] bool Contains(const Geometry& geometry, const Point& point, unsigned axis);

private:

    /**
     * @brief Signed material coverage by solid for the current query.
     */
    std::vector<int> winding_;

    /**
     * @brief Sparse reset list, reused across fragment classifications.
     */
    Ring touched_;
};

}

#endif
