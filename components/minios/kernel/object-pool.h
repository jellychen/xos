/**
 * @file object-pool.h
 * @brief Page-backed fixed-size objects for serialized kernel subsystems.
 */

#ifndef MINIOS_KERNEL_OBJECT_POOL_H
#define MINIOS_KERNEL_OBJECT_POOL_H

#include "kernel/placement.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Packs objects into aligned frames, returning empty frames immediately.
 * @details Only non-full frames are linked. Object addresses never move. The caller
 * serializes all operations and releases all external references before Destroy.
 * @tparam T Kernel object initialized from an empty initializer list.
 * @tparam PageBytes Power-of-two frame size.
 * @tparam Claim Obtains an aligned frame or zero on exhaustion.
 * @tparam Release Returns a previously obtained frame.
 */
template <
    typename T,
    size_t PageBytes,
    uintptr_t (*Claim)() noexcept,
    void (*Release)(uintptr_t) noexcept>
class ObjectPool {
private:

    /**
     * @brief In-frame metadata preceding the aligned object slots.
     */
    struct Slab {
        /**
         * @brief Previous slab with free capacity.
         */
        Slab* previous_;

        /**
         * @brief Next slab with free capacity.
         */
        Slab* next_;

        /**
         * @brief Head of the reusable slot chain.
         */
        void* recycled_;

        /**
         * @brief Number of slots issued at least once.
         */
        unsigned issued_;

        /**
         * @brief Number of objects still allocated from the slab.
         */
        unsigned live_;
    };

    /**
     * @brief Alignment required by both objects and free links.
     */
    static constexpr size_t kAlignment = alignof(T) > alignof(void*) ? alignof(T) : alignof(void*);

    /**
     * @brief Byte offset of the first aligned slot after the slab header.
     */
    static constexpr size_t kStart = (sizeof(Slab) + kAlignment - 1) & ~(kAlignment - 1);

    /**
     * @brief Padded byte distance between neighboring slots.
     */
    static constexpr size_t kStride = (sizeof(T) + kAlignment - 1) & ~(kAlignment - 1);
    static_assert(PageBytes && !(PageBytes & (PageBytes - 1)) && kStart + kStride <= PageBytes);

    /**
     * @brief Maximum number of objects that fit in one slab.
     */
    static constexpr size_t kCapacity = (PageBytes - kStart) / kStride;

    /**
     * @brief Head of the doubly linked list of frames with free slots.
     */
    Slab* available_ = nullptr;

    /**
     * @brief Publishes a new or formerly full frame.
     */
    void Link(Slab& slab) noexcept {
        slab.previous_ = nullptr;
        slab.next_     = available_;
        if (available_) {
            available_->previous_ = &slab;
        }
        available_ = &slab;
    }

    /**
     * @brief Removes a full or emptied frame from the allocation list.
     */
    void Unlink(Slab& slab) noexcept {
        if (slab.previous_) {
            slab.previous_->next_ = slab.next_;
        } else {
            available_ = slab.next_;
        }
        if (slab.next_) {
            slab.next_->previous_ = slab.previous_;
        }
    }

public:

    constexpr ObjectPool() noexcept          = default;
    ObjectPool(const ObjectPool&)            = delete;
    ObjectPool& operator=(const ObjectPool&) = delete;

    /**
     * @brief Takes a recycled slot or advances the unused suffix of the first frame.
     * @return Newly constructed object, or null if no physical frame was available.
     */
    [[nodiscard]] T* Create() noexcept {
        if (!available_) {
            const uintptr_t frame = Claim();
            if (!frame) {
                return nullptr;
            }
            Link(*new (reinterpret_cast<void*>(frame)) Slab{});
        }
        Slab& slab = *available_;
        void* slot = slab.recycled_;
        if (slot) {
            slab.recycled_ = *static_cast<void**>(slot);
        } else {
            slot = reinterpret_cast<void*>(
                reinterpret_cast<uintptr_t>(&slab) + kStart + kStride * slab.issued_++);
        }
        if (++slab.live_ == kCapacity) {
            Unlink(slab);
        }
        return new (slot) T{};
    }

    /**
     * @brief Destroys a live object and returns its slot or whole frame.
     * @param object Exclusive object previously created by this pool.
     */
    void Destroy(T& object) noexcept {
        const uintptr_t frame = reinterpret_cast<uintptr_t>(&object) & ~(PageBytes - 1);
        auto&           slab  = *reinterpret_cast<Slab*>(frame);
        void*           slot  = &object;
        object.~T();
        const bool full = slab.live_ == kCapacity;
        if (!--slab.live_) {
            if (!full) {
                Unlink(slab);
            }
            slab.~Slab();
            Release(frame);
            return;
        }

        slab.recycled_ = new (slot) void*(slab.recycled_);
        if (full) {
            Link(slab);
        }
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
