/**
 * @file session.h
 * @brief Edits a bound polygon mesh and its animation as atomic versions.
 */

#ifndef TS_RIG_SESSION_H
#define TS_RIG_SESSION_H

#include "binding/weight-report.h"
#include "binding/weights.h"
#include "deform/skinning.h"
#include "paint/brush.h"
#include "pose/bone-transform.h"
#include "pose/ik-constraint.h"
#include "pose/pose.h"
#include "result.h"
#include "transfer/projection.h"
#include "transfer/vertex-map.h"

#include <map>
#include <memory>
#include <span>
#include <vector>

namespace XOS::TS::Rig {

namespace Detail {
class Playback;
struct State;
struct Stroke;
}

/**
 * @brief Immutable version retained independently of a session's automatic undo limit.
 */
using Snapshot = std::shared_ptr<const Detail::State>;

/**
 * @brief One bone's local transform keys in ascending frame order.
 */
using Track = std::map<double, Pose>;

/** @brief One mesh-space relationship evaluated after the target's pose and IK. */
struct Follow {
    enum class Mode {
        AIM,
        ROTATION,
        HOLD
    };
    BoneId target_    = kNoBone;
    Mode   mode_      = Mode::AIM;
    double influence_ = 1;

    struct Key {
        double        value_         = 1;
        Interpolation interpolation_ = Interpolation::LINEAR;
    };

    using Track                        = std::map<double, Key>;
    std::shared_ptr<const Track> keys_ = std::make_shared<const Track>();
    [[nodiscard]] double         At(double frame) const;
    // Offset in the target's rigid frame. Scale stays under the owner's control.
    glm::dvec3 offset_{0};
    glm::dquat rotation_{1, 0, 0, 0};
};

/** @brief An action shares immutable tracks, never a mesh, weights, locks or history. */
struct AnimationClip {
    struct Goal {
        IKConstraint                   constraint_;
        IKTarget                       control_;
        std::shared_ptr<const IKTrack> keys_;
    };

    double                                    frame_ = 0;
    std::vector<Pose>                         pose_;
    std::vector<std::shared_ptr<const Track>> keys_;
    std::map<BoneId, Goal>                    goals_;
    std::map<BoneId, Follow>                  follows_;
};

/**
 * @brief Single-writer editor for one bound mesh. Reads and edits require external
 * serialization. Published snapshots stay valid across future edits.
 * @details Call Bind first. For topology edits, build a VertexMap from *Rest(),
 * then call Remap with the edited mesh. Preview always retains the last safe result.
 * Allocations can throw std::bad_alloc without publishing the unfinished candidate.
 */
class Session final {
public:

    /**
     * @brief Creates an unbound session.
     */
    Session();

    /** @brief Capture the current FK and IK channels, including unkeyed controls. */
    [[nodiscard]] AnimationClip CaptureClip() const;
    /** @brief Validate and replace the complete action in one edit on the current binding.
     * The caller must retain no writable aliases to the immutable tracks. */
    [[nodiscard]] Result SetClip(const AnimationClip& clip);
    /** @brief Sample FK and solve IK into local channels for an action strip. */
    [[nodiscard]] Result
    SampleAction(const AnimationClip& clip, double frame, std::vector<Pose>& result) const;

    /**
     * @brief Discards an unfinished stroke and releases owned history.
     */
    ~Session();

    /**
     * @brief Starts a new rig, copying the mesh and armature only after validation.
     * @param mesh Closed, oriented rest mesh borrowed for this call.
     * @param bones Parent-first segments in mesh space.
     * @param weights One sparse row per vertex. Omit to compute automatic weights.
     * @return Failure leaves the previous session and history intact.
     */
    [[nodiscard]] Result
    Bind(const Soup& mesh, std::span<const Bone> bones, std::span<const Weights> weights = {});

    /**
     * @brief Bind distinct scene objects to a common pose and history.
     * @param packed Contiguous position-only polygon streams in armature space.
     * @param ends Exclusive vertex ends, one per object, in the same order as faces.
     *             Empty selects the ordinary single-solid validation path.
     * @param bones Parent-first segments shared by all objects.
     * @param weights Optional packed rows. Heat is solved independently per object.
     * @return Validation failure leaves both the displayed frame and history intact.
     * @details Every object must be an embedded, closed manifold. Overlap between
     * different objects is permitted. Rest and Preview are read-only render buffers
     * for this mode, never a boolean union. Keep the boundaries for export.
     */
    [[nodiscard]] Result BindObjects(
        const Soup&              packed,
        std::span<const size_t>  ends,
        std::span<const Bone>    bones,
        std::span<const Weights> weights = {});

    /**
     * @brief Reads the active skinning policy.
     * @return Linear before binding, otherwise the policy used by Preview.
     */
    [[nodiscard]] Skinning GetSkinning() const noexcept;

    /**
     * @brief Rebuilds and validates the preview under a new skinning policy.
     * @param mode Policy retained in snapshots and edit history.
     * @return Failure leaves the last valid mesh displayed.
     */
    [[nodiscard]] Result SetSkinning(Skinning mode);

    /**
     * @brief Retains the exact version used to construct a VertexMap.
     * @return Immutable rest mesh, or null before binding.
     */
    [[nodiscard]] std::shared_ptr<const Soup> Rest() const noexcept;

    /**
     * @brief Retains the current validated mesh without a copy.
     * @return Immutable mesh or null before binding.
     */
    [[nodiscard]] std::shared_ptr<const Soup> Preview() const noexcept;

    /**
     * @brief Copies the current preview into an independently editable mesh.
     * @return Owned mesh, or null before binding or for a multi-object render buffer.
     */
    [[nodiscard]] std::shared_ptr<Soup> Bake() const;

    /**
     * @brief Reads one logical vertex, including pending brush changes.
     * @param vertex Current vertex index.
     * @return Row borrowed until the next edit, empty for an invalid index.
     */
    [[nodiscard]] std::span<const Influence> GetWeights(uint32_t vertex) const noexcept;

    /**
     * @brief Audits all displayed rows, including uncommitted brush samples.
     * @param limit Optional positive influence budget per vertex, zero disables this warning.
     * @return Sorted problem selections and unused bones. An unbound session reports invalid.
     */
    [[nodiscard]] WeightReport InspectWeights(size_t limit = 0) const;

    /**
     * @brief Copies the displayed group to a reusable weight paint overlay.
     * @param bone Group to display.
     * @param output Exactly one float per vertex, zero for absent membership.
     * @return Failure leaves the output unchanged.
     */
    [[nodiscard]] Result CopyWeights(BoneId bone, std::span<float> output) const;

    /**
     * @brief Finds rows changed since a retained version, including pending brush samples.
     * @param previous Snapshot before editing. Null or a different rest mesh requests all rows.
     * @return Unique logical vertex IDs in increasing order.
     */
    [[nodiscard]] std::vector<uint32_t> ChangedWeights(const Snapshot& previous) const;

    /**
     * @brief Borrows the parent-first bone list for selection and inspection.
     * @return Read-only view valid until the next edit, empty before binding.
     */
    [[nodiscard]] std::span<const Bone> Bones() const noexcept;

    /**
     * @brief Reads one bone's current local channels.
     * @param bone Stable bone index.
     * @return Pointer valid until the next edit, or null for an invalid index.
     */
    [[nodiscard]] const Pose* GetPose(BoneId bone) const noexcept;

    /**
     * @brief Retains one animation track independently of future timeline edits.
     * @param bone Stable bone index.
     * @return Immutable keyframes or null for an invalid bone.
     */
    [[nodiscard]] std::shared_ptr<const Track> GetKeys(BoneId bone) const noexcept;

    /**
     * @brief Reads the FK and IK result of the current frame.
     * @return Posed bones borrowed until the next edit, empty before binding.
     */
    [[nodiscard]] std::span<const BoneTransform> EvaluatedBones() const noexcept;

    /**
     * @brief Evaluates animation and constraints without moving the playhead or deforming the mesh.
     * @param frame Finite time in frames, including subframes.
     * @param output Replaced only after complete success.
     * @return Solver result. No mesh validation is implied by a bone-only sample.
     */
    [[nodiscard]] Result Sample(double frame, std::vector<BoneTransform>& output) const;

    /**
     * @brief Retimes a pose key without overwriting an occupied time.
     * @param bone Bone to animate.
     * @param from Existing key time.
     * @param to Destination time.
     * @return Failure if the source is absent or the destination is occupied.
     */
    [[nodiscard]] Result MoveKey(BoneId bone, double from, double to);

    /**
     * @brief Creates or updates a connected IK chain. Existing keyed targets take priority.
     * @param tip Last bone of the chain.
     * @param constraint Root, default target, pole and solver settings.
     * @return Success only after solving the entire skeleton and checking the mesh.
     */
    [[nodiscard]] Result SetIK(BoneId tip, const IKConstraint& constraint);

    /**
     * @brief Reads the control currently displayed by the editor, before any reach clamping.
     * @param tip Constrained bone.
     * @return Control borrowed until the next edit, or null if missing.
     */
    [[nodiscard]] const IKTarget* GetIKTarget(BoneId tip) const noexcept;

    /**
     * @brief Previews a control without changing animation keys or the persistent default.
     * @param tip Enabled end bone.
     * @param target Mesh-space control. SetFrame discards manual changes.
     * @return Validation result for the solved preview.
     */
    [[nodiscard]] Result SetIKTarget(BoneId tip, const IKTarget& target);

    /**
     * @brief Records the displayed target and pole at the current frame.
     * @param tip End bone of an existing constraint.
     * @return Result of updating the target track.
     */
    [[nodiscard]] Result KeyIK(BoneId tip);

    /**
     * @brief Switches between constrained and authored poses without deleting animation.
     * @param tip Constrained bone.
     * @param enabled Whether this chain should drive its bones.
     * @return Failure if the resulting pose or mesh is invalid.
     */
    [[nodiscard]] Result EnableIK(BoneId tip, bool enabled);

    /**
     * @brief Switches IK and FK at the current pose without rewriting existing keys.
     * @param tip Last driven bone.
     * @param enabled True to fit an IK control, false to capture local FK rotations.
     * @return Failure if the chain, its descendants or the validated skin would jump.
     */
    [[nodiscard]] Result MatchIK(BoneId tip, bool enabled);

    /** @brief Match and key the chain and its drive mode atomically at the playhead. */
    [[nodiscard]] Result SwitchIK(BoneId tip);

    /** @brief Capture the current offset once when attaching to a new target. */
    [[nodiscard]] Result        Attach(BoneId owner, BoneId target, Follow::Mode mode);
    [[nodiscard]] const Follow* GetFollow(BoneId owner) const noexcept;

    /**
     * @brief Inspects the static IK configuration, separate from animated controls.
     * @param tip Last bone of the chain.
     * @return Borrowed definition until the next edit, or null for an unconstrained tip.
     */
    [[nodiscard]] const IKConstraint* GetIK(BoneId tip) const noexcept;

    /**
     * @brief Retains an immutable target track across edits.
     * @param tip Constrained tip bone.
     * @return Keyframe map or null for an unconstrained tip.
     */
    [[nodiscard]] std::shared_ptr<const IKTrack> GetIKKeys(BoneId tip) const noexcept;

    /**
     * @brief Removes a constraint and its keys without modifying the underlying FK tracks.
     * @param tip Last bone of the chain.
     * @return Failure for a missing constraint or unsafe FK result.
     */
    [[nodiscard]] Result ClearIK(BoneId tip);

    /**
     * @brief Keys a position and optional pole on an existing IK constraint.
     * @param tip Last bone of the chain.
     * @param frame Finite key time in frames.
     * @param target Mesh-local target and pole.
     * @return Outcome of evaluating the current frame.
     */
    [[nodiscard]] Result KeyIK(BoneId tip, double frame, const IKTarget& target);

    /**
     * @brief Moves a target key without overwriting adjacent animation.
     * @param tip Last bone of the chain.
     * @param from Existing key time.
     * @param to Destination time.
     * @return Failure on a missing source, invalid time or occupied destination.
     */
    [[nodiscard]] Result MoveIKKey(BoneId tip, double from, double to);

    /**
     * @brief Removes one target key. Deleting the last key restores the default target.
     * @param tip Last bone of the chain.
     * @param frame Exact key time.
     * @return Failure for a missing key or an invalid resulting pose.
     */
    [[nodiscard]] Result DeleteIKKey(BoneId tip, double frame);

    /**
     * @brief Groups validated interactive changes into one undoable edit.
     * @return Failure before binding or during another edit or brush stroke.
     */
    [[nodiscard]] Result BeginEdit();

    /**
     * @brief Commits the most recent successful preview as a single history step.
     * @return Failure when no edit is active.
     */
    [[nodiscard]] Result EndEdit();

    /**
     * @brief Restores the exact state and preview from before BeginEdit without recording history.
     */
    void CancelEdit() noexcept;

    /**
     * @brief Replaces rest coordinates and attributes without changing indexed connectivity.
     * @param mesh Updated rest mesh with the same vertex identity and ordered face loops.
     * @return Mapping required if vertex or polygon indexing changed.
     */
    [[nodiscard]] Result UpdateRest(const Soup& mesh);

    /**
     * @brief Changes rest positions while retaining attributes, weights and animation.
     * @param positions Complete logical vertex array borrowed for this call.
     * @return Failure for a mismatched size or an unsafe rest or posed mesh.
     */
    [[nodiscard]] Result SetPositions(std::span<const glm::vec3> positions);

    /**
     * @brief Transfers weights and corrective offsets through known editor stencils.
     * @param mesh New independent geometry, including any new UV or color layers.
     * @param map Complete map built against Rest().
     * @return Failure if the map is stale, incomplete or the candidate is unsafe.
     */
    [[nodiscard]] Result Remap(const Soup& mesh, const VertexMap& map);

    /**
     * @brief Reprojects a rebuilt rest mesh onto the bound rest surface.
     * @param mesh New rest mesh in the original coordinate system.
     * @param limits Finite distance, ambiguity and normal limits.
     * @return First failed vertex or maximum accepted distance on success.
     */
    [[nodiscard]] Result Project(const Soup& mesh, const Projection& limits);

    /**
     * @brief Refines one Catmull-Clark level with matching sparse weight stencils.
     * @return Unavailable when the optional subdivision module is disabled.
     */
    [[nodiscard]] Result Subdivide();

    /**
     * @brief Tessellates rest polygons with indexed vertices and UV seams intact.
     * @return Failure when checked triangulation or pose validation fails.
     */
    [[nodiscard]] Result Triangulate();

    /**
     * @brief Edits a local bone transform at the current time.
     * @param bone Stable bone index.
     * @param pose New local channels. Keying is explicit.
     * @return Failure if the final skin cannot be published.
     */
    [[nodiscard]] Result SetPose(BoneId bone, const Pose& pose);

    /**
     * @brief Inserts or replaces a local pose key and evaluates the current time.
     * @param bone Stable bone index.
     * @param frame Finite key time in frames.
     * @param pose Local channels, with rotation in radians.
     * @return Success after the current frame passes validation.
     */
    [[nodiscard]] Result KeyPose(BoneId bone, double frame, const Pose& pose);

    /**
     * @brief Deletes a key and resamples its track.
     * @param bone Stable bone index.
     * @param frame Exact authored time.
     * @return Failure if the key does not exist.
     */
    [[nodiscard]] Result DeleteKey(BoneId bone, double frame);

    /**
     * @brief Samples the clip without recording a history step or retaining unkeyed poses.
     * @param frame Finite frame time, including subframes.
     * @return Failure keeps the previous time and preview.
     */
    [[nodiscard]] Result SetFrame(double frame);

    /**
     * @brief Resets the optional cache for validated timeline previews.
     * @param bytes Budget for mesh data and entries, zero disables caching by default.
     */
    void SetPlaybackCache(size_t bytes);

    /**
     * @brief Reads the charge for cached geometry and entries, excluding allocation overhead.
     * @return Zero before the first retained frame or when caching is disabled.
     */
    [[nodiscard]] size_t PlaybackBytes() const noexcept;

    /**
     * @brief Reads the current sample time.
     * @return Time in frames or zero before binding.
     */
    [[nodiscard]] double Frame() const noexcept;

    /**
     * @brief Fits a corrective shape to the current bone rotation without changing the rest shape.
     * @param bone Driver with a nonidentity local rotation.
     * @param positions Desired posed positions in mesh coordinates.
     * @param radius Angular support in radians, no larger than the distance to rest.
     * @return Failure for an invalid driver, shape or support.
     */
    [[nodiscard]] Result
    SetCorrective(BoneId bone, std::span<const glm::vec3> positions, double radius);

    /**
     * @brief Removes the corrective for a driver.
     * @param bone Driver index.
     * @return Failure if no corrective exists.
     */
    [[nodiscard]] Result ClearCorrective(BoneId bone);

    /**
     * @brief Replaces one normalized sparse row while respecting locked contributions.
     * @param vertex Logical vertex index.
     * @param weights Unique bone contributions with positive total weight.
     * @return Failure for invalid weights, locked changes or unsafe deformation.
     */
    [[nodiscard]] Result SetWeights(uint32_t vertex, std::span<const Influence> weights);

    /**
     * @brief Imports a complete weight table as one checked undo step.
     * @param rows One row per vertex. Positive totals are normalized as for a single edit.
     * @return Failure identifies the first invalid row or a rejected deformation.
     */
    [[nodiscard]] Result SetWeights(std::span<const Weights> rows);

    /**
     * @brief Recomputes unlocked weights on the current rest mesh without rebinding the session.
     * @return One undoable edit on change. Failure preserves all weights and animation.
     */
    [[nodiscard]] Result RefreshWeights();

    /**
     * @brief Recomputes selected rows using the heat field of the entire rest mesh.
     * @param vertices Logical vertex IDs. Duplicates are ignored and empty selection does nothing.
     * @return Failure if a vertex is invalid, the solve fails or the skin is unsafe.
     */
    [[nodiscard]] Result RefreshWeights(std::span<const uint32_t> vertices);

    /**
     * @brief Queries the edit lock for one bone.
     * @param bone Weight group index.
     * @return True for a protected group, false for an unlocked or absent group.
     */
    [[nodiscard]] bool IsLocked(BoneId bone) const noexcept;

    /**
     * @brief Protects a bone's contributions against painting and direct edits.
     * @param bone Index of the weight group.
     * @param locked True to protect the group.
     * @return Failure for an invalid index.
     */
    [[nodiscard]] Result Lock(BoneId bone, bool locked);

    /**
     * @brief Starts a single undoable stroke on a frozen posed surface.
     * @param bone Unlocked active bone.
     * @param brush Copied strength and falloff settings.
     * @return Failure if another stroke is active or the settings are invalid.
     */
    [[nodiscard]] Result BeginStroke(BoneId bone, const Brush& brush);

    /**
     * @brief Paints connected vertices near the first ray hit on the frozen surface.
     * @param origin Mesh-local ray origin.
     * @param direction Nonzero mesh-local ray direction.
     * @param pressure Sample pressure in [0, 1].
     * @return Failure leaves the previous samples intact.
     */
    [[nodiscard]] Result
    Dab(const glm::dvec3& origin, const glm::dvec3& direction, double pressure = 1);

    /**
     * @brief Validates and commits all samples as one operation.
     * @return The stroke is discarded on validation failure.
     */
    [[nodiscard]] Result EndStroke();

    /**
     * @brief Discards pending samples without affecting published state.
     */
    void CancelStroke() noexcept;

    /**
     * @brief Pins a complete published state, excluding pending stroke data.
     * @return Shared immutable state or null before binding.
     */
    [[nodiscard]] Snapshot TakeSnapshot() const noexcept;

    /**
     * @brief Restores a retained binding, animation and weights as one edit.
     * @param snapshot Previously published state.
     * @return Failure if no snapshot was provided or a stroke is active.
     */
    [[nodiscard]] Result Rollback(const Snapshot& snapshot);

    /**
     * @brief Counts committed automatic history on both sides of the current version.
     * @return Undo plus redo steps, excluding the current version and caller-held snapshots.
     */
    [[nodiscard]] size_t HistoryCount() const noexcept;

    /**
     * @brief Counts retained predecessors, including temporarily unavailable steps during a drag.
     * @return Number of committed undo steps.
     */
    [[nodiscard]] size_t UndoCount() const noexcept;

    /**
     * @brief Counts retained successors until a new edit clears the redo branch.
     * @return Number of committed redo steps.
     */
    [[nodiscard]] size_t RedoCount() const noexcept;

    /**
     * @brief Discards the oldest undo steps without moving the playhead or clearing redo.
     * @param count Maximum steps to release, defaulting to one.
     * @return Number removed, zero during a stroke or edit. Explicit snapshots remain valid.
     */
    [[nodiscard]] size_t RemoveOldestHistory(size_t count = 1) noexcept;

    /**
     * @brief Queries whether a previous edit can be requested now.
     * @return False while editing or if history is empty.
     */
    [[nodiscard]] bool CanUndo() const noexcept;

    /**
     * @brief Queries whether a previously undone edit can be requested now.
     * @return False while editing or if no redo state remains.
     */
    [[nodiscard]] bool CanRedo() const noexcept;

    /**
     * @brief Restores the most recent edit from shared immutable storage.
     * @return False if busy or the history is empty.
     */
    [[nodiscard]] bool Undo();

    /**
     * @brief Reapplies the last undone edit.
     * @return False if busy or no redo step remains.
     */
    [[nodiscard]] bool Redo();

private:

    /**
     * @brief Solves a full heat field and publishes just the requested rows.
     * @param vertices Prevalidated unique vertex IDs, empty for the complete mesh.
     * @return Atomic solve and publication result.
     */
    [[nodiscard]] Result ApplyHeat(std::span<const uint32_t> vertices);

    /**
     * @brief Records the state at the start of one completed operation.
     * @param snapshot Immutable state before any changes.
     */
    void Record(const Snapshot& snapshot);

    /**
     * @brief Selects history, playback reuse and pose continuity requirements.
     */
    enum class Change {
        /**
         * @brief Record an edit and invalidate all playback entries.
         */
        EDIT,

        /**
         * @brief Sample unchanged tracks at a new time without adding history.
         */
        FRAME,

        /**
         * @brief Record only if the solved armature and the skin stay in place.
         */
        MATCH
    };

    /**
     * @brief Validates the posed candidate before swapping the session state.
     * @param candidate Private copy, never reused by the caller after publication.
     * @param change Only timeline samples may reuse the playback cache.
     * @return Failure keeps the current state untouched.
     */
    [[nodiscard]] Result Publish(
        const std::shared_ptr<Detail::State>& candidate,
        Change                                change = Change::EDIT);

    /**
     * @brief Checks for a usable binding outside of a paint transaction.
     * @return Reason for rejecting an edit, or success.
     */
    [[nodiscard]] Result CheckIdle() const noexcept;

    /**
     * @brief Moves between undo and redo stacks after recomputing the target preview.
     * @param from Nonempty source history on success.
     * @param to Destination receiving the previous current state.
     * @return False without changing either history if the operation is unavailable.
     */
    [[nodiscard]] bool Restore(std::vector<Snapshot>& from, std::vector<Snapshot>& to);

    /**
     * @brief Published binding and derived display mesh.
     */
    Snapshot                    current_;
    std::shared_ptr<const Soup> preview_;

    /**
     * @brief Optional frame cache. Excluded from snapshots and history.
     */
    std::unique_ptr<Detail::Playback> playback_;

    /**
     * @brief Retained values before a drag. Empty outside an edit.
     */
    Snapshot                    edit_start_;
    std::shared_ptr<const Soup> edit_preview_;
    bool                        edit_changed_ = false;

    /**
     * @brief COW versions omit the derived preview.
     */
    std::vector<Snapshot> undo_;
    std::vector<Snapshot> redo_;

    /**
     * @brief Private working data during an interactive stroke.
     */
    std::unique_ptr<Detail::Stroke> stroke_;
};

}

#endif
