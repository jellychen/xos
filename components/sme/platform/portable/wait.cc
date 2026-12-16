/**
 * @file wait.cc
 * @brief Provide portable process wakeups.
 */

#include "../region.h"
#include "../target.h"

#if !defined(XOS_SME_WINDOWS) && !defined(XOS_SME_POSIX)

namespace XOS::Sme::Detail {

/**
 * @brief Wait while a shared sequence is unchanged. Callers always recheck their predicate.
 * @param epoch Shared notification word.
 * @param expected Snapshot observed before releasing the guard.
 * @param budget Positive relative budget for one sleep.
 */
void Region::Wait(std::uint32_t& epoch, std::uint32_t expected, Timeout budget) noexcept {
    static_cast<void>(epoch);
    static_cast<void>(expected);
    static_cast<void>(budget);
}

/**
 * @brief Wake processes waiting on a shared sequence.
 * @param epoch Shared notification word updated before this call.
 */
void Region::Wake(std::uint32_t& epoch) noexcept {
    static_cast<void>(epoch);
}

}  // namespace XOS::Sme::Detail
#endif
