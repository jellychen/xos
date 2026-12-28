/**
 * @file transformer.cc
 * @brief Selection, pointer capture and reversible editor transactions.
 */

#include "transformer.h"
#include "control-state.h"
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Create one weak selection without modifying the target's scene membership.
 * @param target Initial object, or null for an idle tool.
 */
Transformer::Transformer(const std::shared_ptr<Object3D>& target) : EditorControl(100, true) {
    state_->target_ = target;
}

/**
 * @brief Switch the selection between edits.
 * @param target New weak selection or null.
 * @return This control.
 */
Transformer& Transformer::Attach(const std::shared_ptr<Object3D>& target) {
    return Attach(target, 0);
}

/**
 * @brief Apply pivot clearance to this attachment only, including its hit paths.
 * @param target Weakly observed node.
 * @param clearance Logical radius occupied by the pivot symbol.
 * @return This control.
 */
Transformer& Transformer::Attach(const std::shared_ptr<Object3D>& target, float clearance) {
    if (!std::isfinite(clearance) || clearance < 0) {
        throw std::invalid_argument("Invalid pivot clearance");
    }
    /*
     * Selecting the same node during a drag must not reset its undo snapshot.
     */
    if (target != Target() || !target || state_->clearance_ != clearance) {
        Cancel();
        state_->hover_     = Handle::NONE;
        state_->target_    = target;
        state_->clearance_ = clearance;
    }
    return *this;
}

/**
 * @brief Stop editing and relinquish the selection.
 */
void Transformer::Detach() {
    Attach({});
}

/**
 * @brief Acquire ownership for the duration of a single operation.
 * @return Current target, or null if it has expired.
 */
std::shared_ptr<Object3D> Transformer::Target() const noexcept {
    return state_->target_.lock();
}

/**
 * @brief Cancel a drag before changing the available constraints.
 * @param mode Visible handle family.
 * @return This control.
 */
Transformer& Transformer::SetMode(Mode mode) {
    if (state_->mode_ != mode) {
        Cancel();
        state_->hover_ = Handle::NONE;
        state_->mode_  = mode;
    }
    return *this;
}

}
