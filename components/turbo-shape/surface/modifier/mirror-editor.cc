/**
 * @file mirror-editor.cc
 * @brief Routes edits through isolated control or full-neighborhood operations when enabled.
 */

#include "mirror-editor.h"

#include "mirror-motion.h"
#include "surface/algorithms/normals.h"
#include "surface/doctor/doctor.h"
#include "surface/scoped-recycler.h"

#include <cmath>
#include <unordered_set>
#include <utility>

namespace XOS::TS::Surface {
namespace {

/**
 * @brief Finds an unpaired side in a version whose topology was already checked.
 * @param mesh Control or inspected full result.
 * @return True when at least one boundary loop exists.
 */
bool HasBoundary(const Mesh& mesh) {
    for (auto h : mesh.Halfedges()) {
        if (mesh.IsBoundary(h)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Tests whether every selected element has exactly one already welded representative.
 * @param mesh Verified control before reflection.
 * @param full Previously evaluated version of this exact control.
 * @param mirror Unchanged mirror settings.
 * @param selection Original user selection.
 * @return True when the inspected display mesh can be used without another expansion.
 */
bool RetainedSelection(
    const Mesh&            mesh,
    const Mesh&            full,
    const Mirror&          mirror,
    const MirrorSelection& selection) {
    if (!selection.faces_.empty() || !selection.vertices_.empty() || glm::any(mirror.bisect_)) {
        return false;
    }
    std::unordered_set<IndexType> seen;
    for (auto e : selection.edges_) {
        if (!mesh.Available(e) || !full.Available(e) || !seen.insert(e.Index()).second) {
            return false;
        }
        for (unsigned side = 0; side < 2; ++side) {
            const auto v = mesh.GetVertex(e, side);
            if (full.GetVertex(e, side) != v) {
                return false;
            }
            const auto& point = full.GetPosition(v);
            for (int i = 0; i < 3; ++i) {
                if (mirror.axes_[i] && point[i] != Scalar(mirror.origin_[i])) {
                    return false;
                }
            }
        }
    }
    return true;
}

}

/**
 * @brief Drops only local preview state on a change of policy.
 * @param modifier New mirror settings, or nullopt for direct execution.
 */
void MirrorEditor::SetMirror(std::optional<Mirror> modifier) noexcept {
    FinishTransform();
    mirror_ = modifier;
    source_.reset();
    result_.reset();
}

/**
 * @brief Treats a modifier with all axes off as disabled.
 * @return Whether this editor must evaluate a reflection.
 */
bool MirrorEditor::Enabled() const noexcept {
    return mirror_ && (mirror_->axes_.x || mirror_->axes_.y || mirror_->axes_.z);
}

/**
 * @brief Checks the entire control version before reusing the evaluated result.
 * @return Independent COW display version.
 */
std::shared_ptr<Mesh> MirrorEditor::Preview() {
    if (!cage_) {
        return {};
    }
    if (!Enabled()) {
        return cage_->MakeSnapshot();
    }
    if (!source_ || !cage_->SharesStateWith(*source_)) {
        auto result = mirror_->Preview(*cage_);
        if (!result) {
            return {};
        }
        source_ = cage_->MakeSnapshot();
        result_ = std::move(result);
    }
    return result_->MakeSnapshot();
}

/**
 * @brief Precomputes only for controls whose seam layout survives preparation unchanged.
 * @return True when all inspected stages can be reused during a drag.
 */
bool MirrorEditor::PrepareTransform() {
    if (!Enabled() || !cage_) {
        return false;
    }
    if (motion_ && cage_->SharesStateWith(*motion_->stages_[0].source_)) {
        return true;
    }
    FinishTransform();
    auto motion = std::make_shared<Detail::MirrorMotion>();
    auto result = mirror_->Evaluate(*cage_, nullptr, motion.get());
    if (!result) {
        return false;
    }
    source_ = motion->stages_[0].source_;
    result_ = std::move(result);
    motion_ = std::move(motion);
    return true;
}

/**
 * @brief Releases all retained drag indices while keeping the ordinary display cache.
 */
void MirrorEditor::FinishTransform() noexcept {
    motion_.reset();
}

/**
 * @brief Evaluates a sample on a throwaway branch, always relative to the live control.
 * @param vertices Distinct control points to move.
 * @param matrix Absolute transform in object coordinates.
 * @return Independent display mesh after validation or null if the sample is unsafe.
 */
std::shared_ptr<Mesh> MirrorEditor::PreviewTransform(
    std::span<const Vertex> vertices,
    const glm::mat4&        matrix) const {
    if (!cage_) {
        return {};
    }
    /*
     * Projection already returns an independent display and an unpublished
     * control. A preview can return that display without a second editor.
     */
    if (Enabled()) {
        std::shared_ptr<Mesh> work;
        return Project(vertices, matrix, work);
    }
    auto         work = cage_->MakeSnapshot();
    MirrorEditor branch(work);
    if (!branch.Transform(vertices, matrix) || !Doctor::Inspect(*work).IsCleanSurface()) {
        return {};
    }
    return work;
}

/**
 * @brief Publishes a control and its evaluated result together after successful validation.
 * @param work Private edited version.
 * @param evaluated Already inspected result from a dedicated mirror operator, if available.
 * @return False without replacing the current version or cached preview.
 */
bool MirrorEditor::Publish(const std::shared_ptr<Mesh>& work, std::shared_ptr<Mesh> evaluated) {
    /*
     * Dedicated mirror operations supply a private control that cannot escape
     * through a callback. Retain it directly as the cache key. User callbacks
     * may keep editing their work, so those keys still need an independent copy.
     */
    const bool internal = bool(evaluated);
    if (!evaluated) {
        /*
         * Normal reconstruction walks vertex fans, so validate them first
         * only if a cache is present. Preview always checks all geometry.
         */
        if (!work || ((work->HasFaceProperty("f:normal") || work->HasVertexProperty("v:normal")) &&
                      (!work->IsManifoldSurface() || !RefreshNormalCaches(*work)))) {
            return false;
        }

        /*
         * Closure must be inferred from the input, before a deletion can
         * turn an authored solid into an apparently legitimate open cage.
         */
        auto policy = *mirror_;
        if (!policy.require_closed_ && !work->SharesTopologyWith(*cage_)) {
            policy.require_closed_ = !HasBoundary(*cage_);
        }
        evaluated = policy.Preview(*work);
        if (!evaluated) {
            return false;
        }
    }
    auto saved = internal ? work : work->MakeSnapshot();
    *cage_     = *work;
    source_    = std::move(saved);
    result_    = std::move(evaluated);
    FinishTransform();
    return true;
}

/**
 * @brief Clips only moved vertices, never an unselected nearby point.
 * @param edit Callback preserving the original topology columns.
 * @return The original return value when disabled, or success of the entire mirrored edit.
 */
bool MirrorEditor::Positions(const Edit& edit) {
    if (!cage_ || !edit) {
        return false;
    }
    if (!Enabled()) {
        return edit(cage_);
    }
    if ((!source_ || !cage_->SharesGeometryWith(*source_)) && !cage_->IsManifoldSurface()) {
        return false;
    }
    const Detail::ScopedRecycler scope;
    auto                         work = cage_->MakeSnapshot();
    if (!edit(work) || !work || !work->SharesTopologyWith(*cage_)) {
        return false;
    }
    if (mirror_->clipping_) {
        for (auto v : cage_->Vertices()) {
            const auto& start  = cage_->GetPosition(v);
            const auto  target = work->GetPosition(v);
            if (!std::isfinite(target[0]) || !std::isfinite(target[1]) ||
                !std::isfinite(target[2])) {
                return false;
            }
            if (start[0] != target[0] || start[1] != target[1] || start[2] != target[2]) {
                work->SetPosition(v, mirror_->ClipPosition(start, target));
            }
        }
    }
    return Publish(work);
}

/**
 * @brief Runs an ordinary operator on the authored side only.
 * @param edit Operation responsible for any placement of new elements.
 * @return True when the control and its complete mirror are both admissible.
 */
bool MirrorEditor::Control(const Edit& edit) {
    if (!cage_ || !edit) {
        return false;
    }
    if (!Enabled()) {
        return edit(cage_);
    }
    if ((!source_ || !cage_->SharesGeometryWith(*source_)) && !cage_->IsManifoldSurface()) {
        return false;
    }
    const Detail::ScopedRecycler scope;
    auto                         work = cage_->MakeSnapshot();
    return edit(work) && Publish(work);
}

/**
 * @brief Builds a full neighborhood, applies the operation once and restores the authored side.
 * @param selection Untouched original selection.
 * @param edit Symmetric operation acting on all supplied elements.
 * @return True only after validating the full operation and its re-evaluated mirror.
 */
bool MirrorEditor::Joined(const MirrorSelection& selection, const Region& edit) {
    if (!cage_ || !edit) {
        return false;
    }
    if (!Enabled()) {
        return edit(cage_, selection);
    }
    const Detail::ScopedRecycler scope;
    auto                         expanded = selection;
    bool                         closed   = false;
    auto                         work     = BeginJoined(expanded, closed);
    if (!work) {
        return false;
    }
    const auto initial = work->MakeSnapshot();
    if (!edit(work, expanded) || !work) {
        return false;
    }
    if (work->SharesStateWith(*initial)) {
        return true;
    }
    const auto audit = Doctor::Inspect(*work);
    if (!audit.IsCleanSurface() || (closed && !audit.IsClean())) {
        return false;
    }

    return FinishJoined(*work, closed);
}

/**
 * @brief Expands the selection once, reusing a complete result only on an unchanged seam.
 * @param selection Private copy of the original selection.
 * @param closed Original closure requirement.
 * @return Independent editable display or null on failure.
 */
std::shared_ptr<Mesh> MirrorEditor::BeginJoined(MirrorSelection& selection, bool& closed) {
    const bool retained = source_ && cage_->SharesStateWith(*source_) &&
                          RetainedSelection(*cage_, *result_, *mirror_, selection);
    auto work = retained ? result_->MakeSnapshot() : mirror_->Evaluate(*cage_, &selection);
    closed    = work && !HasBoundary(*work);
    return work;
}

/**
 * @brief Restores the authored half after a checked joint edit.
 * @param work Inspected result from the joint operator or the general callback validator.
 * @param closed Require a watertight result if the original was closed.
 * @return True after committing the control with its verified mirror.
 */
bool MirrorEditor::FinishJoined(const Mesh& work, bool closed) {
    /*
     * The working version may be owned by an operator's session. Detach
     * before cutting away reflected sectors, and isolate its free slots.
     */
    const Detail::ScopedRecycler isolated;
    auto                         control = work.MakeSnapshot();
    if (!mirror_->Recover(*control, *cage_) || !RefreshNormalCaches(*control)) {
        return false;
    }
    auto preview = mirror_->Preview(*control);
    if (!preview || (closed && HasBoundary(*preview))) {
        return false;
    }
    return Publish(control, std::move(preview));
}

}
