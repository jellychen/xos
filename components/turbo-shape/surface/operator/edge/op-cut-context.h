/**
 * @file op-cut-context.h
 * @brief Maps a geometric section endpoint back to a source corner or a crossed edge.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_CUT_CONTEXT_H
#define TS_SURFACE_OPERATOR_EDGE_OP_CUT_CONTEXT_H

#include "base/math/spatial/plane.h"
#include "surface/mesh.h"

#include <array>
#include <span>
#include <vector>

namespace XOS::TS::Surface::EdgeOps::Detail {

/**
 * @brief Stores one endpoint of a cut with exactly one of the two handles valid.
 */
struct CutPoint {
    /**
     * @brief Position on the section plane in model coordinates.
     */
    glm::dvec3 position_;

    /**
     * @brief Original corner when the section passes through an existing vertex.
     */
    Vertex vertex_;

    /**
     * @brief Edge to split when the section crosses its interior.
     */
    Edge edge_;
};

using Section = std::array<CutPoint, 2>;

/**
 * @brief Collects interior intervals cut by a plane through a simple planar polygon.
 * @param mesh Surface containing the unmodified face.
 * @param face Face to intersect.
 * @param plane Section plane in model coordinates.
 * @param sections Replaced by the ordered chords, excluding existing boundary segments.
 * @return False for invalid input or a face with no interior crossing.
 */
bool SliceFace(
    const Mesh&           mesh,
    Face                  face,
    const Math3D::Plane&  plane,
    std::vector<Section>& sections);

/**
 * @brief Collects ordered chords using a preclassified surface.
 * @param mesh Validated source surface.
 * @param face Original face to intersect.
 * @param distances Signed distances for all vertex slots, including deleted slots.
 * @param points Reusable crossing buffer.
 * @param sections Interior intervals excluding existing edges.
 * @return True when the face needs an interior split.
 */
[[nodiscard]] bool SliceFace(
    const Mesh&             mesh,
    Face                    face,
    std::span<const double> distances,
    std::vector<CutPoint>&  points,
    std::vector<Section>&   sections);

}

#endif
