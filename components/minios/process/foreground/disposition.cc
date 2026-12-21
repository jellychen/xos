/**
 * @file disposition.cc
 * @brief Allocates signal actions only when a program changes them.
 */

#include "process/foreground/disposition.h"
#include "kernel/frame-allocator.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One owned non-default signal binding.
 */
struct ForegroundBinding {
    /**
     * @brief Next installed action for this process.
     */
    ForegroundBinding* next_;

    /**
     * @brief One-based native signal number.
     */
    unsigned number_;

    /**
     * @brief User callback, dispatcher, additional mask and delivery policy.
     */
    Abi::SignalAction action_;
};

namespace {

constinit KernelObjectPool<ForegroundBinding> g_bindings;

}  // namespace

Abi::SignalAction ForegroundDisposition::Get(unsigned number) const noexcept {
    for (auto* entry = first_; entry; entry = entry->next_) {
        if (entry->number_ == number) {
            return entry->action_;
        }
    }
    return {};
}

bool ForegroundDisposition::Set(unsigned number, const Abi::SignalAction& action) noexcept {
    auto** slot = &first_;
    while (*slot && (*slot)->number_ != number) {
        slot = &(*slot)->next_;
    }
    if (!action.handler_ && !action.mask_ && !action.flags_) {
        if (*slot) {
            auto* old = *slot;
            *slot     = old->next_;
            g_bindings.Destroy(*old);
        }
        return true;
    }
    if (!*slot) {
        *slot = g_bindings.Create();
        if (!*slot) {
            return false;
        }
        (*slot)->number_ = number;
    }
    (*slot)->action_ = action;
    return true;
}

bool ForegroundDisposition::Inherit(const ForegroundDisposition& parent, bool clone) noexcept {
    for (auto* entry = parent.first_; entry; entry = entry->next_) {
        if ((clone || entry->action_.handler_ == Abi::kSigIgnore) &&
            !Set(entry->number_, entry->action_)) {
            Clear();
            return false;
        }
    }
    return true;
}

void ForegroundDisposition::Clear(bool preserveIgnored, uint64_t defaults) noexcept {
    auto** slot = &first_;
    while (*slot) {
        auto* entry = *slot;
        if (preserveIgnored && entry->action_.handler_ == Abi::kSigIgnore &&
            !(defaults & (uint64_t{1} << (entry->number_ - 1)))) {
            slot = &entry->next_;
        } else {
            *slot = entry->next_;
            g_bindings.Destroy(*entry);
        }
    }
}

}  // namespace XOS::MiniOS::Detail
