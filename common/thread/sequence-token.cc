/**
 * @file sequence-token.cc
 * @brief Supplies stable identities for thread- and sequence-affine state.
 */

#include "sequence-token.h"
#include "task-sequence-state.h"
#include "../diagnostics/check.h"

#include <atomic>
#include <limits>

namespace XOS::Common::Detail {
namespace {

/**
 * @brief The last identity allocated to any sequence or ordinary thread.
 */
constinit std::atomic<std::uint64_t> kLastSequenceToken{0};

}  // namespace

/**
 * @brief Allocate an identity with saturation so a retired token can never alias a live one.
 * @return The new identity.
 */
std::uint64_t AllocateSequenceToken() noexcept {
    auto last = kLastSequenceToken.load(std::memory_order_relaxed);
    do {
        CHECK(last != std::numeric_limits<std::uint64_t>::max());
    } while (!kLastSequenceToken.compare_exchange_weak(last, last + 1, std::memory_order_relaxed));
    return last + 1;
}

/**
 * @brief Assign a thread a stable identity even if the OS reuses native thread IDs.
 * @return Token for the current physical thread.
 */
std::uint64_t CurrentThreadToken() noexcept {
    thread_local const auto threadToken = AllocateSequenceToken();
    return threadToken;
}

/**
 * @brief Inspect the logical dispatch context before falling back to the thread's identity.
 * @return Stable token for the current execution context.
 */
std::uint64_t CurrentSequenceToken() noexcept {
    if (const auto* sequence = TaskSequenceState::current_) {
        return sequence->token_;
    }
    return CurrentThreadToken();
}

}  // namespace XOS::Common::Detail
