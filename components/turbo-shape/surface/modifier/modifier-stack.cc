/**
 * @file modifier-stack.cc
 * @brief Evaluates ordered surface modifiers and isolates mutable previews.
 */

#include "modifier-stack.h"

#include "surface/algorithms/intersections.h"
#include "surface/inspector-troubleshoot.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Protects the iteration cursor while a user callback owns control.
 */
class EvaluationScope final {
public:

    /**
     * @brief Marks the owning stack busy until all callbacks finish.
     * @param active Idle flag of the stack currently being evaluated.
     */
    explicit EvaluationScope(bool& active) noexcept : active_(active) {
        active_ = true;
    }

    /**
     * @brief Restores the flag on success, early rejection or exception.
     */
    ~EvaluationScope() {
        active_ = false;
    }

private:

    /**
     * @brief Borrowed flag valid throughout the enclosing evaluation.
     */
    bool& active_;
};

}

/**
 * @brief Adds a new uncached operation to the end of the stack.
 * @param edit Callable taking an editable surface.
 * @return Position of the appended operation.
 * @throws std::invalid_argument If the callback is empty.
 * @throws std::logic_error If a callback tries to append during evaluation.
 */
size_t ModifierStack::Append(Edit edit) {
    if (evaluating_) {
        throw std::logic_error("Cannot append during modifier evaluation");
    }
    if (!edit) {
        throw std::invalid_argument("Missing surface modifier");
    }
    stages_.push_back({std::move(edit), nullptr, true});
    return stages_.size() - 1;
}

/**
 * @brief Preserves the prefix and invalidates the stages following the insertion.
 * @param index Target position, including one past the last operation.
 * @param edit New operation.
 * @return True if the operation was inserted.
 */
bool ModifierStack::Insert(size_t index, Edit edit) {
    if (evaluating_ || index > Count() || !edit) {
        return false;
    }
    stages_.insert(stages_.begin() + index, Stage{std::move(edit), nullptr, true});
    Invalidate(index + 1);
    return true;
}

/**
 * @brief Replaces an operation and its dependent suffix.
 * @param index Stage to edit.
 * @param edit Replacement callback moved into the stack.
 * @return True on a valid replacement.
 */
bool ModifierStack::Replace(size_t index, Edit edit) {
    if (evaluating_ || index >= Count() || !edit) {
        return false;
    }
    stages_[index].edit_ = std::move(edit);
    Invalidate(index);
    return true;
}

/**
 * @brief Changes whether a stage is evaluated.
 * @param index Position of the stage.
 * @param enabled Desired visibility.
 * @return True for a valid position.
 */
bool ModifierStack::SetEnabled(size_t index, bool enabled) {
    if (evaluating_ || index >= Count()) {
        return false;
    }
    if (stages_[index].enabled_ != enabled) {
        stages_[index].enabled_ = enabled;
        Invalidate(index);
    }
    return true;
}

/**
 * @brief Rotates the affected interval without copying captured parameters.
 * @param from Original position.
 * @param to Final position.
 * @return True if both positions are valid.
 */
bool ModifierStack::Move(size_t from, size_t to) {
    if (evaluating_ || from >= Count() || to >= Count()) {
        return false;
    }
    if (from != to) {
        /*
         * Include both endpoints. A forward move shifts the other entries left,
         * while a backward move shifts them right.
         */
        const auto first = std::min(from, to), last = std::max(from, to);
        auto       begin = stages_.begin();
        std::rotate(begin + first, begin + (from < to ? first + 1 : last), begin + last + 1);
        Invalidate(first);
    }
    return true;
}

/**
 * @brief Removes a stage and invalidates all following results.
 * @param index Position to remove.
 * @return False for an unavailable stage.
 */
bool ModifierStack::Remove(size_t index) {
    if (evaluating_ || index >= Count()) {
        return false;
    }
    if (Count() == 1) {
        Clear();
    } else {
        stages_.erase(stages_.begin() + index);
        Invalidate(index);
    }
    return true;
}

/**
 * @brief Releases captured inputs and the last source snapshot, keeping reusable capacity.
 */
void ModifierStack::Clear() noexcept {
    if (!evaluating_) {
        stages_.clear();
        root_.reset();
    }
}

/**
 * @brief Releases affected COW versions while retaining their configurations.
 * @param first Initial stage whose input or parameters changed.
 */
void ModifierStack::Invalidate(size_t first) noexcept {
    if (evaluating_) {
        return;
    }
    for (size_t i = first; i < Count(); ++i) {
        stages_[i].result_.reset();
    }
}

/**
 * @brief Reuses the validated prefix of a stack on an unchanged source.
 * @param source Current control mesh.
 * @return Borrowed evaluated version or null on failure, recursion or stale input.
 * @throws std::exception An edit may throw before its result is cached.
 */
const Mesh* ModifierStack::Evaluate(const Mesh& source) {
    if (evaluating_) {
        return nullptr;
    }

    /*
     * An empty stack should never pin property pages on the source.
     */
    if (IsEmpty()) {
        return IsManifoldWithoutIntersections(source, closed_) ? &source : nullptr;
    }

    /*
     * The root includes property columns. A paint edit or an external undo
     * invalidates cached geometry even when element counts are unchanged.
     */
    if (!root_ || !source.SharesStateWith(*root_)) {
        const bool valid = root_ && source.SharesGeometryWith(*root_)
                               ? TroubleshootInspector(&source).IsValidUpdate(*root_, closed_)
                               : IsManifoldWithoutIntersections(source, closed_);
        if (!valid) {
            return nullptr;
        }
        root_ = source.MakeSnapshot();
        Invalidate();
    }

    /*
     * The root and cached outputs own every borrowed input until iteration ends.
     * Stop at the first invalid stage so its dependents never see damaged geometry.
     */
    const EvaluationScope scope(evaluating_);
    const Mesh*           current = root_.get();
    for (auto& stage : stages_) {
        if (!stage.enabled_) {
            continue;
        }
        if (!stage.result_) {
            auto next = current->MakeSnapshot();
            if (!stage.edit_(next) || !next) {
                return nullptr;
            }

            /*
             * A callback may manipulate raw mesh storage. Certify its entire
             * changed geometry before another stage or a preview can see it.
             * Attribute-only edits inherit the already checked geometry.
             */
            const bool valid =
                next->SharesGeometryWith(*current)
                    ? TroubleshootInspector(next.get()).IsValidUpdate(*current, closed_)
                    : IsManifoldWithoutIntersections(*next, closed_);
            if (!valid) {
                return nullptr;
            }

            /*
             * A callback may retain the mutable candidate. Cache its own
             * descriptor set so later external writes cannot alter this stage.
             */
            stage.result_ = next->MakeSnapshot();
        }
        current = stage.result_.get();
    }
    return source.SharesStateWith(*root_) ? current : nullptr;
}

/**
 * @brief Keeps the editable preview independent from internal cached results.
 * @param source Control mesh that remains owned by the caller.
 * @return Editable snapshot or null if evaluation failed.
 * @throws std::exception Callback failures propagate without publication.
 */
std::shared_ptr<Mesh> ModifierStack::Preview(const Mesh& source) {
    const auto* evaluated = Evaluate(source);
    return evaluated ? evaluated->MakeSnapshot() : nullptr;
}

/**
 * @brief Rejects contacts beyond shared features before consuming the stack and publishing.
 * @param source Control mesh that receives the complete evaluated edit.
 * @return True if all operations succeeded.
 * @throws std::exception Callback failures propagate before publication.
 */
bool ModifierStack::Apply(Mesh& source) {
    const auto* evaluated = Evaluate(source);
    if (!evaluated) {
        return false;
    }
    if (evaluated != &source && !source.SharesStateWith(*evaluated)) {
        source = *evaluated;
    }
    Clear();
    return true;
}

}
