/**
 * @file pipeline.cc
 * @brief Runs optional local repairs in a fixed order before an unconditional publication check.
 */

#include "pipeline.h"

#include "closure-plan.h"
#include "degeneracy.h"
#include "doctor.h"
#include "envelope.h"
#include "repair.h"
#include "triangle-repair.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
#include <optional>

namespace XOS::TS::SoupDoctor {
namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Records verification cost even when editing is disabled for a stage.
 * @param stage Stage record for this run.
 * @param start Monotonic time before the first check.
 * @param enabled Whether edits were permitted.
 * @param outcome Status of this private candidate.
 */
void Finish(Stage& stage, Clock::time_point start, bool enabled, StageStatus outcome) {
    stage.status_ = enabled ? outcome : StageStatus::DISABLED;
    stage.nanoseconds_ =
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
}

/**
 * @brief Indexes incidence and resolves local defects before interpreting any opening.
 * @param soup Source buffers.
 * @param options Local distance and area thresholds.
 * @param policy Enabled editing stages.
 * @param working Receives the validated candidate, rebuilt if shared ears changed incidence.
 * @param details Receives operation counts and timings.
 * @param guidance Optional boundary instructions, reset on each contour retry.
 * @return First unmet prerequisite, or NONE for closed paired incidence.
 */
RepairError Prepare(
    const Soup&                        soup,
    const Options&                     options,
    const Pipeline&                    policy,
    std::optional<Detail::PolygonMap>& working,
    RepairDetails&                     details,
    Detail::ClosurePlan*               guidance) {
    /*
     * A disabled stage must reject defects even if conversion or a later
     * topology operation would otherwise make them disappear.
     */
    if (!policy.repair_degeneracies_) {
        const auto check = Clock::now();
        Report     scan;
        const bool complete =
            FindDegeneracies(soup, scan.degenerate_edges_, scan.degenerate_faces_, options);
        Finish(details.degeneracies_, check, false, StageStatus::DISABLED);
        if (!complete || scan.HasDegeneracies()) {
            return complete ? RepairError::DEGENERATE : RepairError::INVALID_INPUT;
        }
    }

    const bool         triangular = policy.strategy_ == RepairStrategy::TRIANGLES;
    Detail::PolygonMap ancestry;
    Detail::Ring       owners;
    Soup               triangles;
    if (triangular) {
        const auto conversion = Clock::now();
        if (!Detail::Triangulate(soup, triangles, owners, ancestry, details)) {
            Finish(details.triangulation_, conversion, true, StageStatus::FAILED);
            return RepairError::INCOMPLETE;
        }
        Finish(
            details.triangulation_,
            conversion,
            true,
            details.triangulated_faces_ ? StageStatus::APPLIED : StageStatus::UNCHANGED);
    } else {
        details.triangulation_.status_ = StageStatus::DISABLED;
    }

    const auto start = Clock::now();
    Report     input;
    bool       built = triangular ? working->Build(triangles, input, options)
                                  : working->Build(soup, input, options, details.supported_slivers_);
    if (triangular && policy.repair_self_intersections_ && input.details_.split_vertices_ &&
        !input.duplicate_faces_.empty() && details.triangulated_faces_) {
        const auto adjusted = Detail::RepairSharedEars(soup, options, ancestry, triangles);
        if (adjusted) {
            details.flipped_diagonals_ += adjusted;
            input = {};
            built = working.emplace().Build(triangles, input, options);
        }
    }
    auto& map = *working;
    if (triangular && built) {
        /*
         * Restore original chart and face provenance after fan repair. Temporary
         * triangle numbering must never escape into the caller's face selections.
         */
        for (auto& polygon : map.polygons_) {
            polygon.owner_ = owners[map.source_faces_[polygon.owner_]];
        }
        map.source_faces_ = std::move(ancestry.source_faces_);
        map.corners_      = std::move(ancestry.corners_);
        map.offsets_      = std::move(ancestry.offsets_);
        map.uv_starts_    = std::move(ancestry.uv_starts_);
    }

    details.flipped_faces_  = input.details_.flipped_faces_;
    details.split_vertices_ = input.details_.split_vertices_;
    const auto skipped     = triangular && built ? soup.FacesCount() - map.source_faces_.size() : 0;
    details.removed_faces_ = input.details_.removed_faces_ + skipped;
    const auto removed     = details.removed_faces_;

    const bool oriented =
        built && (!triangular || !details.flipped_faces_ || Detail::RestoreDiagonals(soup, map));
    /*
     * Local cleanup runs on the oriented working rings, before an opening
     * can be mistaken for a hole. Keep incidence and cleanup times disjoint.
     */
    Finish(details.manifold_, start, policy.repair_manifold_, StageStatus::UNCHANGED);
    const auto cleanup = Clock::now();
    const auto flips   = details.flipped_diagonals_;
    const bool normalized =
        oriented && (!policy.repair_degeneracies_ || Detail::Normalize(map, options, details));
    if (oriented && policy.repair_degeneracies_) {
        const bool edited = input.HasDegeneracies() || details.collapsed_edges_ ||
                            details.removed_faces_ != removed || skipped ||
                            !details.supported_slivers_.empty() ||
                            details.flipped_diagonals_ != flips;
        const auto outcome = edited ? StageStatus::APPLIED : StageStatus::UNCHANGED;
        Finish(details.degeneracies_, cleanup, true, normalized ? outcome : StageStatus::FAILED);
    }
    if (normalized && triangular && policy.keep_largest_component_ && policy.repair_manifold_) {
        Detail::KeepLargest(map, details);
    }
    const bool changed = !map.paired_charts_.empty() || details.discarded_components_ ||
                         details.split_vertices_ || details.removed_faces_ ||
                         details.flipped_faces_ || details.collapsed_edges_ ||
                         !input.isolated_vertices_.empty() || !input.degenerate_faces_.empty() ||
                         !input.non_manifold_edges_.empty();

    if (!normalized || (changed && !policy.repair_manifold_)) {
        if (policy.repair_manifold_) {
            details.manifold_.status_ = StageStatus::FAILED;
        }
        return input.valid_ ? RepairError::TOPOLOGY : RepairError::INVALID_INPUT;
    }
    if (changed) {
        details.manifold_.status_ = StageStatus::APPLIED;
    }

    /*
     * A closed paired incidence index survives orientation changes and vertex-only
     * fan separation. Rebuild it only if a side may have appeared or disappeared.
     */
    const auto boundaryStart = Clock::now();
    const bool needsBoundary = !input.open_edges_.empty() || !input.non_manifold_edges_.empty() ||
                               details.collapsed_edges_ || removed != details.removed_faces_;
    const bool sealed =
        needsBoundary ? Detail::Seal(map, options, policy.repair_watertight_, details, guidance)
                      : !guidance;
    /*
     * Component selection must not change the diagonals of a warped lid.
     * Use the ordinary checked polygon split for every initial closure.
     * The advancing front is reserved for excised triangle patches.
     */
    const bool filled =
        sealed && (!triangular || (details.cap_sizes_.empty() && !details.conformed_edges_) ||
                   Detail::SplitFragments(map));
    if (!filled) {
        Finish(details.watertight_, boundaryStart, policy.repair_watertight_, StageStatus::FAILED);
        return RepairError::BOUNDARY;
    }
    Finish(
        details.watertight_,
        boundaryStart,
        policy.repair_watertight_,
        details.boundary_edges_ ? StageStatus::APPLIED : StageStatus::UNCHANGED);
    return RepairError::NONE;
}

/**
 * @brief Clears contacts before classifying nested shells, retaining the last verified index.
 * @param map Closed polygon candidate.
 * @param options Constraints on local clearance moves.
 * @param policy Contact edits and selected representation.
 * @param geometry Receives a complete index of the final positions.
 * @param details Contact count and accepted displacement statistics.
 * @return NONE only for a fully classified surface without contacts.
 */
RepairError Resolve(
    Detail::PolygonMap& map,
    const Options&      options,
    const Pipeline&     policy,
    Detail::Geometry&   geometry,
    RepairDetails&      details) {
    Report scan;
    if (!geometry.Build(map, scan, Detail::ContactQuery::PAIRS)) {
        return RepairError::INCOMPLETE;
    }
    details.contact_pairs_ = geometry.pairs_.size();
    if (geometry.pairs_.empty()) {
        return scan.degenerate_faces_.empty() && scan.degenerate_edges_.empty()
                   ? RepairError::NONE
                   : RepairError::VALIDATION;
    }
    if (!policy.repair_self_intersections_) {
        return RepairError::INTERSECTION;
    }
    const bool triangular = policy.strategy_ == RepairStrategy::TRIANGLES;
    /*
     * A different shell may still cross this one after every local fold is clear.
     * Reindex the batch once and leave those cuts for exterior reconstruction.
     */
    const auto largeFold = [&](const Edge& pair) {
        const auto left  = geometry.triangles_[pair[0]].owner_;
        const auto right = geometry.triangles_[pair[1]].owner_;
        return geometry.shells_[left] == geometry.shells_[right] &&
               (map.polygons_[left].ring_.size() > 24 || map.polygons_[right].ring_.size() > 24);
    };
    if (!triangular && (geometry.pairs_.size() > 6 || geometry.volumes_.size() > 1 ||
                        std::ranges::any_of(geometry.pairs_, largeFold))) {
        const auto splits = Detail::UnfoldRegions(map, geometry, options);
        if (splits) {
            details.flipped_diagonals_ += splits;
            geometry = {};
            Report updated;
            if (!geometry.Build(map, updated, Detail::ContactQuery::PAIRS) ||
                !updated.degenerate_faces_.empty() || !updated.degenerate_edges_.empty()) {
                return RepairError::VALIDATION;
            }
            if (geometry.pairs_.empty()) {
                return RepairError::NONE;
            }
        }
    }
    if (!policy.keep_largest_component_ &&
        Detail::Separate(map, geometry, options, triangular, details) && geometry.pairs_.empty()) {
        return RepairError::NONE;
    }

    /*
     * An excision through two independent shells loses both intersection contours.
     * Retain their external triangles unless explicit single-component repair was requested.
     */
    if (triangular) {
        const bool hasFold = std::ranges::any_of(geometry.pairs_, [&](const Edge& pair) {
            const auto& a = geometry.triangles_[pair[0]];
            const auto& b = geometry.triangles_[pair[1]];
            return geometry.shells_[a.owner_] == geometry.shells_[b.owner_] &&
                   std::ranges::any_of(a.vertices_, [&](uint32_t i) {
                       return std::ranges::any_of(b.vertices_, [&](uint32_t j) {
                           return map.points_[i] == map.points_[j];
                       });
                   });
        });
        if (policy.keep_largest_component_ || hasFold) {
            if (!Detail::RepairPatches(map, options, policy, geometry, details)) {
                return RepairError::INTERSECTION;
            }
            if (geometry.pairs_.empty()) {
                return RepairError::NONE;
            }
        }
    }

    const auto original = map.points_.size();
    if (!Detail::Exterior(map, geometry, options, details) ||
        !Detail::CollapseCuts(map, original, details)) {
        return details.ambiguous_shells_.empty() ? RepairError::INTERSECTION
                                                 : RepairError::AMBIGUOUS_MATERIAL;
    }
    Detail::RejoinCuts(map, original);
    if (triangular && !Detail::SplitFragments(map)) {
        return RepairError::INTERSECTION;
    }

    /*
     * Cutting can change connectivity, in contrast to a successful local clearance
     * which already returned its checked index. Rebuild only for the former.
     */
    details.reconstructed_exterior_ = true;
    geometry                        = {};
    Report exterior;
    if (!geometry.Build(map, exterior, Detail::ContactQuery::FIRST) ||
        !exterior.intersections_.empty()) {
        return RepairError::INTERSECTION;
    }
    return RepairError::NONE;
}

/**
 * @brief Checks the changed original polygons and the optional continuous surface budget.
 * @param source Original unmodified soup.
 * @param target Private packed candidate.
 * @param changes Original face selections changed by this candidate.
 * @param options User preservation requirements.
 * @return True if every requested constraint holds.
 */
bool Preserves(
    const Soup&    source,
    const Soup&    target,
    const Report&  changes,
    const Options& options) {
    if (changes.changed_faces_.size() > options.max_changed_faces_) {
        return false;
    }
    for (auto faceIndex : options.protected_faces_) {
        if (std::binary_search(
                changes.changed_faces_.begin(), changes.changed_faces_.end(), faceIndex)) {
            return false;
        }
    }
    return !std::isfinite(options.max_deviation_) ||
           Detail::WithinEnvelope(source, target, options.max_deviation_);
}

/**
 * @brief Checks the measured topology on the exact closed buffers being published.
 * @param soup Validated, compact or padded mesh.
 * @param options Optional constraints from the known design.
 * @param details Receives the Euler characteristic even on a rejected candidate.
 * @param result Receives the preservation diagnostic.
 * @return True when both optional constraints hold.
 */
bool CheckTopology(
    const Soup&    soup,
    const Options& options,
    RepairDetails& details,
    Report&        result) {
    /*
     * Count actual corners to exclude padding slots. Every edge was already
     * checked for exactly two opposite uses by the manifold audit.
     */
    const auto sizes   = soup.FacesVerticesCount().View();
    const auto corners = std::accumulate(sizes.begin(), sizes.end(), int64_t{0});
    details.euler_     = int64_t(soup.VerticesCount()) + int64_t(sizes.size()) - corners / 2;
    if ((options.expected_euler_ && details.euler_ != *options.expected_euler_) ||
        (options.expected_shells_ && details.shells_ != *options.expected_shells_)) {
        result.preservation_failed_ = true;
        return false;
    }
    return true;
}

/**
 * @brief Applies nesting parity and checks the actual packed output before publication.
 * @param soup Original data for all fidelity checks.
 * @param output Receives only a changed, fully validated mesh.
 * @param source Corner-ordered input supplying attributes for this attempt.
 * @param options Preservation limits for this candidate.
 * @param policy Enabled operations.
 * @param map Candidate storage released after packing the independent buffers.
 * @param geometry Contact-free index released after classifying nested shells.
 * @param details Accumulated measurements.
 * @param result Receives diagnostics in the published numbering.
 * @param guidance Optional exact coverage check for selected closures.
 * @return NONE only for a verified retained model.
 */
RepairError Publish(
    const Soup&                        soup,
    Soup&                              output,
    const Soup&                        source,
    const Options&                     options,
    const Pipeline&                    policy,
    std::optional<Detail::PolygonMap>& map,
    Detail::Geometry&                  geometry,
    RepairDetails&                     details,
    Report&                            result,
    const Detail::ClosurePlan*         guidance) {
    details.inferred_surface_ = !details.cap_sizes_.empty() || details.excised_triangles_;
    Report orientation;
    if (guidance && !guidance->Matches(*map, geometry)) {
        result.preservation_failed_ = true;
        return RepairError::PRESERVATION;
    }
    geometry.Orientation(orientation);
    details.shells_   = geometry.bounds_.size();
    const bool solids = Detail::CheckSamples(
        geometry, *map, options.solid_samples_, true, details.failed_solid_samples_);
    const bool voids = Detail::CheckSamples(
        geometry, *map, options.void_samples_, false, details.failed_void_samples_);
    if (!solids || !voids) {
        result.preservation_failed_ = true;
        return RepairError::PRESERVATION;
    }

    /*
     * The orientation report owns the remaining indices. Drop the borrowed
     * positions and BVH before the independent publication check builds its own.
     */
    geometry = Detail::Geometry{};
    if (!orientation.zero_volume_shells_.empty()) {
        return RepairError::VALIDATION;
    }
    if (!orientation.reversed_faces_.empty()) {
        if (!policy.repair_manifold_) {
            return RepairError::TOPOLOGY;
        }
        details.manifold_.status_ = StageStatus::APPLIED;
        details.flipped_faces_ += orientation.reversed_faces_.size();
        for (auto face : orientation.reversed_faces_) {
            auto& ring = map->polygons_[face].ring_;
            std::reverse(ring.begin() + 1, ring.end());
        }
    }

    /*
     * Clean buffers are already indexed at publication precision. Validate the original
     * vertex fans and exact coincidences without allocating a second polygon stream.
     */
    if (details.restored_contours_.empty() && !details.triangulated_faces_ &&
        details.manifold_.status_ != StageStatus::APPLIED && !details.boundary_edges_ &&
        !details.contact_pairs_ && soup.Check() && IsWatertight(soup)) {
        Detail::Coincidences(soup, result);
        if (!result.coincident_vertices_.empty()) {
            return RepairError::VALIDATION;
        }
        result.valid_          = true;
        result.manifold_       = true;
        result.watertight_     = true;
        result.complete_       = true;
        result.retained_faces_ = soup.FacesCount();
        return CheckTopology(soup, options, details, result) ? RepairError::NONE
                                                             : RepairError::PRESERVATION;
    }

    if (!Detail::PreservesFeatures(soup, *map, options, details, guidance)) {
        result.preservation_failed_ = true;
        return RepairError::PRESERVATION;
    }

    Soup   target;
    Report changes;
    if (!map->Pack(source, target, changes)) {
        return RepairError::VALIDATION;
    }

    /*
     * Release polygon headers before their arena. No buffers in the target
     * borrow a candidate corner, attribute or position.
     */
    map.reset();
    if (!details.restored_contours_.empty()) {
        auto& changed = changes.changed_faces_;
        changed.insert(
            changed.end(), details.restored_contours_.begin(), details.restored_contours_.end());
        std::ranges::sort(changed);
        changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
        changes.retained_faces_             = soup.FacesCount() - changed.size();
        details.self_intersections_.status_ = StageStatus::APPLIED;
    }
    result = Inspect(target, options);
    if (!result.IsClean()) {
        details.rejected_faces_ = std::move(changes.changed_faces_);
        return RepairError::VALIDATION;
    }
    if (!CheckTopology(target, options, details, result) ||
        !Preserves(soup, target, changes, options)) {
        details.rejected_faces_     = std::move(changes.changed_faces_);
        result.preservation_failed_ = true;
        return RepairError::PRESERVATION;
    }

    result.changed_faces_   = std::move(changes.changed_faces_);
    result.retained_faces_  = changes.retained_faces_;
    output                  = std::move(target);
    details.inferred_faces_ = std::move(changes.details_.inferred_faces_);
    details.committed_      = true;
    details.output_faces_   = output.FacesCount();
    return RepairError::NONE;
}

}

/**
 * @brief Executes incidence correction, closure, contact repair and mandatory validation.
 * @param soup Original buffers, preserved after any failed attempt.
 * @param options Local editing and fidelity limits.
 * @param remaining Optional diagnostics for the retained model, including attempted stages.
 * @return True only for a clean result.
 * @throws std::invalid_argument For incompatible distance limits.
 */
bool Pipeline::Run(Soup& soup, const Options& options, Report* remaining) const {
    return Detail::RunPipeline(*this, soup, soup, options, remaining, nullptr);
}

/**
 * @brief Runs the regular transactional pipeline with optional session choices.
 * @param policy Enabled operations.
 * @param soup Read-only input for all attempts.
 * @param output Publication destination, allowed to alias the input. Unchanged on a no-op.
 * @param options Fidelity constraints for this attempt.
 * @param remaining Optional destination for diagnostics.
 * @param guidance Explicit boundary choices, null for ordinary automatic repair.
 * @return True when the retained geometry passes all checks.
 * @throws std::invalid_argument For invalid tolerances.
 */
bool Detail::RunPipeline(
    const Pipeline& policy,
    const Soup&     soup,
    Soup&           output,
    const Options&  options,
    Report*         remaining,
    ClosurePlan*    guidance) {
    Detail::Validate(options);
    RepairDetails details;
    details.input_faces_  = soup.FacesCount();
    details.output_faces_ = soup.FacesCount();

    Report      result;
    RepairError error       = RepairError::INVALID_INPUT;
    const auto  invalidFace = [&](uint32_t face) { return face >= soup.FacesCount(); };
    if (std::ranges::any_of(options.solid_faces_, invalidFace) ||
        std::ranges::any_of(options.cavity_faces_, invalidFace) ||
        (policy.strategy_ == RepairStrategy::POLYGONS && policy.keep_largest_component_) ||
        (policy.strategy_ != RepairStrategy::POLYGONS &&
         policy.strategy_ != RepairStrategy::TRIANGLES)) {
        error = RepairError::INVALID_INPUT;
    } else if (std::ranges::any_of(options.protected_faces_, [&](auto face) {
                   return face >= soup.FacesCount();
               })) {
        result.preservation_failed_ = true;
    } else {
        Soup restored;
        for (int attempt = 0; attempt < 2; ++attempt) {
            const auto&                       source = restored.FacesCount() ? restored : soup;
            std::optional<Detail::PolygonMap> map{std::in_place};
            Detail::Geometry                  geometry;
            error = Prepare(source, options, policy, map, details, guidance);
            if (error == RepairError::NONE) {
                const auto start = Clock::now();
                error            = Resolve(*map, options, policy, geometry, details);
                const auto outcome =
                    details.contact_pairs_ ? StageStatus::APPLIED : StageStatus::UNCHANGED;
                Finish(
                    details.self_intersections_,
                    start,
                    policy.repair_self_intersections_,
                    error == RepairError::NONE ? outcome : StageStatus::FAILED);
            }
            if (error == RepairError::NONE) {
                const auto start = Clock::now();
                error            = Publish(
                    soup,
                    output,
                    source,
                    options,
                    policy,
                    map,
                    geometry,
                    details,
                    result,
                    guidance);
                const auto outcome =
                    details.committed_ ? StageStatus::APPLIED : StageStatus::UNCHANGED;
                Finish(
                    details.validation_,
                    start,
                    true,
                    error == RepairError::NONE ? outcome : StageStatus::FAILED);
            }
            if (attempt || error == RepairError::NONE || error == RepairError::DEGENERATE ||
                error == RepairError::PRESERVATION || error == RepairError::AMBIGUOUS_MATERIAL ||
                !policy.repair_manifold_ ||
                (error == RepairError::INVALID_INPUT && !policy.repair_degeneracies_)) {
                break;
            }

            /*
             * Release the failed candidate before indexing the unmodified
             * source. A single retry may combine independent repairs. Both
             * still use the caller's original numbering and fidelity limits.
             */
            geometry = {};
            map.reset();
            RepairDetails retry;
            if (error != RepairError::INVALID_INPUT && policy.repair_self_intersections_) {
                static_cast<void>(
                    Detail::RestoreContours(soup, restored, retry.restored_contours_));
            }
            if (policy.repair_degeneracies_) {
                PolygonMap sourceMap;
                Report     scan;
                const bool built = sourceMap.Build(soup, scan, options);
                if (!MeasureDegeneracies(
                        soup,
                        built ? &sourceMap : nullptr,
                        options,
                        scan,
                        &retry.supported_slivers_)) {
                    break;
                }
                const auto snapped = SnapSamples(soup, scan, options, restored);
                if (policy.strategy_ == RepairStrategy::POLYGONS) {
                    retry.collapsed_edges_ = snapped;
                }
            }
            if (retry.supported_slivers_.empty() && !restored.FacesCount()) {
                break;
            }
            retry.input_faces_ = retry.output_faces_ = soup.FacesCount();
            details                                  = std::move(retry);
            result                                   = {};
        }
    }

    if (remaining) {
        if (error != RepairError::NONE) {
            const bool preservation     = result.preservation_failed_;
            result                      = Inspect(soup, options);
            result.preservation_failed_ = preservation;
            result.repair_error_        = error;
        }
        result.details_ = std::move(details);
        *remaining      = std::move(result);
    }
    return error == RepairError::NONE;
}

}
