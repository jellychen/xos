/**
 * @file revolved-sheet.h
 * @brief Retains checked rational walls, pole fans and source edges of a rotational sweep.
 * @details Adapted from SolidCraft and NVIDIA SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_REVOLVED_SHEET_H
#define TS_SOLID_HELD_REVOLVED_SHEET_H

#include "solid/surface/surface.h"
#include "solid/tessellation/render-mesh.h"
#include "solid/topo/topology.h"

namespace XOS::TS::Solid {

namespace Detail {
struct TurningBuilder;
}

/**
 * @brief Immutable uncapped rotation with one or more oriented shells.
 * @details A full rotation splits at the opposite meridian to avoid same-face seam edges.
 * An endpoint on the axis owns one vertex across all longitudes and no circular edge.
 */
class RevolvedSheet {
public:

    /**
     * @brief Borrows the incidence and region assignments of the finished sweep.
     * @return Topology valid for the lifetime of this result.
     */
    [[nodiscard]] const Topology& Incidence() const& noexcept {
        return topology_;
    }

    /**
     * @brief Tests whether all chains produced closed shells.
     * @return False if any boundary edge has only one use.
     */
    [[nodiscard]] bool IsClosed() const noexcept {
        return closed_;
    }

    /**
     * @brief Borrows bounded rotational charts in canonical face order.
     * @return Tensor patches with longitude in U and the source meridian in V.
     * @details Single full cylinders and cones with a regular first endpoint use the
     *          generator's axial direction. Reversed() gives the oriented face sense.
     */
    [[nodiscard]] std::span<const Surface> Faces() const& noexcept {
        return faces_;
    }

    /**
     * @brief Returns the supporting plane of a radial sector or the bounded rotational tensor.
     * @param face Canonical face number.
     * @return Support before trimming, or an empty handle for an unknown face.
     * @details Use Faces() to sample the trimmed rectangular chart, including collapsed poles.
     */
    [[nodiscard]] Surface Support(std::size_t face) const noexcept;

    /**
     * @brief Borrows the original chain and segment indices in canonical face order.
     * @return One pair per wall, including both halves of a periodic face.
     */
    [[nodiscard]] std::span<const glm::uvec2> Sources() const& noexcept {
        return sources_;
    }

    /**
     * @brief Obtains the orientation of a face relative to U cross V.
     * @param face Canonical face number.
     * @return True for the opposite normal, or no value outside the sweep.
     */
    [[nodiscard]] std::optional<bool> Reversed(std::size_t face) const noexcept;

    /**
     * @brief Locates one shared geometric vertex.
     * @param vertex Canonical vertex number.
     * @return Point in world coordinates or no value outside the sweep.
     */
    [[nodiscard]] std::optional<glm::dvec3> VertexPoint(std::size_t vertex) const noexcept;

    /**
     * @brief Recovers an oriented meridian or parallel in increasing stored edge order.
     * @param edge Canonical edge number.
     * @return Independent spline or no value for a missing edge.
     */
    [[nodiscard]] std::optional<Curve> EdgeCurve(std::size_t edge) const;

    /**
     * @brief Tessellates the sweep with welds across shared arcs, seams and poles.
     * @param tolerance Maximum chord and packing error in model units.
     * @return Oriented mesh or a failure with empty buffers.
     */
    [[nodiscard]] RenderMesh Triangulate(double tolerance = .01) const;

private:

    friend struct Detail::TurningBuilder;

    /**
     * @brief Stores increasing-parameter chart boundaries in bottom, right, top, left order.
     */
    struct Wall {
        /**
         * @brief Native edge ids, with UINT32_MAX for a collapsed parallel.
         */
        glm::uvec4 edges_;
        /**
         * @brief Native corner ids starting with the lower left corner.
         */
        glm::uvec4 corners_;
        /**
         * @brief Whether the outward normal opposes the tensor normal.
         */
        bool reversed_;
        /**
         * @brief Optional untrimmed plane used by a radial sector.
         */
        std::uint32_t plane_ = UINT32_MAX;
    };

    /**
     * @brief Only a fully checked builder may publish the candidate.
     */
    RevolvedSheet() = default;

    /**
     * @brief Canonical incidence, face data and the input identity of each chart.
     */
    Topology                topology_;
    std::vector<Surface>    faces_;
    std::vector<Wall>       walls_;
    std::vector<Surface>    planes_;
    std::vector<glm::uvec2> sources_;
    /**
     * @brief World coordinates in native vertex order.
     */
    std::vector<glm::dvec3> points_;
    /**
     * @brief Local packing origin and bounds on radius, join error and profile clearance.
     */
    glm::dvec3 origin_{};
    double     radius_ = 0., residual_ = 0., limit_ = 0.;
    /**
     * @brief Angular width in radians of each chart and number of charts per meridian.
     */
    double   angle_  = 0.;
    unsigned panels_ = 1;
    /**
     * @brief All shells are closed and have two-sided incidence.
     */
    bool closed_ = false;
};

}

#endif
