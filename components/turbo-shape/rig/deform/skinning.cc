/**
 * @file skinning.cc
 * @brief Changes the skinning policy with normal publication and undo semantics.
 */

#include "skinning.h"

#include "rig/state.h"

namespace XOS::TS::Rig {

/**
 * @brief Reads the current deformation policy.
 * @return Linear before binding or the active mesh policy.
 */
Skinning Session::GetSkinning() const noexcept {
    return current_ ? current_->skinning_ : Skinning::LINEAR;
}

/**
 * @brief Re-evaluates the displayed mesh using the requested blending rule.
 * @param mode Linear or dual quaternion blending.
 * @return Failure preserves the previous preview, policy and undo history.
 */
Result Session::SetSkinning(Skinning mode) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (mode != Skinning::LINEAR && mode != Skinning::DUAL_QUATERNION) {
        return {Status::INVALID};
    }
    if (mode == current_->skinning_) {
        return {};
    }
    auto next       = std::make_shared<Detail::State>(*current_);
    next->skinning_ = mode;
    return Publish(next);
}

}
