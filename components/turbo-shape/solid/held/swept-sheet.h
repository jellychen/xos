/**
 * @file swept-sheet.h
 * @brief Retains exact uncapped walls and the sketch segment behind each face.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_SWEPT_SHEET_H
#define TS_SOLID_HELD_SWEPT_SHEET_H

#include "solid/curve/segment.h"
#include "solid/surface/surface.h"
#include "solid/tessellation/render-mesh.h"
#include "solid/topo/topology.h"

#include <cstdint>

namespace XOS::TS::Solid {

/**
 * @brief Ordered sketch segments. Only the input Bezier spans borrow their controls.
 */
using SketchChain = std::vector<SketchSegment>;

/**
 * @brief Independent one-sided walls with shared generators and free boundary cycles.
 */
class SweptSheet {
public:

    /**
     * @brief Borrows checked shells and oriented loops.
     * @return Incidence in the same order as the surfaces.
     */
    [[nodiscard]] const Topology& Incidence() const& noexcept {
        return topology_;
    }

    /**
     * @brief Borrows the exact tensor patches in canonical face order.
     * @return U follows the sketch unless PathInU() is true. Joined spans keep cumulative knots.
     */
    [[nodiscard]] std::span<const Surface> Faces() const& noexcept {
        return faces_;
    }

    /**
     * @brief Reads the origin of each newly created wall.
     * @return Chain and first source segment in the original sketch, indexed by face.
     */
    [[nodiscard]] std::span<const glm::uvec2> Sources() const& noexcept {
        return sources_;
    }

    /**
     * @brief Identifies the parameter carrying the spatial path.
     * @return True for follow mode and lofts. Translation and linear extrusion carry travel in V.
     */
    [[nodiscard]] bool PathInU() const noexcept {
        return path_in_u_;
    }

    /**
     * @brief Identifies an interpolated set of walls with no independent trajectory.
     * @return True for a sheet constructed from loft profiles.
     */
    [[nodiscard]] bool IsLoft() const noexcept {
        return loft_;
    }

    /**
     * @brief Looks up the path span that generated a wall.
     * @param face Canonical face index.
     * @return Zero-based path span or no value for an unknown face or a sheet without a path.
     */
    [[nodiscard]] std::optional<std::uint32_t> PathSpan(std::size_t face) const noexcept {
        if (loft_ || face >= layout_.size()) {
            return {};
        }
        return layout_[face].x;
    }

    /**
     * @brief Locates a boundary vertex after joining the faces of each chain.
     * @param vertex Local canonical index.
     * @return Shared point or no value outside the table.
     */
    [[nodiscard]] std::optional<glm::dvec3> VertexPoint(std::size_t vertex) const noexcept;

    /**
     * @brief Obtains an oriented isocurve independent of the sheet lifetime.
     * @param edge Canonical index, in the stored direction of EdgeVertices.
     * @return Exact spatial spline, or no value outside the sheet.
     */
    [[nodiscard]] std::optional<Curve> EdgeCurve(std::size_t edge) const;

    /**
     * @brief Samples both rims at common parameters with per-wall attributes and welded seams.
     * @param tolerance Maximum combined position and chord error in model units.
     * @return Oriented mesh or an empty result carrying the failure reason.
     */
    [[nodiscard]] RenderMesh Triangulate(double tolerance = .01) const;

private:

    friend class HeldKernel;

    /**
     * @brief Only the checked builder can publish a sheet.
     */
    SweptSheet() = default;

    /**
     * @brief Creates the walls and one manifold strip per chain.
     * @param plane Plane at the start of the sweep.
     * @param chains Profile in the plane's local coordinates.
     * @param direction Unit direction of travel.
     * @param length Positive displacement along the sweep.
     * @return Full set of strips or no value on unresolved incidence or geometry.
     */
    [[nodiscard]] static std::optional<SweptSheet> Build(
        const PlaneForm&             plane,
        std::span<const SketchChain> chains,
        glm::dvec3                   direction,
        double                       length);

    /**
     * @brief Samples path and section grids once and shares positions across every incident wall.
     * @param tolerance Maximum combined chord and packing error.
     * @return Verified mesh or empty buffers with failure status.
     */
    [[nodiscard]] RenderMesh MeshPath(double tolerance) const;

    /**
     * @brief Surface patches and source coordinates in encounter order.
     */
    Topology                topology_;
    std::vector<Surface>    faces_;
    std::vector<glm::uvec2> sources_;

    /**
     * @brief Path span and spatial generator per wall. Empty for a two-rim extrusion.
     */
    std::vector<glm::uvec2> layout_;
    bool                    path_in_u_ = false;
    bool                    loft_      = false;
    double                  stretch_   = 1.;

    /**
     * @brief Vertex positions indexed by native station and generator ids.
     */
    std::vector<glm::dvec3> points_;

    /**
     * @brief Local origin, maximum joining residual and certified chord budget.
     */
    glm::dvec3 origin_{};
    double     residual_ = 0., limit_ = 0.;
};

}

#endif
