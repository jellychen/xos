/**
 * @file heap.cc
 * @brief Native size-segregated thread caches with page-local remote free lists.
 */

#include "user/include/stdlib.h"

#include "user/include/errno.h"
#include "user/include/sys/mman.h"

#include <stdint.h>

namespace {

/**
 * @brief Native page size, minimum allocation alignment and number of small size classes.
 */
constexpr size_t kPage            = 4096;
constexpr size_t kAlignment       = 16;
constexpr size_t kClasses         = 12;
constexpr size_t kSizes[kClasses] = {16, 32, 48, 64, 96, 128, 192, 256, 384, 512, 768, 1024};

/**
 * @brief One page owned by a single allocating thread until rotation or thread exit.
 * @details Each live block pins the page independently of the owner's TLS lifetime.
 */
struct alignas(kAlignment) Slab {
    /**
     * @brief Owner-only recycled list and first unused byte.
     */
    void* local_;

    /**
     * @brief Byte offset of the next never-issued slab slot.
     */
    unsigned next_;

    /**
     * @brief Reserved references that can be handed out locally without atomic operations.
     */
    unsigned credits_;

    /**
     * @brief Concurrent producers, one consumer using atomic batch exchange.
     */
    void* remote_;

    /**
     * @brief Owner, unused credits and one reference per live or currently returning block.
     */
    unsigned references_;

    /**
     * @brief Immutable index into the block size table.
     */
    unsigned bin_;
};

static_assert(alignof(max_align_t) <= kAlignment && sizeof(Slab) == 32);

/**
 * @brief Returns the per-thread cache slots following the native errno word.
 * @return Zero-initialized slots in the reserved bottom of the native thread stack.
 */
Slab** Cache() noexcept {
    return reinterpret_cast<Slab**>(reinterpret_cast<uintptr_t>(MiniOSErrno()) + kAlignment);
}

/**
 * @brief Drops one reference after the last possible access to this page.
 * @param slab Page to release.
 * @param count One remote reference, or the owner plus its unused credits.
 */
void Drop(Slab* slab, unsigned count) noexcept {
    if (__atomic_sub_fetch(&slab->references_, count, __ATOMIC_ACQ_REL) == 0) {
        munmap(slab, kPage);
    }
}

/**
 * @brief Finds the smallest size class covering a nonzero request up to 1024 bytes.
 * @param size Requested payload size.
 * @return Index in the slab size table.
 */
unsigned Bin(size_t size) noexcept {
    if (size <= 64) {
        return static_cast<unsigned>((size - 1) >> 4);
    }

    const unsigned power = 63 - __builtin_clzll(size - 1);
    return 4 + (power - 6) * 2 + (size > (size_t{3} << (power - 1)));
}

/**
 * @brief Allocates page-aligned backing memory, rejecting representational overflow.
 * @param bytes Positive mapping length.
 * @return Zero-filled mapping or null with ENOMEM.
 */
void* Map(size_t bytes) noexcept {
    if (bytes <= (size_t{1} << 30)) {
        void* memory =
            mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (memory != MAP_FAILED) {
            return memory;
        }
#if defined(MINIOS_FOREGROUND_USER)
        /*
         * The guarded foreground window can fill with idle size classes. Release
         * their cache references once, leaving live blocks pinned during the retry.
         */
        MiniOSCollectHeap();
        memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (memory != MAP_FAILED) {
            return memory;
        }
#endif
    }
    errno = ENOMEM;
    return nullptr;
}

/**
 * @brief Places a two-word mapping record immediately before an oversized allocation.
 * @param size Positive payload bytes.
 * @param alignment Power-of-two alignment of at least 16 bytes.
 * @return Aligned payload with offset 16 or zero within its page, or null.
 */
void* Large(size_t size, size_t alignment) noexcept {
    if (size > PTRDIFF_MAX || alignment > PTRDIFF_MAX || size > PTRDIFF_MAX - alignment) {
        errno = ENOMEM;
        return nullptr;
    }

    const size_t bytes = size + alignment;
    auto*        base  = static_cast<unsigned char*>(Map(bytes));
    if (!base) {
        return nullptr;
    }

    const auto address = (reinterpret_cast<uintptr_t>(base) + alignment) & ~(alignment - 1);
    auto*      record  = reinterpret_cast<uintptr_t*>(address);
    record[-2]         = reinterpret_cast<uintptr_t>(base);
    record[-1]         = bytes;
    return record;
}

/**
 * @brief Returns an allocation's underlying small page.
 * @param pointer Valid allocation.
 * @return Null for page-aligned or header-prefixed large allocations.
 */
Slab* SmallPage(void* pointer) noexcept {
    const uintptr_t address = reinterpret_cast<uintptr_t>(pointer);
    return (address % kPage) >= sizeof(Slab) ? reinterpret_cast<Slab*>(address & ~(kPage - 1))
                                             : nullptr;
}

/**
 * @brief Routes standard and over-aligned requests to the appropriate backing store.
 * @param size Payload size, normalized to one for a zero request.
 * @param alignment Valid power-of-two alignment.
 * @return Owned storage, or null with ENOMEM.
 */
void* Allocate(size_t size, size_t alignment) noexcept {
    size = size ? size : 1;

    /*
     * Reuse ordinary classes for over-aligned small objects. Each class starts
     * at a multiple of its stride's largest power-of-two divisor.
     */
    if (size <= kSizes[kClasses - 1] && alignment <= kSizes[kClasses - 1]) {
        size = (size + alignment - 1) & ~(alignment - 1);
    } else {
        return Large(
            size, alignment > kAlignment ? (alignment < kPage ? kPage : alignment) : kAlignment);
    }
    const unsigned bin    = Bin(size);
    Slab*&         slab   = Cache()[bin];
    const size_t   stride = kSizes[bin];
    if (slab && !slab->local_ && slab->next_ + stride > kPage) {
        slab->local_ = __atomic_exchange_n(&slab->remote_, nullptr, __ATOMIC_ACQUIRE);
        if (!slab->local_) {
            Slab* retired = slab;
            slab          = nullptr;
            Drop(retired, retired->credits_ + 1);
        }
    }
    if (!slab) {
        slab = static_cast<Slab*>(Map(kPage));
        if (!slab) {
            return nullptr;
        }

        slab->bin_            = bin;
        const size_t boundary = stride & -stride;
        slab->next_           = boundary > sizeof(Slab) ? boundary : sizeof(Slab);
        slab->credits_        = kPage / kAlignment;
        slab->references_     = slab->credits_ + 1;
    } else if (!slab->credits_) {
        /*
         * Only remote returns consume credits. Replenish in bounded batches.
         */
        slab->credits_ = kPage / kAlignment;
        __atomic_fetch_add(&slab->references_, slab->credits_, __ATOMIC_RELAXED);
    }
    --slab->credits_;
    if (void* block = slab->local_) {
        slab->local_ = *static_cast<void**>(block);
        return block;
    }

    auto* block = reinterpret_cast<unsigned char*>(slab) + slab->next_;
    slab->next_ += stride;
    return block;
}

}  // namespace

/**
 * @brief Drops the current thread's cache while preserving all outstanding blocks.
 */
extern "C" void MiniOSCollectHeap() noexcept {
    Slab** cache = Cache();
    for (unsigned index = 0; index < kClasses; ++index) {
        if (Slab* slab = cache[index]) {
            cache[index] = nullptr;
            Drop(slab, slab->credits_ + 1);
        }
    }
}

/**
 * @brief Allocates max-aligned bytes.
 * @param size Requested bytes.
 * @return Owned storage or null.
 */
extern "C" void* malloc(size_t size) noexcept {
    return Allocate(size, kAlignment);
}

/**
 * @brief Recycles local blocks directly and publishes cross-thread returns atomically.
 * @param pointer Null or a live heap allocation.
 */
extern "C" void free(void* pointer) noexcept {
    if (!pointer) {
        return;
    }
    if (Slab* slab = SmallPage(pointer)) {
        auto** link = static_cast<void**>(pointer);
        if (Cache()[slab->bin_] == slab) {
            *link        = slab->local_;
            slab->local_ = pointer;
            ++slab->credits_;
            return;
        } else {
            void* head = __atomic_load_n(&slab->remote_, __ATOMIC_RELAXED);
            do {
                *link = head;
            } while (!__atomic_compare_exchange_n(
                &slab->remote_, &head, pointer, true, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
        }
        const int saved = errno;
        Drop(slab, 1);
        errno = saved;
    } else {
        auto*     record = static_cast<uintptr_t*>(pointer);
        const int saved  = errno;
        munmap(reinterpret_cast<void*>(record[-2]), record[-1]);
        errno = saved;
    }
}

/**
 * @brief Checks multiplication before zero-initializing a new array.
 * @param count Element count.
 * @param size Bytes per element.
 * @return Zero-filled allocation or null.
 */
extern "C" void* calloc(size_t count, size_t size) noexcept {
    size_t bytes;
    if (__builtin_mul_overflow(count, size, &bytes)) {
        errno = ENOMEM;
        return nullptr;
    }
    void* result = malloc(bytes);
    if (result && bytes <= kSizes[kClasses - 1]) {
        __builtin_memset(result, 0, bytes);
    }
    return result;
}

/**
 * @brief Grows allocations without losing the original on failure.
 * @param pointer Existing allocation or null.
 * @param size New size, zero to release a non-null pointer.
 * @return Resized block or null.
 */
extern "C" void* realloc(void* pointer, size_t size) noexcept {
    if (!pointer) {
        return malloc(size);
    }
    if (!size) {
        free(pointer);
        return nullptr;
    }

    const Slab*  slab     = SmallPage(pointer);
    const auto*  record   = static_cast<uintptr_t*>(pointer);
    const size_t capacity = slab ? kSizes[slab->bin_]
                                 : record[-1] - (reinterpret_cast<uintptr_t>(pointer) - record[-2]);
    if (size <= capacity) {
        return pointer;
    }
    void* replacement = malloc(size);
    if (replacement) {
        __builtin_memcpy(replacement, pointer, capacity);
        free(pointer);
    }
    return replacement;
}

/**
 * @brief Reports alignment errors directly, preserving errno and the output on failure.
 * @param result Destination pointer.
 * @param alignment Power-of-two multiple of pointer size.
 * @param size Requested bytes.
 * @return Zero, EINVAL or ENOMEM.
 */
extern "C" int posix_memalign(void** result, size_t alignment, size_t size) noexcept {
    if (!result || alignment < sizeof(void*) || (alignment & (alignment - 1))) {
        return EINVAL;
    }

    const int saved  = errno;
    void*     memory = Allocate(size, alignment);
    errno            = saved;
    if (!memory) {
        return ENOMEM;
    }
    *result = memory;
    return 0;
}

/**
 * @brief Allocates a whole number of alignment units.
 * @param alignment Power-of-two byte alignment.
 * @param size Request divisible by alignment.
 * @return Owned pointer or null with errno set.
 */
extern "C" void* aligned_alloc(size_t alignment, size_t size) noexcept {
    if (!alignment || (alignment & (alignment - 1)) || (size & (alignment - 1))) {
        errno = EINVAL;
        return nullptr;
    }

    return Allocate(size, alignment);
}
