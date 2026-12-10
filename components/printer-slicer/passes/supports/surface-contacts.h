/**
 * @file
 * @brief Indexes selected contacts along a sloping underside spanning multiple layers.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_SURFACE_CONTACTS_H
#define PRINTER_SLICER_PASSES_SUPPORTS_SURFACE_CONTACTS_H

#include "../../geometry/edge-index.h"

#include <cstdint>
#include <map>
#include <span>
#include <utility>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Enforces surface sampling distance across adjacent print layers of one overhang.
 */
class SurfaceContacts {
public:

    /**
     * @brief Tests for a nearby retained contact along a continuous chain of material sections.
     * @param point Proposed site in local XY.
     * @param roof Model underside layer.
     * @param spacing Contact pitch in millimeters.
     * @param sections Local boundary indices.
     * @param layers Print intervals.
     * @param stop Cooperative cancellation token.
     * @return True if a connected site already samples this part of the sloping surface.
     */
    [[nodiscard]] bool Samples(
        glm::dvec2                 point,
        std::size_t                roof,
        double                     spacing,
        std::span<const EdgeIndex> sections,
        std::span<const Layer>     layers,
        std::stop_token            stop) const;

    /**
     * @brief Records one physical roof contact for nearby surface samples.
     * @param point Contact in local XY.
     * @param roof Model underside layer.
     * @param spacing Contact pitch used for spatial buckets.
     */
    void Add(glm::dvec2 point, std::size_t roof, double spacing);

private:

    /**
     * @brief Local XY cells with sites appended in ascending underside height.
     */
    std::map<std::array<std::int64_t, 2>, std::vector<std::pair<std::size_t, glm::dvec2>>> cells_;
};

}

#endif
