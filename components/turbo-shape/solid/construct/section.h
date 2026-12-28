/**
 * @file section.h
 * @brief Caches validated polygon data independently of extrusion height.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_SECTION_H
#define TS_SOLID_CONSTRUCT_SECTION_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Flattened counterclockwise exterior and clockwise holes with cap connectivity.
 */
struct Section {
    /**
     * @brief Original sketch frame, unit normal and local range for texture coordinates.
     */
    PlaneForm  frame_;
    glm::dvec3 normal_{};
    glm::dvec2 low_{}, high_{};

    /**
     * @brief Vertices, loop offsets including the sentinel, successor indices and top triangles.
     */
    std::vector<glm::dvec2>    points_;
    std::vector<std::uint32_t> offsets_, next_;
    std::vector<glm::uvec3>    fill_;

    /**
     * @brief Net cap area, total wall length, resolution, minimum clearance and area centroid.
     */
    double     area_ = 0., perimeter_ = 0., epsilon_ = 0., clearance_ = 0.;
    glm::dvec2 centroid_{};

    /**
     * @brief For a directed line sweep, one bit per station selecting the second wall
     * for ordered support queries. Empty for sketches without original spatial lines.
     */
    std::vector<std::uint64_t> sweep_order_;
};

/**
 * @brief Checks planar chains for contacts using ordered segment bounds.
 * @param section Valid nonzero segments with successor indices. A self-index ends an open
 * chain. On success clearance is reduced to the nearest nonincident feature.
 * @return True when chains are simple and separated beyond the requested resolution.
 */
[[nodiscard]] bool Separated(Section& section);

/**
 * @brief Checks the profile, including orientation, separation, nesting and moments.
 * @param outer Exterior ring.
 * @param holes Inner rings.
 * @param frame Orthonormal drawing plane.
 * @param section Empty workspace receiving the normalized boundary.
 * @return Status before triangulation.
 */
[[nodiscard]] BodyStatus PrepareLoops(
    std::span<const glm::dvec2>              outer,
    std::span<const std::vector<glm::dvec2>> holes,
    const PlaneForm&                         frame,
    Section&                                 section);

/**
 * @brief Normalizes a bounded sketch and triangulates its interior without changing the rings.
 * @param region Source sketch.
 * @param section Fresh scratch for the validated result, discarded on failure.
 * @return Diagnostic status for the full construction.
 */
[[nodiscard]] BodyStatus PrepareSection(const Region& region, Section& section);

/**
 * @brief Finds the smallest enclosing ring after rejecting intersections and near contacts.
 * @param rings Unordered cycles without repeated endpoints.
 * @param margin Minimum separation in model units.
 * @param parent Enclosing index or the ring count for exterior cycles.
 * @param areas Signed polygon areas in input order.
 * @return True for a strictly nested forest.
 */
[[nodiscard]] bool NestLoops(
    std::span<const std::vector<glm::dvec2>> rings,
    double                                   margin,
    std::vector<unsigned>&                   parent,
    std::vector<double>&                     areas);

/**
 * @brief Checks strict material coverage between validated regions in the same coordinates.
 * @param sheet Finite cutting tool.
 * @param patch Complete region needed to close a cut.
 * @return True if the patch is inside the tool and their boundaries are disjoint.
 */
[[nodiscard]] bool CoversSection(const Section& sheet, const Section& patch);

/**
 * @brief Triangulates a validated, consistently oriented planar region.
 * @param section Normalized section with empty triangle storage.
 * @return True only for an oriented fill with the required boundary and area.
 */
[[nodiscard]] bool FillSection(Section& section);
}

}

#endif
