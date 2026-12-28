/**
 * @file state.h
 * @brief Shares immutable geometry and paged weights across rig versions.
 */

#ifndef TS_RIG_STATE_H
#define TS_RIG_STATE_H

#include "pose/corrective.h"
#include "pose/ik-binding.h"
#include "session.h"
#include "base/mem/cow-segments-container.h"

#include <map>
#include <optional>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Sparse editable rows detach in small groups rather than copying a full mesh.
 */
inline constexpr size_t kRowsPerPage = 64;
using Rows                           = Base::Storage::CowSegmentsContainer<Weights, kRowsPerPage>;

/**
 * @brief One validated binding plus the channels from which to evaluate a frame.
 */
struct State {
    /**
     * @brief Immutable geometry and parent-first rest definitions.
     */
    std::shared_ptr<const Soup> rest_;
    // Rest templates for independent solids, empty for an ordinary single mesh.
    std::vector<std::shared_ptr<const Soup>> objects_;
    std::vector<Bone>                        bones_;
    std::vector<glm::dmat4>                  frames_;

    /**
     * @brief Tip-indexed constraints and derived frames, separate from authored pose keys.
     */
    std::map<BoneId, IKBinding>                       constraints_;
    std::map<BoneId, Follow>                          follows_;
    std::shared_ptr<const std::vector<BoneTransform>> evaluated_;

    /**
     * @brief Logical vertex influences and per-bone paint locks.
     */
    Rows              rows_;
    std::vector<bool> locked_;

    /**
     * @brief Policy for mixing multiple bone influences.
     */
    Skinning skinning_ = Skinning::LINEAR;

    /**
     * @brief Current local channels and their keyed samples.
     */
    std::vector<Pose>                         pose_;
    std::vector<std::shared_ptr<const Track>> keys_;
    double                                    frame_ = 0;

    /**
     * @brief Optional shape per driver, indexed by stable bone ID.
     */
    std::vector<Corrective> shapes_;
};

/**
 * @brief Validates closed geometry, orientation, attribute layout and contact.
 * @param mesh Read-only candidate at its stored precision.
 * @return True for publishable geometry.
 */
[[nodiscard]] bool Safe(const Soup& mesh);

/**
 * @brief Rechecks all dynamic data on a position-only duplicate of a validated rest mesh.
 * @param mesh Untouched output of Evaluate, with the original closed topology and UVs.
 * @return True only after a complete solid inspection and normal check.
 */
[[nodiscard]] bool SafePreview(const Soup& mesh);

/**
 * @brief Updates normals after a position edit.
 * @param mesh Owned candidate with complete topology.
 */
void RefreshNormals(Soup& mesh);

/**
 * @brief Reads one contribution from a sorted sparse row.
 * @param row Current influences.
 * @param bone Queried group.
 * @return Zero for absent membership.
 */
[[nodiscard]] double Weight(const Weights& row, BoneId bone);

/**
 * @brief Tests exact membership and stored weight values, including explicit zeros.
 * @param a First ordered row.
 * @param b Second ordered row.
 * @return True if both sparse lists agree.
 */
[[nodiscard]] bool SameWeights(std::span<const Influence> a, std::span<const Influence> b);

/**
 * @brief Checks and normalizes the manual input of a single vertex.
 * @param row Mutable row, sorted on success.
 * @param count Number of valid bones.
 * @return False for invalid contributions or no support.
 */
[[nodiscard]] bool Normalize(Weights& row, size_t count);

/**
 * @brief Interpolates all binding channels, including dormant corrective shapes.
 * @param original State containing the source rows.
 * @param map Complete interpolation stencils.
 * @param count Destination row count, including intermediate face points.
 * @param next Private destination copied from the source state.
 * @return Failure if a source row or its support is missing.
 */
[[nodiscard]] Result
Transfer(const State& original, const VertexMap& map, size_t count, State& next);

/**
 * @brief Computes a checked, source-aware heat solution for the rest mesh.
 * @param state Rest surface, skeleton and group locks.
 * @param output Empty private rows in selection order.
 * @param selection Validated vertex IDs, or empty for all logical vertices.
 * @return Failure if a requested vertex has no reliable contribution.
 */
[[nodiscard]] Result
AutoBind(const State& state, Rows& output, std::span<const uint32_t> selection = {});

/**
 * @brief Computes the rest coordinate frame of every bone.
 * @param state Armature under construction.
 * @return False for invalid segments or parent order.
 */
[[nodiscard]] bool BuildFrames(State& state);

/**
 * @brief Samples the persistent target at a given time, ignoring manual previews.
 * @param binding Default control and animation keys.
 * @param time Requested frame time.
 * @return Interpolated target or the default if no keys exist.
 */
[[nodiscard]] IKTarget TargetAt(const IKBinding& binding, double time);

/**
 * @brief Computes the entire skeleton from authored channels and nonoverlapping chains.
 * @param state Bone definitions and target tracks.
 * @param poses Current local FK channels, one per bone.
 * @param frame Time for sampling IK tracks, or no value to use the editor controls.
 * @param output Private output workspace.
 * @return Largest endpoint residual, or a failure with no published changes.
 */
[[nodiscard]] Result SolvePose(
    const State&                state,
    std::span<const Pose>       poses,
    std::optional<double>       frame,
    std::vector<BoneTransform>& output);

/**
 * @brief Rebuilds the skeleton for an unpublished state.
 * @param state Candidate with validated FK channels.
 * @return Solver diagnostic.
 */
[[nodiscard]] Result UpdatePose(State& state);

/**
 * @brief Tests local channels before applying or keying them.
 * @param pose Local transform.
 * @return True for finite channels with positive scale.
 */
[[nodiscard]] bool ValidPose(const Pose& pose);

/**
 * @brief Samples a track without relying on the previously evaluated time.
 * @param keys Ordered local transforms.
 * @param frame Time in frames.
 * @return Interpolated pose or identity for an empty track.
 */
[[nodiscard]] Pose Sample(const std::map<double, Pose>& keys, double frame);

/**
 * @brief Evaluates a state with optional exclusion of one corrective during refitting.
 * @param state Read-only rest geometry and channels.
 * @param exclude Omitted driver or kNoBone to include all shapes.
 * @param basis Optional output for the excluded driver's posed linear transform.
 * @return Unvalidated candidate, rest at identity, or null on a failed decomposition.
 */
[[nodiscard]] std::shared_ptr<const Soup>
Evaluate(const State& state, BoneId exclude = kNoBone, glm::dmat3* basis = nullptr);

}

#endif
