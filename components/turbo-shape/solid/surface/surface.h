/**
 * @file surface.h
 * @brief Provides a small, immutable interface to exact surface forms and their derivatives.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_SURFACE_H
#define TS_SOLID_SURFACE_SURFACE_H

#include "axial.h"
#include "domain.h"
#include "jet.h"
#include "plane.h"
#include "revolution.h"
#include "tensor.h"

#include "solid/tessellation/options.h"
#include "solid/tessellation/render-mesh.h"

#include <memory>
#include <variant>

namespace XOS::TS::Solid {

namespace Detail {
struct SurfaceCell;
struct ProofDefinition;
struct RollChart;
struct VariableChart;
class PeriodicTurn;
class BodyMotion;
}

/**
 * @brief Value representation shared by evaluation, projections and display tessellation.
 */
using SurfaceForm = std::variant<PlaneForm, Tensor, Revolution, AxialForm>;

/**
 * @brief Unvalidated tensor arrays for inspecting edits even when a knot sequence overflows.
 */
struct TensorData {
    /**
     * @brief Polynomial degrees and complete knot vectors in U, V order.
     */
    std::array<unsigned, 2>            degrees_{};
    std::array<std::vector<double>, 2> knots_;

    /**
     * @brief Homogeneous coordinates with U varying fastest.
     */
    std::vector<glm::dvec4> controls_;
};

/**
 * @brief A cheap immutable handle. Invalid construction returns a testable empty handle.
 * @details Copies retain the same read-only form and are safe for concurrent sampling.
 */
class Surface {
public:

    /**
     * @brief Creates an empty handle for failed or deferred construction.
     */
    Surface() noexcept = default;

    /**
     * @brief Constructs an unbounded parameter plane.
     * @param plane Origin and two linearly independent directions.
     * @return Valid plane or empty handle.
     */
    [[nodiscard]] static Surface Plane(const PlaneForm& plane = {});

    /**
     * @brief Creates an owned tensor patch with U varying fastest.
     * @param u First parameter space.
     * @param v Second parameter space.
     * @param controls Homogeneous (xw,yw,zw,w) controls.
     * @return Validated surface or empty handle.
     */
    [[nodiscard]] static Surface
    Nurbs(const Basis& u, const Basis& v, std::span<const glm::dvec4> controls);

    /**
     * @brief Adopts an owned tensor without another control-net copy.
     * @param net Basis pair and controls to transfer.
     * @return Validated surface or empty handle.
     */
    [[nodiscard]] static Surface Nurbs(Tensor&& net);

    /**
     * @brief Rotates a profile through a full turn, preserving its native parameter.
     * @param revolution Owned profile, axis and placement to transfer.
     * @return Validated surface or empty handle.
     */
    [[nodiscard]] static Surface Revolve(Revolution&& revolution);

    /**
     * @brief Interpolates clamped profiles after degree elevation and knot refinement.
     * @param sections Ordered positive-weight curves, with corresponding endpoints.
     * @param degree Degree across the profiles, one through three, limited by their count.
     * @param acrossU True for sections at constant U, false for constant V.
     * @return Tensor support or an empty handle for incompatible or singular data.
     */
    [[nodiscard]] static Surface
    SkinNurbs(std::span<const Curve> sections, unsigned degree = 3, bool acrossU = true);

    /**
     * @brief Creates the exact translational sweep S(u) + T(v) in the supplied domains.
     * @param profile Positive-weight section defining the U parameter.
     * @param trajectory Positive-weight displacement curve defining V.
     * @return Independent surface or an empty handle if the control budget is exceeded.
     * @details The first trajectory point is added too. SweepSurface anchors it at zero.
     */
    [[nodiscard]] static Surface TranslateNurbs(const Curve& profile, const Curve& trajectory);

    /**
     * @brief Builds the rational control net of a right-handed sweep about an axis.
     * @param profile Borrowed generator, retaining its knots and positive weights.
     * @param origin Any finite point on the rotation axis.
     * @param axis Nonzero direction, normalized before constructing the circular rows.
     * @param degrees Angular extent in (0, 360] degrees, in the SMLib conic convention.
     * @param swap True to put the profile in U instead of V.
     * @return Independent tensor patch or an empty handle for invalid or axial-only input.
     * @details A support surface alone does not certify a manifold. Use RevolveSheet for bodies.
     */
    [[nodiscard]] static Surface RevolveNurbs(
        const Curve& profile,
        glm::dvec3   origin,
        glm::dvec3   axis,
        double       degrees,
        bool         swap = false);

    /**
     * @brief Creates an analytic sphere, ring torus, cylinder or conical sheet.
     * @param form Local frame and dimensions in model units.
     * @return Validated surface or empty handle.
     */
    [[nodiscard]] static Surface Axial(const AxialForm& form);

    /**
     * @brief Converts a bounded surface to an exact rational tensor in the same UV order.
     * @details Angular coordinates become quadratic quarter turns, from zero to four
     * for a full circle and from minus one to one for latitude. Distances and original
     * profile parameters are unchanged. Existing tensors share their storage.
     * @return Tensor surface or an empty handle for an unbounded or invalid input.
     */
    [[nodiscard]] Surface ToNurbs() const;

    /**
     * @brief Makes an exact cylindrical wall with a rational chart and analytic provenance.
     * @param frame Orthonormal base frame, with positive height along U cross V.
     * @param radius Positive radius in model units.
     * @param u Increasing quarter-circle spline coordinates, starting in [0,4).
     * @param v Increasing axial distances in model units.
     * @return A bounded chart of at most half a turn, or an invalid surface.
     */
    [[nodiscard]] static Surface
    CylinderPatch(const PlaneForm& frame, double radius, glm::dvec2 u, glm::dvec2 v);

    /**
     * @brief Makes a circular frustum chart with axial domain [0, height].
     * @param frame Orthonormal lower frame.
     * @param radius Positive radius at the lower end.
     * @param topRadius Positive radius at the upper end.
     * @param height Positive axial length.
     * @param u Increasing rational longitude over at most two quadrants.
     * @return Verified chart with its analytic support, or failure.
     */
    [[nodiscard]] static Surface FrustumPatch(
        const PlaneForm& frame,
        double           radius,
        double           topRadius,
        double           height,
        glm::dvec2       u);

    /**
     * @brief Borrows the analytic support of a cylindrical or tapered chart.
     * @return Frame, radii and height, or null for a general surface.
     */
    [[nodiscard]] const AxialForm* LinearSupport() const noexcept {
        if (const auto* axis = std::get_if<AxialForm>(Form())) {
            return axis->kind_ == AxialKind::LINEAR ? axis : nullptr;
        }
        return linear_.get();
    }

    /**
     * @brief Borrows the analytic support of a cylinder chart.
     * @return Frame at axial coordinate zero and radius, or null for an untagged surface.
     */
    [[nodiscard]] const AxialForm* CylinderSupport() const noexcept {
        const auto* axis = LinearSupport();
        return axis && axis->radius_ == axis->end_radius_ ? axis : nullptr;
    }

    /**
     * @brief Tests whether construction succeeded.
     * @return True for a valid parameterized form.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return bool(form_);
    }

    /**
     * @brief Borrows the form for specialized operations.
     * @return Pointer valid while any copy keeps the form alive, or null for an empty handle.
     */
    [[nodiscard]] const SurfaceForm* Form() const noexcept;

    /**
     * @brief Borrows the evaluated U-fast homogeneous control net without materializing a patch.
     * @return Native tensor while this surface is alive, or null for a nontensor or empty form.
     */
    [[nodiscard]] const Tensor* ControlNet() const& noexcept {
        return std::get_if<Tensor>(Form());
    }

    /**
     * @brief Prevents borrowing a tensor from a temporary surface handle.
     * @return No borrowed value from temporaries.
     */
    const Tensor* ControlNet() const&& = delete;

    /**
     * @brief Reads the native parameter bounds.
     * @return Parameter intervals and periods.
     */
    [[nodiscard]] const ParameterDomain& Domain() const noexcept {
        return domain_;
    }

    /**
     * @brief Evaluates only the surface point.
     * @param u First coordinate.
     * @param v Second coordinate.
     * @return World position or failure at an undefined point.
     */
    [[nodiscard]] std::optional<glm::dvec3> Point(double u, double v) const noexcept;

    /**
     * @brief Evaluates the local differential geometry in one pass.
     * @param u First coordinate.
     * @param v Second coordinate.
     * @param order Last derivative to compute, zero through two.
     * @return Finite partials, with unrequested derivatives zeroed, or no value on failure.
     */
    [[nodiscard]] std::optional<SurfaceJet> Jet(double u, double v, unsigned order = 2)
        const noexcept;

    /**
     * @brief Evaluates all mixed partials through total order four.
     * @param u First coordinate.
     * @param v Second coordinate.
     * @return Finite derivatives indexed by U and V order, or no value on failure.
     */
    [[nodiscard]] std::optional<SurfacePartials> Partials(double u, double v) const noexcept;

    /**
     * @brief Reflects a tensor direction and preserves even unrepresentable output knots.
     * @param axis Zero for U, one for V.
     * @return Owned raw arrays or no value for an invalid direction or nontensor surface.
     */
    [[nodiscard]] std::optional<TensorData> ReversedData(unsigned axis) const;

    /**
     * @brief Reverses one NURBS direction, changing the orientation of regular normals.
     * @param axis Zero for U, one for V.
     * @return Independent surface or empty for unsupported input or an invalid basis.
     */
    [[nodiscard]] Surface Reversed(unsigned axis) const;

    /**
     * @brief Rejects lost spans and inconsistent endpoint supports during reversal.
     * @param axis Zero for U, one for V.
     * @return Reversed tensor patch or an empty handle without changing the source.
     */
    [[nodiscard]] Surface ReversedChecked(unsigned axis) const;

    /**
     * @brief Refines a tensor direction without changing the shape.
     * @param axis Zero for U, one for V.
     * @param t Native knot to add.
     * @return Exact refined NURBS or empty on failure.
     */
    [[nodiscard]] Surface Insert(unsigned axis, double t) const;

    /**
     * @brief Measures the largest one-copy homogeneous residual across the tensor.
     * @param axis Zero for U, one for V.
     * @param t Existing interior knot in the native parameter range.
     * @return Residual or no value for unsupported input.
     */
    [[nodiscard]] std::optional<double> KnotRemovalError(unsigned axis, double t) const noexcept;

    /**
     * @brief Attempts conditional removal of one or more copies of a single knot.
     * @details An aborted pass can change earlier lines even with zero removals.
     * @param axis Zero for U, one for V.
     * @param t Interior parameter.
     * @param copies Maximum number of copies to remove.
     * @param tolerance Finite nonnegative native tolerance.
     * @param removed Optional output for the number of completed passes.
     * @return Raw SMLib candidate or empty on failure. Verify before editing.
     */
    [[nodiscard]] Surface RemoveKnot(
        unsigned  axis,
        double    t,
        unsigned  copies,
        double    tolerance,
        unsigned* removed = nullptr) const;

    /**
     * @brief Removes tensor knots in native minimum-residual order.
     * @param tolerance Finite nonnegative native tolerance.
     * @param axis Zero for U, one for V, two for the joint U and V sweep.
     * @return Raw SMLib candidate or empty on failure. Verify before editing.
     */
    [[nodiscard]] Surface RemoveKnots(double tolerance, unsigned axis = 2) const;

    /**
     * @brief Sweeps removable tensor knots while preserving the full multiplicity of rail knots.
     * @param tolerance Finite nonnegative native tolerance.
     * @param keepU Sorted subset of U knot values, optionally including repeats and endpoints.
     * @param keepV Sorted subset of V knot values, optionally including repeats and endpoints.
     * @param axis Zero for U, one for V, two for the joint U and V sweep.
     * @return Raw candidate or an empty handle for invalid input or native failure.
     */
    [[nodiscard]] Surface RemoveKnotsConstrained(
        double                  tolerance,
        std::span<const double> keepU,
        std::span<const double> keepV,
        unsigned                axis = 2) const;

    /**
     * @brief Checks a tensor removal against the original without changing either handle.
     * @param candidate Result with unchanged degrees and only original knots.
     * @param tolerance Finite nonnegative Cartesian displacement limit.
     * @return False for a partial edit without removal or an inconclusive displacement bound.
     */
    [[nodiscard]] bool IsKnotRemovalWithin(const Surface& candidate, double tolerance)
        const noexcept;

    /**
     * @brief Raises a tensor degree while preserving the native knot intervals.
     * @details Very short spans may amplify roundoff. Check the result before editing a body.
     * @param axis Zero for U, one for V.
     * @param degree Absolute degree from the original through sixteen.
     * @return New tensor or an empty handle for unsupported or invalid input.
     */
    [[nodiscard]] Surface ElevateDegree(unsigned axis, unsigned degree) const;

    /**
     * @brief Verifies the elevation over the full tensor domain before returning it.
     * @param axis Zero for U, one for V.
     * @param degree Absolute target degree through sixteen.
     * @param tolerance Positive maximum displacement in model units.
     * @return Unmodified elevated tensor or an empty handle on failure to certify it.
     */
    [[nodiscard]] Surface ElevateDegreeChecked(unsigned axis, unsigned degree, double tolerance)
        const;

    /**
     * @brief Attempts one native reduction along U or V.
     * @details The homogeneous residual alone cannot certify Cartesian displacement.
     * @param axis Zero for U, one for V.
     * @param tolerance Finite nonnegative tolerance in model units.
     * @param error Optional output for the maximum native charge reached, even on refusal.
     * @return Raw reduced tensor or empty on refusal or unsupported input.
     */
    [[nodiscard]] Surface ReduceDegreeOnce(unsigned axis, double tolerance, double* error = nullptr)
        const;

    /**
     * @brief Alternates U and V reductions until the native budget or both axes are exhausted.
     * @param tolerance Finite nonnegative tolerance in model units.
     * @return Last accepted tensor, possibly unchanged, or empty on invalid input or failure.
     */
    [[nodiscard]] Surface ReduceDegree(double tolerance) const;

    /**
     * @brief Verifies one degree reduction over the original tensor domain.
     * @param axis Zero for U, one for V.
     * @param tolerance Finite nonnegative maximum displacement.
     * @return Unmodified reduced tensor or empty if refused or not certified.
     */
    [[nodiscard]] Surface ReduceDegreeOnceChecked(unsigned axis, double tolerance) const;

    /**
     * @brief Verifies the final result of alternating reductions against the input tensor.
     * @param tolerance Finite nonnegative maximum displacement.
     * @return Certified tensor, possibly unchanged, or empty on failure.
     */
    [[nodiscard]] Surface ReduceDegreeChecked(double tolerance) const;

    /**
     * @brief Restricts a tensor patch in one direction, preserving native parameters.
     * @param axis Zero for U, one for V.
     * @param start First parameter to keep.
     * @param end Last parameter to keep.
     * @return Clamped NURBS patch or empty on failure.
     */
    [[nodiscard]] Surface Segment(unsigned axis, double start, double end) const;

    /**
     * @brief Cuts a tensor patch into two independently editable tensor patches.
     * @param axis Zero for U, one for V.
     * @param t Interior cut parameter.
     * @return Both pieces in increasing order or two empty handles on failure.
     */
    [[nodiscard]] std::pair<Surface, Surface> Split(unsigned axis, double t) const;

    /**
     * @brief Extracts a tensor section by knot insertion, rejecting full interior breaks.
     * @details As in SMLib, exact domain ends select the first or last control line.
     *          This represents the boundary only if the end support interpolates it.
     * @param fixed Direction held constant, zero for U and one for V.
     * @param t Native coordinate on that axis.
     * @return Curve over the free axis, or no value for an unsupported input.
     */
    [[nodiscard]] std::optional<Curve> IsoCurve(unsigned fixed, double t) const;

    /**
     * @brief Extracts a section for modeling after checking the fixed axis and output weights.
     * @param fixed Zero to fix U or one to fix V.
     * @param t Native coordinate, wrapped only on a periodic axis.
     * @return Section with positive weights, or no value for an unsupported boundary or input.
     */
    [[nodiscard]] std::optional<Curve> IsoCurveChecked(unsigned fixed, double t) const;

    /**
     * @brief Samples a Cartesian product of parameters into owned row-major jets.
     * @param u U stations, in arbitrary order.
     * @param v V stations, in arbitrary order.
     * @param order Highest derivative through two.
     * @return U-fastest results or an empty vector on any invalid sample.
     */
    [[nodiscard]] std::vector<SurfaceJet>
    SampleGrid(std::span<const double> u, std::span<const double> v, unsigned order = 2) const;

    /**
     * @brief Evaluates a grid into reusable storage for interactive previews.
     * @param u Column parameters independent from output.
     * @param v Row parameters independent from output.
     * @param output Caller-owned scratch, cleared on invalid data, retaining its capacity.
     * @param order Last derivative required, from zero to two.
     * @return True after all samples have been written.
     */
    [[nodiscard]] bool SampleGrid(
        std::span<const double>  u,
        std::span<const double>  v,
        std::vector<SurfaceJet>& output,
        unsigned                 order = 2) const;

    /**
     * @brief Builds an indexed display mesh at a sampled chord tolerance.
     * @param tolerance Positive deviation in model units.
     * @return Completed render streams or failure with no partial buffers.
     */
    [[nodiscard]] RenderMesh Triangulate(double tolerance = .01) const;

    /**
     * @brief Tessellates with explicit bounds, precision and budget controls.
     * @param options Sampling and display controls.
     * @return Completed render streams or failure status.
     */
    [[nodiscard]] RenderMesh Triangulate(const TessellationOptions& options) const;

private:

    friend class Detail::PeriodicTurn;
    friend class Detail::BodyMotion;
    friend struct Detail::SurfaceCell;
    friend struct Detail::ProofDefinition;
    friend struct Detail::RollChart;
    friend struct Detail::VariableChart;
    struct Data;

    /**
     * @brief Validates an axial surface and optionally retains its original rolling frame.
     * @param form Profile and placement to normalize.
     * @param roll Fitted generator before trimming, copied only for paired stock fillets.
     * @return Validated immutable wall or an empty handle.
     */
    [[nodiscard]] static Surface CreateAxial(const AxialForm& form, const Detail::RollChart* roll);

    /**
     * @brief Builds a reversed handle from a validated tensor.
     * @param axis Direction to reverse.
     * @param checked Require span preservation and compatible endpoint evaluation.
     * @return Independent tensor surface or an empty handle.
     */
    [[nodiscard]] Surface ReverseTensor(unsigned axis, bool checked) const;

    /**
     * @brief Stores the immutable form and precomputed seam metadata.
     * @param form Validated geometry to adopt.
     * @param domain Native parameter bounds.
     */
    Surface(SurfaceForm&& form, const ParameterDomain& domain);

    /**
     * @brief Shared immutable shape and the bounds used by every consumer.
     */
    std::shared_ptr<const Data> form_;
    ParameterDomain             domain_;

    /**
     * @brief Available only on factory-built straight-sided round charts. General edits drop this
     * tag.
     */
    std::shared_ptr<const AxialForm> linear_;
};

}

#endif
