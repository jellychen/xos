/**
 * @file planar-sheet.h
 * @brief Builds bounded planar faces with holes and independent islands.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_PLANAR_SHEET_H
#define TS_SOLID_CONSTRUCT_PLANAR_SHEET_H

#include "solid/curve/segment.h"
#include "solid/query/planar-chart.h"
#include "solid/surface/tensor.h"
#include "solid/tessellation/render-mesh.h"
#include "solid/topo/topology.h"

namespace XOS::TS::Solid {
namespace Detail {
struct PlanarEdit;
}

/**
 * @brief Immutable open faces sharing a support plane and their original spatial curves.
 */
class PlanarSheet {
public:

    /**
     * @brief Reads the oriented loops and original curve IDs.
     * @return Canonical sheet topology.
     */
    [[nodiscard]] const Topology& Incidence() const noexcept {
        return topology_;
    }

    /**
     * @brief Reads the spatial splines in input order.
     * @return Edge geometry indexed by Incidence().Edges().Ids().
     */
    [[nodiscard]] std::span<const Curve> Edges() const noexcept {
        return edges_;
    }

    /**
     * @brief Looks up the original endpoint that established a shared vertex.
     * @param vertex Canonical vertex index.
     * @return Position of the owning endpoint or no value for an invalid index.
     */
    [[nodiscard]] std::optional<glm::dvec3> VertexPoint(std::size_t vertex) const noexcept {
        const auto ids = topology_.Vertices().Ids();
        if (vertex >= ids.size()) {
            return {};
        }
        const auto endpoint = ids[vertex];
        const auto poles    = edges_[endpoint / 2].Controls();
        const auto p        = endpoint % 2 ? poles.back() : poles.front();
        return glm::dvec3(p) / p.w;
    }

    /**
     * @brief Builds the shared bilinear support.
     * @return Unit-domain control net in U-fast order.
     */
    [[nodiscard]] Tensor Support() const;

    /**
     * @brief Reads the plane and its parameter scales.
     * @return Shared chart in model coordinates.
     */
    [[nodiscard]] const PlanarChart& Chart() const noexcept {
        return chart_;
    }

    /**
     * @brief Reads the projected parametric curves in loop traversal order.
     * @param face Canonical face index.
     * @return Flattened oriented trims or an empty range for an unknown face.
     */
    [[nodiscard]] std::span<const UVSpline> Trims(std::size_t face) const noexcept {
        if (face >= trims_.size()) {
            return {};
        }
        return trims_[face];
    }

    /**
     * @brief Integrates an exterior and its holes using the retained rational trims.
     * @param face Canonical face index.
     * @return Area and centroid, absent for an invalid index or unresolved integration.
     */
    [[nodiscard]] std::optional<std::pair<double, glm::dvec3>> Properties(std::size_t face) const;

    /**
     * @brief Tessellates each material face while keeping holes empty.
     * @param tolerance Maximum boundary deviation including float packing, in model units.
     * @return Indexed faces with unit-domain UV coordinates or a mesh error.
     */
    [[nodiscard]] RenderMesh Triangulate(double tolerance = .01) const;

private:

    friend struct Detail::PlanarEdit;

    /**
     * @brief Builds bounded faces on a retained chart or fits a new support.
     * @param edges Spatial curves in input order.
     * @param support Existing chart to preserve, or null to infer a plane.
     * @param single Use the single-face constructor's loop start.
     * @return Checked sheet or no value if projection or nesting fails.
     */
    [[nodiscard]] static std::optional<PlanarSheet>
    Build(std::vector<Curve> edges, const PlanarChart* support, bool single = false);

    friend std::optional<PlanarSheet> PlanarFaces(std::span<const PlacedSegment>);

    /**
     * @brief Starts an unpublished sheet for transactional construction.
     */
    PlanarSheet() = default;

    /**
     * @brief Bilinear corners and the corresponding orthonormal chart.
     */
    std::array<glm::dvec3, 4> corners_{};
    PlanarChart               chart_;

    /**
     * @brief Validated boundary incidence.
     */
    Topology topology_;

    /**
     * @brief Input geometry and oriented parameter curves for each face.
     */
    std::vector<Curve>                 edges_;
    std::vector<std::vector<UVSpline>> trims_;

    /**
     * @brief Maximum join gap and projection residual reserved for tessellation.
     */
    double residual_ = 0.;

    /**
     * @brief Fitted sheets retain the support's natural domain after trimming.
     * Planar solid faces and extended rims instead use their own parameter extent.
     */
    bool natural_domain_ = true;
};

/**
 * @brief Orders coplanar curves and constructs one face for each even nesting level.
 * @param curves Unordered lines, circular arcs and clamped positive-weight splines.
 * @return Checked open sheet or no value for ambiguous, crossing or unsupported boundaries.
 */
[[nodiscard]] std::optional<PlanarSheet> PlanarFaces(std::span<const PlacedSegment> curves);

}

#endif
