/**
 * @file wait.cc
 * @brief Provide Windows process wakeups.
 */

#include "../region.h"
#include "../target.h"

#if defined(XOS_SME_WINDOWS)
#include <atomic>

#include <windows.h>

namespace XOS::Sme::Detail {

/**
 * @brief Wait while a shared sequence is unchanged. Callers always recheck their predicate.
 * @param epoch Shared notification word.
 * @param expected Snapshot observed before releasing the guard.
 * @param budget Positive relative budget for one sleep.
 */
void Region::Wait(std::uint32_t& epoch, std::uint32_t expected, Timeout budget) noexcept {
    /*
     * An event can be shared across processes. A waiter racing the reset restores
     * a notification for other participants if the sequence has already advanced.
     */
    std::atomic_ref word(epoch);
    if (word.load(std::memory_order_acquire) != expected) {
        return;
    }
    ResetEvent(event_);
    if (word.load(std::memory_order_acquire) != expected) {
        SetEvent(event_);
        return;
    }
    const auto milliseconds = std::chrono::ceil<std::chrono::milliseconds>(budget);
    WaitForSingleObject(event_, static_cast<DWORD>(milliseconds.count()));
}

/**
 * @brief Wake processes waiting on a shared sequence.
 * @param epoch Shared notification word updated before this call.
 */
void Region::Wake(std::uint32_t& epoch) noexcept {
    static_cast<void>(epoch);
    SetEvent(event_);
}

}  // namespace XOS::Sme::Detail
#endif
