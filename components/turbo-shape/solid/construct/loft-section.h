/**
 * @file loft-section.h
 * @brief Stores a validated cap and the corresponding ordered spatial spans.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_LOFT_SECTION_H
#define TS_SOLID_CONSTRUCT_LOFT_SECTION_H

#include "section.h"

#include <glm/mat4x4.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief A transient station with curves facing toward the last section.
 */
struct LoftSection {
    /**
     * @brief Normalized cap rings and drawing frame.
     */
    Section cap_;
    /**
     * @brief One oriented Bezier span per directed segment in the cap.
     */
    std::vector<Curve> curves_;
};

/**
 * @brief Validates the region before converting directed edges to spatial lines.
 * @param region Borrowed polygonal sketch.
 * @param lines Empty destination receiving checked lines in loop order.
 * @return False for invalid boundaries or frames.
 */
[[nodiscard]] bool SketchLines(const Region& region, std::vector<Curve>& lines);

/**
 * @brief Estimates a plane-facing direction independently of the first seam.
 * @param curves Ordered section curves.
 * @return Mean of their Cartesian control points, or no value on invalid input.
 */
[[nodiscard]] std::optional<glm::dvec3> SectionCenter(std::span<const Curve> curves);

/**
 * @brief Orients and validates the loop structure of a placed station.
 * @param input Borrowed planar section.
 * @param travel Approximate direction of progression.
 * @param previous Prior station for alignment, null to preserve given circle starts.
 * @param output Empty station receiving owned spans.
 * @return True for ordered non-intersecting chord loops.
 */
[[nodiscard]] bool PrepareLoft(
    std::span<const Curve> input,
    glm::dvec3             travel,
    const LoftSection*     previous,
    LoftSection&           output);

/**
 * @brief Adds a planar end with one loop per section ring.
 * @param cap Destination face.
 * @param frame Transported plane.
 * @param offsets Ring boundaries.
 * @param first Index of the first station vertex.
 * @param reverse Reverse every ring of the initial cap.
 */
void EndFace(
    TrimmedFace&              cap,
    const PlaneForm&          frame,
    std::span<const unsigned> offsets,
    unsigned                  first,
    bool                      reverse);

/**
 * @brief Builds shared walls along exact path pieces, optionally using mitred sections.
 * @param section Normalized profile, advanced in place.
 * @param pieces Bezier pieces with common joints.
 * @param follow Turn the section with every circular piece.
 * @param closed Use the initial cap vertex indices for the last joint.
 * @param maps Optional absolute placements at the joints, including the start.
 * @return Entire validated sweep or failure.
 */
[[nodiscard]] Body Carry(
    LoftSection&                section,
    std::span<const Curve>      pieces,
    bool                        follow,
    bool                        closed,
    std::span<const glm::dmat4> maps = {});

/**
 * @brief Fits absolute affine images of one validated section in a single control grid.
 * @param first Oriented and normalized source profile.
 * @param maps Ordered section placements beginning at identity.
 * @return Checked capped solid or failure.
 */
[[nodiscard]] Body MappedSkin(const LoftSection& first, std::span<const glm::dmat4> maps);

}

#endif
