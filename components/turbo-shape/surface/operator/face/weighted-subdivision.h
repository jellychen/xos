/**
 * @file weighted-subdivision.h
 * @brief Opt-in semi-sharp Catmull-Clark previews and atomic edits on a Surface control cage.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_WEIGHTED_SUBDIVISION_H
#define TS_SURFACE_OPERATOR_FACE_WEIGHTED_SUBDIVISION_H

#include "subdivision-report.h"
#include "surface/algorithms/subdivision-uv.h"

#include <cstddef>
#include <memory>
#include <span>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Selects which control vertices on an open rim remain fixed.
 */
enum class SubdivisionBoundary {
    /**
     * @brief Use a cubic boundary curve unless a vertex is explicitly sharpened.
     */
    SMOOTH,

    /**
     * @brief Pin vertices incident to exactly one polygon along the boundary.
     */
    KEEP_CORNERS,

    /**
     * @brief Retain every control vertex on every boundary loop.
     */
    FIXED
};

/**
 * @brief Controls one preview, including an optional limit checked before allocating children.
 */
struct SubdivisionOptions {
    /**
     * @brief Number of successive refinement steps, at least one.
     */
    int levels_ = 1;

    /**
     * @brief Interpolation of open contours. Closed cages ignore this setting.
     */
    SubdivisionBoundary boundary_ = SubdivisionBoundary::SMOOTH;

    /**
     * @brief Reject open inputs when true. Closed inputs always require closed output.
     */
    bool require_closed_ = false;

    /**
     * @brief Maximum live faces in the result. Zero leaves only the handle capacity limit.
     */
    size_t max_faces_ = 0;

    /**
     * @brief Optional packed controls for this evaluation. Existing charts are also propagated.
     */
    SubdivisionUV uv_{};

    /**
     * @brief Optional name of the supplied layer, borrowed during Preview or Apply.
     */
    std::string_view uv_layer_{};

    /**
     * @brief Explicitly ask Doctor to find folds and retreat affected stencils.
     */
    bool prevent_folds_ = false;

    /**
     * @brief Explicitly diagnose and reject invalid geometry without changing the stencils.
     * @details Fold prevention takes priority if both options are enabled.
     */
    bool inspect_geometry_ = false;
};

/**
 * @brief Authors local creases and refines a whole polygon cage without changing legacy operators.
 * @details Sharpness is measured in levels. Zero smooths, each step consumes one unit and
 * ten stays sharp indefinitely. Reacquire borrowed property handles after successful edits.
 * @code
 * using namespace XOS::TS::Surface::FaceOps;
 * if (WeightedSubdivision::SetRimSharpness(cage, selectedFaces, 1.5f)) {
 *     auto preview = WeightedSubdivision::Preview(cage, {.levels_ = 2});
 * }
 * @endcode
 */
class WeightedSubdivision final {
public:

    /**
     * @brief Assigns a uniform crease to live edges in the current cage.
     * @param mesh Cage receiving the e:crease scalar column.
     * @param edges Nonempty selection borrowed for this call.
     * @param sharpness Finite value from zero through ten.
     * @return False without edits on invalid selections, values or property type conflicts.
     */
    [[nodiscard]] static bool
    SetSharpness(Mesh& mesh, std::span<const Edge> edges, Scalar sharpness);

    /**
     * @brief Pins individual vertices independently of the surrounding sharp edges.
     * @param mesh Cage receiving the v:crease scalar column.
     * @param vertices Nonempty selection borrowed for this call.
     * @param sharpness Finite value from zero through ten.
     * @return False without edits on invalid selections, values or property type conflicts.
     */
    [[nodiscard]] static bool
    SetSharpness(Mesh& mesh, std::span<const Vertex> vertices, Scalar sharpness);

    /**
     * @brief Weights only edges incident to exactly one selected face, including inner rims.
     * @param mesh Manifold cage whose face handles must belong to the current version.
     * @param faces Nonempty selection. Repeated faces have no additional effect.
     * @param sharpness Finite value from zero through ten.
     * @return False without edits for invalid input or a selection without a perimeter.
     */
    [[nodiscard]] static bool
    SetRimSharpness(Mesh& mesh, std::span<const Face> faces, Scalar sharpness);

    /**
     * @brief Computes a detached preview, checking the source and every intermediate level.
     * @param mesh Read-only cage. Selection handles refer to this version.
     * @param options Refinement, boundary, closure and capacity policy.
     * @param report Optional rejection and local correction summary.
     * @return Owned result or null on invalid geometry, weights or limits.
     */
    [[nodiscard]] static std::shared_ptr<Mesh> Preview(
        const Mesh&               mesh,
        const SubdivisionOptions& options = {},
        SubdivisionReport*        report  = nullptr);

    /**
     * @brief Publishes a complete preview in a single mesh assignment.
     * @param mesh Active cage, unchanged on rejection.
     * @param options Refinement, boundary, closure and capacity policy.
     * @param report Optional rejection and local correction summary.
     * @return True if all levels were accepted and published.
     */
    [[nodiscard]] static bool
    Apply(Mesh& mesh, const SubdivisionOptions& options = {}, SubdivisionReport* report = nullptr);
};

}

#endif
