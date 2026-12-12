/**
 * @file arena.h
 * @brief Monotonic aligned storage for trivially destructible graph nodes.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_ARENA_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_ARENA_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Own aligned graph storage until the current operation ends.
 */
class Arena {
    template <size_t>
    friend class LocalArena;

    /**
     * @brief First heap block held inline to avoid allocating a one-element ownership array.
     */
    std::unique_ptr<std::byte[]> first_;

    /**
     * @brief Subsequent backing allocations retained until the arena is destroyed.
     */
    std::vector<std::unique_ptr<std::byte[]>> blocks_;

    /**
     * @brief First unallocated byte in the active block.
     */
    std::byte* next_ = nullptr;

    /**
     * @brief Unused bytes in the active block.
     */
    size_t left_ = 0;

    /**
     * @brief Target size in bytes for the next backing block.
     */
    size_t capacity_;

    /**
     * @brief Advance the arena cursor, growing the backing store if necessary.
     * @param n Requested byte count.
     * @param align Required power-of-two alignment in bytes.
     * @return Aligned bytes valid until arena destruction.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    void* Allocate(size_t n, size_t align) {
        size_t pad = (-reinterpret_cast<uintptr_t>(next_)) & (align - 1);
        if (left_ < pad + n) {
            size_t bytes = std::max(n, capacity_);
            auto   block = std::make_unique_for_overwrite<std::byte[]>(bytes);
            auto*  start = block.get();
            if (first_) {
                blocks_.push_back(std::move(block));
            } else {
                first_ = std::move(block);
            }
            next_     = start;
            left_     = bytes;
            capacity_ = std::min<size_t>(bytes * 2, 65536);
            pad       = 0;
        }
        auto p = next_ + pad;
        next_ += pad + n;
        left_ -= pad + n;
        return p;
    }

public:

    /**
     * @brief Initialize an empty arena with a requested first block size.
     * @param capacity Initial allocation size in bytes.
     */
    explicit Arena(size_t capacity = 4096) : capacity_(capacity) {
    }

    /**
     * @brief Construct a trivially destructible node in aligned arena storage.
     * @param args Arguments forwarded to the node constructor.
     * @return Borrowed storage valid until the owning arena is destroyed.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    template <class T, class... Args>
    T* Make(Args&&... args) {
        static_assert(std::is_trivially_destructible_v<T>);
        return new (Allocate(sizeof(T), alignof(T))) T(std::forward<Args>(args)...);
    }

    /**
     * @brief Construct a contiguous array whose lifetime ends with the arena.
     * @param n Number of objects to construct.
     * @return Borrowed storage valid until the owning arena is destroyed.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    template <class T>
    T* MakeArrayDefault(size_t n) {
        static_assert(std::is_trivially_destructible_v<T>);
        return new (Allocate(n * sizeof(T), alignof(T))) T[n];
    }
};

}

#endif
