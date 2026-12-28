/**
 * @file sculpter.cc
 * @brief Executes sculpting strokes on isolated COW versions and publishes validated results.
 */

#include "sculpter.h"
#include "sculpter/adapter/bridge.h"

#include "brushes/operations.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::TS::Sculpter {

namespace {

/**
 * @brief Checks the pressure and all supplied components before any state transition.
 * @param sample Local input from the interaction layer.
 * @return True for a finite sample with positive pressure in the supported range.
 */
bool ValidSample(const Sample& sample) noexcept {
    return sample.radius_scale_ > 0.0 && sample.radius_scale_ <= 1.0 && sample.pressure_ > 0.0 &&
           sample.pressure_ <= 1.0 && Detail::IsFinite(sample.center_) &&
           Detail::IsFinite(sample.normal_) && Detail::IsFinite(sample.drag_) &&
           Detail::IsFinite(sample.view_) && Detail::IsFinite(sample.right_) &&
           std::isfinite(sample.angle_);
}

}

/**
 * @brief Captures a validated baseline without touching the caller's attributes.
 * @param mesh Shared editable mesh.
 * @param historyLimit Maximum number of automatic undo steps.
 * @throws std::invalid_argument If the input cannot be used for surface sculpting.
 */
Session::Session(std::shared_ptr<Surface::Mesh> mesh, size_t historyLimit)
    : mesh_(std::move(mesh)), limit_(historyLimit) {
    if (!mesh_ || !mesh_->FacesCount() || !mesh_->IsManifoldSurface()) {
        throw std::invalid_argument("Sculpting requires a nonempty manifold surface");
    }
    current_ = origin_ = mesh_->MakeSnapshot();
    footprint_.changed_bits_.resize((mesh_->VerticesSize() + 63) / 64);

    /*
     * Prepare the index while opening the session so the first pointer event, and an
     * explicit snapshot taken before that event, both have a warm query path.
     */
    published_tree_ = std::make_shared<Detail::VertexTree>(Detail::ImportMesh(*current_));
}

/**
 * @brief Rejects external topology, attribute and position changes including unrelated undo.
 * @return True while every column still belongs to the published version.
 */
bool Session::IsCurrent() const noexcept {
    return native_ || mesh_->SharesStateWith(*current_);
}

/**
 * @brief Runs one complete stroke without leaving an active tool on failure.
 * @param brush Brush settings.
 * @param sample Model-space hit.
 * @return True after committing the edit.
 * @throws std::exception Propagates allocation and worker errors after cancelling the stroke.
 */
bool Session::Apply(const Brush& brush, const Sample& sample) {
    if (!BeginStroke(brush)) {
        return false;
    }
    try {
        if (Dab(sample) || !short_edges_.empty()) {
            return EndStroke();
        }
        CancelStroke();
        return false;
    } catch (...) {
        CancelStroke();
        throw;
    }
}

/**
 * @brief Keeps stamp positions independent of the input device event rate.
 * @param brush Frozen tool parameters.
 * @param samples Raw pointer samples including the first hit.
 * @param spacing Maximum distance between stamps measured in radii.
 * @return True after a checked, atomic stroke commit.
 */
bool Session::ApplyStroke(const Brush& brush, std::span<const Sample> samples, double spacing) {
    if (samples.empty() || !(spacing > 0 && spacing <= 1)) {
        return false;
    }
    double length = 0;
    for (size_t i = 0; i < samples.size(); ++i) {
        if (!ValidSample(samples[i])) {
            return false;
        }
        if (i) {
            length += glm::distance(samples[i - 1].center_, samples[i].center_);
        }
    }
    const double intervals = std::ceil(length / (spacing * brush.radius_));
    if (!(intervals >= 0 && intervals <= 1000000) || !BeginStroke(brush)) {
        return false;
    }

    try {
        if (IsAnchored(brush.tool_) || length == 0) {
            auto hit = samples.back();
            if (hit.drag_ == glm::dvec3(0.)) {
                hit.drag_ = hit.center_ - samples.front().center_;
            }
            hit.center_ = samples.front().center_;
            hit.normal_ = samples.front().normal_;
            (void)Dab(hit);
        } else if (brush.tool_ == Tool::DENSITY) {
            for (const auto& hit : samples) {
                (void)Dab(hit);
            }
        } else {
            (void)Dab(samples.front());
            auto       previous = samples.front().center_;
            const auto deposit  = [&](Sample hit) {
                if (hit.drag_ == glm::dvec3(0.)) {
                    hit.drag_ = hit.center_ - previous;
                }
                previous = hit.center_;
                (void)Dab(hit);
            };
            size_t index = 1;
            double start = 0;
            for (size_t i = 1; i < samples.size(); ++i) {
                const auto&  a       = samples[i - 1];
                const auto&  b       = samples[i];
                const double segment = glm::distance(a.center_, b.center_);
                const double finish  = start + segment;
                while (segment > 0 && index < size_t(intervals)) {
                    const double distance = length * (double(index) / intervals);
                    if (distance > finish) {
                        break;
                    }
                    const double t = (distance - start) / segment;
                    Sample       hit;
                    hit.center_       = glm::mix(a.center_, b.center_, t);
                    hit.normal_       = glm::mix(a.normal_, b.normal_, t);
                    hit.drag_         = glm::mix(a.drag_, b.drag_, t);
                    hit.pressure_     = std::lerp(a.pressure_, b.pressure_, t);
                    hit.radius_scale_ = std::lerp(a.radius_scale_, b.radius_scale_, t);
                    hit.view_         = glm::mix(a.view_, b.view_, t);
                    hit.right_        = glm::mix(a.right_, b.right_, t);
                    hit.angle_        = std::lerp(a.angle_, b.angle_, t);
                    deposit(hit);
                    ++index;
                }
                start = finish;
            }
            deposit(samples.back());
        }

        /*
         * Each accepted dab has already checked its local patch. Publication has
         * identical semantics for a resampled stroke and for interactive input.
         */
        return EndStroke();
    } catch (...) {
        CancelStroke();
        throw;
    }
}

/**
 * @brief Freezes the brush only after validating its parameters and the session version.
 * @param brush Stroke settings in mesh-local units.
 * @return False for invalid settings, concurrent editing or an active stroke.
 */
bool Session::BeginStroke(const Brush& brush) {
    if (brush_ || !IsCurrent() || static_cast<size_t>(brush.tool_) >= Presets().size() ||
        !(brush.radius_ > 0.0) || !std::isfinite(brush.radius_ * brush.radius_) ||
        !(std::abs(brush.strength_) <= 1.0) || brush.strength_ == 0.0 ||
        !Detail::IsFinite(brush.origin_) || !Detail::IsFinite(glm::dvec3(brush.color_)) ||
        !(brush.falloff_ > 0.0) || !std::isfinite(brush.falloff_) || brush.detail_ < 0.0 ||
        !std::isfinite(brush.detail_) || brush.face_set_ < 1) {
        return false;
    }
    if (native_) {
        if (brush.dynamic_topology_ || !SupportsGeometry(brush.tool_)) {
            return false;
        }
        rest_  = initial_->positions_;
        start_ = native_;
    } else {
        auto start = std::make_shared<Detail::SculptMesh>(
            Detail::ImportMesh(*current_, published_tree_->Topology()));
        rest_  = origin_->VertexPages<Surface::Point>("v:point");
        start_ = std::move(start);
    }
    brush_ = brush;
    if (brush.invert_) {
        brush_->strength_ = -brush.strength_;
    }
    footprint_.blocks_.ready_ = false;
    footprint_.draw_.clear();
    footprint_.previous_draw_.clear();
    footprint_.mask_mode_    = mask_mode_;
    footprint_.tilt_         = 0.0;
    footprint_.scrape_angle_ = 0.;
    footprint_.pressures_.fill(0.);
    footprint_.pressure_index_ = 0;
    footprint_.stabilized_     = 0.;
    preview_                   = current_;
    tree_                      = published_tree_;
    return true;
}

/**
 * @brief Evaluates a private candidate and retains only accepted samples.
 * @param sample Current pressure, pointer displacement and rotation.
 * @param stop Cancel the entire stroke before exposing any partially computed result.
 * @return True if the visible preview changed.
 */
bool Session::Dab(const Sample& sample, const std::stop_token& stop) {
    /*
     * No worker owns session state after TryDab returns. Discard the draft here,
     * even for clients that feed individual samples without ApplyRayStroke.
     */
    const bool changed = !stop.stop_requested() && TryDab(sample, stop);
    if (stop.stop_requested()) {
        if (brush_) {
            CancelStroke();
        }
        return false;
    }
    return changed;
}

/**
 * @brief Compute a private sample with cancellation barriers between geometry phases.
 * @param sample Local brush position, pressure and accumulated motion.
 * @param stop Shared cancellation state borrowed for this synchronous operation.
 * @return True if the candidate passed validation and replaced the private preview.
 */
bool Session::TryDab(const Sample& sample, const std::stop_token& stop) {
    if (!brush_ || !IsCurrent() || !ValidSample(sample)) {
        return false;
    }
    const auto tool = brush_->tool_;
    if (RequiresMotion(tool) && glm::length(sample.drag_) < 1.e-9 * brush_->radius_) {
        return false;
    }
    const bool anchored = IsAnchored(tool);
    Version    source   = anchored ? current_ : preview_;
    auto       hit      = sample;
    if (anchored && anchor_) {
        hit.center_ = anchor_->center_;
        hit.normal_ = anchor_->normal_;
    }

    /*
     * Keep the start index for anchored grabs and the last accepted preview
     * index for incremental tools. Failed samples leave both indexes untouched.
     */
    auto       index  = anchored ? published_tree_ : tree_;
    const bool refine = tool == Tool::DENSITY || brush_->dynamic_topology_;
    auto       stamp  = *brush_;
    stamp.radius_ *= hit.radius_scale_;
    if (tool == Tool::CLAY_THUMB) {
        auto& ring = footprint_.pressures_;
        auto& slot = footprint_.pressure_index_;
        footprint_.stabilized_ += (hit.pressure_ - ring[slot]) / ring.size();
        ring[slot]       = hit.pressure_;
        slot             = (slot + 1) % ring.size();
        footprint_.tilt_ = std::min(1.0471975511965976, footprint_.tilt_ + 0.0139626340159546);
    }
    const bool original =
        !refine &&
        (tool == Tool::RELAX_PINCH || tool == Tool::RELAX_SLIDE || tool == Tool::DRAW_SHARP ||
         tool == Tool::LAYER || tool == Tool::DRAW || tool == Tool::BLOB || tool == Tool::CREASE ||
         tool == Tool::SCRAPE_MULTIPLANE || tool == Tool::CREASE_SHARP);
    const bool         direct = native_ || (!refine && !Detail::IsAttribute(tool));
    const auto&        start  = *start_;
    Detail::SculptMesh imported;
    if (!direct) {
        imported = Detail::ImportMesh(*source, index->Topology());
    }
    const auto& frame = direct ? (anchored || !draft_ ? start : *draft_) : imported;
    if (!footprint_.Prepare(
            frame,
            original ? *published_tree_ : *index,
            stamp,
            hit,
            refine,
            original ? &start : nullptr,
            stop) ||
        stop.stop_requested()) {
        return false;
    }
    if (anchored) {
        anchor_ = hit;
        if (hit.drag_ == glm::dvec3(0.0) && hit.angle_ == 0.0) {
            const bool changed = draft_ || preview_ != current_;
            draft_.reset();
            preview_ = current_;
            tree_    = published_tree_;
            return changed;
        }
    }

    /*
     * Refine and evaluate on the same private branch. A stamp that makes no
     * visible change cannot leave behind unrequested topology or consume undo.
     */
    if (refine) {
        if (tool == Tool::DENSITY && stamp.strength_ < 0) {
            Detail::ShortEdges(*source, footprint_, short_edges_);
            return false;
        }
        auto refined = source->MakeSnapshot();
        if (!Detail::Refine(*refined, *origin_, footprint_)) {
            return false;
        }
        // Density still performs local relaxation if no edge needs splitting.
        if (refined->VerticesSize() != source->VerticesSize()) {
            index    = std::make_shared<Detail::VertexTree>(*index);
            imported = Detail::ImportMesh(*refined);
            index->Append(frame, source->VerticesSize(), footprint_.longest_squared_);
            source = std::move(refined);
        }
        if (!footprint_.Prepare(frame, *index, stamp, hit, false, nullptr, stop) ||
            stop.stop_requested()) {
            return false;
        }
    }

    auto candidate = direct ? nullptr : source->MakeSnapshot();
    if (Detail::IsAttribute(tool)) {
        if (native_) {
            auto painted = frame.MakeSnapshot();
            if (!Detail::Paint(*painted, frame, start, footprint_)) {
                return false;
            }
            draft_ = std::move(painted);
            return true;
        }
        if (!Detail::Paint(*candidate, *source, *current_, footprint_)) {
            return false;
        }
    } else {
        auto edited = frame;
        if (!Detail::Deform(edited, frame, start, rest_, footprint_, stop)) {
            // A planar patch can have a successful split with no relaxation.
            if (tool == Tool::DENSITY && source != preview_) {
                preview_ = std::move(source);
                tree_    = std::move(index);
                return true;
            }
            return false;
        }
        if (stop.stop_requested()) {
            return false;
        }

        /*
         * The local handle and tree_ can be the only two owners on later dabs.
         * A preview snapshot, history entry or frozen start requires a fresh directory.
         */
        if (index.use_count() > (index == tree_ ? 2 : 1)) {
            index = std::make_shared<Detail::VertexTree>(*index);
        }
        if (direct) {
            auto draft = std::make_shared<const Detail::SculptMesh>(std::move(edited));
            index->Refit(*draft, footprint_.visited_, footprint_.longest_squared_);
            tree_  = std::move(index);
            draft_ = std::move(draft);
            return true;
        }
        Detail::ExportPoints(edited, *candidate);
        index->Refit(edited, footprint_.visited_, footprint_.longest_squared_);
    }
    if (refine && tool != Tool::DENSITY && !anchored && !Detail::IsAttribute(tool)) {
        Detail::ShortEdges(*candidate, footprint_, short_edges_);
    }
    tree_    = std::move(index);
    preview_ = std::move(candidate);
    return true;
}

/**
 * @brief Returns a detached descriptor set so the caller cannot alter the private candidate.
 * @return Independent COW snapshot or null for an externally changed session.
 */
std::shared_ptr<Surface::Mesh> Session::Preview() const {
    if (native_ || !IsCurrent()) {
        return {};
    }
    auto result = (preview_ ? preview_ : current_)->MakeSnapshot();
    if (draft_) {
        Detail::ExportPoints(*draft_, *result);
    }
    return result;
}

/**
 * @brief Commits the stroke once, using a directory swap for pure geometry edits.
 * @return True only if a changed preview was published.
 */
bool Session::EndStroke() {
    if (native_) {
        const bool changed = brush_ && draft_ && CommitGeometry(draft_, mask_mode_);
        if (changed) {
            published_tree_ = std::move(tree_);
        }
        CancelStroke();
        return changed;
    }
    if (brush_ && IsCurrent() && !short_edges_.empty()) {
        /*
         * One compaction and one index rebuild per stroke, never per sample.
         * Splits append slots, so the queued handles still name the same patch.
         */
        auto compact = Detail::Coarsen(*preview_, *origin_, *brush_, short_edges_);
        short_edges_.clear();
        if (compact) {
            auto index = std::make_shared<Detail::VertexTree>(Detail::ImportMesh(*compact));
            preview_   = std::move(compact);
            tree_      = std::move(index);
        }
    }
    if (draft_ && IsCurrent()) {
        preview_ = Preview();
    }
    if (!brush_ || !IsCurrent() || preview_ == current_) {
        CancelStroke();
        return false;
    }
    const bool positionsOnly =
        !Detail::IsAttribute(brush_->tool_) && preview_->SharesTopologyWith(*current_);
    if (!Publish(preview_, positionsOnly)) {
        CancelStroke();
        return false;
    }
    published_tree_ = std::move(tree_);
    CancelStroke();
    return true;
}

/**
 * @brief Discards private pages and invalidates any bounds computed on the abandoned version.
 */
void Session::CancelStroke() noexcept {
    // The accepted change list remains available until the next dab.
    footprint_.blocks_.active_.clear();
    footprint_.blocks_.scratch_.clear();
    footprint_.blocks_.order_.reset();
    footprint_.draw_slots_.Release();
    footprint_.touched_.clear();
    footprint_.distances_.Release();
    footprint_.reachable_.Release();
    short_edges_.clear();
    tree_.reset();
    draft_.reset();
    start_.reset();
    rest_ = {};
    preview_.reset();
    anchor_.reset();
    brush_.reset();
}

/**
 * @brief Captures the last accepted preview without allocating a second property directory.
 * @return Persistent version handle, empty on a version conflict.
 */
Snapshot Session::TakeSnapshot() const noexcept {
    Snapshot result;
    if (IsCurrent()) {
        result.origin_    = origin_;
        result.state_     = preview_ ? preview_ : current_;
        result.draft_     = draft_ ? draft_ : native_;
        result.initial_   = initial_;
        result.tree_      = brush_ ? tree_ : published_tree_;
        result.mask_mode_ = mask_mode_;
    }
    return result;
}

/**
 * @brief Publishes a retained snapshot as a new branch.
 * @param snapshot Previously captured version in this editing session.
 * @return False for an invalid session, empty version or unchanged selection.
 */
bool Session::Rollback(const Snapshot& snapshot) {
    if (native_) {
        if (brush_ || snapshot.initial_ != initial_ || !snapshot.draft_ ||
            !CommitGeometry(snapshot.draft_, snapshot.mask_mode_)) {
            return false;
        }
        published_tree_ = snapshot.tree_;
        return true;
    }
    if (brush_ || !IsCurrent() || snapshot.origin_ != origin_ || !snapshot.state_) {
        return false;
    }
    auto state = snapshot.state_;
    if (snapshot.draft_) {
        auto materialized = state->MakeSnapshot();
        Detail::ExportPoints(*snapshot.draft_, *materialized);
        state = std::move(materialized);
    }
    if (!Publish(state, false, snapshot.mask_mode_)) {
        return false;
    }
    published_tree_ = snapshot.tree_;
    return true;
}

/**
 * @brief Keeps the immutable permutation and COW hierarchy pages with the geometry version.
 * @return Current published version and its matching bounds.
 */
Snapshot Session::Published() const noexcept {
    Snapshot result;
    result.origin_    = origin_;
    result.state_     = current_;
    result.draft_     = native_;
    result.initial_   = initial_;
    result.tree_      = published_tree_;
    result.mask_mode_ = mask_mode_;
    return result;
}

/**
 * @brief Retains the parent before committing, so a failed copy leaves the old history usable.
 * @param version Validated version to make current.
 * @param positionsOnly Whether connectivity and custom properties are known to be unchanged.
 * @param mode Optional mask selection rule of the requested version.
 * @return True if the new version was published.
 * @throws std::exception Propagates allocation failure without consuming history.
 */
bool Session::Publish(const Version& version, bool positionsOnly, std::optional<MaskMode> mode) {
    const bool same = version == current_ || version->SharesStateWith(*current_);
    if (same && mode.value_or(mask_mode_) == mask_mode_) {
        return false;
    }
    if (limit_) {
        undo_.push_back(Published());
    }
    try {
        if (!same && positionsOnly) {
            if (!mesh_->RestorePositions(*version)) {
                if (limit_) {
                    undo_.pop_back();
                }
                return false;
            }
        } else if (!same) {
            *mesh_ = *version;
        }
    } catch (...) {
        if (limit_) {
            undo_.pop_back();
        }
        throw;
    }
    mask_mode_ = mode.value_or(mask_mode_);
    current_   = version;
    redo_.clear();
    if (undo_.size() > limit_) {
        undo_.pop_front();
    }
    return true;
}

/**
 * @brief Moves a version between branches after verifying the live mesh is still current.
 * @param source Versions waiting to be restored.
 * @param destination Branch receiving the previous current state.
 * @return True if a step was applied.
 * @throws std::exception Propagates allocation failure after restoring both stacks.
 */
bool Session::Step(std::deque<Snapshot>& source, std::deque<Snapshot>& destination) {
    if (brush_ || source.empty() || !IsCurrent()) {
        return false;
    }
    destination.push_back(Published());
    try {
        if (current_ != source.back().state_) {
            *mesh_ = *source.back().state_;
        }
    } catch (...) {
        destination.pop_back();
        throw;
    }
    mask_mode_ = source.back().mask_mode_;
    current_   = std::move(source.back().state_);
    if (native_) {
        native_ = std::move(source.back().draft_);
    }
    published_tree_ = std::move(source.back().tree_);
    source.pop_back();
    return true;
}

/**
 * @brief Commit only after the replacement geometry and its bounds have been validated.
 * @param revision Native version sharing untouched pages with its predecessor.
 * @param mode Mask policy for this revision.
 * @return True if this commit created a different version.
 */
bool Session::CommitGeometry(
    const std::shared_ptr<const Detail::SculptMesh>& revision,
    MaskMode                                         mode) {
    if (native_ == revision && mode == mask_mode_) {
        return false;
    }
    if (limit_) {
        undo_.push_back(Published());
        if (undo_.size() > limit_) {
            undo_.pop_front();
        }
    }
    native_    = revision;
    mask_mode_ = mode;
    redo_.clear();
    return true;
}

bool Session::SupportsGeometry(Tool tool) noexcept {
    return static_cast<size_t>(tool) < Presets().size() && tool != Tool::DENSITY;
}

bool Session::SetMaskMode(MaskMode mode) {
    return !brush_ && IsCurrent() && mode >= MaskMode::PROTECT && mode <= MaskMode::OUTSIDE &&
           (native_ ? CommitGeometry(native_, mode) : Publish(current_, false, mode));
}

/**
 * @brief Removes protection in one undoable step without rewriting individual weights.
 * @return False for a missing mask, a stale version or an active stroke.
 */
bool Session::ClearMask() {
    return ApplyChannel(ChannelEdit::CLEAR_MASK) == ChannelStatus::EDITED;
}

/**
 * @brief Releases the most distant automatic states and their index pages first.
 * @param limit Combined capacity. A tie preserves the nearest predecessor.
 */
void Session::SetHistoryLimit(size_t limit) noexcept {
    limit_ = limit;
    while (undo_.size() + redo_.size() > limit_) {
        auto& branch = undo_.size() > redo_.size() ? undo_ : redo_;
        branch.pop_front();
    }
}

/**
 * @brief Restores the parent of the current version.
 * @return True after a successful undo.
 */
bool Session::Undo() {
    return Step(undo_, redo_);
}

/**
 * @brief Restores the next retained version until a new edit branches the history.
 * @return True after a successful redo.
 */
bool Session::Redo() {
    return Step(redo_, undo_);
}

}
