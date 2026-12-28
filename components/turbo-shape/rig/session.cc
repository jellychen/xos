/**
 * @file session.cc
 * @brief Publishes validated bindings and manages undoable mesh and pose transactions.
 */

#include "session.h"

#include "animation/playback.h"
#include "paint/stroke.h"
#include "state.h"

#include <algorithm>
#include <utility>

namespace XOS::TS::Rig {

namespace {

// A collection is packed only for drawing and ray queries. Validate the
// declared object boundaries before reading corners or running a heat solve.
// No attributes may silently disappear when the packed stream is split.
bool SplitObjects(const Soup& mesh, std::span<const size_t> ends, Detail::State& state) {
    const auto points  = mesh.Vertices().View();
    const auto indices = mesh.FacesIndices().View();
    const auto counts  = mesh.FacesVerticesCount().View();
    const auto starts  = mesh.FacesVerticesStart().View();
    if (ends.size() < 2 || ends.back() != points.size() || points.size() > UINT32_MAX ||
        indices.size() > UINT32_MAX || counts.size() != starts.size() ||
        !mesh.VerticesNormal().Empty() || !mesh.FacesNormal().Empty() ||
        !mesh.VerticesColor().Empty() || !mesh.VerticesUv().Empty() ||
        !mesh.FacesVerticesUv().Empty() || !mesh.LooseEdgesIndices().Empty()) {
        return false;
    }
    size_t start = 0, face = 0, corner = 0;
    for (auto end : ends) {
        if (end <= start || end > points.size()) {
            return false;
        }
        const size_t first = face, offset = corner;
        while (face < counts.size()) {
            const size_t size = counts[face];
            if (starts[face] != corner || size < 3 || size > indices.size() - corner) {
                return false;
            }
            if (indices[corner] >= end) {
                break;
            }
            for (auto index : indices.subspan(corner, size)) {
                if (index < start || index >= end) {
                    return false;
                }
            }
            corner += size;
            ++face;
        }
        if (face == first) {
            return false;
        }
        auto part = std::make_shared<Soup>(
            end - start, 0, 0, 0, 0, corner - offset, face - first, face - first, 0);
        std::copy_n(points.begin() + start, end - start, part->Vertices().View().begin());
        for (size_t f = first; f < face; ++f) {
            part->FacesVerticesStart().Data()[f - first] = uint32_t(starts[f] - offset);
            part->FacesVerticesCount().Data()[f - first] = counts[f];
        }
        for (size_t i = offset; i < corner; ++i) {
            part->FacesIndices().Data()[i - offset] = uint32_t(indices[i] - start);
        }
        if (!Detail::Safe(*part)) {
            return false;
        }
        state.objects_.push_back(std::move(part));
        start = end;
    }
    return corner == indices.size() && face == counts.size();
}

bool SafeObjects(const Soup& frame, const Detail::State& state) {
    if (state.objects_.empty()) {
        return Detail::SafePreview(frame);
    }
    auto points = frame.Vertices().View();
    for (auto& object : state.objects_) {
        auto       staged = object->Duplicate();
        const auto n      = staged->Vertices().Count();
        if (n > points.size()) {
            return false;
        }
        std::copy_n(points.begin(), n, staged->Vertices().View().begin());
        if (!Detail::SafePreview(*staged)) {
            return false;
        }
        points = points.subspan(n);
    }
    return points.empty();
}

/**
 * @brief Tests all inputs to skinning without scanning a single vertex.
 * @param current Version whose mesh was already validated.
 * @param next Version with a newly solved palette.
 * @return True only if the published mesh can be reused exactly.
 */
bool SameDeformation(const Detail::State& current, const Detail::State& next) {
    if (current.rest_ != next.rest_ || !current.rows_.SharesStorageWith(next.rows_) ||
        current.skinning_ != next.skinning_ || current.shapes_.size() != next.shapes_.size()) {
        return false;
    }
    for (size_t i = 0; i < current.shapes_.size(); ++i) {
        const auto& a      = (*current.evaluated_)[i];
        const auto& b      = (*next.evaluated_)[i];
        const auto& first  = current.shapes_[i];
        const auto& second = next.shapes_[i];
        if (a.deformation_ != b.deformation_ || first.offsets_ != second.offsets_) {
            return false;
        }
        if (first.offsets_ &&
            (first.rotation_ != second.rotation_ || first.radius_ != second.radius_ ||
             a.rotation_ != b.rotation_ || a.matrix_ != b.matrix_)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Detects a pose or mesh discontinuity during a matched IK/FK switch.
 * @param before Published poses.
 * @param after Candidate poses.
 * @param source Previously validated skin.
 * @param target Proposed skin at the same time.
 * @return True when all transforms and stored positions agree to working precision.
 */
bool Matches(
    std::span<const BoneTransform> before,
    std::span<const BoneTransform> after,
    const Soup&                    source,
    const Soup&                    target) {
    for (size_t i = 0; i < before.size(); ++i) {
        for (int column = 0; column < 4; ++column) {
            const auto& a = before[i].matrix_[column];
            const auto& b = after[i].matrix_[column];
            if (!(glm::distance(a, b) <= 1e-8 * std::max(1.0, glm::length(a)))) {
                return false;
            }
        }
    }
    if (&source != &target) {
        for (size_t i = 0; i < source.Vertices().Count(); ++i) {
            const auto a = glm::dvec3(source.GetPosition(i));
            const auto b = glm::dvec3(target.GetPosition(i));
            if (!(glm::distance(a, b) <= 2e-6 * std::max(1.0, glm::length(a)))) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Reuses an identical published result or evaluates and verifies a private duplicate.
 * @param current Published state.
 * @param preview Current immutable preview.
 * @param next Fully solved candidate.
 * @return Safe display mesh or null when geometry or normal generation failed.
 */
std::shared_ptr<const Soup> CheckedPreview(
    const Detail::State&               current,
    const std::shared_ptr<const Soup>& preview,
    const Detail::State&               next) {
    if (SameDeformation(current, next)) {
        return preview;
    }
    const auto result = Detail::Evaluate(next);
    if (!result || result == next.rest_) {
        return result;
    }
    if (result->VerticesNormal().Count() != next.rest_->VerticesNormal().Count() ||
        result->FacesNormal().Count() != next.rest_->FacesNormal().Count() ||
        !SafeObjects(*result, next)) {
        return nullptr;
    }
    return result;
}

}

/**
 * @brief Creates a session without a mesh.
 */
Session::Session() = default;

/**
 * @brief Releases retained versions and discards pending brush changes.
 */
Session::~Session() = default;

/**
 * @brief Starts a new rig, copying the mesh and armature only after validation.
 * @param mesh Closed, oriented rest mesh borrowed for this call.
 * @param bones Parent-first segments in mesh space.
 * @param weights One sparse row per vertex. Omit to compute automatic weights.
 * @return Failure leaves the previous session and history intact.
 */
Result
Session::Bind(const Soup& mesh, std::span<const Bone> bones, std::span<const Weights> weights) {
    return BindObjects(mesh, {}, bones, weights);
}

Result Session::BindObjects(
    const Soup&              mesh,
    std::span<const size_t>  ends,
    std::span<const Bone>    bones,
    std::span<const Weights> weights) {
    if (stroke_) {
        return {Status::STROKE_ACTIVE};
    }
    if (edit_start_) {
        return {Status::CONFLICT};
    }
    const size_t vertices = mesh.Vertices().Count();
    if (bones.empty() || bones.size() >= kNoBone ||
        (!weights.empty() && weights.size() != vertices)) {
        return {Status::INVALID};
    }
    auto next = std::make_shared<Detail::State>();
    if (ends.empty() ? !Detail::Safe(mesh) : !SplitObjects(mesh, ends, *next)) {
        return {Status::UNSAFE_MESH};
    }
    next->bones_.assign(bones.begin(), bones.end());
    if (!Detail::BuildFrames(*next)) {
        return {Status::INVALID};
    }
    next->rest_ = mesh.MakeSnapshot();
    next->pose_.resize(bones.size());
    next->keys_.assign(bones.size(), std::make_shared<const Track>());
    next->locked_.resize(bones.size());
    next->shapes_.resize(bones.size());
    if (weights.empty()) {
        if (const auto result = Detail::AutoBind(*next, next->rows_); !result) {
            return result;
        }
    } else {
        next->rows_.resize(vertices);
        for (uint32_t v = 0; v < vertices; ++v) {
            auto& row = next->rows_[v];
            row       = weights[v];
            if (!Detail::Normalize(row, bones.size())) {
                return {Status::INVALID_WEIGHTS, v};
            }
        }
    }
    if (const auto result = Detail::UpdatePose(*next); !result) {
        return result;
    }
    if (playback_) {
        playback_->Clear();
    }
    current_ = next;
    preview_ = next->rest_;
    undo_.clear();
    redo_.clear();
    return {};
}

/**
 * @brief Replaces the optional playback cache without touching history or the displayed mesh.
 * @param bytes Maximum charged bytes, zero releases all cached geometry.
 */
void Session::SetPlaybackCache(size_t bytes) {
    playback_ = bytes ? std::make_unique<Detail::Playback>(bytes) : nullptr;
}

/**
 * @brief Reports memory charged against the caller's preview budget.
 * @return Cached data and entry bytes, excluding allocator overhead.
 */
size_t Session::PlaybackBytes() const noexcept {
    return playback_ ? playback_->Bytes() : 0;
}

/**
 * @brief Checks for a usable binding outside of a paint transaction.
 * @return Reason for rejecting an edit, or success.
 */
Result Session::CheckIdle() const noexcept {
    if (stroke_) {
        return {Status::STROKE_ACTIVE};
    }
    return {current_ ? Status::OK : Status::INVALID};
}

/**
 * @brief Retains the exact version used to construct a VertexMap.
 * @return Immutable rest mesh, or null before binding.
 */
std::shared_ptr<const Soup> Session::Rest() const noexcept {
    return current_ ? current_->rest_ : nullptr;
}

/**
 * @brief Retains the current validated mesh without a copy.
 * @return Immutable mesh or null before binding.
 */
std::shared_ptr<const Soup> Session::Preview() const noexcept {
    return preview_;
}

/**
 * @brief Copies the current preview into an independently editable mesh.
 * @return Owned mesh, or null before binding or for a multi-object render buffer.
 */
std::shared_ptr<Soup> Session::Bake() const {
    return preview_ && current_->objects_.empty() ? preview_->Duplicate() : nullptr;
}

/**
 * @brief Reads one logical vertex, including pending brush changes.
 * @param vertex Current vertex index.
 * @return Row borrowed until the next edit, empty for an invalid index.
 */
std::span<const Influence> Session::GetWeights(uint32_t vertex) const noexcept {
    if (!current_ || vertex >= current_->rows_.size()) {
        return {};
    }
    return stroke_ ? stroke_->candidate_->rows_.Ref(vertex) : current_->rows_.Ref(vertex);
}

/**
 * @brief Validates the posed candidate before swapping the session state.
 * @param candidate Private copy, never reused by the caller after publication.
 * @param change Edit type governing playback cache use, history and pose matching.
 * @return Failure keeps the current state untouched.
 */
Result Session::Publish(const std::shared_ptr<Detail::State>& candidate, Change change) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    // A topology edit cannot inherit boundaries from a different rest mesh.
    // Restoring an immutable snapshot with its own object templates is valid.
    if (!current_->objects_.empty() && current_->objects_ == candidate->objects_ &&
        current_->rest_ != candidate->rest_) {
        return {Status::CONFLICT};
    }
    const auto solved = Detail::UpdatePose(*candidate);
    if (!solved) {
        return solved;
    }
    const bool record  = change != Change::FRAME;
    auto       preview = !record && playback_ ? playback_->Find(candidate->frame_) : nullptr;
    if (!preview) {
        preview = CheckedPreview(*current_, preview_, *candidate);
        if (!preview) {
            return {Status::UNSAFE_MESH};
        }
        if (!record && playback_) {
            playback_->Remember(candidate->frame_, preview);
        }
    }

    if (change == Change::MATCH &&
        !Matches(*current_->evaluated_, *candidate->evaluated_, *preview_, *preview)) {
        return {Status::NO_MATCH};
    }

    /*
     * Make the last potentially throwing history allocation before replacing
     * any published pointer. Pure time changes keep the redo branch intact.
     */
    if (record && edit_start_) {
        edit_changed_ = true;
    } else if (record) {
        Record(current_);
    }
    if (record && playback_) {
        playback_->Clear();
    }
    current_ = candidate;
    preview_ = preview;
    return solved;
}

/**
 * @brief Records the state at the start of one completed operation.
 * @param snapshot Immutable state before any changes.
 */
void Session::Record(const Snapshot& snapshot) {
    constexpr size_t kHistoryLimit = 64;
    undo_.push_back(snapshot);
    if (undo_.size() > kHistoryLimit) {
        undo_.erase(undo_.begin());
    }
    redo_.clear();
}

/**
 * @brief Groups validated interactive changes into one undoable edit.
 * @return Failure before binding or during another edit or brush stroke.
 */
Result Session::BeginEdit() {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (edit_start_) {
        return {Status::CONFLICT};
    }
    edit_start_   = current_;
    edit_preview_ = preview_;
    edit_changed_ = false;
    return {};
}

/**
 * @brief Commits the most recent successful preview as a single history step.
 * @return Failure when no edit is active.
 */
Result Session::EndEdit() {
    if (!edit_start_) {
        return {Status::INVALID};
    }
    if (edit_changed_) {
        Record(edit_start_);
    }
    edit_start_.reset();
    edit_preview_.reset();
    edit_changed_ = false;
    return {};
}

/**
 * @brief Restores the exact state and preview from before BeginEdit without recording history.
 */
void Session::CancelEdit() noexcept {
    if (edit_start_) {
        if (playback_) {
            playback_->Clear();
        }
        current_      = std::move(edit_start_);
        preview_      = std::move(edit_preview_);
        edit_changed_ = false;
    }
}

/**
 * @brief Pins a complete published state, excluding pending stroke data.
 * @return Shared immutable state or null before binding.
 */
Snapshot Session::TakeSnapshot() const noexcept {
    return current_;
}

/**
 * @brief Restores a retained binding, animation and weights as one edit.
 * @param snapshot Previously published state.
 * @return Failure if no snapshot was provided or a stroke is active.
 */
Result Session::Rollback(const Snapshot& snapshot) {
    if (edit_start_) {
        return {Status::CONFLICT};
    }
    if (!snapshot || !current_) {
        return {Status::INVALID};
    }
    return Publish(std::make_shared<Detail::State>(*snapshot));
}

/**
 * @brief Moves between undo and redo stacks after recomputing the target preview.
 * @param from Nonempty source history on success.
 * @param to Destination receiving the previous current state.
 * @return False without changing either history if the operation is unavailable.
 */
bool Session::Restore(std::vector<Snapshot>& from, std::vector<Snapshot>& to) {
    if (stroke_ || edit_start_ || from.empty()) {
        return false;
    }
    const auto preview = CheckedPreview(*current_, preview_, *from.back());
    if (!preview) {
        return false;
    }
    to.push_back(current_);
    if (playback_) {
        playback_->Clear();
    }
    current_ = from.back();
    from.pop_back();
    preview_ = preview;
    return true;
}

/**
 * @brief Counts only the two automatic branches owned by this session.
 * @return Total retained steps regardless of whether undo and redo are currently enabled.
 */
size_t Session::HistoryCount() const noexcept {
    return UndoCount() + RedoCount();
}

/**
 * @brief Counts committed versions preceding the current state.
 * @return Number of steps in the undo branch.
 */
size_t Session::UndoCount() const noexcept {
    return undo_.size();
}

/**
 * @brief Counts committed versions following the current state.
 * @return Number of steps in the redo branch.
 */
size_t Session::RedoCount() const noexcept {
    return redo_.size();
}

/**
 * @brief Releases a prefix of the undo branch without recording an edit.
 * @param count Requested maximum number of oldest predecessors.
 * @return Actual number released, or zero when busy or no predecessor exists.
 */
size_t Session::RemoveOldestHistory(size_t count) noexcept {
    if (!count || !CanUndo()) {
        return 0;
    }

    /*
     * The newest predecessor is at the back. Erase the prefix in one pass
     * so a batch moves the remaining snapshot handles only once.
     */
    const size_t removed = std::min(count, undo_.size());
    undo_.erase(undo_.begin(), undo_.begin() + removed);
    return removed;
}

/**
 * @brief Reports whether undo is available to an editor command.
 * @return True outside a transaction when an earlier version is retained.
 */
bool Session::CanUndo() const noexcept {
    return !stroke_ && !edit_start_ && !undo_.empty();
}

/**
 * @brief Reports whether redo is available to an editor command.
 * @return True outside a transaction when a later version is retained.
 */
bool Session::CanRedo() const noexcept {
    return !stroke_ && !edit_start_ && !redo_.empty();
}

/**
 * @brief Restores the most recent edit from shared immutable storage.
 * @return False if busy or the history is empty.
 */
bool Session::Undo() {
    return Restore(undo_, redo_);
}

/**
 * @brief Reapplies the last undone edit.
 * @return False if busy or no redo step remains.
 */
bool Session::Redo() {
    return Restore(redo_, undo_);
}

}
