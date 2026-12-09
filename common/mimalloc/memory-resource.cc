/**
 * @file memory-resource.cc
 * @brief Routes standard polymorphic allocator requests through mimalloc.
 */

#include "memory-resource.h"

#if COMMON_MIMALLOC_HAS_PMR
#include "allocator.h"

#include <cstddef>
#include <exception>
#include <new>

namespace XOS::Common::Mimalloc {

namespace {

/**
 * @brief Implements the process-wide memory resource returned by MemoryResource.
 */
class Resource final : public std::pmr::memory_resource {
private:

    /**
     * @brief Allocates aligned bytes for a polymorphic allocator.
     * @param size Requested size in bytes.
     * @param alignment Requested alignment in bytes.
     * @return An owned block for the calling allocator.
     * @throws std::bad_alloc If the requested storage cannot be allocated.
     */
    void* do_allocate(std::size_t size, std::size_t alignment) override {
        // PMR requires an exception on failure instead of a null pointer.
        if (void* block = AllocateAligned(size, alignment)) {
            return block;
        }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        throw std::bad_alloc();
#else
        std::terminate();
#endif
    }

    /**
     * @brief Releases storage allocated by this resource.
     * @param block The owned block to release.
     * @param size Original requested size, unused by mimalloc's general deallocator.
     * @param alignment Original requested alignment, unused by the general deallocator.
     */
    void do_deallocate(void* block, std::size_t /*size*/, std::size_t /*alignment*/) noexcept
        override {
        Deallocate(block);
    }

    /**
     * @brief Checks whether another resource shares this resource's identity.
     * @param other A resource to compare.
     * @return True when both references denote the same resource.
     */
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }
};

}  // namespace

/**
 * @brief Shares one resource with both ordinary and static-lifetime containers.
 * @return The borrowed resource constructed without a dynamic allocation.
 */
std::pmr::memory_resource* MemoryResource() noexcept {
    // Static storage avoids teardown ordering dependencies in global PMR containers.
    alignas(Resource) static std::byte storage[sizeof(Resource)];

    // Function-local initialization constructs the resource once across threads.
    static auto* const resource = ::new (storage) Resource;
    return resource;
}

}  // namespace XOS::Common::Mimalloc

#endif  // COMMON_MIMALLOC_HAS_PMR
