/**
 * @file quad.h
 * @brief Exposes synchronous quadrilateral remeshing of a triangle surface.
 */

#ifndef TS_TRIS_QUAD_H
#define TS_TRIS_QUAD_H

#include "quad-options.h"
#include "quad-preview.h"
#include "quad-report.h"
#include "base/containers/noncopyable.h"
#include "tris.h"

#include <memory>

namespace XOS::TS {

/**
 * @brief Retains a triangle mesh for repeated remeshing at different resolutions.
 * @details Keep input coordinates unchanged during Convert. Use one instance per concurrent job.
 */
class TrisQuad final : public Base::Noncopyable {
public:

    /**
     * @brief Acquires shared ownership of the source surface.
     * @param tris Non-null input mesh.
     * @throws std::runtime_error If the input is null.
     */
    TrisQuad(std::shared_ptr<Tris> tris);

    /**
     * @brief Borrows this converter without extending its lifetime.
     * @return Pointer valid for the lifetime of this instance.
     */
    [[nodiscard]] TrisQuad* GetPtr() noexcept {
        return this;
    }

    /**
     * @brief Rebuilds with feature and boundary protection enabled.
     * @param maxFaces Hard maximum across all output islands.
     * @return True for a complete certified output within the budget.
     */
    [[nodiscard]] bool Convert(size_t maxFaces) {
        return Convert(QuadOptions{.max_faces_ = maxFaces});
    }

    /**
     * @brief Selects a grid of compatible patches and checks shape and quality.
     * @param options Omit to estimate a budget from the input geometry.
     * @return True on a checked result. Failure clears the previous output.
     */
    [[nodiscard]] bool Convert(const QuadOptions& options = {}) {
        return Build(options, true);
    }

    /**
     * @brief Rechecks an organic preview while varying budgets, feature locks or tolerances.
     * @param options A changed atlas density triggers a full solve. Other modes run normally.
     * @param preview Exclusive caller-owned workspace, retained across calls.
     * @return True after the complete output passes the current acceptance tests.
     */
    [[nodiscard]] bool Convert(const QuadOptions& options, QuadPreview& preview) {
        return Build(options, true, nullptr, &preview);
    }

    /**
     * @brief Fits a closed quad layout to the source without changing the face stream.
     * @details Keeps UV and color buffers. A changed layout discards obsolete normals.
     *          Only the layout connectivity is fixed. Positions may move off creases.
     * @param layout Borrowed all-quad solid with the same component topology.
     * @param maxDeviation Absolute tolerance, or zero for automatic sizing.
     * @param maxVolumeError Maximum relative volume drift per shell.
     * @return True for a verified improvement or an already eligible unchanged layout.
     */
    [[nodiscard]] bool
    Refit(const Soup& layout, double maxDeviation = 0, double maxVolumeError = .1);

    /**
     * @brief Retrieves metrics or a rejection reason from the most recent call.
     * @return Borrowed report valid until the next conversion.
     */
    [[nodiscard]] const QuadReport& Report() const noexcept {
        return report_;
    }

    /**
     * @brief Compatibility entry point for surfaces including open sheets.
     * @details Use Convert(maxFaces) for strictly watertight output.
     * @param targetFaces Upper bound on the number of quads.
     * @param preserveSharp Whether to constrain creases above sixty degrees.
     * @param preserveBoundary Whether to keep the open boundary constrained.
     * @param adaptiveScale Whether to vary grid spacing with curvature.
     * @param minimumCostFlow Whether to minimize the cost of integer flow assignments.
     * @return True on success. Failure clears the previously published result.
     */
    [[nodiscard]] bool Convert(
        int  targetFaces,
        bool preserveSharp,
        bool preserveBoundary,
        bool adaptiveScale,
        bool minimumCostFlow);

    /**
     * @brief Obtains the last successful result.
     * @return Shared ownership of the output or null if conversion failed or has not run.
     */
    [[nodiscard]] std::shared_ptr<Soup> GetSoup() const;

private:

    /**
     * @brief Common pipeline for closed solids and the legacy sheet interface.
     * @param options Omit to estimate a budget from the input geometry.
     * @param closed Require a completely closed input and output.
     * @param layout Optional fixed-connectivity input for a fitting pass.
     * @param preview Optional workspace for an audited organic layout.
     * @return True on publication of a complete grid.
     */
    bool Build(
        const QuadOptions& options,
        bool               closed,
        const Soup*        layout  = nullptr,
        QuadPreview*       preview = nullptr);

    /**
     * @brief Source retained across calls and the result of the last conversion.
     */
    std::shared_ptr<Tris> tris_;
    std::shared_ptr<Soup> soup_;

    /**
     * @brief Diagnostics for the last conversion attempt.
     */
    QuadReport report_;
};

}

#endif
