/**
 * @file wait.cc
 * @brief Provide Apple process wakeups.
 */

#include "../region.h"
#include "../target.h"

#if defined(XOS_SME_POSIX) && defined(__APPLE__)

#include <algorithm>
#include <thread>
#if __has_include(<os/os_sync_wait_on_address.h>)
#include <os/os_sync_wait_on_address.h>
#endif

namespace XOS::Sme::Detail {

/**
 * @brief Wait while a shared sequence is unchanged. Callers always recheck their predicate.
 * @param epoch Shared notification word.
 * @param expected Snapshot observed before releasing the guard.
 * @param budget Positive relative budget for one sleep.
 */
void Region::Wait(std::uint32_t& epoch, std::uint32_t expected, Timeout budget) noexcept {
#if __has_include(<os/os_sync_wait_on_address.h>)
    if (__builtin_available(macOS 14.4, iOS 17.4, tvOS 17.4, watchOS 10.4, visionOS 1.1, *)) {
        os_sync_wait_on_address_with_timeout(
            &epoch,
            expected,
            sizeof(epoch),
            OS_SYNC_WAIT_ON_ADDRESS_SHARED,
            OS_CLOCK_MACH_ABSOLUTE_TIME,
            static_cast<std::uint64_t>(budget.count()));
        return;
    }
#endif
    std::this_thread::sleep_for(std::min(budget, Timeout(50000)));
}

/**
 * @brief Wake processes waiting on a shared sequence.
 * @param epoch Shared notification word updated before this call.
 */
void Region::Wake(std::uint32_t& epoch) noexcept {
#if __has_include(<os/os_sync_wait_on_address.h>)
    if (__builtin_available(macOS 14.4, iOS 17.4, tvOS 17.4, watchOS 10.4, visionOS 1.1, *)) {
        os_sync_wake_by_address_all(&epoch, sizeof(epoch), OS_SYNC_WAKE_BY_ADDRESS_SHARED);
    }
#endif
}

}  // namespace XOS::Sme::Detail
#endif
