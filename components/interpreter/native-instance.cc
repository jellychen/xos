/**
 * @file native-instance.cc
 * @brief Releases native class instances after V8 collects their wrappers.
 */

#include "native-instance.h"

#include "runtime.h"

namespace XOS::Interpreter::Detail {

/**
 * @brief Reset the weak handle before any user destructor may run.
 * @param info Weak callback parameters for the collected instance.
 */
void NativeInstance::ResetHandle(const v8::WeakCallbackInfo<NativeInstance>& info) {
    /** @brief Record being unlinked from its V8 wrapper. */
    auto* instance = info.GetParameter();
    instance->wrapper_.Reset();
    --instance->runtime_->live_instances_;
    /** @brief Queue using only native writes so no destructor runs inside V8's GC. */
    auto& retired           = instance->runtime_->retired_instances_;
    instance->next_retired_ = retired;
    retired                 = instance;
    instance->runtime_->QueueCollected();
}

/**
 * @brief Obtain a strong reference to the instance for a typed C++ callback.
 * @return Native ownership while the original instance is alive.
 */
std::shared_ptr<void> NativeInstance::LockObject() const noexcept {
    if (const auto* owned = std::get_if<std::shared_ptr<void>>(&owner_)) {
        return *owned;
    }
    return std::get<std::weak_ptr<void>>(owner_).lock();
}

/**
 * @brief Disambiguate identical addresses with different native owners.
 * @param object Instance currently being returned to JS.
 * @return True if the wrapper and the pointer share a control block.
 */
bool NativeInstance::HasOwner(const std::shared_ptr<void>& object) const noexcept {
    return std::visit(
        [&](const auto& owner) {
            return !owner.owner_before(object) && !object.owner_before(owner);
        },
        owner_);
}

}  // namespace XOS::Interpreter::Detail
