/**
 * @file signal-set.cc
 * @brief Native signal set operations shared by all user ABIs.
 */

#include "user/include/signal.h"

#include "abi/signal.h"
#include "user/include/errno.h"

namespace {

static_assert(SIGRTMAX == XOS::MiniOS::Abi::kSignalCount);
static_assert(SIGRTMAX == sizeof(sigset_t) * 8);

/**
 * @brief Validates the signal before calculating its bit, including on 32-bit targets.
 * @param number One-based native signal number.
 * @return A single bit or zero with errno set for an invalid signal.
 */
[[nodiscard]] sigset_t SignalBit(int number) noexcept {
    if (number <= 0 || number > SIGRTMAX) {
        errno = EINVAL;
        return 0;
    }
    return sigset_t{1} << (number - 1);
}

}  // namespace

/**
 * @brief Initializes an empty set.
 * @param set Writable signal set.
 * @return Zero.
 */
extern "C" int sigemptyset(sigset_t* set) noexcept {
    *set = 0;
    return 0;
}

/**
 * @brief Includes every native signal, even those that cannot be blocked.
 * @param set Writable signal set.
 * @return Zero.
 */
extern "C" int sigfillset(sigset_t* set) noexcept {
    *set = UINT64_MAX;
    return 0;
}

/**
 * @brief Adds a signal without modifying the set on failure.
 * @param set Initialized signal set.
 * @param number Signal to include.
 * @return Zero or minus one with errno set.
 */
extern "C" int sigaddset(sigset_t* set, int number) noexcept {
    const auto bit = SignalBit(number);
    if (!bit) {
        return -1;
    }
    *set |= bit;
    return 0;
}

/**
 * @brief Removes a signal without modifying the set on failure.
 * @param set Initialized signal set.
 * @param number Signal to exclude.
 * @return Zero or minus one with errno set.
 */
extern "C" int sigdelset(sigset_t* set, int number) noexcept {
    const auto bit = SignalBit(number);
    if (!bit) {
        return -1;
    }
    *set &= ~bit;
    return 0;
}

/**
 * @brief Checks whether the supplied signal is present.
 * @param set Initialized signal set.
 * @param number Signal to test.
 * @return One for a member, zero for absence or minus one with errno set.
 */
extern "C" int sigismember(const sigset_t* set, int number) noexcept {
    const auto bit = SignalBit(number);
    return bit ? ((*set & bit) != 0) : -1;
}
