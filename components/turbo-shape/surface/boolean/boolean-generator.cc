/**
 * @file boolean-generator.cc
 * @brief Evaluates ordered solid edits with version-aware prefix reuse.
 */

#include "boolean-generator.h"

#include "boolean-result.h"
#include "surface/algorithms/subdivision-charts.h"
#include "surface/doctor/doctor.h"

#include <algorithm>
#include <utility>

namespace XOS::TS::Surface {

namespace {

/**
 * @brief Checks the operation even when a disjoint or empty input could bypass clipping.
 * @param op Requested set operation.
 * @return True for the five supported combinations.
 */
bool Supported(Boolean op) {
    return op == Boolean::UNION || op == Boolean::INTERSECTION || op == Boolean::A_NOT_B ||
           op == Boolean::B_NOT_A || op == Boolean::XOR;
}

/**
 * @brief Certifies the input before any polygon traversal or property interpolation.
 * @param mesh Untrusted control surface.
 * @return True for a clean solid or the empty set with no stray edges or vertices.
 */
bool ValidInput(const Mesh& mesh) {
    if (!mesh.FacesCount()) {
        return !mesh.VerticesCount() && !mesh.EdgesCount() && mesh.IsManifoldSurface();
    }
    return Doctor::Inspect(mesh).IsClean() && Detail::SubdivisionCharts(mesh).Valid(mesh) &&
           (!mesh.HasVertexProperty("v:normal") || mesh.GetVertexProperty<Normal>("v:normal")) &&
           (!mesh.HasFaceProperty("f:normal") || mesh.GetFaceProperty<Normal>("f:normal"));
}

}

/**
 * @brief Adds a live operation without invalidating earlier results.
 * @param mesh Shared operand.
 * @param op Directed operation.
 * @return New index or SIZE_MAX on rejection.
 */
size_t BooleanGenerator::Append(std::shared_ptr<const Mesh> mesh, Boolean op) {
    const auto index = Count();
    return Insert(index, std::move(mesh), op) ? index : SIZE_MAX;
}

/**
 * @brief Inserts a new step at a valid position.
 * @param index Zero-based insertion position.
 * @param mesh Shared operand.
 * @param op Directed operation.
 * @return True on success.
 */
bool BooleanGenerator::Insert(size_t index, std::shared_ptr<const Mesh> mesh, Boolean op) {
    if (index > Count() || !mesh || !Supported(op)) {
        return false;
    }
    stages_.insert(stages_.begin() + index, Stage{std::move(mesh), {}, {}, op, true});
    Invalidate(index);
    return true;
}

/**
 * @brief Changes an operand while preserving its enabled state.
 * @param index Existing position.
 * @param mesh New shared operand.
 * @param op New operation.
 * @return True on success.
 */
bool BooleanGenerator::Replace(size_t index, std::shared_ptr<const Mesh> mesh, Boolean op) {
    if (index >= Count() || !mesh || !Supported(op)) {
        return false;
    }
    auto& stage = stages_[index];
    if (stage.mesh_ != mesh) {
        stage.mesh_ = std::move(mesh);
        stage.checked_.reset();
        Invalidate(index);
    }
    return SetOperation(index, op);
}

/**
 * @brief Changes one set operation and keeps its certified operand.
 * @param index Existing position.
 * @param op Requested set operation.
 * @return True on success.
 */
bool BooleanGenerator::SetOperation(size_t index, Boolean op) {
    if (index >= Count() || !Supported(op)) {
        return false;
    }
    if (stages_[index].op_ != op) {
        stages_[index].op_ = op;
        Invalidate(index);
    }
    return true;
}

/**
 * @brief Enables or bypasses an operand in place.
 * @param index Existing position.
 * @param enabled Participation flag.
 * @return True on success.
 */
bool BooleanGenerator::SetEnabled(size_t index, bool enabled) {
    if (index >= Count()) {
        return false;
    }
    if (stages_[index].enabled_ != enabled) {
        stages_[index].enabled_ = enabled;
        Invalidate(index);
    }
    return true;
}

/**
 * @brief Rotates an interval, preserving every operand's local settings.
 * @param from Original position.
 * @param to Final position.
 * @return True for valid positions.
 */
bool BooleanGenerator::Move(size_t from, size_t to) {
    if (from >= Count() || to >= Count()) {
        return false;
    }
    if (from != to) {
        const auto first = std::min(from, to), last = std::max(from, to);
        const auto pivot = from < to ? from + 1 : from;
        std::rotate(stages_.begin() + first, stages_.begin() + pivot, stages_.begin() + last + 1);
        Invalidate(first);
    }
    return true;
}

/**
 * @brief Removes a step and any dependent prefix results.
 * @param index Existing position.
 * @return True on success.
 */
bool BooleanGenerator::Remove(size_t index) {
    if (index >= Count()) {
        return false;
    }
    stages_.erase(stages_.begin() + index);
    Invalidate(index);
    if (stages_.empty()) {
        root_.reset();
    }
    return true;
}

/**
 * @brief Releases the expression and all retained versions.
 */
void BooleanGenerator::Clear() noexcept {
    cage_.reset();
    stages_.clear();
    root_.reset();
}

/**
 * @brief Invalidates only downstream geometry, preserving checked operand snapshots.
 * @param first First affected step.
 */
void BooleanGenerator::Invalidate(size_t first) noexcept {
    cage_.reset();
    for (size_t i = first; i < Count(); ++i) {
        stages_[i].result_.reset();
    }
}

/**
 * @brief Rechecks edited operands including attribute-only writes on an existing mesh.
 * @param base Control mesh retained as a private snapshot.
 * @return Borrowed final prefix or null when any required step failed.
 */
const Detail::BooleanResult* BooleanGenerator::Evaluate(const Mesh& base) {
    recomputed_ = 0;
    bool dirty  = !root_ || !root_->mesh_->SharesStateWith(base);
    if (dirty) {
        if (!ValidInput(base)) {
            return nullptr;
        }
        root_ = Detail::BooleanResult::Input(base.MakeSnapshot(), 0);
        Invalidate(0);
    }

    auto current = root_;
    for (size_t i = 0; i < Count(); ++i) {
        auto& stage = stages_[i];
        if (!stage.enabled_) {
            continue;
        }

        /*
         * A cached operand is reusable only if all property directories
         * match. An external edit invalidates the suffix once per pass.
         */
        if (!stage.checked_ || !stage.mesh_->SharesStateWith(*stage.checked_)) {
            if (!ValidInput(*stage.mesh_)) {
                return nullptr;
            }
            if (!dirty) {
                Invalidate(i);
                dirty = true;
            }
            stage.checked_ = stage.mesh_->MakeSnapshot();
        }
        if (!stage.result_) {
            ++recomputed_;
            stage.result_ =
                Detail::BooleanResult::Combine(current, stage.checked_, i + 1, stage.op_);
            if (!stage.result_) {
                return nullptr;
            }
        }
        current = stage.result_;
    }
    return current.get();
}

/**
 * @brief Returns a detached branch without handing out any cached mesh descriptor.
 * @param base Active control mesh.
 * @param mapping Optional correspondence published only with the successful preview.
 * @return Editable checked candidate or null.
 */
std::shared_ptr<Mesh> BooleanGenerator::Preview(const Mesh& base, BooleanMap* mapping) {
    const auto* result = Evaluate(base);
    if (!result) {
        return {};
    }
    auto preview = result->mesh_->MakeSnapshot();
    if (mapping) {
        *mapping = BooleanMap(result->map_);
    }
    return preview;
}

/**
 * @brief Prepares potentially throwing copies before publishing the shared result.
 * @param base Active control version.
 * @param mapping Optional selection for the committed mesh.
 * @return True on successful publication.
 */
bool BooleanGenerator::Apply(Mesh& base, BooleanMap* mapping) {
    const auto* result = Evaluate(base);
    if (!result) {
        return false;
    }
    BooleanMap prepared;
    if (mapping) {
        prepared = result->map_;
    }
    if (!base.SharesStateWith(*result->mesh_)) {
        base = *result->mesh_;
    }
    if (mapping) {
        *mapping = std::move(prepared);
    }
    Clear();
    return true;
}

}
