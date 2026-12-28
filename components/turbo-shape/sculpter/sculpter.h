/**
 * @file sculpter.h
 * @brief Interactive sculpting with direct Soup exchange, COW checkpoints and bounded undo.
 */

#ifndef TS_SCULPTER_SCULPTER_H
#define TS_SCULPTER_SCULPTER_H

#include "surface/edge.h"
#include "sculpter/stroke/footprint.h"
#include "sculpter/session/channels.h"
#include "sculpter/session/snapshot.h"
#include "sculpter/session/hit.h"

#include <deque>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <set>
#include <stop_token>

namespace XOS::TS {
class Soup;
}

namespace XOS::TS::Sculpter {

/**
 * @brief Owns an editing session on one object. Serialize calls on the owning thread.
 * @details Apply executes one complete stroke. For a drag, call BeginStroke, Dab for each
 * sample and EndStroke. Geometry exposes a native Soup preview. CancelStroke drops it.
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
     * @brief Import an independent fixed-topology sculpt directly from ordered Soup polygons.
     * @param soup Oriented manifold with optional open rims, vertex colors and UVs.
     * @param historyLimit Maximum retained steps. Zero uses only caller-owned checkpoints.
     * @throws std::invalid_argument For malformed geometry or incompatible attribute lengths.
     */
    explicit Session(const Soup& soup, size_t historyLimit = 64);

    /**
     * @brief Export a validated, independently owned copy of the current Soup preview.
     * @return Null on an invalid export or when opened through the legacy editor adapter.
     */
    [[nodiscard]] std::shared_ptr<Soup> ToSoup() const;

    /** @brief Borrow the immutable native preview for incremental display or null in editor mode.
     */
    [[nodiscard]] std::shared_ptr<const Detail::SculptMesh> Geometry() const noexcept {
        return native_ && draft_ ? draft_ : native_;
    }

    /** @brief Tools supported by the fixed-topology Soup path. */
    [[nodiscard]] static bool SupportsGeometry(Tool tool) noexcept;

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
    /** @brief Reproject sculpt channels onto a private, validated reconstruction. */
    [[nodiscard]] static bool TransferChannels(
        const Surface::Mesh& original,
        Surface::Mesh&       target);
#endif

    /**
     * @brief Executes a single sample and publishes one validated history step.
     * @param brush Tool and symmetry settings.
     * @param sample Local hit and pressure.
     * @return False for a miss, invalid edit, active stroke or external mesh change.
     */
    [[nodiscard]] bool Apply(const Brush& brush, const Sample& sample);

    /** @brief Pin the committed surface and index for independent read-only viewport queries. */
    using RayQuery = std::function<std::optional<RayHit>(const glm::dvec3&, const glm::dvec3&)>;
    [[nodiscard]] RayQuery FreezeRaycast() const;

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
     * @brief Commit a mask filter, a group selection or a vertex fill as one history step.
     * @param edit Requested operation.
     * @param color Linear fill color.
     * @param group Face set used to derive a mask.
     * @param stop Worker cancellation.
     * @param touched Optional sparse changed vertex ids. Empty requests a full channel check.
     * @param region Object-space predicate for partial mask edits.
     * @return Whether a private version was committed.
     */
    [[nodiscard]] ChannelStatus ApplyChannel(
        ChannelEdit            edit,
        glm::vec3              color   = glm::vec3(1),
        int                    group   = 1,
        std::stop_token        stop    = {},
        std::vector<uint32_t>* touched = nullptr,
        const MaskRegion&      region  = {});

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
     * @param stop Cancellation discards the entire private stroke, including earlier samples.
     * @return True for a preview change. A rejected sample retains the previous preview.
     */
    [[nodiscard]] bool Dab(const Sample& sample, const std::stop_token& stop = {});

    /**
     * @brief Provides a snapshot suitable for rendering without exposing the internal version.
     * @return Editable COW copy for the legacy editor, null for a stale or native session.
     */
    [[nodiscard]] std::shared_ptr<Surface::Mesh> Preview() const;

    /**
     * @brief Share the committed spatial order without exposing the mutable tree.
     * @return Immutable permutation of live vertices, or empty for stale or extended trees.
     */
    [[nodiscard]] std::shared_ptr<const std::vector<Surface::Vertex>> VertexOrder() const noexcept {
        return !brush_ && published_tree_ && IsCurrent() ? published_tree_->Order() : nullptr;
    }

    /** @brief Reserve page directories only. Individual brush samples allocate data lazily. */
    void ReserveSurfaceQuery(size_t vertices) {
        footprint_.distances_.Resize(vertices);
        footprint_.reachable_.Resize(vertices);
        footprint_.draw_slots_.Resize(vertices);
    }

    /**
     * @brief Borrow changed membership for a dense accepted Draw stamp until the next dab.
     * @return Vertex bits, or empty when the sparse list is cheaper or required.
     */
    [[nodiscard]] std::span<const std::uint64_t> DenseChanges() const noexcept {
        if ((!footprint_.blocks_.ready_ && footprint_.draw_.empty()) ||
            footprint_.changed_.size() < footprint_.changed_bits_.size() / 2) {
            return {};
        }
        return footprint_.changed_bits_;
    }

    /** @brief Append vertices touched by the most recent accepted fixed-topology dab. */
    void AppendTouched(std::vector<uint32_t>& out) const {
        if (footprint_.blocks_.ready_ || !footprint_.draw_.empty()) {
            for (auto vertex : footprint_.changed_) {
                out.push_back(vertex.Index());
            }
            return;
        }
        for (const auto& hit : footprint_.hits_) {
            out.push_back(hit.vertex_.Index());
        }
    }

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
     * @brief Evaluate one sample without committing a history version.
     * @param sample Validated by this method before changing any scratch state.
     * @param stop Read by synchronous workers until the last phase returns.
     * @return True when a new private preview was produced.
     */
    [[nodiscard]] bool TryDab(const Sample& sample, const std::stop_token& stop);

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

    /** @brief Native Soup versions share the original rings, UVs, colors and point pages. */
    std::shared_ptr<const Detail::SculptMesh> native_, initial_;
    std::shared_ptr<const Soup>               attributes_;

    /** @brief Commit one validated native revision and invalidate the previous redo branch. */
    bool CommitGeometry(const std::shared_ptr<const Detail::SculptMesh>& revision, MaskMode mode);

    /** @brief Fixed-topology samples stay in the sculpt engine until a consumer needs a mesh. */
    std::shared_ptr<const Detail::SculptMesh> start_, draft_;
    Detail::SculptMesh::Positions             rest_;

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
    /**
     * @brief Candidate contractions. Keep slots stable for all interactive dabs.
     */
    std::set<Surface::Edge> short_edges_;
};

}

#endif
