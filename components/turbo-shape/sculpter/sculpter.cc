/**
 * @file sculpter.cc
 * @brief Executes sculpting strokes on isolated COW versions and publishes validated results.
 */

#include "sculpter.h"

#include "brushes/operations.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::TS::Sculpter {

namespace {

/**
 * @brief Selects tools whose handle is positioned relative to the initial hit.
 * @param tool Active preset.
 * @return True if the stroke must sample its initial coordinates at every step.
 */
bool IsAnchored(Tool tool) noexcept {
    switch (tool) {
    case Tool::GRAB:
    case Tool::GRAB_2D:
    case Tool::GRAB_SILHOUETTE:
    case Tool::ELASTIC_GRAB:
    case Tool::TWIST:
    case Tool::BOUNDARY:
    case Tool::POSE:
    case Tool::GRAB_CLOTH:
    case Tool::GRAB_PLANAR_CLOTH:
    case Tool::GRAB_RANDOM_CLOTH:
    case Tool::BEND_TWIST_CLOTH:
    case Tool::STRETCH_MOVE_CLOTH:
    case Tool::BEND_BOUNDARY_CLOTH:
    case Tool::TWIST_BOUNDARY_CLOTH: return true;
    default:                         return false;
    }
}

/**
 * @brief Checks the pressure and all supplied components before any state transition.
 * @param sample Local input from the interaction layer.
 * @return True for a finite sample with positive pressure in the supported range.
 */
bool ValidSample(const Sample& sample) noexcept {
    return sample.pressure_ > 0.0 && sample.pressure_ <= 1.0 && Detail::IsFinite(sample.center_) &&
           Detail::IsFinite(sample.normal_) && Detail::IsFinite(sample.drag_) &&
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
    footprint_.face_bits_.resize((mesh_->FacesSize() + 63) / 64);

    /*
     * Prepare the index while opening the session so the first pointer event, and an
     * explicit snapshot taken before that event, both have a warm query path.
     */
    published_tree_ = std::make_shared<Detail::VertexTree>(*current_);
}

/**
 * @brief Rejects external topology, attribute and position changes including unrelated undo.
 * @return True while every column still belongs to the published version.
 */
bool Session::IsCurrent() const noexcept {
    return mesh_->SharesStateWith(*current_);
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
        if (Dab(sample)) {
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
            auto hit    = samples.back();
            hit.center_ = samples.front().center_;
            hit.normal_ = samples.front().normal_;
            (void)Dab(hit);
        } else if (brush.tool_ == Tool::DENSITY) {
            for (const auto& hit : samples) {
                (void)Dab(hit);
            }
        } else {
            (void)Dab(samples.front());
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
                    hit.center_   = glm::mix(a.center_, b.center_, t);
                    hit.normal_   = glm::mix(a.normal_, b.normal_, t);
                    hit.drag_     = glm::mix(a.drag_, b.drag_, t);
                    hit.pressure_ = std::lerp(a.pressure_, b.pressure_, t);
                    hit.angle_    = std::lerp(a.angle_, b.angle_, t);
                    (void)Dab(hit);
                    ++index;
                }
                start = finish;
            }
            (void)Dab(samples.back());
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
        brush.detail_ < 0.0 || !std::isfinite(brush.detail_) || brush.face_set_ < 1) {
        return false;
    }
    brush_ = brush;
    if (brush.invert_) {
        brush_->strength_ = -brush.strength_;
    }
    footprint_.mask_mode_ = mask_mode_;
    preview_              = current_;
    tree_                 = published_tree_;
    return true;
}

/**
 * @brief Evaluates a private candidate and retains only accepted samples.
 * @param sample Current pressure, pointer displacement and rotation.
 * @return True if the visible preview changed.
 */
bool Session::Dab(const Sample& sample) {
    if (!brush_ || !IsCurrent() || !ValidSample(sample)) {
        return false;
    }
    const auto tool     = brush_->tool_;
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
    if (!footprint_.Prepare(*source, *index, *brush_, hit, refine)) {
        return false;
    }
    if (anchored) {
        anchor_ = hit;
        if (hit.drag_ == glm::dvec3(0.0) && hit.angle_ == 0.0) {
            const bool changed = preview_ != current_;
            preview_           = current_;
            tree_              = published_tree_;
            return changed;
        }
    }

    /*
     * Refine and evaluate on the same private branch. A stamp that makes no
     * visible change cannot leave behind unrequested topology or consume undo.
     */
    if (refine) {
        auto refined = source->MakeSnapshot();
        if (!Detail::Refine(*refined, *origin_, footprint_)) {
            return false;
        }
        if (refined->VerticesSize() != source->VerticesSize()) {
            index = std::make_shared<Detail::VertexTree>(*index);
            index->Append(*refined, source->VerticesSize(), footprint_.longest_squared_);
            source = std::move(refined);
        } else if (tool == Tool::DENSITY) {
            return false;
        }
        if (tool == Tool::DENSITY) {
            preview_ = std::move(source);
            tree_    = std::move(index);
            return true;
        }
        if (!footprint_.Prepare(*source, *index, *brush_, hit)) {
            return false;
        }
    }

    auto candidate = source->MakeSnapshot();
    if (Detail::IsAttribute(tool)) {
        if (!Detail::Paint(*candidate, *source, footprint_)) {
            return false;
        }
    } else {
        if (!Detail::Deform(*candidate, *source, *current_, *origin_, footprint_)) {
            return false;
        }
        /*
         * The local handle and tree_ can be the only two owners on later dabs.
         * A preview snapshot, history entry or frozen start requires a fresh directory.
         */
        if (index.use_count() > (index == tree_ ? 2 : 1)) {
            index = std::make_shared<Detail::VertexTree>(*index);
        }
        index->Refit(*candidate, footprint_.visited_, footprint_.longest_squared_);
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
    return IsCurrent() ? (preview_ ? preview_ : current_)->MakeSnapshot() : nullptr;
}

/**
 * @brief Commits the stroke once, using a directory swap for pure geometry edits.
 * @return True only if a changed preview was published.
 */
bool Session::EndStroke() {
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
    preview_.reset();
    anchor_.reset();
    brush_.reset();
    return true;
}

/**
 * @brief Discards private pages and invalidates any bounds computed on the abandoned version.
 */
void Session::CancelStroke() noexcept {
    tree_.reset();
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
    if (brush_ || !IsCurrent() || snapshot.origin_ != origin_ || !snapshot.state_ ||
        !Publish(snapshot.state_, false, snapshot.mask_mode_)) {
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
    mask_mode_      = source.back().mask_mode_;
    current_        = std::move(source.back().state_);
    published_tree_ = std::move(source.back().tree_);
    source.pop_back();
    return true;
}

/**
 * @brief Records a mode-only step with the same geometry, index and mask pages.
 * @param mode Requested mask behavior.
 * @return True on a valid mode change while idle.
 */
bool Session::SetMaskMode(MaskMode mode) {
    return !brush_ && IsCurrent() && mode >= MaskMode::PROTECT && mode <= MaskMode::OUTSIDE &&
           Publish(current_, false, mode);
}

/**
 * @brief Removes protection in one undoable step without rewriting individual weights.
 * @return False for a missing mask, a stale version or an active stroke.
 */
bool Session::ClearMask() {
    if (brush_ || !IsCurrent() || !current_->GetVertexProperty<float>("v:sculpt:mask")) {
        return false;
    }
    auto candidate = current_->MakeSnapshot();
    auto mask      = candidate->GetVertexProperty<float>("v:sculpt:mask");
    candidate->RemoveVertexProperty(mask);
    return Publish(candidate, false);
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
