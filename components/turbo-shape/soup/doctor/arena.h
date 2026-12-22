/**
 * @file arena.h
 * @brief Provides bounded inline storage for a single repair phase or working mesh.
 */

#ifndef TS_SOUP_DOCTOR_ARENA_H
#define TS_SOUP_DOCTOR_ARENA_H

#include <array>
#include <cstddef>
#include <memory>
#include <memory_resource>

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Owns scratch pages on the calling thread. Destroy all clients before this arena.
 */
class Arena final {
public:

    /**
     * @brief Uses the inline page for small tasks and a pre-sized first page for large ones.
     * @param bytes Expected working bytes. This hint is never a hard capacity limit.
     */
    explicit Arena(size_t bytes = 0);

    /**
     * @brief Supplies a non-owning allocator for phase-local containers.
     * @return Resource valid until this arena is destroyed on the same thread.
     */
    [[nodiscard]] std::pmr::memory_resource* Resource() noexcept;

private:

    /**
     * @brief First two KiB of scratch space, declared before the resource that refers to it.
     */
    alignas(std::max_align_t) std::array<std::byte, 2048> storage_;

    /**
     * @brief Exact initial block for a large known working set, released after the arena.
     */
    std::unique_ptr<std::byte[]> block_;

    /**
     * @brief Bump allocator that returns all overflow pages together at scope exit.
     */
    std::pmr::monotonic_buffer_resource memory_;
};

}

#endif
