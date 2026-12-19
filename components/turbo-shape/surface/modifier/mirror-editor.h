/**
 * @file mirror-editor.h
 * @brief Explicit edit routing for regular controls and active mirror modifiers.
 */

#ifndef TS_SURFACE_MODIFIER_MIRROR_EDITOR_H
#define TS_SURFACE_MODIFIER_MIRROR_EDITOR_H

#include "mirror.h"
#include "mirror-selection.h"

#include <functional>
#include <optional>

#include <glm/mat4x4.hpp>

namespace XOS::TS::Surface {

namespace Chamfer::E {
struct BevelOptions;
}

/**
 * @brief Adapts ordinary operators without changing their constructors or global mesh behavior.
 * @details The referenced shared pointer must outlive this editor. With no active axis
 * callbacks receive the original pointer and selection directly, including their failure semantics.
 * With active mirrors callbacks must edit only the supplied version, without external side effects.
 */
class MirrorEditor final {
public:

    /**
     * @brief One control operation, including any final displacement of its private session.
     */
    using Edit = std::function<bool(std::shared_ptr<Mesh>&)>;

    /**
     * @brief A full-mesh operation receiving the control selection and all reflected partners.
     */
    using Region = std::function<bool(std::shared_ptr<Mesh>&, const MirrorSelection&)>;

    /**
     * @brief Binds a live control without allocating a preview.
     * @param cage Owning pointer kept by the caller.
     * @param modifier Optional configuration. No modifier is the default.
     */
    explicit MirrorEditor(
        std::shared_ptr<Mesh>& cage,
        std::optional<Mirror>  modifier = std::nullopt)
        : cage_(cage), mirror_(modifier) {
    }

    /**
     * @brief Changes edit policy without changing the model.
     * @param modifier New settings, or nullopt to disable mirror editing.
     */
    void SetMirror(std::optional<Mirror> modifier) noexcept;

    /**
     * @brief Tests whether any mirror plane participates in the current edit.
     * @return True only for a configured modifier with an active axis.
     */
    [[nodiscard]] bool Enabled() const noexcept;

    /**
     * @brief Returns the independent display mesh, reusing a checked result only for its exact
     * source.
     * @return Snapshot of the evaluated surface or null on an invalid mirror.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Preview();

    /**
     * @brief Retains per-axis contact indices for repeated absolute transform previews.
     * @return True if accelerated. Trimming, disabled mirrors and invalid controls return false.
     * @details PreviewTransform remains usable without preparation. The next successful edit,
     * FinishTransform or SetMirror releases the indices.
     */
    [[nodiscard]] bool PrepareTransform();

    /**
     * @brief Drops retained spatial indices without applying the last sample.
     */
    void FinishTransform() noexcept;

    /**
     * @brief Evaluates an absolute transform without writing to the control or its history.
     * @param vertices Selected control handles.
     * @param matrix Model-space transform relative to the current unmodified control.
     * @return Independent checked display mesh or null for an unsafe sample.
     */
    [[nodiscard]] std::shared_ptr<Mesh> PreviewTransform(
        std::span<const Vertex> vertices,
        const glm::mat4&        matrix) const;

    /**
     * @brief Applies clipping to changed vertices of an operator with fixed connectivity.
     * @param edit Position edit with the original handle identity.
     * @return Direct operator result when disabled, otherwise a checked mirror commit.
     */
    [[nodiscard]] bool Positions(const Edit& edit);

    /**
     * @brief Runs a topology edit on the control and validates its complete reflection.
     * @param edit Control operation, such as a cut, split, delete or weld.
     * @return Direct operator result when disabled, otherwise a checked mirror commit.
     */
    [[nodiscard]] bool Control(const Edit& edit);

    /**
     * @brief Executes an operation needing neighbors across a shared seam, then recovers the
     * control.
     * @param selection Source handles, or empty for a whole-surface operation.
     * @param edit Joint operation on all corresponding elements in the expanded mesh.
     * @return False on an invalid edit or ambiguous recovery of a control that spans both sides.
     */
    [[nodiscard]] bool Joined(const MirrorSelection& selection, const Region& edit);

    /**
     * @brief Transforms control vertices, with clipping only when enabled.
     * @param vertices Selected source handles.
     * @param matrix Model-space transformation.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool Transform(std::span<const Vertex> vertices, const glm::mat4& matrix);

    /**
     * @brief Transforms each endpoint of the selected edges once.
     * @param edges Selected source handles.
     * @param matrix Model-space transformation.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool Transform(std::span<const Edge> edges, const glm::mat4& matrix);

    /**
     * @brief Transforms all distinct corners of a face selection.
     * @param faces Selected source handles.
     * @param matrix Model-space transformation.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool Transform(std::span<const Face> faces, const glm::mat4& matrix);

    /**
     * @brief Performs a region inset with an optional border along open mirror seams.
     * @param faces Selected control polygons.
     * @param thickness Inward offset.
     * @param boundary Include open edges when mirroring.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool Inset(std::span<const Face> faces, float thickness, bool boundary = false);

    /**
     * @brief Extrudes each connected set of faces along its own region normal.
     * @param faces Selected control region.
     * @param distance Signed displacement.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool Extrude(std::span<const Face> faces, float distance);

    /**
     * @brief Projects selected faces onto their local planes with seam clipping.
     * @param faces Original control polygons.
     * @return Whether the projected cage was accepted.
     */
    [[nodiscard]] bool Planarization(std::span<const Face> faces);

    /**
     * @brief Slides selected edges on the control with transform clipping.
     * @param sides Directed selection.
     * @param offset Relative slide parameter.
     * @return Whether the movement was accepted.
     */
    [[nodiscard]] bool Drift(std::span<const Halfedge> sides, float offset);

    /**
     * @brief Inserts a midpoint on a control edge, including a shared seam.
     * @param edge Control edge.
     * @return New control vertex, or invalid on rejection.
     */
    [[nodiscard]] Vertex CenterSplit(Edge edge);

    /**
     * @brief Connects two existing corners of a control polygon.
     * @param a First endpoint.
     * @param b Second endpoint.
     * @return New control halfedge, or invalid on rejection.
     */
    [[nodiscard]] Halfedge Connect(Vertex a, Vertex b);

    /**
     * @brief Dissolves an authored edge and checks the resulting reflected polygons.
     * @param edge Original control edge.
     * @return True on successful dissolution.
     */
    [[nodiscard]] bool Dissolve(Edge edge);

    /**
     * @brief Collapses toward a target respecting the clipped source components.
     * @param side Directed edge in the control.
     * @param result Surviving handle, written only after the operation succeeds.
     * @return True on successful collapse.
     */
    [[nodiscard]] bool Collapse(Halfedge side, Vertex* result = nullptr);

    /**
     * @brief Deletes selected control vertices.
     * @param vertices Original vertex handles.
     * @return Whether the deletion passed the active closure policy.
     */
    [[nodiscard]] bool Delete(std::span<const Vertex> vertices);

    /**
     * @brief Deletes selected control edges.
     * @param edges Original edge handles.
     * @return Whether the deletion passed the active closure policy.
     */
    [[nodiscard]] bool Delete(std::span<const Edge> edges);

    /**
     * @brief Deletes selected control polygons.
     * @param faces Original face handles.
     * @return Whether the deletion passed the active closure policy.
     */
    [[nodiscard]] bool Delete(std::span<const Face> faces);

    /**
     * @brief Triangulates authored polygons once and reflects their chosen diagonals.
     * @return Whether triangulation succeeded.
     */
    [[nodiscard]] bool Triangulate();

    /**
     * @brief Applies planar subdivision before reflecting the new faces.
     * @param levels Number of refinement steps.
     * @return Whether subdivision succeeded.
     */
    [[nodiscard]] bool CoplanarSubdivision(int levels = 1);

    /**
     * @brief Cuts a ring on the authored side and reflects the resulting edges.
     * @param edge Source edge of the loop.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool RingCut(Edge edge);

    /**
     * @brief Bevels the complete reflected selection including real seam neighbors.
     * @param edges Control edges.
     * @param options Ordinary polygon bevel settings.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool Bevel(std::span<const Edge> edges, const Chamfer::E::BevelOptions& options);

    /**
     * @brief Subdivides with complete vertex fans across enabled seams.
     * @param levels Number of Catmull-Clark steps.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool CatmullClark(int levels = 1);

    /**
     * @brief Smooths using both sides of a seam.
     * @param iterations Number of smoothing steps.
     * @param uniform Use uniform neighbor weights.
     * @return Whether the edit succeeded.
     */
    [[nodiscard]] bool Smoothing(unsigned iterations = 10, bool uniform = false);

private:

    /**
     * @brief Evaluates clipped vertex targets on a single private control.
     * @param vertices Distinct original handles.
     * @param matrix Absolute transform in control coordinates.
     * @param work Receives the clipped control only on success.
     * @return Independent evaluated display mesh or null.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Project(
        std::span<const Vertex> vertices,
        const glm::mat4&        matrix,
        std::shared_ptr<Mesh>&  work) const;

    /**
     * @brief Resolves a control selection to the full inspected neighborhood.
     * @param selection Original elements, expanded in place only on the private copy.
     * @param closed Reports the closure requirement of the unedited display.
     * @return Independent version for a joint operation with active mirrors.
     */
    [[nodiscard]] std::shared_ptr<Mesh> BeginJoined(MirrorSelection& selection, bool& closed);

    /**
     * @brief Recovers the control from an already inspected joint operation.
     * @param work Complete valid surface including all reflected sectors.
     * @param closed Whether the operation must preserve a closed shell.
     * @return True only after inspecting and publishing the reflected control.
     */
    [[nodiscard]] bool FinishJoined(const Mesh& work, bool closed);

    /**
     * @brief Checks and commits a private control with its evaluated mirror.
     * @param work Unpublished control.
     * @param evaluated Optional previously inspected mirror of work.
     * @return True after publication of an admissible edit.
     */
    [[nodiscard]] bool Publish(
        const std::shared_ptr<Mesh>& work,
        std::shared_ptr<Mesh>        evaluated = {});

    /**
     * @brief Caller-owned control and local mirror policy.
     */
    std::shared_ptr<Mesh>& cage_;
    std::optional<Mirror>  mirror_;

    /**
     * @brief One validated control/evaluation pair, including all custom property versions.
     */
    std::shared_ptr<const Mesh> source_;
    std::shared_ptr<const Mesh> result_;

    /**
     * @brief Optional immutable acceleration data shared with temporary preview branches.
     */
    std::shared_ptr<const Detail::MirrorMotion> motion_;
};

}

#endif
