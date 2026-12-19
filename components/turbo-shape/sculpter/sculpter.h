/**
 * @file sculpter.h
 * @brief Interactive sculpting, COW checkpoints and bounded undo on a shared surface mesh.
 */

#ifndef TS_SCULPTER_SCULPTER_H
#define TS_SCULPTER_SCULPTER_H

#include "footprint.h"
#include "snapshot.h"
#include "ray-hit.h"

#include <deque>
#include <optional>
#include <span>

namespace XOS::TS::Sculpter {

/**
 * @brief Owns an editing session on one live surface. Serialize calls on the owning thread.
 * @details Apply executes one complete stroke. For a drag, call BeginStroke, Dab for each
 * sample and EndStroke. Preview returns an isolated version. CancelStroke drops it.
 * Publishing attributes, topology or history may invalidate borrowed property handles.
 * Reopen the session if an external operator changes the live mesh.
 */
class Session final {
    using Version = std::shared_ptr<const Surface::Mesh>;

public:

    /**
     * @brief Validates the initial mesh, prepares its index and retains a displacement reference.
     * @param mesh Shared nonempty manifold, with optional simple open boundaries.
     * @param historyLimit Maximum undo steps, zero disables automatic history.
     * @throws std::invalid_argument If the input is null, empty or nonmanifold.
     */
    explicit Session(std::shared_ptr<Surface::Mesh> mesh, size_t historyLimit = 64);

    /**
     * @brief Prevents two histories from sharing one active editor.
     */
    Session(const Session&) = delete;

    /**
     * @brief Keeps the live mesh binding stable.
     * @return Assignment is disabled.
     */
    Session& operator=(const Session&) = delete;

#if defined(TS_HAS_VOXELS) && defined(TS_HAS_CONVERT) && defined(TS_HAS_BVH)
    /**
     * @brief Rebuilds a closed sculpt as one undoable sparse distance field edit.
     * @details Reprojects masks, paint colors and face sets. UV charts and arbitrary
     * topology-specific properties stay on the original history version.
     * @param voxelSize Positive voxel spacing in model units.
     * @return False for a busy or stale session, invalid input or an unsafe result.
     */
    [[nodiscard]] bool VoxelRemesh(float voxelSize);
#endif

    /**
     * @brief Executes a single sample and publishes one validated history step.
     * @param brush Tool and symmetry settings.
     * @param sample Local hit and pressure.
     * @return False for a miss, invalid edit, active stroke or external mesh change.
     */
    [[nodiscard]] bool Apply(const Brush& brush, const Sample& sample);

    /**
     * @brief Picks the nearest visible polygon, including any accepted preview.
     * @param origin Model-space ray origin.
     * @param direction Nonzero model-space ray direction, not necessarily normalized.
     * @return Hit with the original winding, or no value for an invalid ray, miss or stale mesh.
     */
    [[nodiscard]] std::optional<RayHit> Raycast(
        const glm::dvec3& origin,
        const glm::dvec3& direction) const;

    /**
     * @brief Changes mask interpretation as an undoable editing step.
     * @param mode Protection, unrestricted editing, inside only or outside only.
     * @return False when unchanged, invalid, busy or stale.
     */
    [[nodiscard]] bool SetMaskMode(MaskMode mode);

    /**
     * @brief Reports the current mask selection rule.
     * @return Mode captured by the next snapshot and stroke.
     */
    [[nodiscard]] MaskMode GetMaskMode() const noexcept {
        return mask_mode_;
    }

    /**
     * @brief Drops the painted mask column while preserving its selection mode.
     * @return True when the mask was removed as one undoable operation.
     */
    [[nodiscard]] bool ClearMask();

    /**
     * @brief Resamples a complete stroke by arc length and records one undo step.
     * @details Pressure and normals are interpolated. Anchored handles use the
     * first hit and final displacement. Refinement keeps explicit sample events.
     * @param brush Settings frozen across the stroke.
     * @param samples Ordered pointer samples in mesh coordinates.
     * @param spacing Maximum stamp spacing in brush radii, in (0, 1].
     * @return False on a miss, invalid input or an unsafe resulting surface.
     */
    [[nodiscard]] bool
    ApplyStroke(const Brush& brush, std::span<const Sample> samples, double spacing = .25);

    /**
     * @brief Freezes the tool settings and starts a private edit.
     * @param brush Settings copied for all samples of the stroke.
     * @return True if the session was idle and the brush is valid.
     */
    [[nodiscard]] bool BeginStroke(const Brush& brush);

    /**
     * @brief Advances the preview without modifying the live mesh.
     * @param sample Hit in local model units. Anchored tools use total drag.
     * @return False when the last valid preview was retained.
     */
    [[nodiscard]] bool Dab(const Sample& sample);

    /**
     * @brief Provides a snapshot suitable for rendering without exposing the internal version.
     * @return Editable COW copy of the current preview or null for a stale session.
     */
    [[nodiscard]] std::shared_ptr<Surface::Mesh> Preview() const;

    /**
     * @brief Commits all accepted samples as a single undoable step.
     * @return False if no changed, valid version is available.
     */
    [[nodiscard]] bool EndStroke();

    /**
     * @brief Abandons the preview, leaving history and the live mesh untouched.
     */
    void CancelStroke() noexcept;

    /**
     * @brief Retains the current preview or published version beyond the automatic history limit.
     * @return Opaque snapshot, empty if an external edit invalidated this session.
     */
    [[nodiscard]] Snapshot TakeSnapshot() const noexcept;

    /**
     * @brief Restores the captured geometry, attributes and topology as an undoable operation.
     * @param snapshot A capture from this session.
     * @return False for foreign, stale or empty snapshots and during a stroke.
     */
    [[nodiscard]] bool Rollback(const Snapshot& snapshot);

    /**
     * @brief Restores the version immediately preceding the last stroke.
     * @return True if a retained step was available and the editor was idle.
     */
    [[nodiscard]] bool Undo();

    /**
     * @brief Reapplies the most recently undone version.
     * @return True if the redo branch exists and the editor was idle.
     */
    [[nodiscard]] bool Redo();

    /**
     * @brief Trims the combined automatic history to the nearest retained steps.
     * @param limit New number of steps. Zero clears and disables automatic history.
     * @details Equal distances favor undo. Explicit snapshots and active previews survive.
     */
    void SetHistoryLimit(size_t limit) noexcept;

    /**
     * @brief Reports the configured capacity across both automatic branches.
     * @return Maximum retained steps, excluding the current version.
     */
    [[nodiscard]] size_t HistoryLimit() const noexcept {
        return limit_;
    }

    /**
     * @brief Reports retained predecessors.
     * @return Number of automatic undo steps.
     */
    [[nodiscard]] size_t UndoCount() const noexcept {
        return undo_.size();
    }

    /**
     * @brief Reports retained successors.
     * @return Number of automatic redo steps.
     */
    [[nodiscard]] size_t RedoCount() const noexcept {
        return redo_.size();
    }

private:

    /**
     * @brief Checks live storage identities before publishing or restoring a version.
     * @return False after any external write to a retained mesh column.
     */
    [[nodiscard]] bool IsCurrent() const noexcept;

    /**
     * @brief Captures geometry and its matching spatial index at a history boundary.
     * @return Retained published state, ignoring any in-progress preview.
     */
    [[nodiscard]] Snapshot Published() const noexcept;

    /**
     * @brief Stores a new version in the live mesh and records its predecessor.
     * @param version Validated private geometry.
     * @param positionsOnly Use the position directory for fixed-topology edits.
     * @param mode Optional new mask rule, including mode-only history steps.
     * @return True after an atomic publish.
     */
    [[nodiscard]] bool Publish(
        const Version&          version,
        bool                    positionsOnly,
        std::optional<MaskMode> mode = std::nullopt);

    /**
     * @brief Transfers one version between the two history stacks.
     * @param source Versions available to restore.
     * @param destination Opposite branch receiving the previous current version.
     * @return True after successful restoration.
     */
    [[nodiscard]] bool Step(std::deque<Snapshot>& source, std::deque<Snapshot>& destination);

    /**
     * @brief Live destination shared with the model editor.
     */
    std::shared_ptr<Surface::Mesh> mesh_;

    /**
     * @brief Initial reference, published state and private stroke preview.
     */
    Version origin_, current_, preview_;

    /**
     * @brief Undo and redo branches together retain at most the configured number of versions.
     */
    std::deque<Snapshot> undo_, redo_;
    size_t               limit_;

    /**
     * @brief Current selection rule. Mask values are stored on the mesh.
     */
    MaskMode mask_mode_ = MaskMode::PROTECT;

    /**
     * @brief Present only during a stroke. Anchored tools retain the initial hit.
     */
    std::optional<Brush>  brush_;
    std::optional<Sample> anchor_;

    /**
     * @brief Reusable spatial index and per-dab scratch storage.
     */
    std::shared_ptr<Detail::VertexTree> tree_, published_tree_;
    Detail::Footprint                   footprint_;
};

}

#endif
