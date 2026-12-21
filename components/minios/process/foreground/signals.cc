/**
 * @file signals.cc
 * @brief On-demand signal metadata for low-memory foreground targets.
 */

#include "process/foreground/signals.h"

#include "abi/signal.h"
#include "abi/syscall.h"
#include "kernel/frame-allocator.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One pending signal in a stable ordered list.
 */
struct ForegroundOccurrence {
    /**
     * @brief Next signal, sorted by number and then insertion order.
     */
    ForegroundOccurrence* next_;

    /**
     * @brief Native payload bits, including pointer values on either word size.
     */
    uintptr_t value_;

    /**
     * @brief Validated one-based signal number.
     */
    unsigned number_;

    /**
     * @brief Originating process identifier at send time.
     */
    unsigned source_;

    /**
     * @brief Delivery cause reported in si_code.
     */
    int code_;
};

namespace {

constinit KernelObjectPool<ForegroundOccurrence> g_entries;

}  // namespace

int ForegroundSignals::Post(unsigned number, unsigned source, int code, uintptr_t value) noexcept {
    const auto bit      = uint64_t{1} << (number - 1);
    const bool realtime = number >= Abi::kFirstRealtimeSignal;
    if (!realtime && (pending_ & bit)) {
        return 0;
    }
    if (realtime && realtime_ == Abi::kRealtimeQueueDepth) {
        return -Abi::kAgain;
    }

    auto* entry = g_entries.Create();
    if (!entry) {
        return -Abi::kAgain;
    }
    auto** slot = &first_;
    while (*slot && (*slot)->number_ <= number) {
        slot = &(*slot)->next_;
    }
    *entry = {*slot, value, number, source, code};
    *slot  = entry;
    pending_ |= bit;
    realtime_ += realtime;
    return 0;
}

void ForegroundSignals::Take(unsigned number, siginfo_t& info) noexcept {
    auto** slot = &first_;
    while ((*slot)->number_ != number) {
        slot = &(*slot)->next_;
    }
    auto* entry = *slot;
    *slot       = entry->next_;
    if (!*slot || (*slot)->number_ != number) {
        pending_ &= ~(uint64_t{1} << (number - 1));
    }
    realtime_ -= number >= Abi::kFirstRealtimeSignal;

    info.si_signo = number;
    info.si_code  = entry->code_;
    auto& sender  = info.minios_data.sender;
    sender.pid    = entry->source_;
    static_assert(sizeof(sender.value) == sizeof(entry->value_));
    if (number == Abi::kSigChild && entry->code_ > 0) {
        sender.status = static_cast<int>(entry->value_);
    } else {
        __builtin_memcpy(&sender.value, &entry->value_, sizeof(sender.value));
    }
    g_entries.Destroy(*entry);
}

void ForegroundSignals::Discard(unsigned number) noexcept {
    while (pending_ & (uint64_t{1} << (number - 1))) {
        siginfo_t discard{};
        Take(number, discard);
    }
}

void ForegroundSignals::DiscardStops() noexcept {
    for (unsigned number = Abi::kSigStop; number <= Abi::kSigTerminalOutput; ++number) {
        Discard(number);
    }
}

void ForegroundSignals::Clear() noexcept {
    while (first_) {
        auto* entry = first_;
        first_      = entry->next_;
        g_entries.Destroy(*entry);
    }
    pending_  = 0;
    realtime_ = 0;
}

}  // namespace XOS::MiniOS::Detail
