/**
 * @file arena.h
 * @brief Fixed-capacity aligned bump allocation for the lifetime of one geometry snapshot.
 */

#ifndef TS_OCCLUSION_ARENA_H
#define TS_OCCLUSION_ARENA_H

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace XOS::TS::Detail {

/**
 * @brief Owns one aligned block shared by trivially destructible arrays.
 * @details Reserve the full layout before taking pointers. Allocation and reset require
 * exclusive access. No operation relocates live arrays except an explicit growth request.
 */
class Arena final {
public:

    /**
     * @brief Starts with no block or allocation requests.
     */
    Arena() noexcept = default;

    /**
     * @brief Releases all arrays with a single matching aligned delete.
     */
    ~Arena() {
        if (base_) {
            ::operator delete(base_, std::align_val_t{alignment_});
        }
    }

    /**
     * @brief Prevents copying exclusive ownership of the allocation.
     */
    Arena(const Arena&) = delete;

    /**
     * @brief Prevents replacing a live block through a shallow copy.
     */
    Arena& operator=(const Arena&) = delete;

    /**
     * @brief Grows to the requested byte capacity without touching the new pages.
     * @param bytes Required total capacity including alignment padding.
     * @throws std::bad_alloc On allocation failure, leaving old storage and cursor intact.
     * @details Successful growth invalidates previous allocations. Smaller requests leave
     * the current cursor untouched.
     */
    void Reserve(std::size_t bytes) {
        if (bytes > capacity_) {
            auto* block =
                static_cast<std::byte*>(::operator new(bytes, std::align_val_t{alignment_}));
            if (base_) {
                ::operator delete(base_, std::align_val_t{alignment_});
            }
            base_     = block;
            capacity_ = bytes;
            used_     = 0;
        }
    }

    /**
     * @brief Starts an uninitialized array at the next suitably aligned address.
     * @tparam Value Trivial element type with alignment no greater than the block alignment.
     * @param count Element count. A zero count consumes no space and returns null.
     * @return Borrowed array valid until reset, growth or destruction of its owner.
     * @throws std::bad_alloc For insufficient room or a count exceeding the size limit.
     */
    template <typename Value>
    [[nodiscard]] Value* Allocate(std::size_t count) {
        static_assert(std::is_trivial_v<Value> && alignof(Value) <= alignment_);
        if (!count) {
            return nullptr;
        }

        /*
         * Subtract padding before testing the element count. Only multiply after
         * the capacity check, so neither an offset nor the byte count can wrap.
         */
        const auto padding = (std::size_t(0) - used_) & (alignof(Value) - 1);
        const auto free    = capacity_ - used_;
        if (padding > free || count > (free - padding) / sizeof(Value)) {
            throw std::bad_alloc();
        }
        const auto offset = used_ + padding;
        auto*      result = ::new (static_cast<void*>(base_ + offset)) Value[count];
        used_             = offset + count * sizeof(Value);
        return result;
    }

    /**
     * @brief Invalidates all previous slices in constant time without clearing or freeing memory.
     */
    void Reset() noexcept {
        used_ = 0;
    }

    /**
     * @brief Exchanges ownership without moving payload bytes or changing their addresses.
     * @param other Exclusive owner of the other block, possibly empty.
     */
    void Swap(Arena& other) noexcept {
        std::swap(base_, other.base_);
        std::swap(capacity_, other.capacity_);
        std::swap(used_, other.used_);
    }

    /**
     * @brief Reports the retained byte capacity including unused space.
     * @return Total reserved bytes, zero before the first reservation.
     */
    [[nodiscard]] std::size_t Capacity() const noexcept {
        return capacity_;
    }

private:

    /**
     * @brief Base address alignment in bytes, matching the four-way node records.
     */
    static constexpr std::size_t alignment_ = 128;

    /**
     * @brief Start of the exclusively owned aligned block, null before reservation.
     */
    std::byte* base_ = nullptr;

    /**
     * @brief Total bytes available in the block, including room retained across resets.
     */
    std::size_t capacity_ = 0;

    /**
     * @brief First unassigned byte offset, counting padding consumed by prior slices.
     */
    std::size_t used_ = 0;
};

}

#endif
