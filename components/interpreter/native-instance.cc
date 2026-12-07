/**
 * @file native-instance.cc
 * @brief Releases native class instances after V8 collects their wrappers.
 */

#include "native-instance.h"

namespace XOS::Interpreter::Detail {

/**
 * @brief Reset the weak handle before any user destructor may run.
 * @param info Weak callback parameters for the collected instance.
 */
void NativeInstance::ResetHandle(const v8::WeakCallbackInfo<NativeInstance>& info) {
    /** @brief Instance whose remaining GC work may be scheduled on the V8 platform. */
    auto* instance = info.GetParameter();
    instance->wrapper_.Reset();
    ++instance->runtime_->pending_weak_callbacks_;
    info.SetSecondPassCallback(ReleaseObject);
}

/**
 * @brief Remove the record, allowing the shared native instance to be destroyed.
 * @param info Weak callback parameters for the collected instance.
 */
void NativeInstance::ReleaseObject(const v8::WeakCallbackInfo<NativeInstance>& info) {
    /** @brief Instance record kept alive by its runtime through both GC callbacks. */
    auto* instance = info.GetParameter();
    --instance->runtime_->pending_weak_callbacks_;

    /** @brief Runtime queue that releases native objects after the GC callback has returned. */
    auto& retired = instance->runtime_->retired_instances_;
    retired.splice(retired.begin(), instance->runtime_->instances_, instance->entry_);
}

}  // namespace XOS::Interpreter::Detail
