/**
 * @file held-body.h
 * @brief Retains a checked immutable native body and its record tolerances.
 * @details C++20 adaptation of SolidCore held geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_HELD_BODY_H
#define TS_SOLID_HELD_HELD_BODY_H

#include "body-record.h"
#include "chain-angles.h"
#include "contact-depth.h"
#include "merge-history.h"
#include "proof.h"
#include "run-on-column.h"
#include "stored-body.h"
#include "solid/curve/plane-section.h"
#include "solid/tessellation/tess-plan.h"
#include "solid/topo/body.h"

#include <any>
#include <string_view>

namespace XOS::TS::Solid {

/**
 * @brief Immutable solid with constant-time copy and typed access to its native snapshot.
 */
class HeldBody {
public:

    /**
     * @brief Identifies the owner of the native record.
     * @return Stable backend name.
     */
    [[nodiscard]] static constexpr std::string_view Backend() noexcept {
        return "turbo-shape";
    }

    /**
     * @brief Borrows the immutable solid without changing its identity.
     * @return A reference valid for the lifetime of this handle.
     */
    [[nodiscard]] const Body& Native() const& noexcept {
        return body_;
    }

    /**
     * @brief Prevents borrowing through a temporary handle.
     * @return No reference may escape the lifetime of a temporary.
     */
    const Body& Native() const&& = delete;

    /**
     * @brief Keeps the backend-specific handle alive across a type-erased boundary.
     * @return A copy recoverable by std::any_cast<HeldBody>.
     */
    [[nodiscard]] std::any AsAny() const {
        return *this;
    }

    /**
     * @brief Detaches the editable incidence from its immutable owner.
     * @return Native geometry record without construction history or display caches.
     */
    [[nodiscard]] BodyRecord Export() const;

    /**
     * @brief Writes a native SCBREP05 shape for a closed planar single shell.
     * @return Versioned bytes and optional local numbering, or no value when the
     * current shape needs the record fallback.
     */
    [[nodiscard]] std::optional<StoredBody> Store() const;

    /**
     * @brief Moves a checked solid by a proper rigid motion, preserving local topology ids.
     * @param matrix Column-major rotation and translation.
     * @return New snapshot, or no value for unsupported geometry or a failed check.
     */
    [[nodiscard]] std::optional<HeldBody> Moved(const glm::dmat4& matrix) const;

    /**
     * @brief Applies a nonsingular affine map and keeps each face at its source index.
     * @param matrix Column-major placement, including scale, shear or reflection.
     * @return New snapshot, or no value if the mapped shell cannot be certified.
     */
    [[nodiscard]] std::optional<HeldBody> Transformed(const glm::dmat4& matrix) const;

    /**
     * @brief Reads the recorded tolerance of a vertex.
     * @param vertex Local vertex id.
     * @return Absolute tolerance or no value for an unknown id.
     */
    [[nodiscard]] std::optional<double> VertexTolerance(std::size_t vertex) const noexcept;

    /**
     * @brief Accounts for retained geometry independently of topology and display data.
     * @return Geometry payload bytes charged per record, including shared support payloads.
     */
    [[nodiscard]] std::size_t GeometryBytes() const noexcept;

    /**
     * @brief Inspects the complete solid, including faces outside the requested subset.
     * @param faces Optional local face ids. Unknown ids invalidate the request.
     * @return Full native inspection and its first failing stage.
     */
    [[nodiscard]] Inspection Check(std::span<const std::uint64_t> faces = {}) const;

    /**
     * @brief Enumerates the faces carrying a sampled definition in this snapshot.
     * @return Local face ids in record order.
     */
    [[nodiscard]] std::vector<std::uint64_t> UncheckedFaces() const;

    /**
     * @brief Proves all sampled offset bounds without changing the source or its markings.
     * @return Ordered proof results, empty if none are pending, or no value on cancellation.
     */
    [[nodiscard]] std::optional<FaceProofs> Prove() const;

    /**
     * @brief Proves the requested subset, omitting absent, duplicate and unmarked ids.
     * @param faces Requested local face ids. An empty list selects no faces.
     * @return Ordered proof results or no value on cancellation.
     */
    [[nodiscard]] std::optional<FaceProofs> Prove(std::span<const std::uint64_t> faces) const;

    /**
     * @brief Walks tangent creases from a set of picked edges in native record order.
     * @param seeds Nonempty initial selection. Repeated indices retain their first occurrence.
     * @param passedOver Edges suppressed during pick resolution, excluded from expansion.
     * @param angles Join and smoothness limits in radians and optional crease stop.
     * @return Seeds followed by their continuations or no value on invalid input.
     */
    [[nodiscard]] std::optional<std::vector<std::size_t>> EdgeChain(
        std::span<const std::size_t> seeds,
        std::span<const std::size_t> passedOver = {},
        ChainAngles                  angles     = {}) const;

    /**
     * @brief Dissolves selected coplanar seams on a closed straight-edged solid.
     * @param edges Local edge ids. Duplicate ids and sharp edges have no additional effect.
     * @param history Optional source-to-result map, changed only after a successful edit.
     * @return Independent solid, or no value on no change, bad ids or failed validation.
     */
    [[nodiscard]] std::optional<HeldBody> MergeFaces(
        std::span<const std::size_t> edges,
        MergeHistory*                history = nullptr) const;

    /**
     * @brief Tests for shared material or boundary contact within tolerance.
     * @param other Second checked snapshot.
     * @param tolerance Positive finite distance in model units.
     * @return Certified answer, unresolved bracket or reason for refusal.
     */
    [[nodiscard]] ContactVerdict Meets(const HeldBody& other, double tolerance) const;

    /**
     * @brief Tests for absence of shared interior volume, allowing flush contact.
     * @param other Second checked snapshot.
     * @return Certified answer or a non-decisive status.
     */
    [[nodiscard]] ContactVerdict InteriorsDisjoint(const HeldBody& other) const;

    /**
     * @brief Encloses the deepest penetration of either boundary into the opposite solid.
     * @param other Second checked snapshot.
     * @param tolerance Finite positive depth tolerance.
     * @param remaining Poll budget charged for supported branches only.
     * @return Bounds or the specific reason no bracket is available.
     */
    [[nodiscard]] ContactDepth
    Penetration(const HeldBody& other, double tolerance, std::size_t& remaining) const;

    /**
     * @brief Proves that all boundary faces miss a drilling column beyond its start plane.
     * @details Excluding material also requires an exterior witness in the upper cylinder.
     * @param column Finite drilling region with a positive clearance margin.
     * @return True only if every face clears the region. Invalid or unresolved input gives false.
     */
    [[nodiscard]] bool FacesClearOfRunOn(const RunOnColumn& column) const noexcept;

    /**
     * @brief Plans face-local display triangles and shared edges for CPU or GPU evaluation.
     * @param chord Positive chord distance in model units. Invalid values select 0.05.
     * @param angle Optional positive facet angle in radians.
     * @return An immutable plan or no plan when a complete boundary cannot be certified.
     */
    [[nodiscard]] std::shared_ptr<const TessPlan> DisplayPlan(
        double                chord,
        std::optional<double> angle = {}) const;

private:

    friend class HeldKernel;

    /**
     * @brief Reads the shared tolerance for a uniform original or transformed vertex table.
     * @return Positive model-space tolerance.
     */
    [[nodiscard]] double UniformTolerance() const noexcept {
        return body_.placement_zone_ > 0.
                   ? body_.placement_zone_
                   : (body_.Shell().seams_ ? ZoneTolerance() : 2. * ZoneTolerance());
    }

    /**
     * @brief Adopts an inspected body.
     * @param body Verified candidate.
     */
    explicit HeldBody(Body body) noexcept : body_(std::move(body)) {
        if (const auto& seams = body_.Shell().seams_; seams && !seams->radii_.empty()) {
            tolerances_ = std::shared_ptr<const std::vector<double>>(seams, &seams->radii_);
        }
    }

    /**
     * @brief Complete native snapshot.
     */
    Body body_;

    /**
     * @brief Absent for the uniform native vertex tolerance.
     */
    std::shared_ptr<const std::vector<double>> tolerances_;
};

}

#endif
