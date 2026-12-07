/**
 * @file weak-reference-flag.cc
 * @brief Enforces sequence-affine access to weakly referenced objects.
 */

#include "weak-reference-flag.h"
#include "../diagnostics/check.h"
#include "../thread/sequence-token.h"

namespace XOS::Common::Detail {

/**
 * @brief Validate the calling sequence before observing this generation.
 * @return True when the factory has not retired this flag.
 */
bool WeakReferenceFlag::IsValid() const noexcept {
    CheckSequence();
    return MaybeValid();
}

/**
 * @brief Read the advisory invalidation bit without touching the target.
 * @return True when no invalidation has been observed.
 */
bool WeakReferenceFlag::MaybeValid() const noexcept {
    return valid_.load(std::memory_order_acquire);
}

/**
 * @brief Publish invalidation to all observers.
 */
void WeakReferenceFlag::Invalidate() noexcept {
    CheckSequence();
    valid_.store(false, std::memory_order_release);
}

/**
 * @brief Return an unshared flag to the unbound state.
 */
void WeakReferenceFlag::Detach() noexcept {
    sequence_.store(0, std::memory_order_relaxed);
}

/**
 * @brief Keep every target access and invalidation on the same execution sequence.
 */
void WeakReferenceFlag::CheckSequence() const noexcept {
    const auto current = CurrentSequenceToken();
    auto       bound   = sequence_.load(std::memory_order_relaxed);
    if (bound == 0) {
        if (sequence_.compare_exchange_strong(bound, current, std::memory_order_relaxed)) {
            return;
        }
    }
    CHECK(bound == current);
}

}  // namespace XOS::Common::Detail
