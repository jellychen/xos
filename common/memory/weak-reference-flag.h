/**
 * @file weak-reference-flag.h
 * @brief Holds the sequence binding and invalidation of one weak-pointer generation.
 */

#ifndef COMMON_MEMORY_WEAK_REFERENCE_FLAG_H
#define COMMON_MEMORY_WEAK_REFERENCE_FLAG_H

#include <atomic>
#include <cstdint>

namespace XOS::Common::Detail {

/**
 * @brief Shared metadata that outlives its target and never owns it.
 */
class WeakReferenceFlag final {
public:

    /**
     * @brief Bind on first access and check the sequence before reporting validity.
     * @return True while this generation has not been invalidated.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Observe invalidation without binding or accessing the target.
     * @return False if this generation was invalidated. True is only an advisory result.
     */
    [[nodiscard]] bool MaybeValid() const noexcept;

    /**
     * @brief Permanently invalidate the generation on its bound sequence.
     */
    void Invalidate() noexcept;

    /**
     * @brief Release the sequence binding when no weak pointers remain.
     * @pre The factory is the only owner of this flag.
     */
    void Detach() noexcept;

private:

    /**
     * @brief Bind an unused flag or enforce access on its existing sequence.
     */
    void CheckSequence() const noexcept;

    // Zero is unbound. The validity bit can be observed even on a foreign sequence.

    /**
     * @brief Owning sequence token, or zero until the flag binds to a sequence.
     */
    mutable std::atomic<std::uint64_t> sequence_{0};

    /**
     * @brief Atomic liveness state visible to off-sequence validity hints.
     */
    std::atomic<bool> valid_{true};
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_MEMORY_WEAK_REFERENCE_FLAG_H
