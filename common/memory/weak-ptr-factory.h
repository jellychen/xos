/**
 * @file weak-ptr-factory.h
 * @brief Starts and invalidates generations of non-owning object references.
 */

#ifndef COMMON_MEMORY_WEAK_PTR_FACTORY_H
#define COMMON_MEMORY_WEAK_PTR_FACTORY_H

#include "weak-ptr.h"

#include <memory>
#include <utility>

namespace XOS::Common {

/**
 * @brief Issues weak references to a single object without extending its lifetime.
 * @tparam T Object type owned elsewhere.
 * @details Serialize access to the factory itself. Invalidation runs on the sequence that
 *          first used the current generation. Place the factory last in the target's member
 *          declarations so it invalidates refs before the other members are destroyed.
 */
template <class T>
class WeakPtrFactory final {
    static_assert(std::is_object_v<T>);

public:

    /**
     * @brief Create a factory for a non-null target without allocating a generation yet.
     * @param target Object that owns, or outlives, this factory.
     */
    explicit WeakPtrFactory(T* target) noexcept : target_(target) {
        CHECK(target);
    }

    /**
     * @brief Invalidate all current references before releasing the factory.
     */
    ~WeakPtrFactory() {
        InvalidateWeakPtrs();
    }

    /**
     * @brief Disallow copying this object's weak-reference authority.
     * @param other Factory that would otherwise be copied.
     */
    WeakPtrFactory(const WeakPtrFactory& other) = delete;

    /**
     * @brief Disallow replacing this object's weak-reference authority.
     * @param other Factory that would otherwise be copied.
     * @return This factory.
     */
    WeakPtrFactory& operator=(const WeakPtrFactory& other) = delete;

    /**
     * @brief Issue a reference in the current generation.
     * @return Weak reference or an empty handle after permanent invalidation.
     * @throws std::bad_alloc If first use of a generation cannot allocate its flag.
     */
    [[nodiscard]] WeakPtr<T> GetWeakPtr() {
        return WeakPtr<T>(target_, ShareGeneration());
    }

    /**
     * @brief Issue a const reference from a const factory.
     * @return Weak reference to the const target or an empty handle.
     * @throws std::bad_alloc If first use of a generation cannot allocate its flag.
     */
    [[nodiscard]] WeakPtr<const T> GetWeakPtr() const {
        return WeakPtr<const T>(target_, ShareGeneration());
    }

    /**
     * @brief Test whether any handles remain in the factory's current generation.
     * @return True when at least one weak reference still shares that generation.
     */
    [[nodiscard]] bool HasWeakPtrs() const noexcept {
        return generation_ && generation_.use_count() > 1;
    }

    /**
     * @brief Retire all issued handles while allowing a new generation to be issued later.
     * @pre Invalidate on the same sequence as first use while any references remain.
     */
    void InvalidateWeakPtrs() noexcept {
        auto retired = std::move(generation_);
        if (retired && retired.use_count() > 1) {
            retired->Invalidate();
        }
    }

    /**
     * @brief Retire existing references and permanently disable issuance.
     * @pre Invalidate on the same sequence as first use while any references remain.
     */
    void InvalidateWeakPtrsAndDoom() noexcept {
        doomed_ = true;
        InvalidateWeakPtrs();
    }

private:

    /**
     * @brief Obtain the current metadata and detach it after its last external reference drops.
     * @return Shared generation or an empty handle if issuance was disabled.
     * @throws std::bad_alloc If creating a new generation fails.
     */
    [[nodiscard]] std::shared_ptr<const Detail::WeakReferenceFlag> ShareGeneration() const {
        if (doomed_) {
            return {};
        }
        if (!generation_) {
            generation_ = std::make_shared<Detail::WeakReferenceFlag>();
        } else if (!HasWeakPtrs()) {
            // No handle can still access this flag until the factory issues a new one.
            generation_->Detach();
        }
        return generation_;
    }

    // Target lifetime is external. Factory operations serialize changes to the generation.

    /**
     * @brief Borrowed target address that must outlive this factory.
     */
    T* const target_;

    /**
     * @brief Shared validity flag for the current set of issued weak pointers.
     */
    mutable std::shared_ptr<Detail::WeakReferenceFlag> generation_;

    /**
     * @brief Whether invalidation permanently disabled issuing further pointers.
     */
    bool doomed_ = false;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_WEAK_PTR_FACTORY_H
