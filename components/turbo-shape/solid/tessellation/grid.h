/**
 * @file grid.h
 * @brief Coordinates bounded sampling and seam-aware triangle assembly for display.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_GRID_H
#define TS_SOLID_TESSELLATION_GRID_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief A rectangular sampling plan. All primitive and spline paths share the index builder.
 */
struct Grid {
    /**
     * @brief Native intervals, interval counts and axes spanning a whole seam.
     */
    std::array<glm::dvec2, 2>  bounds_{};
    std::array<std::size_t, 2> steps_{};
    std::array<bool, 2>        closed_{};

    /**
     * @brief Collapsed sides ordered U minimum, U maximum, V minimum, V maximum.
     */
    std::array<bool, 4> poles_{};

    /**
     * @brief Lists mandatory stations on one parameter axis before adaptive refinement.
     * @param surface Native support.
     * @param d Zero for U or one for V.
     * @return Sorted knot and span samples, empty for disconnected parameter spans.
     */
    [[nodiscard]] std::vector<double> Initial(const Surface& surface, int d) const;

    /**
     * @brief Checks count arithmetic before any allocation.
     * @param options Mesh limits.
     * @return True when the exact number of triangles fits the budget and indices fit in 32 bits.
     */
    [[nodiscard]] bool Fits(const TessellationOptions& options) const noexcept;

    /**
     * @brief Creates one display vertex for each UV station, including seam copies.
     * @param mesh Target local buffers.
     * @param options Sampling controls including world origin.
     */
    void Allocate(RenderMesh& mesh, const TessellationOptions& options) const;

    /**
     * @brief Creates canonical position indices, winding and pole fans.
     * @param mesh Populated display streams.
     * @return Success or the reason connectivity cannot be published.
     */
    [[nodiscard]] MeshStatus Connect(RenderMesh& mesh) const;
};

/**
 * @brief Tessellates exact axial primitives using analytic circular chord bounds.
 * @param form Analytic profile.
 * @param grid Local sampling plan.
 * @param options Chord tolerance and output limits.
 * @param mesh Display buffers owned by the caller.
 * @return Completion status.
 */
[[nodiscard]] MeshStatus SampleAxial(
    const AxialForm&           form,
    Grid&                      grid,
    const TessellationOptions& options,
    RenderMesh&                mesh);

/**
 * @brief Refines a conforming knot grid and evaluates an exact surface at its stations.
 * @param surface Non-axial surface.
 * @param grid Native limits and initial segment request.
 * @param options Chord tolerance and output limits.
 * @param mesh Display buffers owned by the caller.
 * @param stations Optional grid seeds and final native coordinates shared across faces.
 * @return Completion status.
 */
[[nodiscard]] MeshStatus SamplePatch(
    const Surface&                      surface,
    Grid&                               grid,
    const TessellationOptions&          options,
    RenderMesh&                         mesh,
    std::array<std::vector<double>, 2>* stations = nullptr);
}

}

#endif
