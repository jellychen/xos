/**
 * @file geometry.h
 * @brief Defines temporary geometry for contact detection and shell containment.
 */

#ifndef TS_SOUP_DOCTOR_GEOMETRY_H
#define TS_SOUP_DOCTOR_GEOMETRY_H

#include "polygon-map.h"
#include "triangle.h"
#include "base/math/spatial/aabb/box-tree.h"

namespace XOS::TS::SoupDoctor::Detail {

using Point     = glm::dvec3;
using Positions = std::array<Point, 3>;
using XOS::TS::Detail::Bounds;
using XOS::TS::Detail::BoxTree;

/**
 * @brief Controls how much contact provenance a query must materialize.
 */
enum class ContactQuery {
    /**
     * @brief Stop after any confirmed violation.
     */
    FIRST,

    /**
     * @brief Keep triangle pairs for editing without grouping them by source polygon.
     */
    PAIRS,

    /**
     * @brief Build complete contact regions in addition to triangle pairs.
     */
    REGIONS
};

/**
 * @brief Spatial index and connected shells for one immutable polygon configuration.
 */
struct Geometry {
    /**
     * @brief Positions borrowed from the candidate until its next topology or coordinate edit.
     */
    std::span<const glm::vec3> points_;

    /**
     * @brief Oriented triangles used exclusively by spatial queries.
     */
    std::vector<Triangle> triangles_;

    /**
     * @brief First temporary triangle for each polygon, followed by the end of the stream.
     */
    Ring offsets_;

    /**
     * @brief Indices of triangle pairs that cross or touch outside a shared feature.
     */
    std::vector<Edge> pairs_;

    /**
     * @brief Connected component id of each working polygon.
     */
    Ring shells_;

    /**
     * @brief Signed material volume per shell, measured about a local origin.
     */
    std::vector<double> volumes_;

    /**
     * @brief Axis-aligned bounds of each shell.
     */
    std::vector<Bounds> bounds_;

    /**
     * @brief Spatial index over the temporary triangle stream.
     */
    BoxTree tree_;

    /**
     * @brief Decomposes faces and collects contacts at float publication precision.
     * @param map Candidate polygons.
     * @param report Receives working face and vertex ids.
     * @param query Requested contact detail.
     * @return True if the decomposition completed.
     */
    [[nodiscard]] bool
    Build(const PolygonMap& map, Report& report, ContactQuery query = ContactQuery::REGIONS);

    /**
     * @brief Returns one triangle in double precision.
     * @param id Triangle index.
     * @return Oriented positions.
     */
    [[nodiscard]] Positions Get(uint32_t id) const;

    /**
     * @brief Counts one half-open ray hit normalized to the shell's outward orientation.
     * @param id Triangle in the indexed candidate.
     * @param point Ray origin away from the tested boundary.
     * @param axis Positive coordinate ray direction.
     * @return One for an exit, minus one for an entry or zero for a miss.
     */
    [[nodiscard]] int Crossing(uint32_t id, const Point& point, unsigned axis) const;

    /**
     * @brief Tests material winding by a half-open projected ray.
     * @param point Probe in model coordinates.
     * @param shell Component to omit.
     * @param cluster Optional cluster ids restricting the search to crossing shells.
     * @param includeSource Count signed contributions from the source of a self-cut.
     * @param axis Positive coordinate direction of the ray.
     * @return True inside material with the specified exclusions.
     */
    [[nodiscard]] bool Inside(
        const Point&              point,
        uint32_t                  shell,
        std::span<const uint32_t> cluster       = {},
        bool                      includeSource = false,
        unsigned                  axis          = 0) const;

    /**
     * @brief Checks orientation relative to shell containment depth.
     * @param report Receives reversed faces and shells without volume.
     */
    void Orientation(Report& report) const;
};

}

#endif
